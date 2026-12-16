#include "game/tile.h"

#include <assert.h>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#define _USE_MATH_DEFINES
#include <math.h>

#include <algorithm>

#include <SDL.h>

#include "game/config.h"
#include "game/game_trace.h"
#include "game/gconfig.h"
#include "game/gmouse.h"
#include "game/light.h"
#include "game/map.h"
#include "game/object.h"
#include "platform_compat.h"
#include "plib/color/color.h"
#include "plib/db/db.h"
#include "plib/gnw/debug.h"
#include "plib/gnw/grbuf.h"
#include "plib/gnw/input.h"

namespace fallout {

#define TILE_IS_VALID(tile) ((tile) >= 0 && (tile) < grid_size)

typedef struct RightsideUpTableEntry {
    int field_0;
    int field_4;
} RightsideUpTableEntry;

typedef struct UpsideDownTableEntry {
    int field_0;
    int field_4;
} UpsideDownTableEntry;

typedef struct STRUCT_51DA6C {
    int field_0;
    int offsets[2];
    int intensity;
} STRUCT_51DA6C;

typedef struct RightsideUpTriangle {
    int field_0;
    int field_4;
    int field_8;
} RightsideUpTriangle;

typedef struct UpsideDownTriangle {
    int field_0;
    int field_4;
    int field_8;
} UpsideDownTriangle;

static void refresh_mapper(Rect* rect, int elevation);
static void refresh_game(Rect* rect, int elevation);
static bool tile_on_edge(int tile);
static void roof_fill_on(int x, int y, int elevation);
static void roof_fill_off(int x, int y, int elevation);
static void roof_draw(int fid, int x, int y, Rect* rect, int light);

// 0x508330
static bool borderInitialized = false;

// 0x508334
static bool scroll_blocking_on = true;

// 0x508338
static bool scroll_limiting_on = true;

// 0x50833C
static bool show_roof = true;

// 0x508340
static bool show_grid = false;

// 0x508344
static TileWindowRefreshElevationProc* tile_refresh = refresh_game;

// 0x508348
static bool refresh_enabled = true;

// 0x50834C
int off_tile[2][6] = {
    {
        16,
        32,
        16,
        -16,
        -32,
        -16,
    },
    {
        -12,
        0,
        12,
        12,
        0,
        -12,
    }
};

// 0x50837C
static RightsideUpTableEntry rightside_up_table[13] = {
    { -1, 2 },
    { 78, 2 },
    { 76, 6 },
    { 73, 8 },
    { 71, 10 },
    { 68, 14 },
    { 65, 16 },
    { 63, 18 },
    { 61, 20 },
    { 58, 24 },
    { 55, 26 },
    { 53, 28 },
    { 50, 32 },
};

// 0x5083E4
static UpsideDownTableEntry upside_down_table[13] = {
    { 0, 32 },
    { 48, 32 },
    { 49, 30 },
    { 52, 26 },
    { 55, 24 },
    { 57, 22 },
    { 60, 18 },
    { 63, 16 },
    { 65, 14 },
    { 67, 12 },
    { 70, 8 },
    { 73, 6 },
    { 75, 4 },
};

// 0x50844C
static STRUCT_51DA6C verticies[10] = {
    { 16, -1, -201, 0 },
    { 48, -2, -2, 0 },
    { 960, 0, 0, 0 },
    { 992, 199, -1, 0 },
    { 1024, 198, 198, 0 },
    { 1936, 200, 200, 0 },
    { 1968, 399, 199, 0 },
    { 2000, 398, 398, 0 },
    { 2912, 400, 400, 0 },
    { 2944, 599, 399, 0 },
};

// 0x5084EC
static RightsideUpTriangle rightside_up_triangles[5] = {
    { 2, 3, 0 },
    { 3, 4, 1 },
    { 5, 6, 3 },
    { 6, 7, 4 },
    { 8, 9, 6 },
};

// 0x508528
static UpsideDownTriangle upside_down_triangles[5] = {
    { 0, 3, 1 },
    { 2, 5, 3 },
    { 3, 6, 4 },
    { 5, 8, 6 },
    { 6, 9, 7 },
};

// 0x665274
static int intensity_map[3280];

// Deltas to perform tile calculations in given direction.
//
// 0x6685B4
static int dir_tile[2][6];

// 0x6685E4
static Rect tile_border;

// 0x6685F4
static Rect buf_rect;

// 0x668604
static unsigned char tile_grid_blocked[512];

// 0x668804
static unsigned char tile_grid_occupied[512];

// 0x668A04
static unsigned char tile_mask[512];

// 0x668C04
static unsigned char tile_grid[32 * 16];

// 0x668E04
static int tile_offy;

// 0x668E08
static int tile_offx;

// 0x668E0C
static int square_y;

// 0x668E10
static int square_x;

// 0x668E14
static int square_offx;

// 0x668E18
static int square_offy;

// 0x668E1C
static int buf_length;

// 0x668E20
static TileWindowRefreshProc* blit;

// 0x668E24
static int tile_x;

// 0x668E28
static int tile_y;

// 0x668E2C
static int buf_full;

// 0x668E30
static int buf_width;

// 0x668E34
static int square_size;

// Number of tiles horizontally.
//
// Currently this value is always 200.
//
// 0x668E38
static int grid_width;

// 0x668E3C
static TileData** squares;

// 0x668E40
static unsigned char* buf;

// Number of tiles vertically.
//
// Currently this value is always 200.
//
// 0x668E44
static int grid_length;

// The number of tiles in the hex grid.
//
// 0x668E48
static int grid_size;

// 0x668E4C
static int square_length;

// 0x668E50
static int square_width;

// 0x668E54
int tile_center_tile;

// 0x49D880
int tile_init(TileData** a1, int squareGridWidth, int squareGridHeight, int hexGridWidth, int hexGridHeight, unsigned char* buffer, int windowWidth, int windowHeight, int windowPitch, TileWindowRefreshProc* windowRefreshProc)
{
    int v11;
    int v12;
    int v13;

    int v20;
    int v21;
    int v22;
    int v23;
    int v24;
    int v25;

    square_width = squareGridWidth;
    squares = a1;
    grid_length = hexGridHeight;
    square_length = squareGridHeight;
    grid_width = hexGridWidth;
    dir_tile[0][0] = -1;
    dir_tile[0][4] = 1;
    dir_tile[1][1] = -1;
    grid_size = hexGridWidth * hexGridHeight;
    dir_tile[1][3] = 1;
    buf = buffer;
    buf_width = windowWidth;
    buf_length = windowHeight;
    buf_full = windowPitch;
    buf_rect.lrx = windowWidth - 1;
    square_size = squareGridHeight * squareGridWidth;
    buf_rect.lry = windowHeight - 1;
    buf_rect.ulx = 0;
    blit = windowRefreshProc;
    buf_rect.uly = 0;
    dir_tile[0][1] = hexGridWidth - 1;
    dir_tile[0][2] = hexGridWidth;
    show_grid = 0;
    dir_tile[0][3] = hexGridWidth + 1;
    dir_tile[1][2] = hexGridWidth;
    dir_tile[0][5] = -hexGridWidth;
    dir_tile[1][0] = -hexGridWidth - 1;
    dir_tile[1][4] = 1 - hexGridWidth;
    dir_tile[1][5] = -hexGridWidth;

    v11 = 0;
    v12 = 0;
    do {
        v13 = 64;
        do {
            tile_mask[v12++] = v13 > v11;
            v13 -= 4;
        } while (v13);

        do {
            tile_mask[v12++] = v13 > v11 ? 2 : 0;
            v13 += 4;
        } while (v13 != 64);

        v11 += 16;
    } while (v11 != 64);

    v11 = 0;
    do {
        v13 = 0;
        do {
            tile_mask[v12++] = 0;
            v13++;
        } while (v13 < 32);
        v11++;
    } while (v11 < 8);

    v11 = 0;
    do {
        v13 = 0;
        do {
            tile_mask[v12++] = v13 > v11 ? 0 : 3;
            v13 += 4;
        } while (v13 != 64);

        v13 = 64;
        do {
            tile_mask[v12++] = v13 > v11 ? 0 : 4;
            v13 -= 4;
        } while (v13);

        v11 += 16;
    } while (v11 != 64);

    buf_fill(tile_grid, 32, 16, 32, 0);
    draw_line(tile_grid, 32, 16, 0, 31, 4, colorTable[4228]);
    draw_line(tile_grid, 32, 31, 4, 31, 12, colorTable[4228]);
    draw_line(tile_grid, 32, 31, 12, 16, 15, colorTable[4228]);
    draw_line(tile_grid, 32, 0, 12, 16, 15, colorTable[4228]);
    draw_line(tile_grid, 32, 0, 4, 0, 12, colorTable[4228]);
    draw_line(tile_grid, 32, 16, 0, 0, 4, colorTable[4228]);

    buf_fill(tile_grid_occupied, 32, 16, 32, 0);
    draw_line(tile_grid_occupied, 32, 16, 0, 31, 4, colorTable[31]);
    draw_line(tile_grid_occupied, 32, 31, 4, 31, 12, colorTable[31]);
    draw_line(tile_grid_occupied, 32, 31, 12, 16, 15, colorTable[31]);
    draw_line(tile_grid_occupied, 32, 0, 12, 16, 15, colorTable[31]);
    draw_line(tile_grid_occupied, 32, 0, 4, 0, 12, colorTable[31]);
    draw_line(tile_grid_occupied, 32, 16, 0, 0, 4, colorTable[31]);

    buf_fill(tile_grid_blocked, 32, 16, 32, 0);
    draw_line(tile_grid_blocked, 32, 16, 0, 31, 4, colorTable[31744]);
    draw_line(tile_grid_blocked, 32, 31, 4, 31, 12, colorTable[31744]);
    draw_line(tile_grid_blocked, 32, 31, 12, 16, 15, colorTable[31744]);
    draw_line(tile_grid_blocked, 32, 0, 12, 16, 15, colorTable[31744]);
    draw_line(tile_grid_blocked, 32, 0, 4, 0, 12, colorTable[31744]);
    draw_line(tile_grid_blocked, 32, 16, 0, 0, 4, colorTable[31744]);

    for (v20 = 0; v20 < 16; v20++) {
        v21 = v20 * 32;
        v22 = 31;
        v23 = v21 + 31;

        if (tile_grid_blocked[v23] == 0) {
            do {
                --v22;
                --v23;
            } while (v22 > 0 && tile_grid_blocked[v23] == 0);
        }

        v24 = v21;
        v25 = 0;
        if (tile_grid_blocked[v21] == 0) {
            do {
                ++v25;
                ++v24;
            } while (v25 < 32 && tile_grid_blocked[v24] == 0);
        }

        draw_line(tile_grid_blocked, 32, v25, v20, v22, v20, colorTable[31744]);
    }

    // In order to calculate scroll borders correctly we need to pretend we're
    // at original resolution. Since border is calculated only once at start,
    // there is not need to change it all the time.
    buf_width = ORIGINAL_ISO_WINDOW_WIDTH;
    buf_length = ORIGINAL_ISO_WINDOW_HEIGHT;

    tile_set_center(hexGridWidth * (hexGridHeight / 2) + hexGridWidth / 2, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);
    tile_set_border(windowWidth, windowHeight, hexGridWidth, hexGridHeight);

    // Restore actual window size and set center one more time to calculate
    // correct screen offsets, which are required for subsequent object update
    // area calculations.
    buf_width = windowWidth;
    buf_length = windowHeight;

    tile_set_center(hexGridWidth * (hexGridHeight / 2) + hexGridWidth / 2, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);

    char* executable;
    config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_EXECUTABLE_KEY, &executable);
    if (compat_stricmp(executable, "mapper") == 0) {
        tile_refresh = refresh_mapper;
    }

