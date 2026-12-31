/* GPS Map v13 overlay leaf: labels and POI icons. */
#include <stdint.h>
#include <stdbool.h>
#include "gpsmap_app.h"

static uint16_t get16(const uint8_t *p)
{
    return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static char packed_character(uint8_t code)
{
    if (!code) return ' ';
    if (code <= 26u) return (char)('A' + code - 1u);
    if (code <= 36u) return (char)('0' + code - 27u);
    if (code == 37u) return '\'';
    if (code == 38u) return '-';
    if (code == 39u) return '.';
    if (code == 40u) return '/';
    return 0;
}

static bool dictionary_label(uint16_t id, char *text, uint8_t *length)
{
    if (!dictionary_size || id >= dictionary_count) return false;
    uint8_t offsets[4];
    A->sys_storage_read(GPS_MAP_TILE_ADDRESS + 2u + (uint32_t)id * 2u, offsets, 4u);
    const uint16_t start = get16(offsets), end = get16(offsets + 2u);
    if (end <= start || (uint16_t)(end - start) > (uint16_t)GPSMAP_LABEL_LENGTH_MAX)
        return false;
    const uint32_t text_offset = 2u + ((uint32_t)dictionary_count + 1u) * 2u;
    const uint32_t first_bit = (uint32_t)start * 6u;
    const uint8_t shift = (uint8_t)(first_bit & 7u);
    const uint8_t bytes_needed = (uint8_t)((shift + (uint32_t)(end - start) * 6u + 7u) >> 3);
    uint8_t packed[13];
    if (bytes_needed > sizeof(packed)) return false;
    A->sys_storage_read(GPS_MAP_TILE_ADDRESS + text_offset + (first_bit >> 3), packed, bytes_needed);
    *length = (uint8_t)(end - start);
    for (uint8_t index = 0u; index < *length; index++) {
        const uint16_t bit = shift + (uint16_t)index * 6u;
        uint16_t value = packed[bit >> 3] >> (bit & 7u);
        if ((bit & 7u) > 2u)
            value |= (uint16_t)packed[(bit >> 3) + 1u] << (8u - (bit & 7u));
        const char decoded = packed_character((uint8_t)(value & 0x3fu));
        if (!decoded) return false;
        text[index] = decoded;
    }
    text[*length] = 0;
    return true;
}

static uint8_t *page(uint8_t index)
{
    return index ? A->fb[index - 1u] : A->status_line;
}

static void pixel(int16_t x, int16_t y, bool ink)
{
    if (x < 0 || x >= 128 || y < 0 || y >= 64) return;
    uint8_t *const byte = &page((uint8_t)(y >> 3))[x];
    const uint8_t bit = (uint8_t)(1u << (y & 7));
    if (ink) *byte |= bit;
    else *byte &= (uint8_t)~bit;
}

/* A name and its one-pixel light border, which keeps it readable over the
 * lines. print_tiny cannot write across the status line and the frame buffer:
 * the glyphs are printed in the status line, then moved to their place. */
static void label(const char *text, uint8_t width, uint8_t x, uint8_t y)
{
    uint8_t *const status = &A->status_line[x];
    uint8_t columns_of[GPSMAP_LABEL_LENGTH_MAX * 4u];
    for (uint8_t column = 0u; column < width; column++) {
        columns_of[column] = status[column];
        status[column] = 0u;
    }
    A->print_tiny(text, x, 0u, true, true);
    for (uint8_t column = 0u; column < width; column++) {
        const uint8_t glyph = status[column];
        status[column] = columns_of[column];
        columns_of[column] = glyph;
    }
    /* The border starts one row above and one column before the text. */
    const uint8_t first = (uint8_t)(y - 1u);
    const uint8_t shift = first & 7u;
    const uint16_t mask = (uint16_t)(0x7fu << shift);
    for (uint8_t column = 0u; column <= width; column++) {
        const uint16_t glyph = column ? (uint16_t)((columns_of[column - 1u] << 1) << shift) : 0u;
        uint8_t *byte = &page(first >> 3)[x - 1u + column];
        *byte = (uint8_t)((*byte & ~mask) | glyph);
        if (!(mask >> 8)) continue;
        byte = &page((uint8_t)((first >> 3) + 1u))[x - 1u + column];
        *byte = (uint8_t)((*byte & ~(mask >> 8)) | (glyph >> 8));
    }
}

/* 3 x 3 glyphs inside the 5 x 5 POI frame, bit 0 at the top left, row by
 * row: 1 fuel pump, 2 hospital cross, 3 parking P, 4 post envelope, 5 cafe
 * cup, 6 town hall or bank pediment. UVStudio draws the same pixels. */
static const uint16_t poi_glyphs[6] = { 0x0fb, 0x0ba, 0x05b, 0x1d5, 0x1ed, 0x17a };

static void poi(uint8_t type, int16_t x, int16_t y)
{
    for (int16_t yy = y - 3; yy <= y + 3; yy++)
        for (int16_t xx = x - 3; xx <= x + 3; xx++) pixel(xx, yy, false);
    for (int16_t d = -2; d <= 2; d++) {
        pixel(x + d, y - 2, true);
        pixel(x + d, y + 2, true);
        pixel(x - 2, y + d, true);
        pixel(x + 2, y + d, true);
    }
    uint16_t glyph = poi_glyphs[type - 1u];
    for (int16_t yy = y - 1; yy <= y + 1; yy++)
        for (int16_t xx = x - 1; xx <= x + 1; xx++, glyph >>= 1)
            if (glyph & 1u) pixel(xx, yy, true);
}

/* left, top: the tile corner on the screen. */
static bool draw_tile(int16_t left, int16_t top)
{
    const uint8_t *const commands = tile_commands;
    const uint16_t size = tile_size;
    const uint8_t label_mode = (display_options & GPSMAP_OPT_LABEL_MASK) >> GPSMAP_OPT_LABEL_SHIFT;

    uint16_t cursor = 0u;
    while (cursor < size) {
        const uint8_t op = commands[cursor++];
        if (op == 0u) return cursor == size;
        if (op >= GPSMAP_OP_WATER && op <= GPSMAP_OP_MAJOR) {
            if (cursor + 4u > size) return false;
            cursor += 4u;
            continue;
        }
        if (op == GPSMAP_OP_BUILDING || op == GPSMAP_OP_WATER_AREA) {
            if (cursor >= size) return false;
            const uint8_t points = commands[cursor++];
            if (points < 3u || points > GPSMAP_POLYGON_POINTS_MAX ||
                cursor + (uint16_t)points * 2u > size) return false;
            cursor += (uint16_t)points * 2u;
            continue;
        }
        if (op == GPSMAP_OP_BUILDING_DELTA ||
            (op >= GPSMAP_OP_POLYLINE_BASE && op <= GPSMAP_OP_POLYLINE_LAST)) {
            if (cursor + 3u > size) return false;
            const uint8_t points = commands[cursor++];
            cursor += 2u;
            if (points < (op == GPSMAP_OP_BUILDING_DELTA ? 3u : 2u) ||
                points > (op == GPSMAP_OP_BUILDING_DELTA ? GPSMAP_POLYGON_POINTS_MAX :
                                                           GPSMAP_POLYLINE_POINTS_MAX)) return false;
            for (uint8_t index = 1u; index < points; index++) {
                if (cursor >= size) return false;
                if (commands[cursor++] == GPSMAP_POLYLINE_ESCAPE) {
                    if (cursor + 2u > size) return false;
                    cursor += 2u;
                }
            }
            continue;
        }
        if (op == GPSMAP_OP_POI) {
            if (cursor + 3u > size) return false;
            const uint8_t type = commands[cursor++];
            const int16_t x = (int16_t)(left + (commands[cursor++] << zoom_shift));
            const int16_t y = (int16_t)(top + (commands[cursor++] << zoom_shift));
            if (!type || type > 6u) return false;
            if (label_mode < 2u) poi(type, x, y);
            continue;
        }

        bool road = op == GPSMAP_OP_LABEL_ROAD_REF;
        bool place = op == GPSMAP_OP_LABEL_PLACE_REF;
        char text[GPSMAP_LABEL_LENGTH_MAX + 1u];
        uint8_t length = 0u;
        int16_t x, y;
        if (road || place) {
            if (cursor + 4u > size) return false;
            const uint16_t id = (uint16_t)commands[cursor] |
                                ((uint16_t)commands[cursor + 1u] << 8);
            cursor += 2u;
            x = commands[cursor++];
            y = commands[cursor++];
            if (!dictionary_label(id, text, &length)) return false;
        } else {
            road = op > GPSMAP_LABEL_ROAD_BASE &&
                   op <= GPSMAP_LABEL_ROAD_BASE + GPSMAP_LABEL_LENGTH_MAX;
            place = op > GPSMAP_LABEL_PLACE_BASE &&
                    op <= GPSMAP_LABEL_PLACE_BASE + GPSMAP_LABEL_LENGTH_MAX;
            length = road ? op - GPSMAP_LABEL_ROAD_BASE :
                     place ? op - GPSMAP_LABEL_PLACE_BASE : 0u;
            if (!length || cursor + 2u + length > size) return false;
            x = commands[cursor++];
            y = commands[cursor++];
            for (uint8_t index = 0u; index < length; index++) {
                const uint8_t character = commands[cursor++];
                if (character < 0x20u || character > 0x5au) return false;
                text[index] = (char)character;
            }
            text[length] = 0;
        }
        const bool visible = label_mode == 0u || (label_mode == 1u && place) ||
                             (label_mode == 2u && road);
        /* A magnified name keeps its size: it grows from its centre. */
        const uint8_t width = (uint8_t)(length * 4u);
        if (zoom_shift) {
            x += x + (width >> 1);
            y += y + 2;
        }
        x += left;
        y += top;
        /* Whole names only, clear of the scale bar in the bottom left corner
         * and of the position marker in the middle. */
        if (!visible || x < 1 || x + width > 127 || y < 1 || y > 58 ||
            (y > 50 && x < 55) ||
            (x <= 68 && x + width >= 62 && y >= 24 && y <= 36)) continue;
        label(text, width, (uint8_t)x, (uint8_t)y);
    }
    return false;
}

bool gpsmap_render_overlay_tile(int32_t tile_left, int32_t tile_top,
                                int32_t screen_left, int32_t screen_top)
{
    return draw_tile((int16_t)((tile_left - screen_left) * (1 << zoom_shift)),
                     (int16_t)((tile_top - screen_top) * (1 << zoom_shift)));
}
