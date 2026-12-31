/* GPS Map v13 geometry leaf: rivers, paths, railways and roads. */
#include <stdint.h>
#include <stdbool.h>
#include "gpsmap_app.h"

#define OP_WATER   1u
#define OP_PATH    2u
#define OP_RAILWAY 3u
#define OP_MINOR   4u
#define OP_MEDIUM  5u
#define OP_MAJOR   6u
#define OP_BUILDING 7u
#define OP_POLYLINE_BASE 8u
#define OP_POLYLINE_LAST 13u
#define POLYLINE_POINTS_MAX 12u
#define POLYLINE_ESCAPE 0xffu
#define LABEL_ROAD_BASE 0x80u
#define LABEL_PLACE_BASE 0xa0u
#define LABEL_LENGTH_MAX 16u
#define OP_LABEL_ROAD_REF 14u
#define OP_LABEL_PLACE_REF 15u
#define OP_BUILDING_DELTA 16u
#define OP_POI 17u
#define OP_WATER_AREA 18u

/* Area the current pass may touch: the lines spill freely over the tile edge,
 * but the light border stops there, so it never cuts into a neighbour. */
static int16_t minimum_x, minimum_y, maximum_x, maximum_y;

static void pixel(int16_t x, int16_t y, bool ink)
{
    if (x < minimum_x || x > maximum_x || y < minimum_y || y > maximum_y) return;
    uint8_t *const row = y < 8 ? A->status_line : A->fb[(y >> 3) - 1];
    const uint8_t bit = (uint8_t)(1u << (y & 7));
    if (ink) row[x] |= bit;
    else row[x] &= (uint8_t)~bit;
}

/* Pattern position along the current command. It is reset once per segment
 * or polyline command, so dashes run on across the joints of a winding path
 * instead of restarting (and looking solid) on every short piece. */
static uint8_t phase;

/* River wave, two pixels per step across the line: 0, -1, 0, +1. */
static const int8_t wave[4] = { 0, -1, 0, 1 };

/* `width` pixels across the line from `offset`: along y for a flat line,
 * along x otherwise. */
static void brush(int16_t x, int16_t y, int8_t offset, uint8_t width, bool flat, bool ink)
{
    int16_t *const axis = flat ? &y : &x;
    *axis += offset;
    while (width--) {
        pixel(x, y, ink);
        ++*axis;
    }
}

/* Line styles: water waves, paths are dashed (2 on, 3 off), railways are a
 * solid line with a sleeper every 4 pixels, roads are solid and 1, 2 or 3
 * pixels wide (minor, medium, major). Without `ink`, the line only clears its
 * own width and one pixel on each side: the light border that detaches it from
 * the buildings and the other lines. */
static void line(int16_t x0, int16_t y0, int16_t x1, int16_t y1, uint8_t op, bool ink)
{
    const int16_t adx = x1 >= x0 ? x1 - x0 : x0 - x1;
    const int16_t ady = y1 >= y0 ? y1 - y0 : y0 - y1;
    const int16_t sx = x0 < x1 ? 1 : -1;
    const int16_t sy = y0 < y1 ? 1 : -1;
    const int16_t dy = (int16_t)-ady;
    const bool flat = adx >= ady;
    const uint8_t period = op == OP_PATH ? 5u : op == OP_WATER ? 8u : 4u;
    uint8_t width = op > OP_MINOR ? (uint8_t)(op - OP_MINOR + 1u) : 1u;
    if (!ink) width += 2u;
    const int8_t offset = (int8_t)-(int8_t)(width >> 1);
    /* A line out of the screen only moves the pattern on, so the dashes stay
     * in place while the map scrolls. */
    if ((x0 < -3 && x1 < -3) || (x0 > 130 && x1 > 130) ||
        (y0 < -3 && y1 < -3) || (y0 > 66 && y1 > 66)) {
        uint16_t steps = (uint16_t)(phase + (flat ? adx : ady));
        while (steps >= period) steps -= period;
        phase = (uint8_t)steps;
        return;
    }
    int16_t error = adx + dy;
    for (;;) {
        if (!ink || op >= OP_MINOR) {
            brush(x0, y0, offset, width, flat, ink);
        } else if (op == OP_WATER) {
            brush(x0, y0, wave[(phase >> 1) & 3u], 1u, flat, true);
        } else if (op == OP_RAILWAY && phase == 0u) {
            brush(x0, y0, -1, 3u, flat, true);
        } else if (op == OP_RAILWAY || phase < 2u) {
            pixel(x0, y0, true);
        }
        if (x0 == x1 && y0 == y1) break;
        const int16_t twice = (int16_t)(error + error);
        if (twice >= dy) { error += dy; x0 += sx; }
        if (twice <= adx) { error += adx; y0 += sy; }
        if (++phase >= period) phase = 0u;
    }
}

static bool geometry_visible(uint8_t op, uint8_t mode)
{
    if (op == OP_PATH) return mode == 0u;
    if (op == OP_MINOR) return mode < 2u;
    return true;
}