    return 0;
}

// 0x49DDC8
void tile_set_border(int windowWidth, int windowHeight, int hexGridWidth, int hexGridHeight)
{
    // TODO: Borders, scroll blockers and tile system overall were designed
    // with 640x480 in mind, so using windowWidth and windowHeight is
    // meaningless for calculating borders. For now keep borders for original
    // resolution.
    int v1 = tile_num(-320, -240, 0);
    int v2 = tile_num(-320, ORIGINAL_ISO_WINDOW_HEIGHT + 240, 0);

    tile_border.ulx = abs(hexGridWidth - 1 - v2 % hexGridWidth - tile_x) + 6;
    tile_border.uly = abs(tile_y - v1 / hexGridWidth) + 7;
    tile_border.lrx = hexGridWidth - tile_border.ulx - 1;
    tile_border.lry = hexGridHeight - tile_border.uly - 1;

    if ((tile_border.ulx & 1) == 0) {
        tile_border.ulx++;
    }

    if ((tile_border.lrx & 1) == 0) {
        tile_border.ulx--;
    }

    borderInitialized = true;
}

// 0x49DE80
void tile_reset()
{
}

// 0x49DE80
void tile_exit()
{
}

// 0x49DE8C
void tile_disable_refresh()
{
    refresh_enabled = false;
}

// 0x49DE98
void tile_enable_refresh()
{
    refresh_enabled = true;
}

// 0x49DEA4
// FRAME-PACING METER: how much drawing a frame did (main.cc reads and zeroes it every frame). Every
// redraw of the world goes through these two, so their count, area and time are the whole bill.
static int tile_stat_refreshes = 0;
static long long tile_stat_pixels = 0;
static double tile_stat_ms = 0.0;
// Whole-display redraws (a camera move, a map change) among them -- each one repaints every pixel.
static int tile_stat_full = 0;

int tile_take_full_refreshes()
{
    int full = tile_stat_full;
    tile_stat_full = 0;
    return full;
}

void tile_take_refresh_stats(int* count, long long* pixels, double* ms)
{
    *count = tile_stat_refreshes;
    *pixels = tile_stat_pixels;
    *ms = tile_stat_ms;
    tile_stat_refreshes = 0;
    tile_stat_pixels = 0;
    tile_stat_ms = 0.0;
}

static void tile_refresh_timed(Rect* rect, int elevation)
{
    Uint64 start = SDL_GetPerformanceCounter();
    tile_refresh(rect, elevation);
    tile_stat_ms += (double)(SDL_GetPerformanceCounter() - start) * 1000.0 / (double)SDL_GetPerformanceFrequency();
    tile_stat_refreshes++;
    tile_stat_pixels += (long long)(rect->lrx - rect->ulx + 1) * (rect->lry - rect->uly + 1);
}

void tile_refresh_rect(Rect* rect, int elevation)
{
    if (refresh_enabled) {
        if (elevation == map_elevation) {
            tile_refresh_timed(rect, elevation);
        }
    }
}

// 0x49DEBC
void tile_refresh_display()
{
    if (refresh_enabled) {
        tile_stat_full++;
        tile_refresh_timed(&buf_rect, map_elevation);
    }
}

// Realtime build: the High Resolution Patch's map edges. Vanilla's scroll blockers stop the CENTRE
// tile where a 640x480 view just reaches the end of the art; our 853 px wide view (768 on the Deck)
// then shows a strip past it on both sides (CE's bounds_render blacks most of it out, the view still
// slides into the black). The HRP fixed exactly that with one maps\<map>.edg per map (68 of them,
// loose in Steam's DATA\MAPS): per elevation, the tiles at the left, top, right and bottom extremes
// of the area the player may see. fallout1-ce never read them. Here the view is clamped into that
// area (centred on it where it is narrower than the window) and what still lies outside it is
// painted black. f1_res.ini [MAPS] keeps the HRP's own switches: IGNORE_MAP_EDGES=1 drops the clamp,
// EDGE_CLIPPING_ON=0 the black. No .edg (no HRP installed) = vanilla behaviour. Ported from
// fallout2-ce (2026-10-27, "při hraní vidím za mapu").
//
// File (big-endian ints): 'EDGE', version (1 or 2), then for elevations 0..2: the elevation number,
// [version 2: a square rect (4) + a clip value (1) -- not used, sfall ignores them too], and one or
// more rects of 4 tile numbers (left, top, right, bottom) -- a rect followed by the SAME elevation
// number again is a further area of that elevation (maps made of separate parts, e.g. LAADYTUM).
#define TILE_EDGE_MAX_RECTS 8
#define TILE_EDGE_MAGIC 0x45444745 // 'EDGE'

typedef struct TileEdgeRect {
    int left;
    int top;
    int right;
    int bottom;
} TileEdgeRect;

static TileEdgeRect tile_edges[ELEVATION_COUNT][TILE_EDGE_MAX_RECTS];
static int tile_edge_count[ELEVATION_COUNT];
static int tile_edge_active = 0;
static char tile_edge_map_name[sizeof(map_data.name) + 1] = "\x01";
static bool tile_edge_config_read = false;
static bool tile_edge_clamp_on = true;
static bool tile_edge_clip_on = true;
static bool tile_edge_clamp_deferred = false;

// db_freadInt does not tell EOF from a read, and the loader needs it (the list simply ends after elevation 2).
static bool tile_edge_read_int(DB_FILE* stream, int* value)
{
    unsigned char b[4];
    if (db_fread(b, 1, 4, stream) != 4) {
        return false;
    }
    *value = (int)(((unsigned int)b[0] << 24) | ((unsigned int)b[1] << 16) | ((unsigned int)b[2] << 8) | b[3]);
    return true;
}

static void tile_edges_load()
{
    if (!tile_edge_config_read) {
        tile_edge_config_read = true;
        Config config;
        if (config_init(&config)) {
            if (config_load(&config, "f1_res.ini", false)) {
                int value;
                if (config_get_value(&config, "MAPS", "IGNORE_MAP_EDGES", &value)) {
                    tile_edge_clamp_on = value == 0;
                }
                if (config_get_value(&config, "MAPS", "EDGE_CLIPPING_ON", &value)) {
                    tile_edge_clip_on = value != 0;
                }
            }
            config_exit(&config);
        }
    }

    char name[sizeof(map_data.name) + 1];
    strncpy(name, map_data.name, sizeof(name) - 1);
    name[sizeof(name) - 1] = '\0';
    char* dot = strchr(name, '.');
    if (dot != NULL) {
        *dot = '\0';
    }
    if (compat_stricmp(name, tile_edge_map_name) == 0) {
        return;
    }
    strcpy(tile_edge_map_name, name);
    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        tile_edge_count[elevation] = 0;
    }
    tile_edge_active = 0;
    if (name[0] == '\0') {
        return;
    }

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "MAPS\\%s.edg", name);
    DB_FILE* stream = db_fopen(path, "rb");
    if (stream == NULL) {
        trace_event(TRACE_FLOW, "map-edges", "map=%s none", name);
        return;
    }

    bool ok = true;
    int magic;
    int version = 0;
    int tag = -1;
    if (!tile_edge_read_int(stream, &magic) || magic != TILE_EDGE_MAGIC
        || !tile_edge_read_int(stream, &version) || (version != 1 && version != 2)
        || !tile_edge_read_int(stream, &tag)) {
        ok = false;
    }
    for (int elevation = 0; ok && elevation < ELEVATION_COUNT; elevation++) {
        if (tag != elevation) {
            ok = false;
            break;
        }
        if (version == 2) {
            int unused;
            for (int index = 0; index < 5; index++) {
                if (!tile_edge_read_int(stream, &unused)) {
                    ok = false;
                }
            }
        }
        while (ok) {
            int t[4];
            for (int index = 0; index < 4; index++) {
                if (!tile_edge_read_int(stream, &t[index]) || !TILE_IS_VALID(t[index])) {
                    ok = false;
                }
            }
            if (!ok) {
                break;
            }
            // The HRP's "no edge" default is the whole 200x200 grid: nothing to clamp to.
            bool whole = t[0] == 199 && t[1] == 0 && t[2] == 39800 && t[3] == 39999;
            if (!whole && tile_edge_count[elevation] < TILE_EDGE_MAX_RECTS) {
                TileEdgeRect* rect = &(tile_edges[elevation][tile_edge_count[elevation]++]);
                rect->left = t[0];
                rect->top = t[1];
                rect->right = t[2];
                rect->bottom = t[3];
            }
            if (!tile_edge_read_int(stream, &tag)) {
                // The file ends after the last elevation's rects; anywhere else it is broken.
                tag = -1;
                if (elevation != ELEVATION_COUNT - 1) {
                    ok = false;
                }
                break;
            }
            if (tag != elevation) {
                break;
            }
        }
    }
    db_fclose(stream);

    if (!ok) {
        for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
            tile_edge_count[elevation] = 0;
        }
    }
    trace_event(TRACE_FLOW, "map-edges", "map=%s ver=%d ok=%d rects=%d/%d/%d clamp=%d clip=%d", name, version, ok ? 1 : 0,
        tile_edge_count[0], tile_edge_count[1], tile_edge_count[2], tile_edge_clamp_on ? 1 : 0, tile_edge_clip_on ? 1 : 0);
}

