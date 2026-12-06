/* Copyright 2026 Armel F4HWN
 *
 * Licensed under the Apache License, Version 2.0 (the "License");
 * you may not use this file except in compliance with the License.
 */

#include "driver/bluetooth.h"

#include "py32f071_ll_bus.h"
#include "py32f071_ll_dma.h"
#include "py32f071_ll_gpio.h"
#include "py32f071_ll_system.h"
#include "py32f071_ll_usart.h"

#include "driver/bk4819.h"
#include "driver/keyboard.h"
#include "driver/py25q16.h"
#include "scheduler.h"
#include "settings.h"

#define BT_USART          USART3
#define BT_DMA_CHANNEL    LL_DMA_CHANNEL_1
#define BT_POWER_PIN      BK4819_K10_BT_EN
#define BT_TX_TIMEOUT     20000u
#define BT_POWER_RESET_MS 300u
#define BT_BOOT_SETTLE_MS 200u
#define BT_FRAME_START_0  0xABu
#define BT_FRAME_START_1  0xCDu
#define BT_FRAME_END_0    0xDCu
#define BT_FRAME_END_1    0xBAu

static uint8_t btDma[256];
static uint8_t btReadPos;
static bool btEnabled;
static bool btStarted;
static bool btPeripheralReady;
static ParseState_t btParser;
static bool btTxFrameActive;
static uint16_t btTxFrameRemaining;
static uint16_t btTxFrameCrc;

/* ACK-based flow control. The PHY6235 bridge only buffers about one
 * K5Viewer frame: pushing the next one before the previous one has left over
 * the air overflows it and corrupts both. Frames go in bursts (see
 * k5viewer.c); UV Studio answers the last frame of a burst with
 * 55 AA 08 <lo> <hi>, the XOR of the CRCs of every frame of the burst it
 * decoded. A frame lost or corrupted in the burst makes the ACK differ, and
 * the radio sends the burst again. */
static uint16_t btAckCrc;
static bool btAwaitingAck;
static int8_t btFrameAnswer;  // for BT_TakeFrameAck

/* The stock firmware only talks to the PHY6235 to answer a BLE command, and
 * never less than 3 ticks of 10 ms after receiving it (FUN_08002c70 and the
 * other 0x05xx handlers: delay of (3 - elapsed) * 10 ms when the port is
 * BLE). Sending on our own initiative collided with writes from the central:
 * the PHY6235 then rejected the write ("GATT operation failed") or wedged its
 * GATT server until the 30 s ATT timeout. So a frame is only a reply: it
 * needs a message (ACK, keepalive or key) received since the previous frame.
 * The bridge answers each FFF2 write (write with response only) about one
 * connection interval after forwarding its bytes to the UART: writes take
 * 46 ms from Chrome on macOS once the link has settled, about 70 ms at the
 * start of a session. Measured on the radio, with 78-byte frames:
 * - 20 to 30 ms after the bytes: the BLE link died on the first frame;
 * - 80 to 90 ms: stable, 7 frames/s, no error;
 * - 60 to 70 ms (with 148-byte frames): the link died on the first frame.
 * So the message must be more than 80 ms old (BT_RX_QUIET_10MS ticks of
 * 10 ms, counted from the tick the bytes were seen), and at most 190 ms:
 * while idle, UV Studio sends a keepalive 300 ms after its last write, once
 * any reply to that write has reached it, and this keepalive opens the next
 * window. */
#define BT_RX_QUIET_10MS     9u
#define BT_REPLY_WINDOW_10MS 19u
static uint32_t btLastRx10ms;
static bool btRxSinceFrame;
static bool btFrameSent;   // a frame went out since the module (re)started

static void BT_ResetFlowControl(void)
{
    btRxSinceFrame = false;
    btFrameSent = false;
    btAwaitingAck = false;
    btFrameAnswer = 0;
    btParser.ackReady = false;
}

static uint16_t BT_Crc16Byte(uint16_t crc, uint8_t value)
{
    crc ^= value;
    for (uint8_t bit = 0; bit < 8u; bit++)
        crc = (crc & 1u) != 0u ? (crc >> 1) ^ 0x8408u : crc >> 1;

    return crc;
}

