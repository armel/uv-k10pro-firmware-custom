/* Copyright 2026 Armel F4HWN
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

#include "driver/backlight.h"
#include "driver/gpio.h"
#include "driver/keyboard.h"
#include "driver/mb_flash.h"
#ifdef ENABLE_FEAT_F4HWN_MULTIBOOT_HOT_CFG
#include "driver/py25q16.h"
#endif
#include "driver/st7565.h"
#include "driver/system.h"
#include "ui/helper.h"
#include "ui/multiboot.h"
#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
#include "k5viewer.h"
#endif

static uint8_t gRunningSlot = 0xFFu;
static uint8_t gActiveBank  = 0u;

#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
static void mb_k5viewer_service(void)
{
    /* The Multiboot selector is modal and does not return to APP_Update(). */
    K5VIEWER_ParseInput();
    K5VIEWER_Update(false);
}
#endif

static uint8_t mb_remember_boot_state(uint8_t slot, uint8_t bank)
{
    gRunningSlot = slot;
    gActiveBank  = bank;
    return bank;
}

uint8_t MB_GetRunningSlot(void)
{
    return gRunningSlot;
}

uint8_t MB_GetActiveBank(void)
{
    return gActiveBank;
}

#ifdef ENABLE_FEAT_F4HWN_MULTIBOOT_HOT_CFG
void MB_ApplyBankMapping(uint8_t bank)
{
    /* A cached sector belongs to the old physical bank. Drop it before the
     * logical addresses start resolving against the new base. */
    PY25Q16_InvalidateCache();
    PY25Q16_SetBankBase(MB_BankBase(bank));
    gActiveBank = bank;
}
#endif

static const char *mb_error_text(uint8_t err)
{
    static const char *const kMbErrors[] = {
        [MB_OK]                = "OK",
        [MB_ERR_MAGIC]         = "empty",
        [MB_ERR_VERSION]       = "new header",
        [MB_ERR_NOT_COMMITTED] = "incomplete",
        [MB_ERR_SIZE]          = "bad size",
        [MB_ERR_CRC]           = "CRC ERROR",
        [MB_ERR_SPI]           = "SPI ERROR",
        [MB_ERR_SLOT]          = "bad index",
        [MB_ERR_AUTH]          = "auth",
        [MB_ERR_RAM_LOAD]      = "RAM LOAD ERROR",
    };

    return (err < (sizeof(kMbErrors) / sizeof(kMbErrors[0]))) ? kMbErrors[err] : "error";
}

static uint8_t mb_copy_slot_version(char *dst, uint8_t cap, const mb_slot_header_t *header)
{
    uint8_t n = 0;

    dst[0] = 0;
    for (uint8_t i = 0; i + 1u < MB_VERSION_LEN && header->fw_version[i]; i++)
    {
        if (header->fw_version[i] == 'v' &&
            header->fw_version[i + 1u] >= '0' &&
            header->fw_version[i + 1u] <= '9')
        {
            if (n + 1u < cap)
                dst[n++] = 'v';
            i++;
            while (n + 1u < cap && i < MB_VERSION_LEN)
            {
                const char c = header->fw_version[i];
                if ((c < '0' || c > '9') && c != '.')
                    break;
                dst[n++] = c;
                i++;
            }
            break;
        }
    }

    dst[n] = 0;
    return n;
}

/* "F4HWN MULTIBOOT" banner in the top status bar, shown on every screen - the
 * same way the firmware puts mode labels there (inverse 3x5 capsule). */
static void mb_status_bar(void)
{
    UI_DrawSelectorHeader("F4HWN MULTIBOOT");
}

/* Fixed selection capsule around the firmware name.  The slot index stays in
 * the normal font while the version is plain 3x5 metadata. */
#define MB_NAME_BOX_START 12u
#define MB_NAME_BOX_END   96u
#define MB_NAME_TEXT_X    14u

static void mb_show_message(const char *line1, const char *line2, const char *line3)
{
    UI_DrawSelectorMessage("F4HWN MULTIBOOT", line1, line2, line3, 126u);
#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
    mb_k5viewer_service();
#endif
}

static void mb_wait_release(void)
{
    uint8_t stable = 0;
    while (stable < 10u)
    {
        if (!GPIO_IsPttPressed() && KEYBOARD_Poll() == KEY_INVALID)
            stable++;
        else
            stable = 0;
        SYSTEM_DelayMs(10);
    }
}

static KEY_Code_t mb_get_key(void)
{
    for (;;)
    {
#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
        mb_k5viewer_service();
#endif
        KEY_Code_t key = KEYBOARD_Poll();
        if (key != KEY_INVALID)
        {
            SYSTEM_DelayMs(30);
            if (KEYBOARD_Poll() == key)
            {
                while (KEYBOARD_Poll() != KEY_INVALID)
                    SYSTEM_DelayMs(10);
                return key;
            }
        }
        SYSTEM_DelayMs(10);
    }
}