// One edge rect in CURRENT window coordinates, half-open [left, right) x [top, bottom): the left
// tile's left corner to the right tile's right corner (a hex is 32x16 px).
static void tile_edge_screen_rect(const TileEdgeRect* edge, TileEdgeRect* rect)
{
    int x;
    int y;
    tile_coord(edge->left, &x, &y, map_elevation);
    rect->left = x;
    tile_coord(edge->top, &x, &y, map_elevation);
    rect->top = y;
    tile_coord(edge->right, &x, &y, map_elevation);
    rect->right = x + 32;
    tile_coord(edge->bottom, &x, &y, map_elevation);
    rect->bottom = y + 16;
}

// The active edge of this elevation in window coordinates, or false when it has none.
static bool tile_edge_current_rect(TileEdgeRect* rect)
{
    if (map_elevation < 0 || map_elevation >= ELEVATION_COUNT || tile_edge_count[map_elevation] == 0) {
        return false;
    }
    if (tile_edge_active >= tile_edge_count[map_elevation]) {
        tile_edge_active = 0;
    }
    tile_edge_screen_rect(&(tile_edges[map_elevation][tile_edge_active]), rect);
    return true;
}

// Limits `shift` so a point at `pos` (inside [low, high] before the shift) stays inside after it.
static int tile_edge_keep_visible(int pos, int shift, int low, int high)
{
    if (pos < low || pos > high) {
        return shift;
    }
    if (pos + shift < low) {
        return low - pos;
    }
    if (pos + shift > high) {
        return high - pos;
    }
    return shift;
}

// Shifts the view (both anchor pairs, like tile_set_center_offset) so it stays inside the current
// map edge. Runs after every centring; continuous, so the realtime follow camera simply slides up
// to the edge and stops there instead of stepping.
static void tile_edge_clamp_view()
{
    tile_edges_load();
    if (!tile_edge_clamp_on || map_elevation < 0 || map_elevation >= ELEVATION_COUNT || tile_edge_count[map_elevation] == 0) {
        return;
    }

    // A map made of separate parts: the part holding the window's centre, else the nearest one.
    int cx = buf_width / 2;
    int cy = buf_length / 2;
    int best = -1;
    int bestDistance = 0;
    for (int index = 0; index < tile_edge_count[map_elevation]; index++) {
        TileEdgeRect r;
        tile_edge_screen_rect(&(tile_edges[map_elevation][index]), &r);
        int dx = cx < r.left ? r.left - cx : (cx >= r.right ? cx - r.right + 1 : 0);
        int dy = cy < r.top ? r.top - cy : (cy >= r.bottom ? cy - r.bottom + 1 : 0);
        if (best == -1 || dx + dy < bestDistance) {
            best = index;
            bestDistance = dx + dy;
        }
    }
    tile_edge_active = best;

    TileEdgeRect r;
    tile_edge_screen_rect(&(tile_edges[map_elevation][best]), &r);

    int shiftX = 0;
    if (r.right - r.left <= buf_width) {
        shiftX = (buf_width - (r.right - r.left)) / 2 - r.left;
    } else if (r.left > 0) {
        shiftX = -r.left;
    } else if (r.right < buf_width) {
        shiftX = buf_width - r.right;
    }

    int shiftY = 0;
    if (r.bottom - r.top <= buf_length) {
        shiftY = (buf_length - (r.bottom - r.top)) / 2 - r.top;
    } else if (r.top > 0) {
        shiftY = -r.top;
    } else if (r.bottom < buf_length) {
        shiftY = buf_length - r.bottom;
    }

    // The edge must never push the dude off the screen: where he stands past it (an HRP area does
    // not always cover every walkable hex), the shift stops while he is still 48 px in (72 at the
    // top, his sprite). Only when he was on screen before the shift, so a script's camera aimed
    // elsewhere keeps its framing.
    if (obj_dude != NULL && obj_dude->elevation == map_elevation && TILE_IS_VALID(obj_dude->tile)) {
        int x;
        int y;
        tile_coord(obj_dude->tile, &x, &y, map_elevation);
        x += 16 + obj_dude->x;
        y += 8 + obj_dude->y;
        shiftX = tile_edge_keep_visible(x, shiftX, 48, buf_width - 48);
        shiftY = tile_edge_keep_visible(y, shiftY, 72, buf_length - 24);
    }

    tile_offx += shiftX;
    tile_offy += shiftY;
    square_offx += shiftX;
    square_offy += shiftY;
}

// Paints what lies outside the current map edge black (EDGE_CLIPPING_ON), after the map is drawn
// into `rect` and before the overlays.
static void tile_edge_clip(const Rect* rect)
{
    if (!tile_edge_clip_on) {
        return;
    }
    TileEdgeRect edge;
    if (!tile_edge_current_rect(&edge)) {
        return;
    }

    // The dude past the edge (see tile_edge_clamp_view) walks in the plain map, never in the black.
    if (obj_dude != NULL && obj_dude->elevation == map_elevation && TILE_IS_VALID(obj_dude->tile)) {
        int x;
        int y;
        tile_coord(obj_dude->tile, &x, &y, map_elevation);
        if (x + 32 <= edge.left || x >= edge.right || y + 16 <= edge.top || y >= edge.bottom) {
            return;
        }
    }

    // `rect` is inclusive, `edge` half-open.
    int left = rect->ulx;
    int right = rect->lrx + 1;
    int top = rect->uly;
    int bottom = rect->lry + 1;

    int bandTop = std::min(std::max(edge.top, top), bottom);
    int bandBottom = std::max(std::min(edge.bottom, bottom), bandTop);
    if (bandTop > top) {
        buf_fill(buf + top * buf_full + left, right - left, bandTop - top, buf_full, 0);
    }
    if (bottom > bandBottom) {
        buf_fill(buf + bandBottom * buf_full + left, right - left, bottom - bandBottom, buf_full, 0);
    }
    if (bandBottom > bandTop) {
        int innerLeft = std::min(std::max(edge.left, left), right);
        int innerRight = std::max(std::min(edge.right, right), innerLeft);
        if (innerLeft > left) {
            buf_fill(buf + bandTop * buf_full + left, innerLeft - left, bandBottom - bandTop, buf_full, 0);
        }
        if (right > innerRight) {
            buf_fill(buf + bandTop * buf_full + innerRight, right - innerRight, bandBottom - bandTop, buf_full, 0);
        }
    }
}

// 0x49DEDC
int tile_set_center(int tile, int flags)
{
    if (!TILE_IS_VALID(tile)) {
        return -1;
    }

    if ((flags & TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS) == 0) {
        if (scroll_limiting_on) {
            int tileScreenX;
            int tileScreenY;
            tile_coord(tile, &tileScreenX, &tileScreenY, map_elevation);

            int dudeScreenX;
            int dudeScreenY;
            tile_coord(obj_dude->tile, &dudeScreenX, &dudeScreenY, map_elevation);

            int dx = abs(dudeScreenX - tileScreenX);
            int dy = abs(dudeScreenY - tileScreenY);

            if (dx > abs(dudeScreenX - tile_offx)
                || dy > abs(dudeScreenY - tile_offy)) {
                if (dx >= 480 || dy >= 400) {
                    return -1;
                }
            }
        }

        if (scroll_blocking_on) {
            if (obj_scroll_blocking_at(tile, map_elevation) == 0) {
                return -1;
            }
        }
    }

    int new_tile_x = grid_width - 1 - tile % grid_width;
    int new_tile_y = tile / grid_width;

    if (borderInitialized) {
        if (new_tile_x <= tile_border.ulx || new_tile_x >= tile_border.lrx || new_tile_y <= tile_border.uly || new_tile_y >= tile_border.lry) {
            return -1;
        }
    }

    tile_y = new_tile_y;
    tile_offx = (buf_width - 32) / 2;
    tile_x = new_tile_x;
    tile_offy = (buf_length - 16) / 2;

    if (tile_x & 1) {
        tile_x -= 1;
        tile_offx -= 32;
    }

    square_x = tile_x / 2;
    square_y = tile_y / 2;
    square_offx = tile_offx - 16;
    square_offy = tile_offy - 2;

    if (tile_y & 1) {
        square_offy -= 12;
        square_offx -= 16;
    }

    // Realtime build: keep the view inside the HRP map edge (tile_set_center_offset clamps itself,
    // after its pixel shift).
    if (!tile_edge_clamp_deferred) {
        tile_edge_clamp_view();
    }

    tile_center_tile = tile;

    // CE: Updates bounds screen coordinates.
    tile_update_bounds_rect();

    if ((flags & TILE_SET_CENTER_REFRESH_WINDOW) != 0) {
        // NOTE: Uninline.
        tile_refresh_display();
    }

    return 0;
}

// Realtime follow-cam helper. Centers on `tile` exactly like tile_set_center,
// then shifts the whole rendered view by (offsetX, offsetY) pixels. Both anchor
// pairs are nudged by the same delta -- tile_offx/y (tiles, grid, objects) and
// square_offx/y (floor, roof) -- so the ground and everything on it move
// together with no tearing. combat_rt eases a shrinking offset frame-to-frame
// so the camera slides into place instead of snapping a whole tile at once.
// Returns tile_set_center's result (-1 if the tile is out of bounds/blocked, in
// which case no shift is applied).
int tile_set_center_offset(int tile, int flags, int offsetX, int offsetY)
{
    // Do the centering without refreshing yet -- we refresh once below, after
    // the pixel shift, so a transition frame costs a single redraw.
    tile_edge_clamp_deferred = true;
    int rc = tile_set_center(tile, flags & ~TILE_SET_CENTER_REFRESH_WINDOW);
    tile_edge_clamp_deferred = false;
    if (rc != 0) {
        return rc;
    }

    tile_offx += offsetX;
    tile_offy += offsetY;
    square_offx += offsetX;
    square_offy += offsetY;

    // The map edge clamps the FINAL view, shift included -- clamping before the shift would let the
    // shift push the view back out (and a clamp of a clamp is not smooth).
    tile_edge_clamp_view();

    // Bounds were computed from the unshifted anchors inside tile_set_center;
    // recompute so scroll bounds track the shifted view.
    tile_update_bounds_rect();

    if ((flags & TILE_SET_CENTER_REFRESH_WINDOW) != 0) {
        tile_refresh_display();
    }

    return 0;
}

