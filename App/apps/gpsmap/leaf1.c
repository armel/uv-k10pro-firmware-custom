/* GPS Map v13 background pass: water and buildings before roads and labels. */
#include <stdint.h>
#include <stdbool.h>
#include "gpsmap_app.h"

static uint8_t *pixel_row(int16_t y)
{
    return y < 8 ? A->status_line : A->fb[(y >> 3) - 1];
}

static void outline(int16_t x0, int16_t y0, int16_t x1, int16_t y1)
{
    const int16_t adx = x1 >= x0 ? x1 - x0 : x0 - x1;
    const int16_t ady = y1 >= y0 ? y1 - y0 : y0 - y1;
    const int16_t sx = x0 < x1 ? 1 : -1;
    const int16_t sy = y0 < y1 ? 1 : -1;
    const int16_t dy = (int16_t)-ady;
    int16_t error = adx + dy;
    for (;;) {
        if (x0 >= 0 && x0 < 128 && y0 >= 0 && y0 < 64)
            pixel_row(y0)[x0] |= (uint8_t)(1u << (y0 & 7));
        if (x0 == x1 && y0 == y1) break;
        const int16_t twice = (int16_t)(error + error);
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= adx) { error += adx; y0 += sy; }
    }
}

/* Every second pixel of every second row, shifted from one row to the next:
 * light enough for the roads to stand out. Water keeps its slanted lines. The
 * pattern follows the map, not the screen, so it does not crawl on a scroll.
 * Merged blocks toggle the dots, which leaves the courtyards empty. */
static void fill_polygon(const uint8_t *points, uint8_t count,
                         int16_t left, int16_t top, bool water)
{
    const bool merged = !water && (display_options & GPSMAP_OPT_MERGED);
    int16_t minimum_y = 64;
    int16_t maximum_y = -1;
    for (uint8_t index = 0u; index < count; index++) {
        const int16_t y = top + gpsmap_scale(points[index * 2u + 1u], 63u);
        if (y < minimum_y) minimum_y = y;
        if (y > maximum_y) maximum_y = y;
    }
    if (minimum_y < 0) minimum_y = 0;
    if (maximum_y > 63) maximum_y = 63;
    for (int16_t y = minimum_y; y <= maximum_y; y++) {
        const uint8_t row = (uint8_t)(y - top);
        if (!water && (row & 1u)) continue;
        int16_t intersections[GPSMAP_POLYGON_POINTS_MAX];
        uint8_t hits = 0u;
        for (uint8_t index = 0u; index < count; index++) {
            const uint8_t next = (uint8_t)(index + 1u == count ? 0u : index + 1u);
            int16_t x0 = left + gpsmap_scale(points[index * 2u], 127u);
            int16_t y0 = top + gpsmap_scale(points[index * 2u + 1u], 63u);
            int16_t x1 = left + gpsmap_scale(points[next * 2u], 127u);
            int16_t y1 = top + gpsmap_scale(points[next * 2u + 1u], 63u);
            if (y0 > y1) {
                /* Always from the top: the edge shared by two parts of an
                 * outline must give the same pixels in both. */
                const int16_t x = x0, swap = y0;
                x0 = x1; y0 = y1;
                x1 = x; y1 = swap;
            }
            if (y0 > y || y1 <= y) continue;
            const int32_t numerator = (int32_t)(y - y0) * (x1 - x0);
            intersections[hits++] = (int16_t)(x0 +
                (int32_t)(uint32_t)A->idivmod(numerator, y1 - y0));
        }
        for (uint8_t index = 1u; index < hits; index++) {
            const int16_t value = intersections[index];
            uint8_t cursor = index;
            while (cursor && intersections[cursor - 1u] > value) {
                intersections[cursor] = intersections[cursor - 1u];
                cursor--;
            }
            intersections[cursor] = value;
        }
        uint8_t *const pixels = pixel_row(y);
        const uint8_t bit = (uint8_t)(1u << (y & 7));
        for (uint8_t index = 0u; index + 1u < hits; index += 2u) {
            int16_t x = intersections[index];
            /* The end pixel is on the outline: leaving it out keeps the parts
             * of a merged block from toggling it twice. */
            int16_t end = intersections[index + 1u];
            if (water) end++;
            if (x < 0) x = 0;
            if (end > 128) end = 128;
            for (; x < end; x++) {
                const uint8_t column = (uint8_t)(x - left);
                if (water) {
                    if (((column + row * 2u) & 7u) == 0u) pixels[x] |= bit;
                } else if (!(column & 1u) && !((column + row) & 2u)) {
                    if (merged) pixels[x] ^= bit;
                    else pixels[x] |= bit;
                }
            }
        }
    }
}

