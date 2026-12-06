/* Copyright 2024 Armel F4HWN
 * https://github.com/armel
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 * You may obtain a copy of the License at
 *
 *     http://www.apache.org/licenses/LICENSE-2.0
 *
 *     Unless required by applicable law or agreed to in writing, software
 *     distributed under the License is distributed on an "AS IS" BASIS,
 *     WITHOUT WARRANTIES OR CONDITIONS OF ANY KIND, either express or implied.
 *     See the License for the specific language governing permissions and
 *     limitations under the License.
 */

#include <string.h>

#include "debugging.h"
#ifdef ENABLE_AIRCOPY_UART
#include "app/aircopy.h"
#endif
#include "driver/st7565.h"
#include "k5viewer.h"
#include "misc.h"
#include "scheduler.h"
#ifdef ENABLE_UART
#include "driver/uart.h"
#endif
#ifdef ENABLE_USB
#include "driver/vcp.h"
#endif
#ifdef ENABLE_BT
#include "driver/bluetooth.h"
#endif
#include "driver/keyboard.h"
#include "driver/bk4819.h"
#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
#include "app/rxtx_log.h"
#endif

// SRAM optimization: minimize static allocations
// - previousHash: one fingerprint per 8-byte chunk instead of a full
//   1024-byte copy of the previous frame (chunks are only compared,
//   never retransmitted from history). A 16-bit fingerprint keeps the
//   collision odds at ~1/65536 per chunk, so a stale chunk slipping
//   through is rare; the forcedBlock rotation repairs that residual
//   within at most 128 frames.
// Stack optimization: chunks are computed on demand straight from
// gStatusLine/gFrameBuffer instead of building the whole 1024-byte
// frame on the stack. Changed chunks are tracked in a 16-byte bitmap.
// Peak stack drops from ~1.3 KB to ~40 bytes, at the cost of
// transforming each transmitted chunk twice (negligible next to the
// blocking UART transfer).
static uint16_t previousHash[128];
static uint8_t previousStateFlags = 0xFF;
static uint8_t forcedBlock = 0;
static uint8_t keepAlive = 3;
static bool hasConnectionPing = false;
static bool wasConnected = false;
#ifdef ENABLE_BT
// BLE transport through the PHY6235 bridge. Frames go in bursts of up to
// K5VIEWER_BT_BURST_FRAMES, one every K5VIEWER_BT_BURST_GAP_10MS so the
// bridge has sent the previous one; UV Studio writes nothing during a burst
// and acknowledges its last frame. A burst carries as many display updates
// as the LCD produces meanwhile: the chunk fingerprints are committed as
// they are sent, and the chunks of a burst UV Studio did not fully receive
// (wrong or missing ACK) are sent again. One ACK round trip costs about
// 140 ms (write with response, then the reply delay of BT_ReplyAllowed):
// with one frame per ACK the link stayed at 7 frames/s, and with one
// display update per ACK at about 3 updates/s.
enum {
    // LCD data per BLE frame, plus the 7-byte K5Viewer envelope and the
    // 8-byte stock UART envelope: 147 bytes on the wire, one notification.
    // 63 bytes (78 on the wire) are proven: bursts of them ran for minutes
    // at 12 frames/s. Frames of 143 to 148 bytes killed the PHY6235 when
    // they reached it 30 or 60-70 ms after a write; never tried with the
    // 90 ms of BT_ReplyAllowed. A busy screen update (S-meter, spectrum)
    // fits in one 132-byte frame: twice the updates per second. If the link
    // dies on the first frames, go back to 63.
    K5VIEWER_BT_PAYLOAD = 132,
    K5VIEWER_BT_MAX_CHUNKS = 64,            // chunks per display update
    K5VIEWER_BT_ENTRY_MAX = 10,
    K5VIEWER_BT_CHUNK_BYTES = 8,
};
static uint8_t bluetoothPayload[K5VIEWER_BT_PAYLOAD + 1];  // + 0x0A end
static bool bluetoothK5ViewerActive = false;
static uint8_t bluetoothRefreshChunk = 128;
static uint8_t bluetoothNextChunk;
static uint32_t bluetoothLastFrame10ms;
static uint32_t bluetoothLastPing10ms;
static uint32_t bluetoothLastScan10ms;
static bool bluetoothFrameInFlight;
static bool bluetoothBurstNext;      // the frame in flight announced another
static uint8_t bluetoothBurstFrames;
// Chunks sent since the last acknowledged burst, one bit each.
static uint8_t bluetoothBurstChunks[128 / 8];
// Display content not scanned yet (redraw since the last scan).
static bool bluetoothDirty;
// Display update being sent: every chunk the viewer does not have, copied in
// a single scan so that they all show the same instant. An update takes
// several frames; UV Studio stages them and draws the screen only with the
// frame that completes the update. Sent straight from the LCD buffer, the
// frames mixed rows of two screens (old and new channel name) whenever the
// display changed faster than the link could follow, e.g. while scrolling.
static bool bluetoothUpdateActive;
static bool bluetoothUpdateShown;    // the last frame of the update draws it
static bool bluetoothUpdateHeld;     // the previous update was not drawn
static uint8_t bluetoothUpdateCount;
static uint8_t bluetoothUpdateSent;  // chunks sent
static uint8_t bluetoothFrameEnd;    // first chunk after the frame being built
static uint8_t bluetoothUpdateRefresh;
static uint8_t bluetoothUpdateNextChunk;
static uint8_t bluetoothRepairChunk;
static uint8_t bluetoothUpdateIdx[K5VIEWER_BT_MAX_CHUNKS];
static uint8_t bluetoothUpdateData[K5VIEWER_BT_MAX_CHUNKS][K5VIEWER_BT_CHUNK_BYTES];
#endif
static int32_t gpsLatitudeCas;
static int32_t gpsLongitudeCas;
static uint32_t gpsUpdated10ms;
static bool gpsValid;
#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
static uint32_t previousRfLogSignature = 0;
static bool rfLogSent = false;
// Pagination bound of the history dump: rows with trafficSeq below this
// value remain to be sent; HISTORY_START arms a new dump, 0 means done.
static uint32_t rfLogHistoryBefore = RXTX_LOG_K5VIEWER_HISTORY_START;
#endif