// A snapshot of the view (centre + both anchor pairs) for map_scroll: a scroll the map edge stopped
// must leave the view exactly as it was, follow-camera pixel shift included.
static int tile_view_saved[9];

void tile_view_save()
{
    int* s = tile_view_saved;
    s[0] = tile_center_tile;
    s[1] = tile_x;
    s[2] = tile_y;
    s[3] = tile_offx;
    s[4] = tile_offy;
    s[5] = square_x;
    s[6] = square_y;
    s[7] = square_offx;
    s[8] = square_offy;
}

void tile_view_restore()
{
    const int* s = tile_view_saved;
    tile_center_tile = s[0];
    tile_x = s[1];
    tile_y = s[2];
    tile_offx = s[3];
    tile_offy = s[4];
    square_x = s[5];
    square_y = s[6];
    square_offx = s[7];
    square_offy = s[8];

    // CE: the bounds follow the view.
    tile_update_bounds_rect();
}

// Debug overlay: radius (in hex tiles) of a red ring drawn around obj_dude, or 0 for
// off. Used to visualize a tile distance (e.g. the gunshot-hearing radius) in-world.
static int tile_dbg_ring_radius = 0;

void tile_debug_ring_set(int radius)
{
    tile_dbg_ring_radius = radius > 0 ? radius : 0;
    tile_refresh_display();
}

int tile_debug_ring_get()
{
    return tile_dbg_ring_radius;
}

// Draws the debug ring: every hex tile at exactly tile_dist == radius from obj_dude
// gets a small red marker, so the outline is the TRUE 15-tile hex boundary (what
// obj_dist / the gunshot check measures), not a screen-space circle. Called from the
// map refresh AFTER the world is composited, clipped to the dirty rect, so it survives
// every redraw. Bounded box scan around the dude's grid cell -- cheap enough for a
// debug tool.
static void tile_render_debug_ring(Rect* rectToUpdate, int elevation)
{
    if (tile_dbg_ring_radius <= 0 || obj_dude == NULL || obj_dude->elevation != elevation) {
        return;
    }

    int R = tile_dbg_ring_radius;
    int center = obj_dude->tile;
    int col = center % grid_width;
    int row = center / grid_width;
    int red = colorTable[31744];

    for (int dr = -R - 1; dr <= R + 1; dr++) {
        int r2 = row + dr;
        if (r2 < 0 || r2 >= grid_length) {
            continue;
        }
        for (int dc = -2 * R - 2; dc <= 2 * R + 2; dc++) {
            int c2 = col + dc;
            if (c2 < 0 || c2 >= grid_width) {
                continue;
            }

            int t = r2 * grid_width + c2;
            if (!TILE_IS_VALID(t) || tile_dist(center, t) != R) {
                continue;
            }

            int sx, sy;
            if (tile_coord(t, &sx, &sy, elevation) == -1) {
                continue;
            }
            sx += 16; // tile anchor -> approx hex centre
            sy += 8;

            for (int py = sy - 1; py <= sy + 1; py++) {
                if (py < rectToUpdate->uly || py > rectToUpdate->lry) {
                    continue;
                }
                for (int px = sx - 1; px <= sx + 1; px++) {
                    if (px < rectToUpdate->ulx || px > rectToUpdate->lrx) {
                        continue;
                    }
                    buf[py * buf_full + px] = red;
                }
            }
        }
    }
}

static TileOverlayFn tile_overlay = NULL;

void tile_set_overlay(TileOverlayFn fn)
{
    tile_overlay = fn;
}

// A one-pixel line into the composited world, clipped to clip (window coordinates, as tile_coord gives).
void tile_overlay_line(Rect* clip, int x0, int y0, int x1, int y1, int color)
{
    int dx = abs(x1 - x0);
    int dy = -abs(y1 - y0);
    int sx = x0 < x1 ? 1 : -1;
    int sy = y0 < y1 ? 1 : -1;
    int err = dx + dy;
    for (int guard = 0; guard < 4096; guard++) {
        if (x0 >= clip->ulx && x0 <= clip->lrx && y0 >= clip->uly && y0 <= clip->lry) {
            buf[y0 * buf_full + x0] = (unsigned char)color;
        }
        if (x0 == x1 && y0 == y1) {
            break;
        }
        int e2 = 2 * err;
        if (e2 >= dy) {
            err += dy;
            x0 += sx;
        }
        if (e2 <= dx) {
            err += dx;
            y0 += sy;
        }
    }
}

void tile_overlay_blend(Rect* clip, int x, int y, int rgb, int alpha)
{
    if (x < clip->ulx || x > clip->lrx || y < clip->uly || y > clip->lry || alpha <= 0) {
        return;
    }
    if (alpha > 256) {
        alpha = 256;
    }
    unsigned char* p = &buf[y * buf_full + x];
    int bg = Color2RGB(*p);
    int r = (((bg >> 10) & 31) * (256 - alpha) + ((rgb >> 10) & 31) * alpha) >> 8;
    int g = (((bg >> 5) & 31) * (256 - alpha) + ((rgb >> 5) & 31) * alpha) >> 8;
    int b = ((bg & 31) * (256 - alpha) + (rgb & 31) * alpha) >> 8;
    *p = colorTable[(r << 10) | (g << 5) | b];
}

// 0x49E138
static void refresh_mapper(Rect* rect, int elevation)
{
    Rect rectToUpdate;

    if (rect_inside_bound(rect, &buf_rect, &rectToUpdate) == -1) {
        return;
    }

    buf_fill(buf + buf_full * rectToUpdate.uly + rectToUpdate.ulx,
        rectToUpdate.lrx - rectToUpdate.ulx + 1,
        rectToUpdate.lry - rectToUpdate.uly + 1,
        buf_full,
        0);

    square_render_floor(&rectToUpdate, elevation);
    grid_render(&rectToUpdate, elevation);
    obj_render_pre_roof(&rectToUpdate, elevation);
    square_render_roof(&rectToUpdate, elevation);
    obj_render_post_roof(&rectToUpdate, elevation);
    blit(&rectToUpdate);
}

// 0x49E1CC
static void refresh_game(Rect* rect, int elevation)
{
    Rect rectToUpdate;

    if (rect_inside_bound(rect, &buf_rect, &rectToUpdate) == -1) {
        return;
    }

    buf_fill(buf + buf_full * rectToUpdate.uly + rectToUpdate.ulx,
        rectGetWidth(&rectToUpdate),
        rectGetHeight(&rectToUpdate),
        buf_full,
        0);

    square_render_floor(&rectToUpdate, elevation);
    obj_render_pre_roof(&rectToUpdate, elevation);
    square_render_roof(&rectToUpdate, elevation);
    bounds_render(&rectToUpdate, elevation);
    obj_render_post_roof(&rectToUpdate, elevation);
    tile_edge_clip(&rectToUpdate);
    tile_render_debug_ring(&rectToUpdate, elevation);
    if (tile_overlay != NULL) {
        tile_overlay(&rectToUpdate, elevation);
    }
    blit(&rectToUpdate);
}

// 0x49E218
void tile_toggle_roof(int a1)
{
    show_roof = 1 - show_roof;

    if (a1) {
        // NOTE: Uninline.
        tile_refresh_display();
    }
}

// 0x49E250
int tile_roof_visible()
{
    return show_roof;
}

// 0x49E258
int tile_coord(int tile, int* screenX, int* screenY, int elevation)
{
    int v3;
    int v4;
    int v5;
    int v6;

    if (!TILE_IS_VALID(tile)) {
        return -1;
    }

    v3 = grid_width - 1 - tile % grid_width;
    v4 = tile / grid_width;

    *screenX = tile_offx;
    *screenY = tile_offy;

    v5 = (v3 - tile_x) / -2;
    *screenX += 48 * ((v3 - tile_x) / 2);
    *screenY += 12 * v5;

    if (v3 & 1) {
        if (v3 <= tile_x) {
            *screenX -= 16;
            *screenY += 12;
        } else {
            *screenX += 32;
        }
    }

    v6 = v4 - tile_y;
    *screenX += 16 * v6;
    *screenY += 12 * v6;

    return 0;
}

// 0x49E354
int tile_num(int screenX, int screenY, int elevation, bool ignoreBounds)
{
    int v2;
    int v3;
    int v4;
    int v5;
    int v6;
    int v7;
    int v8;
    int v9;
    int v10;
    int v11;
    int v12;

    v2 = screenY - tile_offy;
    if (v2 >= 0) {
        v3 = v2 / 12;
    } else {
        v3 = (v2 + 1) / 12 - 1;
    }

    v4 = screenX - tile_offx - 16 * v3;
    v5 = v2 - 12 * v3;

    if (v4 >= 0) {
        v6 = v4 / 64;
    } else {
        v6 = (v4 + 1) / 64 - 1;
    }

    v7 = v6 + v3;
    v8 = v4 - (v6 * 64);
    v9 = 2 * v6;

    if (v8 >= 32) {
        v8 -= 32;
        v9++;
    }

    v10 = tile_y + v7;
    v11 = tile_x + v9;

    switch (tile_mask[32 * v5 + v8]) {
    case 2:
        v11++;
        if (v11 & 1) {
            v10--;
        }
        break;
    case 1:
        v10--;
        break;
    case 3:
        v11--;
        if (!(v11 & 1)) {
            v10++;
        }
        break;
    case 4:
        v10++;
        break;
    default:
        break;
    }

    v12 = grid_width - 1 - v11;
    if (v12 >= 0 && v12 < grid_width && v10 >= 0 && v10 < grid_length) {
        return grid_width * v10 + v12;
    }

    if (ignoreBounds) {
        return grid_width * v10 + v12;
    }

    return -1;
}