/* `points` has room for one more point, which closes the outline. */
static void outline_polygon(uint8_t *points, uint8_t count, int16_t left, int16_t top)
{
    /* A part of a longer outline repeats its first point: the edge that closes
     * it crosses the building. */
    if (points[0] == points[2] && points[1] == points[3]) {
        count--;
    } else {
        points[count * 2u] = points[0];
        points[count * 2u + 1u] = points[1];
    }
    for (uint8_t index = 0u; index < count; index++) {
        const uint8_t *const point = points + index * 2u;
        const uint8_t x0 = point[0], y0 = point[1], x1 = point[2], y1 = point[3];
        /* Clipping a polygon to a 128 x 64 storage tile creates edges on
         * x=0/127 or y=0/63 which are not part of the real feature. Drawing
         * them from both adjacent tiles produced the thick horizontal and
         * vertical seams visible while panning the map. */
        if ((x0 == 0u && x1 == 0u) || (x0 == 127u && x1 == 127u) ||
            (y0 == 0u && y1 == 0u) || (y0 == 63u && y1 == 63u)) continue;
        outline((int16_t)(left + gpsmap_scale(x0, 127u)), (int16_t)(top + gpsmap_scale(y0, 63u)),
                (int16_t)(left + gpsmap_scale(x1, 127u)), (int16_t)(top + gpsmap_scale(y1, 63u)));
    }
}

static bool read_absolute(const uint8_t *commands, uint16_t size, uint16_t *cursor,
                          uint8_t *points, uint8_t *point_count)
{
    if (*cursor >= size) return false;
    *point_count = commands[(*cursor)++];
    const uint16_t bytes = (uint16_t)*point_count * 2u;
    if (*point_count < 3u || *point_count > GPSMAP_POLYGON_POINTS_MAX ||
        *cursor + bytes > size) return false;
    for (uint16_t index = 0u; index < bytes; index += 2u) {
        if (commands[*cursor + index] > 127u || commands[*cursor + index + 1u] > 63u)
            return false;
        points[index] = commands[*cursor + index];
        points[index + 1u] = commands[*cursor + index + 1u];
    }
    *cursor += bytes;
    return true;
}

static bool read_delta(const uint8_t *commands, uint16_t size, uint16_t *cursor,
                       uint8_t *points, uint8_t *point_count)
{
    if (*cursor + 3u > size) return false;
    *point_count = commands[(*cursor)++];
    int16_t x = commands[(*cursor)++], y = commands[(*cursor)++];
    if (*point_count < 3u || *point_count > GPSMAP_POLYGON_POINTS_MAX || x > 127 || y > 63)
        return false;
    points[0] = (uint8_t)x;
    points[1] = (uint8_t)y;
    for (uint8_t index = 1u; index < *point_count; index++) {
        if (*cursor >= size) return false;
        const uint8_t delta = commands[(*cursor)++];
        if (delta == GPSMAP_POLYLINE_ESCAPE) {
            if (*cursor + 2u > size) return false;
            x = commands[(*cursor)++];
            y = commands[(*cursor)++];
        } else {
            const uint8_t encoded_x = delta >> 4;
            const uint8_t encoded_y = delta & 0x0fu;
            if (encoded_x > 14u || encoded_y > 14u) return false;
            x += (int16_t)encoded_x - 7;
            y += (int16_t)encoded_y - 7;
        }
        if (x < 0 || x > 127 || y < 0 || y > 63) return false;
        points[index * 2u] = (uint8_t)x;
        points[index * 2u + 1u] = (uint8_t)y;
    }
    return true;
}

static bool draw_background(int16_t left, int16_t top, bool walls)
{
    const uint8_t *const commands = tile_commands;
    const uint16_t size = tile_size;

    uint16_t cursor = 0u;
    while (cursor < size) {
        const uint8_t op = commands[cursor++];
        if (op == 0u) return cursor == size;
        if (op != GPSMAP_OP_WATER_AREA && op != GPSMAP_OP_BUILDING &&
            op != GPSMAP_OP_BUILDING_DELTA) return true;
        uint8_t points[(GPSMAP_POLYGON_POINTS_MAX + 1u) * 2u], point_count;
        const bool valid = op == GPSMAP_OP_BUILDING_DELTA
            ? read_delta(commands, size, &cursor, points, &point_count)
            : read_absolute(commands, size, &cursor, points, &point_count);
        if (!valid) return false;
        const bool water = op == GPSMAP_OP_WATER_AREA;
        if (!water && !(display_options & GPSMAP_OPT_BUILDINGS)) continue;
        if (walls) outline_polygon(points, point_count, left, top);
        else fill_polygon(points, point_count, left, top, water);
    }
    return false;
}

/* The outlines come after every area: toggling the dots of a block must not
 * punch holes in the walls of the previous one. */
bool gpsmap_render_buildings_tile(int32_t tile_left, int32_t tile_top,
                                  int32_t screen_left, int32_t screen_top)
{
    const int16_t left = (int16_t)((tile_left - screen_left) * (1 << zoom_shift));
    const int16_t top = (int16_t)((tile_top - screen_top) * (1 << zoom_shift));
    return draw_background(left, top, false) && draw_background(left, top, true);
}