#define K5VIEWER_GPS_LAT_MAX_CAS 32400000L
#define K5VIEWER_GPS_LON_MAX_CAS 64800000L
#define K5VIEWER_GPS_MAX_AGE_10MS 1500u
#define K5VIEWER_BT_ACK_TIMEOUT_10MS  100u  // > UV Studio's 500 ms burst stall + ACK write
#define K5VIEWER_BT_BURST_FRAMES      6u    // UV Studio keys wait for the end of a burst
#define K5VIEWER_BT_BURST_GAP_10MS    5u    // > 40 ms: about one connection interval
#define K5VIEWER_BT_BURST_LATE_10MS   15u   // well before UV Studio's 500 ms stall ACK
#define K5VIEWER_BT_SESSION_GAP_10MS  50u
#define K5VIEWER_BT_LINK_TIMEOUT_10MS 150u  // no ping for 1.5 s: link lost

#ifdef ENABLE_BT
static void K5VIEWER_BluetoothResetUpdate(void)
{
    bluetoothUpdateActive = false;
    bluetoothUpdateHeld = false;
    bluetoothUpdateCount = 0;
    bluetoothUpdateSent = 0;
    bluetoothFrameEnd = 0;
    bluetoothBurstNext = false;
    memset(bluetoothBurstChunks, 0, sizeof(bluetoothBurstChunks));
}
#endif

bool K5VIEWER_SetGps(int32_t lat_cas, int32_t lon_cas)
{
    if (lat_cas < -K5VIEWER_GPS_LAT_MAX_CAS || lat_cas > K5VIEWER_GPS_LAT_MAX_CAS ||
        lon_cas < -K5VIEWER_GPS_LON_MAX_CAS || lon_cas > K5VIEWER_GPS_LON_MAX_CAS)
        return false;

    gpsLatitudeCas = lat_cas;
    gpsLongitudeCas = lon_cas;
    gpsUpdated10ms = SCHEDULER_GetTick10ms();
    gpsValid = true;
    return true;
}

bool K5VIEWER_GetGps(int32_t *lat_cas, int32_t *lon_cas)
{
    if (!gpsValid ||
        SCHEDULER_GetTick10ms() - gpsUpdated10ms > K5VIEWER_GPS_MAX_AGE_10MS)
        return false;

    if (lat_cas != NULL)
        *lat_cas = gpsLatitudeCas;
    if (lon_cas != NULL)
        *lon_cas = gpsLongitudeCas;
    return true;
}

// FNV-1a over one 8-byte chunk, folded to 16 bits
static uint16_t K5VIEWER_Hash(const uint8_t *data)
{
    uint32_t h = 2166136261u;
    for (uint8_t i = 0; i < 8; i++) {
        h = (h ^ data[i]) * 16777619u;
    }
    return (uint16_t)(h ^ (h >> 16));
}