// 0x49E45C
int tile_dist(int tile1, int tile2)
{
    int tile = tile1;
    int distance = 0;
    int parity;
    int dir;

    while (tile != tile2) {
        parity = (tile % grid_width) & 1;
        dir = tile_dir(tile, tile2);
        tile += dir_tile[parity][dir];
        distance++;
    }

    return distance;
}

// 0x49E4A0
bool tile_in_front_of(int tile1, int tile2)
{
    int x1;
    int y1;
    tile_coord(tile1, &x1, &y1, 0);

    int x2;
    int y2;
    tile_coord(tile2, &x2, &y2, 0);

    int dx = x2 - x1;
    int dy = y2 - y1;

    return (double)dx <= (double)dy * -4.0;
}

// 0x49E508
bool tile_to_right_of(int tile1, int tile2)
{
    int x1;
    int y1;
    tile_coord(tile1, &x1, &y1, 0);

    int x2;
    int y2;
    tile_coord(tile2, &x2, &y2, 0);

    int dx = x2 - x1;
    int dy = y2 - y1;

    // NOTE: the value below looks like 4/3, which is 0x3FF55555555555, but it's
    // binary value is slightly different: 0x3FF55555555556. This difference plays
    // important role as seen right in the beginning of the game, comparing tiles
    // 17488 (0x4450) and 15288 (0x3BB8).
    return (double)dx <= (double)dy * 1.3333333333333335;
}

// 0x49E570
int tile_num_in_direction(int tile, int rotation, int distance)
{
    int newTile = tile;
    for (int index = 0; index < distance; index++) {
        if (tile_on_edge(newTile)) {
            break;
        }

        int parity = (newTile % grid_width) & 1;
        newTile += dir_tile[parity][rotation];
    }

    return newTile;
}

// 0x49E5C0
int tile_dir(int tile1, int tile2)
{
    int x1;
    int y1;
    tile_coord(tile1, &x1, &y1, 0);

    int x2;
    int y2;
    tile_coord(tile2, &x2, &y2, 0);

    int dy = y2 - y1;
    x2 -= x1;
    y2 -= y1;

    if (x2 != 0) {
        // TODO: Check.
        int v6 = (int)trunc(atan2((double)-dy, (double)x2) * 180.0 * 0.3183098862851122);
        int v7 = 360 - (v6 + 180) - 90;
        if (v7 < 0) {
            v7 += 360;
        }

        v7 /= 60;

        if (v7 >= ROTATION_COUNT) {
            v7 = ROTATION_NW;
        }
        return v7;
    }

    return dy < 0 ? ROTATION_NE : ROTATION_SE;
}

// 0x49E680
int tile_num_beyond(int from, int to, int distance)
{
    if (distance <= 0 || from == to) {
        return from;
    }

    int fromX;
    int fromY;
    tile_coord(from, &fromX, &fromY, 0);
    fromX += 16;
    fromY += 8;

    int toX;
    int toY;
    tile_coord(to, &toX, &toY, 0);
    toX += 16;
    toY += 8;

    int deltaX = toX - fromX;
    int deltaY = toY - fromY;

    int v27 = 2 * abs(deltaX);

    int stepX = 0;
    if (deltaX > 0)
        stepX = 1;
    else if (deltaX < 0)
        stepX = -1;

    int v26 = 2 * abs(deltaY);

    int stepY = 0;
    if (deltaY > 0)
        stepY = 1;
    else if (deltaY < 0)
        stepY = -1;

    int v28 = from;
    int tileX = fromX;
    int tileY = fromY;

    int v6 = 0;

    if (v27 > v26) {
        int middle = v26 - v27 / 2;
        while (true) {
            int tile = tile_num(tileX, tileY, 0);
            if (tile != v28) {
                v6 += 1;
                if (v6 == distance || tile_on_edge(tile)) {
                    return tile;
                }

                v28 = tile;
            }

            if (middle >= 0) {
                middle -= v27;
                tileY += stepY;
            }

            middle += v26;
            tileX += stepX;
        }
    } else {
        int middle = v27 - v26 / 2;
        while (true) {
            int tile = tile_num(tileX, tileY, 0);
            if (tile != v28) {
                v6 += 1;
                if (v6 == distance || tile_on_edge(tile)) {
                    return tile;
                }

                v28 = tile;
            }

            if (middle >= 0) {
                middle -= v26;
                tileX += stepX;
            }

            middle += v27;
            tileY += stepY;
        }
    }

    assert(false && "Should be unreachable");
}

// 0x49E814
static bool tile_on_edge(int tile)
{
    if (!TILE_IS_VALID(tile)) {
        return false;
    }

    if (tile < grid_width) {
        return true;
    }

    if (tile >= grid_size - grid_width) {
        return true;
    }

    if (tile % grid_width == 0) {
        return true;
    }

    if (tile % grid_width == grid_width - 1) {
        return true;
    }

    return false;
}

// 0x49E874
void tile_enable_scroll_blocking()
{
    scroll_blocking_on = true;
}

// 0x49E880
void tile_disable_scroll_blocking()
{
    scroll_blocking_on = false;
}

// 0x49E88C
bool tile_get_scroll_blocking()
{
    return scroll_blocking_on;
}

// 0x49E894
void tile_enable_scroll_limiting()
{
    scroll_limiting_on = true;
}

// 0x49E8A0
void tile_disable_scroll_limiting()
{
    scroll_limiting_on = false;
}

// 0x49E8AC
bool tile_get_scroll_limiting()
{
    return scroll_limiting_on;
}

// 0x49E8B4
int square_coord(int squareTile, int* coordX, int* coordY, int elevation)
{
    int v5;
    int v6;
    int v7;
    int v8;
    int v9;

    if (squareTile < 0 || squareTile >= square_size) {
        return -1;
    }

    v5 = square_width - 1 - squareTile % square_width;
    v6 = squareTile / square_width;
    v7 = square_x;

    *coordX = square_offx;
    *coordY = square_offy;

    v8 = v5 - v7;
    *coordX += 48 * v8;
    *coordY -= 12 * v8;

    v9 = v6 - square_y;
    *coordX += 32 * v9;
    *coordY += 24 * v9;

    return 0;
}

// 0x49E954
int square_coord_roof(int squareTile, int* screenX, int* screenY, int elevation)
{
    int v5;
    int v6;
    int v7;
    int v8;
    int v9;
    int v10;

    if (squareTile < 0 || squareTile >= square_size) {
        return -1;
    }

    v5 = square_width - 1 - squareTile % square_width;
    v6 = squareTile / square_width;
    v7 = square_x;
    *screenX = square_offx;
    *screenY = square_offy;

    v8 = v5 - v7;
    *screenX += 48 * v8;
    *screenY -= 12 * v8;

    v9 = v6 - square_y;
    *screenX += 32 * v9;
    v10 = 24 * v9 + *screenY;
    *screenY = v10;
    *screenY = v10 - 96;

    return 0;
}

// 0x49E9F8
int square_num(int screenX, int screenY, int elevation)
{
    int coordY;
    int coordX;

    square_xy(screenX, screenY, elevation, &coordX, &coordY);

    if (coordX >= 0 && coordX < square_width && coordY >= 0 && coordY < square_length) {
        return coordX + square_width * coordY;
    }

    return -1;
}

// 0x49EA40
int square_num_roof(int screenX, int screenY, int elevation)
{
    int x;
    int y;

    square_xy_roof(screenX, screenY, elevation, &x, &y);

    if (x >= 0 && x < square_width && y >= 0 && y < square_length) {
        return x + square_width * y;
    }

    return -1;
}

// 0x49EA88
void square_xy(int screenX, int screenY, int elevation, int* coordX, int* coordY)
{
    int v4;
    int v5;
    int v6;
    int v8;

    v4 = screenX - square_offx;
    v5 = screenY - square_offy - 12;
    v6 = 3 * v4 - 4 * v5;
    *coordX = v6 >= 0 ? (v6 / 192) : ((v6 + 1) / 192 - 1);

    v8 = 4 * v5 + v4;
    *coordY = v8 >= 0 ? (v8 / 128) : ((v8 + 1) / 128 - 1);

    *coordX += square_x;
    *coordY += square_y;

    *coordX = square_width - 1 - *coordX;
}

// 0x49EB30
void square_xy_roof(int screenX, int screenY, int elevation, int* coordX, int* coordY)
{
    int v4;
    int v5;
    int v6;
    int v8;

    v4 = screenX - square_offx;
    v5 = screenY + 96 - square_offy - 12;
    v6 = 3 * v4 - 4 * v5;

    *coordX = (v6 >= 0) ? (v6 / 192) : ((v6 + 1) / 192 - 1);

    v8 = 4 * v5 + v4;
    *coordY = v8 >= 0 ? (v8 / 128) : ((v8 + 1) / 128 - 1);

    *coordX += square_x;
    *coordY += square_y;

    *coordX = square_width - 1 - *coordX;
}

// 0x49EBDC
void square_render_roof(Rect* rect, int elevation)
{
    if (!show_roof) {
        return;
    }

    int temp;
    int minY;
    int minX;
    int maxX;
    int maxY;

    // CE: Constrain rect to tile bounds so that we don't draw outside.
    Rect constrainedRect = *rect;
    if (tile_inside_bound(&constrainedRect) != 0) {
        return;
    }

    square_xy_roof(constrainedRect.ulx, constrainedRect.uly, elevation, &temp, &minY);
    square_xy_roof(constrainedRect.lrx, constrainedRect.uly, elevation, &minX, &temp);
    square_xy_roof(constrainedRect.ulx, constrainedRect.lry, elevation, &maxX, &temp);
    square_xy_roof(constrainedRect.lrx, constrainedRect.lry, elevation, &temp, &maxY);

    if (minX < 0) {
        minX = 0;
    }

    if (minX >= square_width) {
        minX = square_width - 1;
    }

    if (minY < 0) {
        minY = 0;
    }

    // FIXME: Probably a bug - testing X, then changing Y.
    if (minX >= square_length) {
        minY = square_length - 1;
    }

    int light = light_get_ambient();

    int baseSquareTile = square_width * minY;

    for (int y = minY; y <= maxY; y++) {
        for (int x = minX; x <= maxX; x++) {
            int squareTile = baseSquareTile + x;
            int frmId = squares[elevation]->field_0[squareTile];
            frmId >>= 16;
            if ((((frmId & 0xF000) >> 12) & 0x01) == 0) {
                int fid = art_id(OBJ_TYPE_TILE, frmId & 0xFFF, 0, 0, 0);
                if (fid != art_id(OBJ_TYPE_TILE, 1, 0, 0, 0)) {
                    int screenX;
                    int screenY;
                    square_coord_roof(squareTile, &screenX, &screenY, elevation);
                    roof_draw(fid, screenX, screenY, &constrainedRect, light);
                }
            }
        }
        baseSquareTile += square_width;
    }
}