static bool BT_SendByte(uint8_t value)
{
    uint32_t timeout = BT_TX_TIMEOUT;
    while (!LL_USART_IsActiveFlag_TXE(BT_USART) && timeout > 0u)
        timeout--;
    if (!LL_USART_IsActiveFlag_TXE(BT_USART))
        return false;

    LL_USART_TransmitData8(BT_USART, value);
    return true;
}

/* The stock firmware keeps USART3 RX (PB11) ready at all times.  BT_EN is
 * asserted first, then PB10 is connected to the already-idle USART TX.  This
 * avoids presenting a low level or a partial byte to the PHY6235 while it
 * boots. */
static void BT_SetTxEnabled(bool enabled)
{
    LL_GPIO_InitTypeDef gpio;
    LL_GPIO_StructInit(&gpio);
    gpio.Pin        = LL_GPIO_PIN_10;
    gpio.Mode       = enabled ? LL_GPIO_MODE_ALTERNATE : LL_GPIO_MODE_INPUT;
    gpio.Alternate  = LL_GPIO_AF4_USART3;
    gpio.Speed      = LL_GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
    gpio.Pull       = enabled ? LL_GPIO_PULL_UP : LL_GPIO_PULL_NO;
    LL_GPIO_Init(GPIOB, &gpio);
}

static void BT_InitPeripheral(void)
{
    if (btPeripheralReady)
        return;

    LL_IOP_GRP1_EnableClock(LL_IOP_GRP1_PERIPH_GPIOB);
    LL_AHB1_GRP1_EnableClock(LL_AHB1_GRP1_PERIPH_DMA1);
    LL_APB1_GRP2_EnableClock(LL_APB1_GRP2_PERIPH_SYSCFG);
    LL_APB1_GRP1_EnableClock(LL_APB1_GRP1_PERIPH_USART3);

    BT_SetTxEnabled(false);

    LL_GPIO_InitTypeDef gpio;
    LL_GPIO_StructInit(&gpio);
    gpio.Pin        = LL_GPIO_PIN_11;
    gpio.Mode       = LL_GPIO_MODE_ALTERNATE;
    gpio.Alternate  = LL_GPIO_AF4_USART3;
    gpio.Speed      = LL_GPIO_SPEED_FREQ_VERY_HIGH;
    gpio.OutputType = LL_GPIO_OUTPUT_PUSHPULL;
    gpio.Pull       = LL_GPIO_PULL_UP;
    LL_GPIO_Init(GPIOB, &gpio);

    LL_DMA_DisableChannel(DMA1, BT_DMA_CHANNEL);
    LL_DMA_InitTypeDef dma;
    LL_DMA_StructInit(&dma);
    dma.Direction              = LL_DMA_DIRECTION_PERIPH_TO_MEMORY;
    dma.Mode                   = LL_DMA_MODE_CIRCULAR;
    dma.PeriphOrM2MSrcAddress  = LL_USART_DMA_GetRegAddr(BT_USART);
    dma.PeriphOrM2MSrcIncMode  = LL_DMA_PERIPH_NOINCREMENT;
    dma.PeriphOrM2MSrcDataSize = LL_DMA_PDATAALIGN_BYTE;
    dma.MemoryOrM2MDstAddress  = (uint32_t)btDma;
    dma.MemoryOrM2MDstDataSize = LL_DMA_MDATAALIGN_BYTE;
    dma.MemoryOrM2MDstIncMode  = LL_DMA_MEMORY_INCREMENT;
    dma.NbData                 = sizeof(btDma);
    dma.Priority               = LL_DMA_PRIORITY_HIGH;
    LL_DMA_Init(DMA1, BT_DMA_CHANNEL, &dma);
    LL_SYSCFG_SetDMARemap(DMA1, BT_DMA_CHANNEL, LL_SYSCFG_DMA_MAP_USART3_RD);

    LL_APB1_GRP1_ForceReset(LL_APB1_GRP1_PERIPH_USART3);
    LL_APB1_GRP1_ReleaseReset(LL_APB1_GRP1_PERIPH_USART3);

    LL_USART_InitTypeDef usart;
    LL_USART_StructInit(&usart);
    usart.BaudRate          = 115200u;
    usart.TransferDirection = LL_USART_DIRECTION_TX_RX;
    LL_USART_Init(BT_USART, &usart);
    LL_USART_EnableDMAReq_RX(BT_USART);

    btReadPos = 0;
    KEYBOARD_ResetProtocolParser(&btParser);
    BT_ResetFlowControl();
    LL_DMA_EnableChannel(DMA1, BT_DMA_CHANNEL);
    LL_USART_Enable(BT_USART);
    btPeripheralReady = true;
}