void K5VIEWER_ParseInput(void)
{
#ifdef ENABLE_AIRCOPY_UART
    if (gAircopyState == AIRCOPY_TRANSFER && AIRCOPY_UsesUart())
        return;
#endif

    if (K5VIEWER_IsLocked())
        return;

#ifdef ENABLE_UART
    if (UART_IsCableConnected()) {
        keepAlive = 15;
        hasConnectionPing = true;
        gUSB_K5ViewerEnabled = false;
#ifdef ENABLE_BT
        bluetoothK5ViewerActive = false;
#endif
        return;
    }
#endif

#ifdef ENABLE_BT
    if (BT_K5ViewerPing()) {
        const uint32_t now10ms = SCHEDULER_GetTick10ms();
        const bool newSession = !bluetoothK5ViewerActive ||
                                now10ms - bluetoothLastPing10ms > K5VIEWER_BT_SESSION_GAP_10MS;
        bluetoothLastPing10ms = now10ms;
        keepAlive = 15;
        hasConnectionPing = true;
        gUSB_K5ViewerEnabled = false;
        bluetoothK5ViewerActive = true;
        if (newSession) {
            wasConnected = false;
            bluetoothRefreshChunk = 0;
            bluetoothNextChunk = 0;
            bluetoothFrameInFlight = false;
            K5VIEWER_BluetoothResetUpdate();
            bluetoothDirty = true;
        }
        return;
    }
#endif

#ifdef ENABLE_USB
    if (VCP_K5ViewerPing()) {
        keepAlive = 15;
        hasConnectionPing = true;
        gUSB_K5ViewerEnabled = true;
#ifdef ENABLE_BT
        bluetoothK5ViewerActive = false;
#endif
    }
#endif

}

static void K5VIEWER_Send(const uint8_t *buf, uint16_t len)
{
#if defined(ENABLE_UART) && defined(ENABLE_USB)
    if (gUSB_K5ViewerEnabled) {
        cdc_acm_data_send_with_dtr(buf, len);
    } else {
        UART_Send(buf, len);
    }
#elif defined(ENABLE_USB)
    cdc_acm_data_send_with_dtr(buf, len);
#elif defined(ENABLE_UART)
    UART_Send(buf, len);
#else
    (void)buf;
    (void)len;
#endif
}

#ifdef ENABLE_BT
// The frame just sent counts as received: the next display update can
// start without waiting for the ACK. Its chunks are remembered until the
// burst is acknowledged.
static void K5VIEWER_BluetoothCommit(void)
{
    if (!bluetoothUpdateActive)
        return;

    for (uint8_t i = bluetoothUpdateSent; i < bluetoothFrameEnd; i++) {
        const uint8_t chunkIdx = bluetoothUpdateIdx[i];
        previousHash[chunkIdx] = K5VIEWER_Hash(bluetoothUpdateData[i]);
        bluetoothBurstChunks[chunkIdx >> 3] |= (uint8_t)(1u << (chunkIdx & 7u));
    }
    bluetoothUpdateSent = bluetoothFrameEnd;
    if (bluetoothUpdateSent < bluetoothUpdateCount)
        return;

    // Update complete: scan again for what changed in the meantime.
    bluetoothUpdateActive = false;
    bluetoothUpdateHeld = !bluetoothUpdateShown;
    bluetoothRefreshChunk = bluetoothUpdateRefresh;
    bluetoothNextChunk = bluetoothUpdateNextChunk;
    bluetoothDirty = true;
}

// UV Studio missed a frame (wrong ACK) or did not answer: the chunks sent
// since the last acknowledged burst are marked as changed, and the update
// in progress starts over from a new snapshot.
static void K5VIEWER_BluetoothResend(void)
{
    for (uint8_t chunkIdx = 0; chunkIdx < 128; chunkIdx++) {
        if (bluetoothBurstChunks[chunkIdx >> 3] & (1u << (chunkIdx & 7u)))
            previousHash[chunkIdx] = (uint16_t)~previousHash[chunkIdx];
    }
    K5VIEWER_BluetoothResetUpdate();
    bluetoothDirty = true;
}