// 0x49EDC0
static void roof_fill_on(int x, int y, int elevation)
{
    if (x >= 0 && x < square_width && y >= 0 && y < square_length) {
        int squareTileIndex = square_width * y + x;
        int squareTile = squares[elevation]->field_0[squareTileIndex];
        int roof = (squareTile >> 16) & 0xFFFF;

        int id = roof & 0xFFF;
        if (art_id(OBJ_TYPE_TILE, id, 0, 0, 0) != art_id(OBJ_TYPE_TILE, 1, 0, 0, 0)) {
            int flag = (roof & 0xF000) >> 12;
            if ((flag & 0x01) != 0) {
                flag &= ~0x01;

                squares[elevation]->field_0[squareTileIndex] = (squareTile & 0xFFFF) | (((flag << 12) | id) << 16);

                roof_fill_on(x - 1, y, elevation);
                roof_fill_on(x + 1, y, elevation);
                roof_fill_on(x, y - 1, elevation);
                roof_fill_on(x, y + 1, elevation);
            }
        }
    }
}

// 0x49EEC4
void tile_fill_roof(int x, int y, int elevation, bool on)
{
    if (on) {
        roof_fill_on(x, y, elevation);
    } else {
        roof_fill_off(x, y, elevation);
    }
}

// 0x49EECC
static void roof_fill_off(int x, int y, int elevation)
{
    if (x >= 0 && x < square_width && y >= 0 && y < square_length) {
        int squareTileIndex = square_width * y + x;
        int squareTile = squares[elevation]->field_0[squareTileIndex];
        int roof = (squareTile >> 16) & 0xFFFF;

        int id = roof & 0xFFF;
        if (art_id(OBJ_TYPE_TILE, id, 0, 0, 0) != art_id(OBJ_TYPE_TILE, 1, 0, 0, 0)) {
            int flag = (roof & 0xF000) >> 12;
            if ((flag & 0x03) == 0) {
                flag |= 0x01;

                squares[elevation]->field_0[squareTileIndex] = (squareTile & 0xFFFF) | (((flag << 12) | id) << 16);

                roof_fill_off(x - 1, y, elevation);
                roof_fill_off(x + 1, y, elevation);
                roof_fill_off(x, y - 1, elevation);
                roof_fill_off(x, y + 1, elevation);
            }
        }
    }
}

// 0x49EFD0
static void roof_draw(int fid, int x, int y, Rect* rect, int light)
{
    CacheEntry* tileFrmHandle;
    Art* tileFrm = art_ptr_lock(fid, &tileFrmHandle);
    if (tileFrm == NULL) {
        return;
    }

    int tileWidth = art_frame_width(tileFrm, 0, 0);
    int tileHeight = art_frame_length(tileFrm, 0, 0);

    Rect tileRect;
    tileRect.ulx = x;
    tileRect.uly = y;
    tileRect.lrx = x + tileWidth - 1;
    tileRect.lry = y + tileHeight - 1;

    if (rect_inside_bound(&tileRect, rect, &tileRect) == 0) {
        unsigned char* tileFrmBuffer = art_frame_data(tileFrm, 0, 0);
        tileFrmBuffer += tileWidth * (tileRect.uly - y) + (tileRect.ulx - x);

        CacheEntry* eggFrmHandle;
        Art* eggFrm = art_ptr_lock(obj_egg->fid, &eggFrmHandle);
        if (eggFrm != NULL) {
            int eggWidth = art_frame_width(eggFrm, 0, 0);
            int eggHeight = art_frame_length(eggFrm, 0, 0);

            int eggScreenX;
            int eggScreenY;
            tile_coord(obj_egg->tile, &eggScreenX, &eggScreenY, obj_egg->elevation);

            eggScreenX += 16;
            eggScreenY += 8;

            eggScreenX += eggFrm->xOffsets[0];
            eggScreenY += eggFrm->yOffsets[0];

            eggScreenX += obj_egg->x;
            eggScreenY += obj_egg->y;

            Rect eggRect;
            eggRect.ulx = eggScreenX - eggWidth / 2;
            eggRect.uly = eggScreenY - eggHeight + 1;
            eggRect.lrx = eggRect.ulx + eggWidth - 1;
            eggRect.lry = eggScreenY;

            obj_egg->sx = eggRect.ulx;
            obj_egg->sy = eggRect.uly;

            Rect intersectedRect;
            if (rect_inside_bound(&eggRect, &tileRect, &intersectedRect) == 0) {
                Rect rects[4];

                rects[0].ulx = tileRect.ulx;
                rects[0].uly = tileRect.uly;
                rects[0].lrx = tileRect.lrx;
                rects[0].lry = intersectedRect.uly - 1;

                rects[1].ulx = tileRect.ulx;
                rects[1].uly = intersectedRect.uly;
                rects[1].lrx = intersectedRect.ulx - 1;
                rects[1].lry = intersectedRect.lry;

                rects[2].ulx = intersectedRect.lrx + 1;
                rects[2].uly = intersectedRect.uly;
                rects[2].lrx = tileRect.lrx;
                rects[2].lry = intersectedRect.lry;

                rects[3].ulx = tileRect.ulx;
                rects[3].uly = intersectedRect.lry + 1;
                rects[3].lrx = tileRect.lrx;
                rects[3].lry = tileRect.lry;

                for (int i = 0; i < 4; i++) {
                    Rect* cr = &(rects[i]);
                    if (cr->ulx <= cr->lrx && cr->uly <= cr->lry) {
                        dark_trans_buf_to_buf(tileFrmBuffer + tileWidth * (cr->uly - tileRect.uly) + (cr->ulx - tileRect.ulx),
                            cr->lrx - cr->ulx + 1,
                            cr->lry - cr->uly + 1,
                            tileWidth,
                            buf,
                            cr->ulx,
                            cr->uly,
                            buf_full,
                            light);
                    }
                }

                unsigned char* eggBuf = art_frame_data(eggFrm, 0, 0);
                intensity_mask_buf_to_buf(tileFrmBuffer + tileWidth * (intersectedRect.uly - tileRect.uly) + (intersectedRect.ulx - tileRect.ulx),
                    intersectedRect.lrx - intersectedRect.ulx + 1,
                    intersectedRect.lry - intersectedRect.uly + 1,
                    tileWidth,
                    buf + buf_full * intersectedRect.uly + intersectedRect.ulx,
                    buf_full,
                    eggBuf + eggWidth * (intersectedRect.uly - eggRect.uly) + (intersectedRect.ulx - eggRect.ulx),
                    eggWidth,
                    light);
            } else {
                dark_trans_buf_to_buf(tileFrmBuffer, tileRect.lrx - tileRect.ulx + 1, tileRect.lry - tileRect.uly + 1, tileWidth, buf, tileRect.ulx, tileRect.uly, buf_full, light);
            }

            art_ptr_unlock(eggFrmHandle);
        }
    }

    art_ptr_unlock(tileFrmHandle);
}

// 0x49F3EC
void square_render_floor(Rect* rect, int elevation)
{
    int minY;
    int maxX;
    int maxY;
    int minX;
    int temp;

    // CE: Constrain rect to tile bounds so that we don't draw outside.
    Rect constrainedRect = *rect;
    if (tile_inside_bound(&constrainedRect) != 0) {
        return;
    }

    square_xy(constrainedRect.ulx, constrainedRect.uly, elevation, &temp, &minY);
    square_xy(constrainedRect.lrx, constrainedRect.uly, elevation, &minX, &temp);
    square_xy(constrainedRect.ulx, constrainedRect.lry, elevation, &maxX, &temp);
    square_xy(constrainedRect.lrx, constrainedRect.lry, elevation, &temp, &maxY);

    if (minX < 0) {
        minX = 0;
    }

    if (minX >= square_width) {
        minX = square_width - 1;
    }

    if (minY < 0) {
        minY = 0;
    }

    if (minX >= square_length) {
        minY = square_length - 1;
    }

    light_get_ambient();

    int baseSquareTile = square_width * minY;

    for (int y = minY; y <= maxY; y++) {
        for (int x = minX; x <= maxX; x++) {
            int squareTile = baseSquareTile + x;
            int frmId = squares[elevation]->field_0[squareTile];
            if ((((frmId & 0xF000) >> 12) & 0x01) == 0) {
                int tileScreenX;
                int tileScreenY;
                square_coord(squareTile, &tileScreenX, &tileScreenY, elevation);
                int fid = art_id(OBJ_TYPE_TILE, frmId & 0xFFF, 0, 0, 0);
                floor_draw(fid, tileScreenX, tileScreenY, &constrainedRect);
            }
        }
        baseSquareTile += square_width;
    }
}

// 0x49F5B4
bool square_roof_intersect(int x, int y, int elevation)
{
    if (!show_roof) {
        return false;
    }

    bool result = false;

    int tileX;
    int tileY;
    square_xy_roof(x, y, elevation, &tileX, &tileY);

    TileData* ptr = squares[elevation];
    int idx = square_width * tileY + tileX;
    int upper = ptr->field_0[square_width * tileY + tileX] >> 16;
    int fid = art_id(OBJ_TYPE_TILE, upper & 0xFFF, 0, 0, 0);
    if (fid != art_id(OBJ_TYPE_TILE, 1, 0, 0, 0)) {
        if ((((upper & 0xF000) >> 12) & 1) == 0) {
            int fid = art_id(OBJ_TYPE_TILE, upper & 0xFFF, 0, 0, 0);
            CacheEntry* handle;
            Art* art = art_ptr_lock(fid, &handle);
            if (art != NULL) {
                unsigned char* data = art_frame_data(art, 0, 0);
                if (data != NULL) {
                    int v18;
                    int v17;
                    square_coord_roof(idx, &v18, &v17, elevation);

                    int width = art_frame_width(art, 0, 0);
                    if (data[width * (y - v17) + x - v18] != 0) {
                        result = true;
                    }
                }
                art_ptr_unlock(handle);
            }
        }
    }

    return result;
}