static void mb_show_prompt(const char *line1, const char *line2, const char *prompt)
{
    mb_show_message(line1, line2, prompt);
    (void)mb_get_key();
}

/* Shown from the normal settings menu (SetCfg), not the boot selector, so it does
 * NOT paint the "F4HWN MULTIBOOT" status banner - just a plain acknowledged message. */
void UI_MultibootShowConfigError(uint8_t err)
{
    char prompt[UI_TEXT_SIZE];

#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
    gKeyReading0 = KEY_INVALID;
    gKeyReading1 = KEY_INVALID;
#endif
    UI_LoadText(prompt, sizeof(prompt), UI_TEXT_PRESS_ANY_KEY);
    UI_DrawSelectorMessage(NULL, "CFG ERROR", mb_error_text(err), prompt, 126u);
#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
    mb_k5viewer_service();
#endif
    /* The MENU press that confirmed SetCfg may still be down; wait for a clean
     * release first so it isn't consumed as the acknowledgement immediately. */
    mb_wait_release();
    (void)mb_get_key();
}

static void mb_scan_slots(mb_slot_header_t headers[MB_SLOT_COUNT], uint8_t status[MB_SLOT_COUNT])
{
    mb_show_message("Scanning slots...", NULL, "Please wait");
    for (uint8_t slot = 0; slot < MB_SLOT_COUNT; slot++)
        status[slot] = MB_ValidateSlot(slot, &headers[slot], NULL);
}

static void mb_render_slots(uint8_t selected,
                            const mb_slot_header_t headers[MB_SLOT_COUNT],
                            const uint8_t status[MB_SLOT_COUNT])
{
    char name[13];
    char version[8]; /* v + up to six version digits/dots in the 3x5 column. */

    mb_status_bar();

    for (uint8_t slot = 0; slot < MB_SLOT_COUNT; slot++)
    {
        const uint8_t fbLine = (uint8_t)(slot + 1u); /* page 1 stays blank */
        char index[2];
        uint8_t version_len = 0;
        uint8_t version_x = 0;

        name[0] = '\0';
        /* Slot 0 is the auto-backed-up main firmware: label it 'M' (Main) so it
         * reads apart from the numbered user slots 1..4. */
        index[0] = (slot == 0u) ? 'M' : (char)('0' + slot);
        index[1] = '\0';

        if (status[slot] == MB_OK)
        {
            version_len = mb_copy_slot_version(version, sizeof(version), &headers[slot]);
            if (version_len)
                version_x = (uint8_t)(LCD_WIDTH - 2u - version_len * 4u);

            if (headers[slot].name[0])
                UI_CopyText(name, sizeof(name), headers[slot].name, MB_NAME_LEN);
            else if (!version_len)
                UI_CopyText(name, sizeof(name), headers[slot].fw_version, MB_VERSION_LEN);
        }
        else
            UI_CopyText(name, sizeof(name), mb_error_text(status[slot]), sizeof(name));

        UI_PrintStringSmallNormal(index, 2u, 0, fbLine);
        UI_PrintStringSmallNormal(name, MB_NAME_TEXT_X, 0, fbLine);
        if (version_len)
            GUI_DisplaySmallest(version, version_x,
                                (uint8_t)(fbLine * 8u + 2u), false, true);

        /* Selected row: fixed rounded inverse capsule around the name only. */
        if (slot == selected)
            UI_InvertRowCapsule(fbLine, MB_NAME_BOX_START, MB_NAME_BOX_END);
    }

    UI_DrawMenuKeyHints("SELECT", "QUIT");
    ST7565_BlitSelector();
}

static void mb_format_restore_title(char out[16], uint8_t slot, bool confirm)
{
    char *p = out;
    memcpy(p, "Restore ", 8u);
    p += 8u;
    if (slot == 0u)
    {
        memcpy(p, "Main", 4u);
        p += 4u;
    }
    else
    {
        memcpy(p, "slot 0", 6u);
        p[5] = (char)('0' + slot);
        p += 6u;
    }
    if (confirm)
        *p++ = '?';
    *p = '\0';
}

/* Full progress frame used while restoring a slot or backing up Main
 * (detail == NULL skips the banner and detail line for discreet Main init). */
