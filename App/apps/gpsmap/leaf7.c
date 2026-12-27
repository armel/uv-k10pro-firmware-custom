/* GPS Map chrome leaf: the scale bar, and the capsules shown after a key. */
#include <stdint.h>
#include <stdbool.h>
#include "gpsmap_app.h"
#include "gpsmap_assets.h"

/* Scale bar lengths, in metres. The longest that fits 32 pixels is drawn. */
static const uint16_t lengths[] = {
    10u, 20u, 50u, 100u, 200u, 500u, 1000u, 2000u, 5000u, 10000u, 20000u
};

/* Write a distance, in kilometres from 1000 m on, and return its length. */
static uint8_t distance(char *text, uint16_t meters, bool half)
{
    char digits[5];
    uint8_t count = 0u;
    uint8_t length = 0u;
    const bool km = meters >= 1000u;
    if (km) meters = (uint16_t)(uint32_t)A->uidivmod(meters, 1000u);
    do {
        const uint64_t qr = A->uidivmod(meters, 10u);
        digits[count++] = (char)('0' + (uint32_t)(qr >> 32));
        meters = (uint16_t)(uint32_t)qr;
    } while (meters);
    while (count) text[length++] = digits[--count];
    if (half) {
        text[length++] = '.';
        text[length++] = '5';
    }
    if (km) text[length++] = 'K';
    text[length++] = 'M';
    text[length] = 0;
    return length;
}

static void scale_bar(void)
{
    char text[TEXT_MAX];
    const uint16_t resolution = levels[level].meters_per_pixel;
    uint8_t index = (uint8_t)(sizeof(lengths) / sizeof(lengths[0]));
    uint32_t width;
    do {
        index--;
        width = (uint32_t)A->uidivmod((uint32_t)lengths[index] << zoom_shift, resolution);
    } while (width > 32u && index);

    const uint8_t end = (uint8_t)(2u + width);
    const uint8_t clear = (uint8_t)(end + 3u + distance(text, lengths[index], false) * 4u);
    uint8_t *const row = A->fb[6];
    for (uint8_t x = 0u; x <= clear; x++) row[x] = x >= 2u && x <= end ? 0x20u : 0u;
    row[2] = row[end] = 0x3cu;
    A->print_tiny(text, (uint8_t)(end + 3u), 49u, false, true);
}

static void capsule(const char *text, uint8_t x, uint8_t end)
{
    for (uint8_t column = (uint8_t)(x - 2u); column <= end; column++)
        A->status_line[column] = 0u;
    A->print_inverse(text, x, 0u, true, true, end);
}

static void banner(void)
{
    char text[TEXT_MAX];
    const uint16_t resolution = levels[level].meters_per_pixel;
    A->asset_read(T_TITLE, text, T_TITLE_LEN);
    capsule(text, 2u, 30u);
    /* At most 4 characters (2.5M, 250M, 1KM): it ends before x = 54. */
    const uint8_t length = distance(text, (uint16_t)(resolution >> zoom_shift),
                                    zoom_shift && (resolution & 1u));
    capsule(text, 36u, (uint8_t)(36u + length * 4u));

    text[1] = 0;
    if (display_options & GPSMAP_OPT_BUILDINGS) {
        text[0] = 'B';
        capsule(text, 56u, 60u);
    }
    const uint8_t network_mode = (display_options & GPSMAP_OPT_NETWORK_MASK) >>
                                 GPSMAP_OPT_NETWORK_SHIFT;
    text[0] = network_mode == 0u ? 'C' : network_mode == 1u ? 'R' : 'E';
    capsule(text, 66u, 70u);
    const uint8_t label_mode = (display_options & GPSMAP_OPT_LABEL_MASK) >>
                               GPSMAP_OPT_LABEL_SHIFT;
    text[0] = label_mode == 0u ? 'A' : label_mode == 1u ? 'V' :
              label_mode == 2u ? 'R' : '-';
    capsule(text, 76u, 80u);
    /* The resident may write a voltage or a percentage before the icon. */
    for (uint8_t x = 83u; x < 128u; x++) A->status_line[x] = 0u;
    A->draw_battery();
}

void gpsmap_render_chrome(void)
{
    scale_bar();
    if (banner_ticks) banner();
}