// 0x49F900
void grid_toggle()
{
    show_grid = 1 - show_grid;
}

// 0x49F918
void grid_on()
{
    show_grid = 1;
}

// 0x49F924
void grid_off()
{
    show_grid = 0;
}

// 0x49F930
int get_grid_flag()
{
    return show_grid;
}

// 0x49F938
void grid_render(Rect* rect, int elevation)
{
    if (!show_grid) {
        return;
    }

    for (int y = rect->uly - 12; y < rect->lry + 12; y += 6) {
        for (int x = rect->ulx - 32; x < rect->lrx + 32; x += 16) {
            int tile = tile_num(x, y, elevation);
            draw_grid(tile, elevation, rect);
        }
    }
}

// 0x49F990
void grid_draw(int tile, int elevation)
{
    Rect rect;

    tile_coord(tile, &(rect.ulx), &(rect.uly), elevation);

    rect.lrx = rect.ulx + 32 - 1;
    rect.lry = rect.uly + 16 - 1;
    if (rect_inside_bound(&rect, &buf_rect, &rect) != -1) {
        draw_grid(tile, elevation, &rect);
        blit(&rect);
    }
}

// 0x49F9EC
void draw_grid(int tile, int elevation, Rect* rect)
{
    if (tile == -1) {
        return;
    }

    int x;
    int y;
    tile_coord(tile, &x, &y, elevation);

    Rect r;
    r.ulx = x;
    r.uly = y;
    r.lrx = x + 32 - 1;
    r.lry = y + 16 - 1;

    if (rect_inside_bound(&r, rect, &r) == -1) {
        return;
    }

    if (obj_blocking_at(NULL, tile, elevation) != NULL) {
        trans_buf_to_buf(tile_grid_blocked + 32 * (r.uly - y) + (r.ulx - x),
            r.lrx - r.ulx + 1,
            r.lry - r.uly + 1,
            32,
            buf + buf_full * r.uly + r.ulx,
            buf_full);
        return;
    }

    if (obj_occupied(tile, elevation)) {
        trans_buf_to_buf(tile_grid_occupied + 32 * (r.uly - y) + (r.ulx - x),
            r.lrx - r.ulx + 1,
            r.lry - r.uly + 1,
            32,
            buf + buf_full * r.uly + r.ulx,
            buf_full);
        return;
    }

    translucent_trans_buf_to_buf(tile_grid_occupied + 32 * (r.uly - y) + (r.ulx - x),
        r.lrx - r.ulx + 1,
        r.lry - r.uly + 1,
        32,
        buf + buf_full * r.uly + r.ulx,
        0,
        0,
        buf_full,
        wallBlendTable,
        commonGrayTable);
}

// 0x49FB64
void floor_draw(int fid, int x, int y, Rect* rect)
{
    if (art_get_disable(FID_TYPE(fid)) != 0) {
        return;
    }

    CacheEntry* cacheEntry;
    Art* art = art_ptr_lock(fid, &cacheEntry);
    if (art == NULL) {
        return;
    }

    int elev = map_elevation;
    int left = rect->ulx;
    int top = rect->uly;
    int width = rect->lrx - rect->ulx + 1;
    int height = rect->lry - rect->uly + 1;
    int frameWidth;
    int frameHeight;
    int tile;
    int v76;
    int v77;
    int v78;
    int v79;

    int savedX = x;
    int savedY = y;

    if (left < 0) {
        left = 0;
    }

    if (top < 0) {
        top = 0;
    }

    if (left + width > buf_width) {
        width = buf_width - left;
    }

    if (top + height > buf_length) {
        height = buf_length - top;
    }

    if (x >= buf_width || x > rect->lrx || y >= buf_length || y > rect->lry) goto out;

    frameWidth = art_frame_width(art, 0, 0);
    frameHeight = art_frame_length(art, 0, 0);

    if (left < x) {
        v79 = 0;
        int v12 = left + width;
        v77 = frameWidth + x <= v12 ? frameWidth : v12 - x;
    } else {
        v79 = left - x;
        x = left;
        v77 = frameWidth - v79;
        if (v77 > width) {
            v77 = width;
        }
    }

    if (top < y) {
        int v14 = height + top;
        v78 = 0;
        v76 = frameHeight + y <= v14 ? frameHeight : v14 - y;
    } else {
        v78 = top - y;
        y = top;
        v76 = frameHeight - v78;
        if (v76 > height) {
            v76 = height;
        }
    }

    if (v77 <= 0 || v76 <= 0) goto out;

    tile = tile_num(savedX, savedY + 13, map_elevation);
    if (tile != -1) {
        int parity = tile & 1;
        int ambientIntensity = light_get_ambient();
        for (int i = 0; i < 10; i++) {
            // NOTE: calling light_get_tile two times, probably a result of using __min kind macro
            int tileIntensity = light_get_tile(elev, tile + verticies[i].offsets[parity]);
            if (tileIntensity <= ambientIntensity) {
                tileIntensity = ambientIntensity;
            }

            verticies[i].intensity = tileIntensity;
        }

        int v23 = 0;
        for (int i = 0; i < 9; i++) {
            if (verticies[i + 1].intensity != verticies[i].intensity) {
                break;
            }

            v23++;
        }

        if (v23 == 9) {
            unsigned char* frame_data = art_frame_data(art, 0, 0);
            dark_trans_buf_to_buf(frame_data + frameWidth * v78 + v79, v77, v76, frameWidth, buf, x, y, buf_full, verticies[0].intensity);
            goto out;
        }

        for (int i = 0; i < 5; i++) {
            RightsideUpTriangle* triangle = &(rightside_up_triangles[i]);
            int v32 = verticies[triangle->field_8].intensity;
            int v33 = verticies[triangle->field_8].field_0;
            int v34 = verticies[triangle->field_4].intensity - verticies[triangle->field_0].intensity;
            // TODO: Probably wrong.
            int v35 = v34 / 32;
            int v36 = (verticies[triangle->field_0].intensity - v32) / 13;
            int* v37 = &(intensity_map[v33]);
            if (v35 != 0) {
                if (v36 != 0) {
                    for (int i = 0; i < 13; i++) {
                        int v41 = v32;
                        int v42 = rightside_up_table[i].field_4;
                        v37 += rightside_up_table[i].field_0;
                        for (int j = 0; j < v42; j++) {
                            *v37++ = v41;
                            v41 += v35;
                        }
                        v32 += v36;
                    }
                } else {
                    for (int i = 0; i < 13; i++) {
                        int v38 = v32;
                        int v39 = rightside_up_table[i].field_4;
                        v37 += rightside_up_table[i].field_0;
                        for (int j = 0; j < v39; j++) {
                            *v37++ = v38;
                            v38 += v35;
                        }
                    }
                }
            } else {
                if (v36 != 0) {
                    for (int i = 0; i < 13; i++) {
                        int v46 = rightside_up_table[i].field_4;
                        v37 += rightside_up_table[i].field_0;
                        for (int j = 0; j < v46; j++) {
                            *v37++ = v32;
                        }
                        v32 += v36;
                    }
                } else {
                    for (int i = 0; i < 13; i++) {
                        int v44 = rightside_up_table[i].field_4;
                        v37 += rightside_up_table[i].field_0;
                        for (int j = 0; j < v44; j++) {
                            *v37++ = v32;
                        }
                    }
                }
            }
        }

        for (int i = 0; i < 5; i++) {
            UpsideDownTriangle* triangle = &(upside_down_triangles[i]);
            int v50 = verticies[triangle->field_0].intensity;
            int v51 = verticies[triangle->field_0].field_0;
            int v52 = verticies[triangle->field_8].intensity - v50;
            // TODO: Probably wrong.
            int v53 = v52 / 32;
            int v54 = (verticies[triangle->field_4].intensity - v50) / 13;
            int* v55 = &(intensity_map[v51]);
            if (v53 != 0) {
                if (v54 != 0) {
                    for (int i = 0; i < 13; i++) {
                        int v59 = v50;
                        int v60 = upside_down_table[i].field_4;
                        v55 += upside_down_table[i].field_0;
                        for (int j = 0; j < v60; j++) {
                            *v55++ = v59;
                            v59 += v53;
                        }
                        v50 += v54;
                    }
                } else {
                    for (int i = 0; i < 13; i++) {
                        int v56 = v50;
                        int v57 = upside_down_table[i].field_4;
                        v55 += upside_down_table[i].field_0;
                        for (int j = 0; j < v57; j++) {
                            *v55++ = v56;
                            v56 += v53;
                        }
                    }
                }
            } else {
                if (v54 != 0) {
                    for (int i = 0; i < 13; i++) {
                        int v64 = upside_down_table[i].field_4;
                        v55 += upside_down_table[i].field_0;
                        for (int j = 0; j < v64; j++) {
                            *v55++ = v50;
                        }
                        v50 += v54;
                    }
                } else {
                    for (int i = 0; i < 13; i++) {
                        int v62 = upside_down_table[i].field_4;
                        v55 += upside_down_table[i].field_0;
                        for (int j = 0; j < v62; j++) {
                            *v55++ = v50;
                        }
                    }
                }
            }
        }

        unsigned char* v66 = buf + buf_full * y + x;
        unsigned char* v67 = art_frame_data(art, 0, 0) + frameWidth * v78 + v79;
        int* v68 = &(intensity_map[160 + 80 * v78]) + v79;
        int v86 = frameWidth - v77;
        int v85 = buf_full - v77;
        int v87 = 80 - v77;

        while (--v76 != -1) {
            for (int kk = 0; kk < v77; kk++) {
                if (*v67 != 0) {
                    *v66 = intensityColorTable[*v67][*v68 >> 9];
                }
                v67++;
                v68++;
                v66++;
            }
            v66 += v85;
            v68 += v87;
            v67 += v86;
        }
    }

out:

    art_ptr_unlock(cacheEntry);
}