// Returns true when a new frame may be sent now. Called at most once per
// 10 ms tick: the chunk scan behind it costs about a millisecond.
static bool K5VIEWER_BluetoothCanSend(uint32_t now10ms)
{
    if (bluetoothFrameInFlight) {
        const uint32_t elapsed = now10ms - bluetoothLastFrame10ms;
        const int8_t answer = BT_TakeFrameAck();
        if (answer == 0) {
            if (bluetoothBurstNext) {
                // Inside a burst: the next frame needs no reply, but stops
                // if UV Studio wrote meanwhile (it then answers the burst).
                if (elapsed < K5VIEWER_BT_BURST_GAP_10MS)
                    return false;
                // Too late (key held, busy loop): UV Studio is about to
                // send the ACK, a frame now could meet that write in the
                // bridge.
                if (elapsed < K5VIEWER_BT_BURST_LATE_10MS && BT_LastFrameUnanswered())
                    return true;
                bluetoothBurstNext = false;
                return false;
            }
            if (elapsed < K5VIEWER_BT_ACK_TIMEOUT_10MS)
                return false;
        }
        // Wrong ACK (UV Studio missed a frame of the burst) or none in time
        // (the last frame or the ACK was lost): its chunks go again.
        if (answer > 0)
            memset(bluetoothBurstChunks, 0, sizeof(bluetoothBurstChunks));
        else
            K5VIEWER_BluetoothResend();
        bluetoothFrameInFlight = false;
        bluetoothBurstNext = false;
    }

    // Reply-only, like the stock firmware: wait for an ACK, keepalive or
    // key, then 90 ms, so the bridge never receives a frame while it is
    // handling a write from the central.
    if (!BT_ReplyAllowed(now10ms))
        return false;

    if (now10ms == bluetoothLastScan10ms)
        return false;
    bluetoothLastScan10ms = now10ms;
    return true;
}
#endif

enum {
    K5VIEWER_CHUNK_SIZE = 8,
    K5VIEWER_CHUNKS_PER_LINE = 16,
    K5VIEWER_HALF_LINE_COLUMNS = LCD_WIDTH / 2,
    K5VIEWER_MARKER_BASE = 0xF0,
    K5VIEWER_TYPE_DIFF = 0x02,
    K5VIEWER_TYPE_RXTX_LOG = 0x05,
    K5VIEWER_TYPE_RXTX_LOG_HISTORY = 0x06,
    // BLE only. Entries of 2 to 10 bytes:
    // [index | 0x80 when the background is 0xFF] [mask] [bytes differing
    // from the background, for each bit set in mask, LSB = byte 0].
    // 0x09 completes a display update: the viewer draws the screen. 0x0B
    // is a part of an update, staged by the viewer until it is complete.
    // Both end a burst: UV Studio answers with the ACK. 0x0D and 0x0C are
    // the same, and another frame of the burst follows.
    K5VIEWER_TYPE_DIFF_SPARSE = 0x09,
    K5VIEWER_TYPE_DIFF_SPARSE_PART = 0x0B,
    K5VIEWER_TYPE_DIFF_SPARSE_PART_MORE = 0x0C,
    K5VIEWER_TYPE_DIFF_SPARSE_MORE = 0x0D,
    K5VIEWER_FLAG_DEEP_SLEEP = 1 << 0,
    K5VIEWER_FLAG_LED_RED = 1 << 1,
    K5VIEWER_FLAG_LED_GREEN = 1 << 2,
};

static uint8_t K5VIEWER_StateFlags(void)
{
    uint8_t flags = 0;

#ifdef ENABLE_FEAT_F4HWN_SLEEP
    if (gWakeUp)
        flags |= K5VIEWER_FLAG_DEEP_SLEEP;
#endif

    if (BK4819_IsGpioOutSet(BK4819_GPIO5_PIN1_RED))
        flags |= K5VIEWER_FLAG_LED_RED;

    if (BK4819_IsGpioOutSet(BK4819_GPIO6_PIN2_GREEN))
        flags |= K5VIEWER_FLAG_LED_GREEN;

    return flags;
}

#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
static bool K5VIEWER_HasPendingRfLogUpdate(void)
{
    if (!RXTX_LOG_IsEnabled())
        rfLogHistoryBefore = RXTX_LOG_K5VIEWER_HISTORY_START;

    if ((gSerialViewerFeatures & SERIAL_VIEWER_FEATURE_RF_LOG_RESTART) != 0) {
        gSerialViewerFeatures &= ~SERIAL_VIEWER_FEATURE_RF_LOG_RESTART;
        rfLogSent = false;
        rfLogHistoryBefore = RXTX_LOG_K5VIEWER_HISTORY_START;
    }

    if ((gSerialViewerFeatures & SERIAL_VIEWER_FEATURE_RF_LOG) == 0)
        return false;

    return !rfLogSent || RXTX_LOG_K5ViewerSignature() != previousRfLogSignature;
}

static void K5VIEWER_SendRfLogFrameHeader(uint8_t type, uint16_t len)
{
    uint8_t header[5] = {0xAA, 0x55, type, (uint8_t)(len >> 8), (uint8_t)len};

    K5VIEWER_Send(header, sizeof(header));
}

static void K5VIEWER_SendRfLogFrameEnd(void)
{
    const uint8_t end = 0x0A;

    K5VIEWER_Send(&end, 1);
}