/* Non-blocking power cycle of the PHY6235 (BT ON, BT_RestartModule): supply
 * off for BT_POWER_RESET_MS, on, then BT_BOOT_SETTLE_MS before TX
 * reconnects. Driven from BT_K5ViewerPing. */
enum { BT_CYCLE_IDLE = 0, BT_CYCLE_OFF, BT_CYCLE_BOOT };
static uint8_t btCycle;
static uint32_t btCycleAt10ms;

static void BT_Resume(void)
{
    btReadPos = (uint8_t)(sizeof(btDma) -
                          LL_DMA_GetDataLength(DMA1, BT_DMA_CHANNEL));
    KEYBOARD_ResetProtocolParser(&btParser);
    BT_ResetFlowControl();
    BT_SetTxEnabled(true);
    btTxFrameActive = false;
    btStarted = true;
}

static void BT_ServiceRestart(void)
{
    const uint32_t now10ms = SCHEDULER_GetTick10ms();
    const uint32_t elapsed = now10ms - btCycleAt10ms;

    if (btCycle == BT_CYCLE_OFF && elapsed >= BT_POWER_RESET_MS / 10u) {
        BK4819_K10SetSupply(BT_POWER_PIN, true);
        btCycle = BT_CYCLE_BOOT;
        btCycleAt10ms = now10ms;
    } else if (btCycle == BT_CYCLE_BOOT && elapsed >= BT_BOOT_SETTLE_MS / 10u) {
        btCycle = BT_CYCLE_IDLE;
        BT_Resume();
    }
}

static void BT_PowerCycle(void)
{
    btTxFrameActive = false;
    btStarted = false;
    BT_SetTxEnabled(false);
    BK4819_K10SetSupply(BT_POWER_PIN, false);
    btCycle = BT_CYCLE_OFF;
    btCycleAt10ms = SCHEDULER_GetTick10ms();
}

static void BT_HwStart(void)
{
    if (btStarted || btCycle != BT_CYCLE_IDLE)
        return;

    BT_InitPeripheral();

    /* A firmware reset can otherwise deassert BT_EN for only a few
     * milliseconds before this function runs.  That is not long enough to
     * discharge the PHY6235 rail and clear a wedged GATT state.  Always force
     * a real power cycle, keep TX disconnected while the SoC boots, then drop
     * any bytes received during the reset window (BT_Resume). */
    BT_PowerCycle();
}

static void BT_HwStop(void)
{
    btCycle = BT_CYCLE_IDLE;
    btTxFrameActive = false;
    BT_ResetFlowControl();
    BT_SetTxEnabled(false);
    BK4819_K10SetSupply(BT_POWER_PIN, false);
    btStarted = false;
}

static void BT_SaveSetting(void)
{
    const uint8_t rec[2] = { btEnabled, K10_BT_MAGIC };
    PY25Q16_WriteBuffer(K10_BT_ADDR, rec, sizeof(rec), false);
}

void BT_Init(void)
{
    uint8_t rec[2];
    PY25Q16_ReadBuffer(K10_BT_ADDR, rec, sizeof(rec));
    btEnabled = rec[1] == K10_BT_MAGIC && rec[0] != 0;

    BT_InitPeripheral();

    if (btEnabled)
        BT_HwStart();
    else
        BT_HwStop();
}

bool BT_IsEnabled(void)
{
    return btEnabled;
}

void BT_SetEnabled(bool enabled)
{
    if (btEnabled == enabled)
        return;

    btEnabled = enabled;
    if (enabled)
        BT_HwStart();
    else
        BT_HwStop();
    BT_SaveSetting();
}