/* left, top: the tile corner on the screen. */
static bool draw_tile(int16_t left, int16_t top, bool ink)
{
    const uint8_t network_mode = (display_options & GPSMAP_OPT_NETWORK_MASK) >>
                                 GPSMAP_OPT_NETWORK_SHIFT;
    const uint8_t *const commands = tile_commands;
    const uint16_t size = tile_size;

    uint16_t cursor = 0u;
    while (cursor < size) {
        const uint8_t op = commands[cursor++];
        if (op == 0u) return cursor == size;
        if (op >= OP_WATER && op <= OP_MAJOR) {
            if (cursor + 4u > size) return false;
            const int16_t x0 = (int16_t)(left + gpsmap_scale(commands[cursor++], 127u));
            const int16_t y0 = (int16_t)(top + gpsmap_scale(commands[cursor++], 63u));
            const int16_t x1 = (int16_t)(left + gpsmap_scale(commands[cursor++], 127u));
            const int16_t y1 = (int16_t)(top + gpsmap_scale(commands[cursor++], 63u));
            phase = 0u;
            if (geometry_visible(op, network_mode)) line(x0, y0, x1, y1, op, ink);
            continue;
        }
        /* Areas, POIs and labels are only skipped here: leaf1 validates the
         * areas it fills and leaf3 the POIs and names it draws. A command that
         * runs past the tile end still ends the loop and fails the tile. */
        if (op == OP_BUILDING || op == OP_WATER_AREA) {
            if (cursor >= size) return false;
            cursor += (uint16_t)commands[cursor] * 2u + 1u;
            continue;
        }
        if (op == OP_BUILDING_DELTA) {
            if (cursor >= size) return false;
            uint8_t point_count = commands[cursor];
            cursor += 3u;
            while (--point_count && cursor < size)
                cursor += commands[cursor] == POLYLINE_ESCAPE ? 3u : 1u;
            continue;
        }
        if (op >= OP_POLYLINE_BASE && op <= OP_POLYLINE_LAST) {
            if (cursor + 3u > size) return false;
            const uint8_t point_count = commands[cursor++];
            int16_t x = commands[cursor++];
            int16_t y = commands[cursor++];
            if (point_count < 2u || point_count > POLYLINE_POINTS_MAX || x > 127 || y > 63)
                return false;
            const uint8_t line_op = (uint8_t)(op - OP_POLYLINE_BASE + OP_WATER);
            phase = 0u;
            for (uint8_t index = 1u; index < point_count; index++) {
                const uint8_t previous_x = (uint8_t)x;
                const uint8_t previous_y = (uint8_t)y;
                if (cursor >= size) return false;
                const uint8_t delta = commands[cursor++];
                if (delta == POLYLINE_ESCAPE) {
                    if (cursor + 2u > size) return false;
                    x = commands[cursor++];
                    y = commands[cursor++];
                } else {
                    const uint8_t encoded_x = delta >> 4;
                    const uint8_t encoded_y = delta & 0x0fu;
                    if (encoded_x > 14u || encoded_y > 14u) return false;
                    x += (int16_t)encoded_x - 7;
                    y += (int16_t)encoded_y - 7;
                }
                if (x < 0 || x > 127 || y < 0 || y > 63) return false;
                if (geometry_visible(line_op, network_mode))
                    line((int16_t)(left + gpsmap_scale(previous_x, 127u)),
                         (int16_t)(top + gpsmap_scale(previous_y, 63u)),
                         (int16_t)(left + gpsmap_scale((uint8_t)x, 127u)),
                         (int16_t)(top + gpsmap_scale((uint8_t)y, 63u)), line_op, ink);
            }
            continue;
        }
        if (op == OP_POI) {
            cursor += 3u;
            continue;
        }
        if (op == OP_LABEL_ROAD_REF || op == OP_LABEL_PLACE_REF) {
            cursor += 4u;
            continue;
        }
        const bool road_label = op > LABEL_ROAD_BASE &&
                                op <= LABEL_ROAD_BASE + LABEL_LENGTH_MAX;
        const bool place_label = op > LABEL_PLACE_BASE &&
                                 op <= LABEL_PLACE_BASE + LABEL_LENGTH_MAX;
        if (!road_label && !place_label) return false;
        cursor += 2u + (op & 0x1fu);
    }
    return false;
}

bool gpsmap_render_geometry_tile(int32_t tile_left, int32_t tile_top,
                                 int32_t screen_left, int32_t screen_top)
{
    const int16_t left = (int16_t)((tile_left - screen_left) * (1 << zoom_shift));
    const int16_t top = (int16_t)((tile_top - screen_top) * (1 << zoom_shift));
    const int16_t right = (int16_t)(left + (128 << zoom_shift) - 1);
    const int16_t bottom = (int16_t)(top + (64 << zoom_shift) - 1);
    minimum_x = left < 0 ? 0 : left;
    minimum_y = top < 0 ? 0 : top;
    maximum_x = right > 127 ? 127 : right;
    maximum_y = bottom > 63 ? 63 : bottom;
    if (!draw_tile(left, top, false)) return false;
    minimum_x = minimum_y = 0;
    maximum_x = 127;
    maximum_y = 63;
    return draw_tile(left, top, true);
}