static void K5VIEWER_SendRfLog(void)
{
    // Capture the signature before streaming: a state change landing
    // during the blocking send still differs afterwards and triggers a
    // resend on the next cycle.
    previousRfLogSignature = RXTX_LOG_K5ViewerSignature();
    rfLogSent = true;

    const uint16_t size = RXTX_LOG_IsEnabled()
                            ? RXTX_LOG_K5VIEWER_PACKET_SIZE
                            : RXTX_LOG_K5VIEWER_STATUS_PACKET_SIZE;
    K5VIEWER_SendRfLogFrameHeader(K5VIEWER_TYPE_RXTX_LOG, size);
    RXTX_LOG_SendK5ViewerPacket(K5VIEWER_Send);
    K5VIEWER_SendRfLogFrameEnd();
}

static bool K5VIEWER_HasPendingRfLogHistory(void)
{
    return RXTX_LOG_IsEnabled() &&
           (gSerialViewerFeatures & SERIAL_VIEWER_FEATURE_RF_LOG_HISTORY) != 0 &&
           rfLogHistoryBefore != 0;
}

static void K5VIEWER_SendRfLogHistory(void)
{
    K5VIEWER_SendRfLogFrameHeader(K5VIEWER_TYPE_RXTX_LOG_HISTORY,
                                  RXTX_LOG_K5VIEWER_HISTORY_PACKET_SIZE);
    rfLogHistoryBefore = RXTX_LOG_SendK5ViewerHistoryPage(rfLogHistoryBefore, K5VIEWER_Send);
    K5VIEWER_SendRfLogFrameEnd();
}
#endif

bool K5VIEWER_HasPendingStateChange(void)
{
    if (gUART_LockK5Viewer > 0 || keepAlive == 0 || !hasConnectionPing)
        return false;

#ifdef ENABLE_BT
    // Keep polling while the BLE link has work: unsent display changes,
    // the initial refresh, or a frame waiting for its ACK or timeout.
    // Without this, chunks dropped by the pacing or by the 7-chunk limit
    // stayed stale until the radio redrew its screen for another reason.
    if (bluetoothK5ViewerActive)
        return bluetoothDirty || bluetoothFrameInFlight || bluetoothUpdateActive ||
               !wasConnected || K5VIEWER_StateFlags() != previousStateFlags ||
               SCHEDULER_GetTick10ms() - bluetoothLastPing10ms > K5VIEWER_BT_LINK_TIMEOUT_10MS;
#endif

#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
    if (K5VIEWER_HasPendingRfLogUpdate())
        return true;
    if (K5VIEWER_HasPendingRfLogHistory())
        return true;
#endif

    return !wasConnected || K5VIEWER_StateFlags() != previousStateFlags;
}

// Compute one 8-byte output chunk directly from the display buffers.
// Frame layout: per line (status + 7 frame lines), 8 bit layers of
// 16 bytes each. Each bit layer is split into two 64-column chunks.
static void K5VIEWER_Chunk(uint8_t chunkIdx, uint8_t *dest)
{
    const uint8_t chunkInLine = chunkIdx % K5VIEWER_CHUNKS_PER_LINE;
    const uint8_t line = chunkIdx / K5VIEWER_CHUNKS_PER_LINE;
    const uint8_t bit = chunkInLine / 2;
    const uint8_t columnBase = (chunkInLine % 2) * K5VIEWER_HALF_LINE_COLUMNS;
    const uint8_t *src = (line == 0 ? gStatusLine : gFrameBuffer[line - 1])
                         + columnBase;

    for (uint8_t j = 0; j < K5VIEWER_CHUNK_SIZE; j++) {
        uint8_t acc = 0;
        for (uint8_t k = 0; k < K5VIEWER_CHUNK_SIZE; k++) {
            if (src[j * K5VIEWER_CHUNK_SIZE + k] & (1 << bit)) acc |= (1 << k);
        }
        dest[j] = gSetting_set_inv ? ~acc : acc;
    }
}

#ifdef ENABLE_BT
// Most LCD chunks are blank, or solid in inverted areas: send only the bytes
// that differ from the dominant background. Returns the entry size.
static uint8_t K5VIEWER_SparseEncode(uint8_t chunkIdx, const uint8_t *data, uint8_t *out)
{
    uint8_t zeros = 0;
    uint8_t ones = 0;
    for (uint8_t j = 0; j < K5VIEWER_CHUNK_SIZE; j++) {
        if (data[j] == 0x00)
            zeros++;
        else if (data[j] == 0xFF)
            ones++;
    }

    const uint8_t background = ones > zeros ? 0xFF : 0x00;
    uint8_t mask = 0;
    uint8_t size = 2;
    for (uint8_t j = 0; j < K5VIEWER_CHUNK_SIZE; j++) {
        if (data[j] != background) {
            mask |= (uint8_t)(1u << j);
            out[size++] = data[j];
        }
    }
    out[0] = (uint8_t)(chunkIdx | (background ? 0x80u : 0x00u));
    out[1] = mask;
    return size;
}