void BT_RestartModule(void)
{
    if (btStarted)
        BT_PowerCycle();
}

bool BT_LastFrameUnanswered(void)
{
    if (!btStarted || !btFrameSent || btRxSinceFrame)
        return false;

    // Bytes waiting in the DMA ring are an answer not parsed yet (the main
    // loop was busy): the link is alive, do not cut it.
    const uint8_t writePos = (uint8_t)(sizeof(btDma) -
                                       LL_DMA_GetDataLength(DMA1, BT_DMA_CHANNEL));
    return btReadPos == writePos;
}

bool BT_K5ViewerPing(void)
{
    if (btCycle != BT_CYCLE_IDLE) {
        BT_ServiceRestart();
        return false;
    }
    if (!btStarted)
        return false;

    bool connected = false;
    const uint8_t writePos = (uint8_t)(sizeof(btDma) -
                                       LL_DMA_GetDataLength(DMA1, BT_DMA_CHANNEL));
    __COMPILER_BARRIER();

    uint16_t processed = 0;
    if (btReadPos != writePos) {
        btLastRx10ms = SCHEDULER_GetTick10ms();
        btRxSinceFrame = true;
    }
    while (btReadPos != writePos && processed < sizeof(btDma)) {
        if (KEYBOARD_ProcessProtocolByte(&btParser, btDma[btReadPos++]))
            connected = true;
        processed++;

        if (btParser.ackReady) {
            btParser.ackReady = false;
            // UV Studio answers once per burst: a wrong value means it
            // missed a frame, no need to wait for the timeout.
            if (btAwaitingAck) {
                btAwaitingAck = false;
                btFrameAnswer = btParser.ack == btAckCrc ? 1 : -1;
            }
        }
    }
    return connected;
}

int8_t BT_TakeFrameAck(void)
{
    const int8_t answer = btFrameAnswer;
    btFrameAnswer = 0;
    return answer;
}

bool BT_ReplyAllowed(uint32_t now10ms)
{
    const uint32_t age = now10ms - btLastRx10ms;
    return btRxSinceFrame && age >= BT_RX_QUIET_10MS && age <= BT_REPLY_WINDOW_10MS;
}

void BT_FrameBegin(uint16_t size, bool burstStart)
{
    if (!btStarted)
        return;

    const uint8_t header[4] = {
        BT_FRAME_START_0,
        BT_FRAME_START_1,
        (uint8_t)size,
        (uint8_t)(size >> 8),
    };
    btTxFrameActive = false;
    if (burstStart) {
        btAckCrc = 0;
        btAwaitingAck = false;
        btFrameAnswer = 0;
    }
    btRxSinceFrame = false;
    btFrameSent = true;
    for (uint8_t i = 0; i < sizeof(header); i++) {
        if (!BT_SendByte(header[i]))
            return;
    }

    btTxFrameRemaining = size;
    btTxFrameCrc = 0xFFFFu;
    btTxFrameActive = true;
}

void BT_FrameWrite(const void *buffer, uint16_t size)
{
    if (!btTxFrameActive || size > btTxFrameRemaining) {
        btTxFrameActive = false;
        return;
    }

    const uint8_t *data = buffer;
    while (size-- > 0u) {
        const uint8_t value = *data++;
        btTxFrameCrc = BT_Crc16Byte(btTxFrameCrc, value);
        if (!BT_SendByte(value)) {
            btTxFrameActive = false;
            return;
        }
        btTxFrameRemaining--;
    }
}

bool BT_FrameEnd(void)
{
    if (!btTxFrameActive || btTxFrameRemaining != 0u) {
        btTxFrameActive = false;
        return false;
    }

    const uint16_t crc = (uint16_t)~btTxFrameCrc;
    const uint8_t trailer[4] = {
        (uint8_t)crc,
        (uint8_t)(crc >> 8),
        BT_FRAME_END_0,
        BT_FRAME_END_1,
    };

    btTxFrameActive = false;
    for (uint8_t i = 0; i < sizeof(trailer); i++) {
        if (!BT_SendByte(trailer[i]))
            return false;
    }

    btAckCrc ^= crc;
    btAwaitingAck = true;
    return true;
}