__attribute__((noinline)) static void mb_prepare_progress_screen(const char *title,
                                                                  const char *detail)
{
    UI_DrawSelectorHeader(detail ? "F4HWN MULTIBOOT" : NULL);
    UI_PrintStringSmallNormal(title, 2, 126, 1);
    UI_PrintStringSmallNormal("DO NOT POWER OFF", 2, 126, 3);
    if (detail)
        UI_PrintStringSmallNormal(detail, 2, 126, 5);
    /* Empty gauge that the RAM copier fills as it reflashes. */
    gFrameBuffer[6][3] = 0x0Cu;
    gFrameBuffer[6][4] = 0x12u;
    gFrameBuffer[6][123] = 0x12u;
    gFrameBuffer[6][124] = 0x0Cu;
    for (uint8_t x = 5; x < 123u; x++)
        gFrameBuffer[6][x] = 0x21u;
    ST7565_BlitSelector();
#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
    if (detail)
        mb_k5viewer_service();
#endif
}

static void mb_prepare_progress(uint8_t slot)
{
    char title[16];
    mb_format_restore_title(title, slot, false);
    mb_prepare_progress_screen(title, "Writing / Verify");
}

static void mb_backup_progress(uint32_t done, uint32_t total)
{
    uint32_t cols = total ? (done * 118u / total) : 118u;
    if (cols > 118u)
        cols = 118u;
    for (uint32_t i = 0; i < cols; i++)
        gFrameBuffer[6][5u + i] = 0x2Du;
    ST7565_BlitFullScreen();
}

/* With no trustworthy bank, continuing would let normal boot-time settings
 * writes modify an arbitrary bank. Keep the radio in a read-only error state;
 * a power cycle can recover from a transient SPI fault. */
__attribute__((noreturn)) static void mb_state_error_halt(void)
{
    BACKLIGHT_TurnOn();
    mb_show_message("STATE ERROR", "Flash state unknown", "Restart radio");
    for (;;)
        SYSTEM_DelayMs(100);
}

static void mb_confirm_screen(uint8_t slot)
{
    char title[16];
    mb_format_restore_title(title, slot, true);
    mb_status_bar();
    UI_PrintStringSmallNormal(title, 2, 126, 3);
    UI_DrawMenuKeyHints("CONFIRM", "BACK");
    ST7565_BlitSelector();
}

void UI_MultibootSelector(void)
{
    mb_slot_header_t headers[MB_SLOT_COUNT];
    uint8_t status[MB_SLOT_COUNT];
    uint8_t selected = 0;
    char prompt[UI_TEXT_SIZE];

    UI_LoadText(prompt, sizeof(prompt), UI_TEXT_PRESS_ANY_KEY);

#ifdef ENABLE_FEAT_F4HWN_K5VIEWER
    /* The selector is entered from a boot key event. Clear that stale key so
     * K5Viewer is allowed to publish the first selector frame immediately. */
    gKeyReading0 = KEY_INVALID;
    gKeyReading1 = KEY_INVALID;
#endif

    /* Clear + blit the LCD BEFORE the backlight comes on, otherwise it reveals
     * the random power-on contents of the display RAM for a moment. */
    mb_show_message("Release keys", NULL, NULL);
    BACKLIGHT_TurnOn();
    mb_wait_release();
    mb_scan_slots(headers, status);

    /* Pre-select the exact firmware slot resolved at boot, independently of the
     * active config bank (SetCfg can point the bank elsewhere), so the cursor
     * lands on "where you are". An unknown or now-invalid slot falls back to the
     * first valid slot below. */
    selected = MB_GetRunningSlot();
    if (selected >= MB_SLOT_COUNT || status[selected] != MB_OK)
    {
        for (uint8_t slot = 0; slot < MB_SLOT_COUNT; slot++)
        {
            if (status[slot] == MB_OK)
            {
                selected = slot;
                break;
            }
        }
    }

    for (;;)
    {
        mb_render_slots(selected, headers, status);
        KEY_Code_t key = mb_get_key();

        if (key == KEY_EXIT)
        {
            /* MENU was latched by BOOT_GetMode(). Do not let that stale boot
             * key reach the normal application after leaving the selector. */
            gKeyReading0 = KEY_INVALID;
            gKeyReading1 = KEY_INVALID;
            gDebounceCounter = 0;
            return;
        }
        if (key == KEY_UP)
        {
            selected = (uint8_t)((selected + MB_SLOT_COUNT - 1u) % MB_SLOT_COUNT);
            continue;
        }
        if (key == KEY_DOWN)
        {
            selected = (uint8_t)((selected + 1u) % MB_SLOT_COUNT);
            continue;
        }
        if (key != KEY_MENU)
            continue;

        if (status[selected] != MB_OK)
        {
            mb_show_prompt("SLOT NOT VALID", mb_error_text(status[selected]), prompt);
            continue;
        }

        mb_confirm_screen(selected);
        key = mb_get_key();
        if (key != KEY_MENU)
            continue;

        /* Bind this slot to its own settings bank BEFORE reflashing. The
         * write is verified (read-back); if it can't be confirmed we must NOT
         * reflash - otherwise the next boot could resolve to the wrong bank
         * (e.g. when two slots hold the same firmware image). */
        if (MB_SetActiveSlot(selected) != MB_OK)
        {
            mb_show_prompt("STATE ERROR", "Marker not saved", prompt);
            continue;
        }

        mb_prepare_progress(selected);
        uint8_t err = MB_RestoreSlot(selected, gFrameBuffer[6]);

        /* Only reached when the final pre-erase validation refused the slot. */
        status[selected] = err;
        mb_show_prompt("RESTORE REFUSED", mb_error_text(err), prompt);
        mb_scan_slots(headers, status);
    }
}