// Starts a display update: copies every chunk the viewer does not have (all
// of them during the initial refresh of a session), at most
// K5VIEWER_BT_MAX_CHUNKS, as they are at this instant.
static void K5VIEWER_BluetoothSnapshot(void)
{
    const bool refresh = bluetoothRefreshChunk < 128;
    // The scan resumes where the previous update stopped: at the refresh
    // cursor during the initial refresh (the chunks never sent come
    // first), after the last chunk sent otherwise. A busy part of the LCD
    // (spectrum) then cannot starve the rest when more than
    // K5VIEWER_BT_MAX_CHUNKS chunks change between two updates.
    const uint8_t start = refresh ? bluetoothRefreshChunk : bluetoothNextChunk;
    uint8_t count = 0;
    uint8_t next = bluetoothNextChunk;
    bool truncated = false;

    for (uint8_t scanOffset = 0; scanOffset < 128; scanOffset++) {
        const uint8_t chunkIdx = (uint8_t)((start + scanOffset) & 0x7Fu);
        // During the refresh, chunks from the cursor on have never been sent
        // this session; those before it were, and go again if they changed.
        const bool unsent = refresh && chunkIdx >= bluetoothRefreshChunk;

        uint8_t data[K5VIEWER_BT_CHUNK_BYTES];
        K5VIEWER_Chunk(chunkIdx, data);
        const uint16_t hash = K5VIEWER_Hash(data);
        if (!unsent && hash == previousHash[chunkIdx])
            continue;

        if (count == K5VIEWER_BT_MAX_CHUNKS) {
            truncated = true;
            break;
        }
        memcpy(bluetoothUpdateData[count], data, sizeof(data));
        bluetoothUpdateIdx[count] = chunkIdx;
        count++;
        next = (uint8_t)((chunkIdx + 1u) & 0x7Fu);
    }

    // Like forcedBlock on UART, one more chunk rides along with each update
    // even if its fingerprint matches: a 16-bit fingerprint collision would
    // otherwise leave a stale chunk on the viewer for good.
    if (!refresh && count != 0 && count < K5VIEWER_BT_MAX_CHUNKS) {
        const uint8_t repair = bluetoothRepairChunk;
        bluetoothRepairChunk = (uint8_t)((repair + 1u) & 0x7Fu);
        bool taken = false;
        for (uint8_t i = 0; i < count; i++)
            taken |= bluetoothUpdateIdx[i] == repair;
        if (!taken) {
            K5VIEWER_Chunk(repair, bluetoothUpdateData[count]);
            bluetoothUpdateIdx[count] = repair;
            count++;
        }
    }

    bluetoothUpdateCount = count;
    bluetoothUpdateSent = 0;
    bluetoothFrameEnd = 0;
    // Cut among the chunks never sent: the refresh goes on from the first
    // one left out. Cut later (next wrapped to or below the cursor): they
    // were all sent.
    bluetoothUpdateRefresh = 128;
    if (refresh && truncated && next > bluetoothRefreshChunk)
        bluetoothUpdateRefresh = next;
    bluetoothUpdateNextChunk = next;
    // A truncated update is completed by the next one: draw the screen at
    // the end of that one. Never hold two in a row, so a screen changing
    // everywhere all the time (spectrum) is still drawn.
    bluetoothUpdateShown = !truncated || bluetoothUpdateHeld;
    // With nothing new, an empty update still draws what a held one staged.
    bluetoothUpdateActive = count != 0 || bluetoothUpdateHeld;
}

// Encodes into bluetoothPayload the next chunks of the update, from chunk
// `first`. Returns the payload length.
static uint8_t K5VIEWER_BluetoothBuildFrame(uint8_t first)
{
    uint8_t len = 0;
    uint8_t i = first;

    while (i < bluetoothUpdateCount) {
        uint8_t entry[K5VIEWER_BT_ENTRY_MAX];
        const uint8_t size = K5VIEWER_SparseEncode(bluetoothUpdateIdx[i],
                                                   bluetoothUpdateData[i], entry);
        if (len + size > K5VIEWER_BT_PAYLOAD)
            break;
        memcpy(&bluetoothPayload[len], entry, size);
        len += size;
        i++;
    }

    bluetoothFrameEnd = i;
    return len;
}