// 0x4A01CC
int tile_make_line(int from, int to, int* tiles, int tilesCapacity)
{
    if (tilesCapacity <= 1) {
        return 0;
    }

    int count = 0;

    int fromX;
    int fromY;
    tile_coord(from, &fromX, &fromY, map_elevation);
    fromX += 16;
    fromY += 8;

    int toX;
    int toY;
    tile_coord(to, &toX, &toY, map_elevation);
    toX += 16;
    toY += 8;

    tiles[count++] = from;

    int stepX;
    int deltaX = toX - fromX;
    if (deltaX > 0)
        stepX = 1;
    else if (deltaX < 0)
        stepX = -1;
    else
        stepX = 0;

    int stepY;
    int deltaY = toY - fromY;
    if (deltaY > 0)
        stepY = 1;
    else if (deltaY < 0)
        stepY = -1;
    else
        stepY = 0;

    int v28 = 2 * abs(toX - fromX);
    int v27 = 2 * abs(toY - fromY);

    int tileX = fromX;
    int tileY = fromY;

    if (v28 <= v27) {
        int middleX = v28 - v27 / 2;
        while (true) {
            int tile = tile_num(tileX, tileY, map_elevation);
            tiles[count] = tile;

            if (tile == to) {
                count++;
                break;
            }

            if (tile != tiles[count - 1] && (count == 1 || tile != tiles[count - 2])) {
                count++;
                if (count == tilesCapacity) {
                    break;
                }
            }

            if (tileY == toY) {
                break;
            }

            if (middleX >= 0) {
                tileX += stepX;
                middleX -= v27;
            }

            middleX += v28;
            tileY += stepY;
        }
    } else {
        int middleY = v27 - v28 / 2;
        while (true) {
            int tile = tile_num(tileX, tileY, map_elevation);
            tiles[count] = tile;

            if (tile == to) {
                count++;
                break;
            }

            if (tile != tiles[count - 1] && (count == 1 || tile != tiles[count - 2])) {
                count++;
                if (count == tilesCapacity) {
                    break;
                }
            }

            if (tileX == toX) {
                return count;
            }

            if (middleY >= 0) {
                tileY += stepY;
                middleY -= v28;
            }

            middleY += v27;
            tileX += stepX;
        }
    }

    return count;
}

// 0x4A03C4
int tile_scroll_to(int tile, int flags)
{
    if (tile == tile_center_tile) {
        return -1;
    }

    int oldCenterTile = tile_center_tile;

    int v9[200];
    int count = tile_make_line(tile_center_tile, tile, v9, 200);
    if (count == 0) {
        return -1;
    }

    int index = 1;
    for (; index < count; index++) {
        if (tile_set_center(v9[index], 0) == -1) {
            break;
        }
    }

    int rc = 0;
    if ((flags & 0x01) != 0) {
        if (index != count) {
            tile_set_center(oldCenterTile, 0);
            rc = -1;
        }
    }

    if ((flags & 0x02) != 0) {
        // NOTE: Uninline.
        tile_refresh_display();
    }

    return rc;
}

static Rect tile_bounds_rect;
static int tile_bounds_left_off;
static int tile_bounds_top_off;
static int tile_bounds_right_off;
static int tile_bounds_bottom_off;

void tile_update_bounds_base()
{
    int min_x = INT_MAX;
    int min_y = INT_MAX;
    int max_x = INT_MIN;
    int max_y = INT_MIN;

    // Determine bounding rectangle of scroll blocking objects.
    for (int tile = 0; tile < grid_size; tile++) {
        if (obj_scroll_blocking_at(tile, map_elevation) == 0) {
            int x;
            int y;
            tile_coord(tile, &x, &y, map_elevation);
            x += 16;
            y += 8;

            if (x < min_x) {
                min_x = x;
            }

            if (y < min_y) {
                min_y = y;
            }

            if (x > max_x) {
                max_x = x;
            }

            if (y > max_y) {
                max_y = y;
            }
        }
    }

    // Translate bounding rectangle in screen coordinates (which are relative
    // to screen center tile) to offsets from reference tile (geometric center
    // of the map).

    int geometric_center_x;
    int geometric_center_y;
    tile_coord(20100, &geometric_center_x, &geometric_center_y, map_elevation);
    geometric_center_x += 16;
    geometric_center_y += 8;

    tile_bounds_left_off = min_x - geometric_center_x;
    tile_bounds_top_off = min_y - geometric_center_y;
    tile_bounds_right_off = max_x - geometric_center_x;
    tile_bounds_bottom_off = max_y - geometric_center_y;
}

void tile_update_bounds_rect()
{
    // Translate offsets from reference tile to screen coordinates.

    int geometric_center_x;
    int geometric_center_y;
    tile_coord(20100, &geometric_center_x, &geometric_center_y, map_elevation);
    geometric_center_x += 16;
    geometric_center_y += 8;

    tile_bounds_rect.ulx = tile_bounds_left_off + geometric_center_x;
    tile_bounds_rect.uly = tile_bounds_top_off + geometric_center_y;
    tile_bounds_rect.lrx = tile_bounds_right_off + geometric_center_x;
    tile_bounds_rect.lry = tile_bounds_bottom_off + geometric_center_y;

    // The bounding rectangle' corners are centers from scroll blocking objects.
    // Since we're dealing with hex map where each row is shifted, we have two
    // sets of blockers on each edge - to handle odd and even rows. Depending
    // on scroll blockers location we can either have center tile to "touch"
    // one scroll blocker or be "surrounded" by three of them. This requires
    // bounds to be multiple of scroll steps.

    int tile_center_x;
    int tile_center_y;
    tile_coord(tile_center_tile, &tile_center_x, &tile_center_y, map_elevation);
    tile_center_x += 16;
    tile_center_y += 8;

    tile_bounds_rect.ulx -= (tile_bounds_rect.ulx - tile_center_x) % 32;
    tile_bounds_rect.uly -= (tile_bounds_rect.uly - tile_center_y) % 24;
    tile_bounds_rect.lrx -= (tile_bounds_rect.lrx - tile_center_x) % 32;
    tile_bounds_rect.lry -= (tile_bounds_rect.lry - tile_center_y) % 24;

    // Scroll blocker itself cannot become center tile, so inset bounds for one
    // full tile size.
    tile_bounds_rect.ulx += 32;
    tile_bounds_rect.uly += 16;
    tile_bounds_rect.lrx -= 32;
    tile_bounds_rect.lry -= 16;

    // Scroll blockers where placed for 640x480 resolution, which means visible
    // rect is half of than amount in each direction.
    tile_bounds_rect.ulx -= 640 / 2;
    tile_bounds_rect.uly -= (480 - 100) / 2;
    tile_bounds_rect.lrx += 640 / 2;
    tile_bounds_rect.lry += (480 - 100) / 2;

    // Adjust for vertical layout.
    tile_bounds_rect.uly += 8;
    tile_bounds_rect.lry -= 8;

    // Decrement one px to make sure rect is what engine expects it to be.
    tile_bounds_rect.lrx -= 1;
    tile_bounds_rect.lry -= 1;
}

int tile_inside_bound(Rect* rect)
{
    return rect_inside_bound(rect, &tile_bounds_rect, rect);
}

bool tile_point_inside_bound(int x, int y)
{
    return x >= tile_bounds_rect.ulx && x <= tile_bounds_rect.lrx
        && y >= tile_bounds_rect.uly && y <= tile_bounds_rect.lry;
}

void bounds_render(Rect* rect, int elevation)
{
    constexpr int kShadowSize = 16;

    Rect edge;

    // Left.
    edge.ulx = tile_bounds_rect.ulx;
    edge.uly = tile_bounds_rect.uly;
    edge.lrx = tile_bounds_rect.ulx + kShadowSize;
    edge.lry = tile_bounds_rect.lry;
    if (rect_inside_bound(&edge, rect, &edge) == 0) {
        for (int y = edge.uly; y <= edge.lry; y++) {
            unsigned char* dest = buf + buf_full * y + edge.ulx;
            int step = edge.ulx - tile_bounds_rect.ulx;
            for (int x = edge.ulx; x <= edge.lrx; x++) {
                unsigned char color = *dest;
                *dest++ = intensityColorTable[color][step * 128 / kShadowSize];
                step++;
            }
        }
    }

    // Top.
    edge.ulx = tile_bounds_rect.ulx;
    edge.uly = tile_bounds_rect.uly;
    edge.lrx = tile_bounds_rect.lrx;
    edge.lry = tile_bounds_rect.uly + kShadowSize;
    if (rect_inside_bound(&edge, rect, &edge) == 0) {
        int step = edge.uly - tile_bounds_rect.uly;
        for (int y = edge.uly; y <= edge.lry; y++) {
            unsigned char* dest = buf + buf_full * y + edge.ulx;
            for (int x = edge.ulx; x <= edge.lrx; x++) {
                unsigned char color = *dest;
                *dest++ = intensityColorTable[color][step * 128 / kShadowSize];
            }
            step++;
        }
    }

    // Right.
    edge.ulx = tile_bounds_rect.lrx - kShadowSize;
    edge.uly = tile_bounds_rect.uly;
    edge.lrx = tile_bounds_rect.lrx;
    edge.lry = tile_bounds_rect.lry;
    if (rect_inside_bound(&edge, rect, &edge) == 0) {
        for (int y = edge.uly; y <= edge.lry; y++) {
            unsigned char* dest = buf + buf_full * y + edge.lrx;
            int step = tile_bounds_rect.lrx - edge.lrx;
            for (int x = edge.lrx; x >= edge.ulx; x--) {
                unsigned char color = *dest;
                *dest-- = intensityColorTable[color][step * 128 / kShadowSize];
                step++;
            }
        }
    }

    // Bottom.
    edge.ulx = tile_bounds_rect.ulx;
    edge.uly = tile_bounds_rect.lry - kShadowSize;
    edge.lrx = tile_bounds_rect.lrx;
    edge.lry = tile_bounds_rect.lry;
    if (rect_inside_bound(&edge, rect, &edge) == 0) {
        int step = tile_bounds_rect.lry - edge.lry;
        for (int y = edge.lry; y >= edge.uly; y--) {
            unsigned char* dest = buf + buf_full * y + edge.ulx;
            for (int x = edge.ulx; x <= edge.lrx; x++) {
                unsigned char color = *dest;
                *dest++ = intensityColorTable[color][step * 128 / kShadowSize];
            }
            step++;
        }
    }
}

} // namespace fallout