/* Adopt the running internal firmware as Main: back it up into slot 0 and point
 * the marker at bank 0. Reached when the firmware was installed outside
 * multiboot (fresh radio, or a plain Flash-Firmware). */
static uint8_t mb_adopt_internal_as_main(void)
{
    mb_prepare_progress_screen("Init Main", NULL);
    BACKLIGHT_TurnOn();
    if (MB_BackupInternalToSlot0(mb_backup_progress) == MB_OK)
        (void)MB_SetActiveSlot(MB_SLOT_BACKUP);
    return MB_SLOT_BACKUP;
}

static mb_fw_match_t mb_match_slot_retry(uint8_t slot)
{
    mb_fw_match_t m = MB_FW_IO;
    for (uint8_t retry = 0; retry < 3u && m == MB_FW_IO; retry++)
        m = MB_InternalMatchesSlot(slot);
    return m;
}

uint8_t MB_BootResolveState(void)
{
    mb_state_t mark;
    mb_mark_status_t ms = MB_MARK_IO;

    for (uint8_t retry = 0; retry < 3u && ms == MB_MARK_IO; retry++)
    {
        ms = MB_ReadActiveState(&mark);
        if (ms == MB_MARK_IO)
            SYSTEM_DelayMs(10);
    }

    /* A reliably-read marker is authoritative: it carries the expected internal
     * identity, so we don't even need the slot header. */
    if (ms == MB_MARK_VALID)
    {
        if (MB_InternalMatchesState(&mark))
            return mb_remember_boot_state(mark.firmware_slot, mark.config_bank);

        /* Marker read fine but internal no longer carries its identity -> the
         * firmware was replaced outside multiboot (a plain Flash-Firmware). Adopt
         * it as Main. Deliberately NOT a content scan here: a build that merely
         * duplicates a user slot (or a marker that already points at such a slot)
         * must still refresh Main. */
        return mb_remember_boot_state(mb_adopt_internal_as_main(), MB_SLOT_BACKUP);
    }

    /* Marker unreliable (MISSING / LEGACY / CORRUPT / IO): identify the running
     * firmware by content, and never destroy Main on uncertainty - internal is
     * adopted only when it matches no slot AND every read was clean, so a
     * transient SPI error or a half-written marker can never destroy Main. */

    /* An FMP1 record still names a coupled slot/bank; honour it before the
     * content scan so a duplicate image in a lower slot cannot hijack the
     * migration. Falls through to the scan below on mismatch or IO. */
    if (ms == MB_MARK_LEGACY && mark.firmware_slot < MB_SLOT_COUNT &&
        mb_match_slot_retry(mark.firmware_slot) == MB_FW_MATCH)
    {
        (void)MB_SetActiveSlot(mark.firmware_slot);
        return mb_remember_boot_state(mark.firmware_slot, mark.config_bank);
    }

    bool had_io = false;
    for (uint8_t slot = 0; slot < MB_SLOT_COUNT; slot++)
    {
        const mb_fw_match_t m = mb_match_slot_retry(slot);
        if (m == MB_FW_MATCH)
        {
            (void)MB_SetActiveSlot(slot);    /* record/repair the marker */
            return mb_remember_boot_state(slot, slot);
        }
        if (m == MB_FW_IO)
            had_io = true;
    }

    if (had_io || ms == MB_MARK_IO || ms == MB_MARK_CORRUPT)
    {
        /* Halt to protect an existing Main while the flash state is uncertain;
         * but if slot 0 holds no valid backup there is nothing to protect, so
         * fall through and adopt instead of bricking a first boot. */
        uint8_t main_status = MB_SlotInfo(MB_SLOT_BACKUP, NULL);
        bool main_exists = (main_status != MB_ERR_MAGIC &&
                            main_status != MB_ERR_NOT_COMMITTED);
        if (main_exists)
            mb_state_error_halt();
    }

    return mb_remember_boot_state(mb_adopt_internal_as_main(), MB_SLOT_BACKUP);
}