// Sends the next BLE frame: the next part of the display update, only the
// state flags when they changed, or an empty frame that ends a burst.
// Returns true when a frame went out.
static bool K5VIEWER_BluetoothSend(uint8_t stateFlags, bool stateChanged)
{
    if (!bluetoothUpdateActive)
        K5VIEWER_BluetoothSnapshot();

    // Nothing new: a burst that announced another frame ends with an empty
    // one.
    if (!bluetoothUpdateActive) {
        bluetoothDirty = false;
        if (!stateChanged && !bluetoothBurstNext)
            return false;
    }

    // The frame is sent byte by byte: do not hold up the key scan while a
    // key is down. The update waits, unchanged.
    if (gKeyReading0 != KEY_INVALID)
        return false;

    // A burst starts after an ACK or a timeout. It goes on, without
    // waiting for an ACK, while the display has something new, up to
    // K5VIEWER_BT_BURST_FRAMES frames; its last frame asks for the ACK.
    const bool burstStart = !bluetoothBurstNext;
    if (burstStart)
        bluetoothBurstFrames = 0;
    const bool more = ++bluetoothBurstFrames < K5VIEWER_BT_BURST_FRAMES;
    uint8_t len = 0;
    bool draw = true;
    bluetoothBurstNext = false;
    if (bluetoothUpdateActive) {
        len = K5VIEWER_BluetoothBuildFrame(bluetoothUpdateSent);
        draw = bluetoothFrameEnd >= bluetoothUpdateCount && bluetoothUpdateShown;
        bluetoothBurstNext = more;
    }
    const uint8_t type = draw ? (bluetoothBurstNext ? K5VIEWER_TYPE_DIFF_SPARSE_MORE
                                                    : K5VIEWER_TYPE_DIFF_SPARSE)
                              : (bluetoothBurstNext ? K5VIEWER_TYPE_DIFF_SPARSE_PART_MORE
                                                    : K5VIEWER_TYPE_DIFF_SPARSE_PART);

    // 0xF0 keeps a resync-safe marker before the standard AA 55 header.
    const uint8_t header[6] = {
        (uint8_t)(K5VIEWER_MARKER_BASE | stateFlags),
        0xAA, 0x55, type, 0x00, len,
    };
    bluetoothPayload[len] = 0x0A;

    BT_FrameBegin(sizeof(header) + len + 1u, burstStart);
    BT_FrameWrite(header, sizeof(header));
    BT_FrameWrite(bluetoothPayload, len + 1u);
    if (!BT_FrameEnd()) {
        // UART stalled mid-frame: its chunks go in a later frame. A burst
        // already open waits for UV Studio's answer.
        bluetoothBurstNext = false;
        return false;
    }

    K5VIEWER_BluetoothCommit();
    bluetoothLastFrame10ms = SCHEDULER_GetTick10ms();
    bluetoothFrameInFlight = true;
    return true;
}
#endif

void K5VIEWER_Update(bool force)
{
#ifdef ENABLE_AIRCOPY_UART
    if (gAircopyState == AIRCOPY_TRANSFER && AIRCOPY_UsesUart())
        return;
#endif

    if (K5VIEWER_IsLocked())
        return;

#ifdef ENABLE_BT
    if (bluetoothK5ViewerActive) {
        const uint32_t now10ms = SCHEDULER_GetTick10ms();
        // Every call may follow a redraw: remember it until a scan finds
        // nothing left to send.
        bluetoothDirty = true;
        // The BLE link is supervised by the age of the last ping: Update is
        // polled at a variable rate here, so the keepAlive countdown would
        // not measure time.
        if (now10ms - bluetoothLastPing10ms > K5VIEWER_BT_LINK_TIMEOUT_10MS) {
            keepAlive = 1;
        } else {
            if (keepAlive != 0)
                keepAlive = 15;
            if (!K5VIEWER_BluetoothCanSend(now10ms))
                return;
        }
    }
#endif

    if (keepAlive > 0) {
        if (--keepAlive == 0) {
            // Connection just lost → reset state for next reconnection
            wasConnected = false;
            hasConnectionPing = false;
            previousStateFlags = 0xFF;
#ifdef ENABLE_BT
            // The session died on a frame nobody answered: the PHY6235 GATT
            // server may be wedged (writes rejected, discovery timing out
            // on the next connection). Power-cycle it so the next
            // connection starts clean. A normal disconnection ends on a
            // message from UV Studio and leaves the module alone.
            if (bluetoothK5ViewerActive && BT_LastFrameUnanswered())
                BT_RestartModule();
            bluetoothK5ViewerActive = false;
            bluetoothRefreshChunk = 128;
            bluetoothNextChunk = 0;
            bluetoothFrameInFlight = false;
            K5VIEWER_BluetoothResetUpdate();
            bluetoothDirty = false;
#endif
#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
            gSerialViewerFeatures = 0;
            rfLogSent = false;
            rfLogHistoryBefore = RXTX_LOG_K5VIEWER_HISTORY_START;
#endif
            return;
        }
    } else {
        return;
    }

    // Connection is alive — detect reconnection and force full frame
    if (!wasConnected) {
        force = true;
#ifdef ENABLE_BT
        if (bluetoothK5ViewerActive && bluetoothRefreshChunk >= 128)
            bluetoothRefreshChunk = 0;
#endif
    }

    const uint8_t stateFlags = K5VIEWER_StateFlags();
    const bool stateChanged = (stateFlags != previousStateFlags);

#ifdef ENABLE_BT
    // BLE: display updates from snapshots, see K5VIEWER_BluetoothSend. The
    // 1.6 KB RF log packets cannot go through the PHY6235 bridge.
    if (bluetoothK5ViewerActive) {
        if (K5VIEWER_BluetoothSend(stateFlags, stateChanged)) {
            previousStateFlags = stateFlags;
            wasConnected = true;
        }
        return;
    }
#endif

#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
    const bool rfLogPending = K5VIEWER_HasPendingRfLogUpdate();
    const bool rfLogHistoryPending = K5VIEWER_HasPendingRfLogHistory();
#else
    const bool rfLogPending = false;
    const bool rfLogHistoryPending = false;
#endif

    // ==== FIRST PASS: Count changed chunks ====
    uint16_t deltaLen = 0;
    uint8_t changedBitmap[16] = {0};  // 1 bit per chunk
    uint8_t chunk[9];                 // [0] = index, [1..8] = payload

    for (uint8_t chunkIdx = 0; chunkIdx < 128; chunkIdx++) {
        K5VIEWER_Chunk(chunkIdx, &chunk[1]);

        bool changed = K5VIEWER_Hash(&chunk[1]) != previousHash[chunkIdx];
        bool isForced = (chunkIdx == forcedBlock);

        if (changed || isForced || force) {
            changedBitmap[chunkIdx >> 3] |= 1 << (chunkIdx & 7);
            deltaLen += 9;
        }
    }

    forcedBlock = (forcedBlock + 1) % 128;

    if (deltaLen == 0 && !stateChanged && !rfLogPending && !rfLogHistoryPending)
        return;

    // Skip transmission if a key is currently pressed
    // UART_Send is blocking - would freeze the main loop and lose keypresses
    if (gKeyReading0 != KEY_INVALID)
        return;

#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
    // A pending RF log packet may be the only thing to send: skip the
    // frame section when it carries nothing. Without the RF log stream
    // the early return above already guarantees this condition.
    if (deltaLen != 0 || stateChanged)
#endif
    {
        // ==== Send version marker and state flags ====
        // 0xF0 keeps a resync-safe marker before the standard AA 55 header.
        uint8_t versionMarker = K5VIEWER_MARKER_BASE | stateFlags;
        K5VIEWER_Send(&versionMarker, 1);

        // ==== Send header ====
        uint8_t header[5] = {
            0xAA, 0x55, K5VIEWER_TYPE_DIFF,
            (uint8_t)(deltaLen >> 8),
            (uint8_t)(deltaLen & 0xFF)
        };

        K5VIEWER_Send(header, 5);

        // ==== SECOND PASS: Send only changed chunks ====
        for (uint8_t chunkIdx = 0; chunkIdx < 128; chunkIdx++) {
            if (!(changedBitmap[chunkIdx >> 3] & (1 << (chunkIdx & 7))))
                continue;

            chunk[0] = chunkIdx;
            K5VIEWER_Chunk(chunkIdx, &chunk[1]);

            K5VIEWER_Send(chunk, 9);

            // Update the fingerprint only once the chunk is actually sent,
            // so chunks skipped by an early return stay marked as changed.
            // Hashing the recomputed payload also keeps the fingerprint in
            // sync if the display buffer changed between the two passes.
            previousHash[chunkIdx] = K5VIEWER_Hash(&chunk[1]);
        }

        uint8_t end = 0x0A;
        K5VIEWER_Send(&end, 1);
    }

#ifdef ENABLE_FEAT_F4HWN_RXTX_LOG_K5VIEWER
    if (rfLogPending)
        K5VIEWER_SendRfLog();
    if (rfLogHistoryPending)
        K5VIEWER_SendRfLogHistory();
#endif

    previousStateFlags = stateFlags;
    wasConnected = true;
}
