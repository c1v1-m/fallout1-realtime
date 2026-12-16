#include "game/fight_hud.h"

#include <algorithm>
#include <limits.h>
#include <stdio.h>
#include <string.h>

#include "game/art.h"
#include "game/combat.h"
#include "game/combat_defs.h"
#include "game/combat_rt.h"
#include "game/critter.h"
#include "game/game_trace.h"
#include "game/gamepad_ui.h"
#include "game/gconfig.h"
#include "game/gdialog.h"
#include "game/intface.h"
#include "game/inventry.h"
#include "game/item.h"
#include "game/map.h"
#include "game/object.h"
#include "game/options.h"
#include "game/stat.h"
#include "game/tile.h"
#include "plib/color/color.h"
#include "plib/gnw/gnw.h"
#include "plib/gnw/grbuf.h"
#include "plib/gnw/input.h"
#include "plib/gnw/svga.h"
#include "plib/gnw/text.h"

namespace fallout {

// THE FIGHT'S DISPLAY. One file, the same in Fallout 1 and 2 (the second through its f1compat names).
//
// The numbers and the reach lines are painted into the world by the tile overlay, so they move with it; the strip is
// a window of its own, at a fixed place. All three tick as a background process: it runs in every loop there is --
// the realtime game, his turn's input, the enemies' turns.

#define FH_RGB(r, g, b) (((r) << 10) | ((g) << 5) | (b))

// --- HIT NUMBERS ---------------------------------------------------------------------------------
//
// A number keeps the spot it was born at, never the body: that may be gone before the number is.

#define FH_NUM_MAX 12
// 2026-12-16 his "at je animace rychlejsi, ted pomalu vzletaji nahoru": up for 700 ms (was 900) and 24 px (was 16 at
// an even pace), fast at first and slowing at the top.
#define FH_NUM_MS 700 // how long it is up
#define FH_NUM_RISE 24 // how far it floats in that time
#define FH_NUM_W 96 // room for the biggest font
#define FH_NUM_H 32
// A critical (his "kdyz je crit tak se cisla tresou a jsou lehce vetsi a pulsuji"): a pixel jump every
// FH_CRIT_SHAKE_MS, and every FH_CRIT_PULSE_MS a flash to white and back (white ones flash yellow). The plain size:
// digits a pixel heavier "jsou moc tluste kdyz pulzuji a vypadaji smesne" (2026-12-16).
#define FH_CRIT_SHAKE_MS 50
#define FH_CRIT_PULSE_MS 90

typedef struct FhNumber {
    int victim;
    int tile;
    int elevation;
    int dx; // its left top from the tile's spot
    int dy;
    int w;
    int h;
    unsigned int born;
    Rect last; // where it was last painted
    bool painted;
    bool crit;
    bool lastPulse; // which of the two a critical showed when last painted
    unsigned char px[FH_NUM_W * FH_NUM_H];
    unsigned char px2[FH_NUM_W * FH_NUM_H]; // a critical's pulse: the flash colour
} FhNumber;

static bool fh_numbers_on = true;
static FhNumber fh_numbers[FH_NUM_MAX];
static int fh_number_count = 0;

static bool fh_number_rect(const FhNumber* n, Rect* out)
{
    int x;
    int y;
    if (n->elevation != map_elevation || tile_coord(n->tile, &x, &y, n->elevation) == -1) {
        return false;
    }
    int age = (int)elapsed_time(n->born);
    if (age > FH_NUM_MS) {
        age = FH_NUM_MS;
    }
    int left = FH_NUM_MS - age;
    int rise = FH_NUM_RISE * (FH_NUM_MS * FH_NUM_MS - left * left) / (FH_NUM_MS * FH_NUM_MS); // eases out
    int sx = 0;
    int sy = 0;
    if (n->crit) {
        // Its own little hash, never the game's dice: the shake must not move a single roll.
        unsigned int k = n->born * 2654435761u ^ (unsigned int)(age / FH_CRIT_SHAKE_MS) * 40503u;
        k ^= k >> 13;
        k *= 0x5bd1e995u;
        k ^= k >> 15;
        sx = (int)(k % 3) - 1;
        sy = (int)((k / 3) % 3) - 1;
    }
    out->ulx = x + n->dx + sx;
    out->uly = y + n->dy - rise + sy;
    out->lrx = out->ulx + n->w - 1;
    out->lry = out->uly + n->h - 1;
    return true;
}

static bool fh_number_pulse(const FhNumber* n)
{
    return n->crit && (elapsed_time(n->born) / FH_CRIT_PULSE_MS) % 2 == 1;
}

// The text in vanilla's own glyphs, each stroke `thick` pixels heavier (printed again one pixel right and down), the
// letters moved apart as much so they do not run together.
static int fh_thick_width(const char* text, int thick)
{
    int w = 0;
    for (const char* p = text; *p != '\0'; p++) {
        w += text_char_width(*p) + thick + text_spacing(); // the font asks room for its spacing after the last one too
    }
    return w;
}

static void fh_thick_text(unsigned char* buf, int pitch, const char* text, int thick, int color)
{
    int x = 0;
    for (const char* p = text; *p != '\0'; p++) {
        char one[2] = { *p, '\0' };
        int cw = text_char_width(*p);
        for (int oy = 0; oy <= thick; oy++) {
            for (int ox = 0; ox <= thick; ox++) {
                text_to_buf(buf + oy * pitch + x + ox, one, cw + text_spacing(), pitch, color);
            }
        }
        x += cw + thick + text_spacing();
    }
}

bool fight_hud_number_over(const Rect* r)
{
    for (int i = 0; i < fh_number_count; i++) {
        Rect at;
        if (elapsed_time(fh_numbers[i].born) < FH_NUM_MS && fh_number_rect(&fh_numbers[i], &at) && at.lrx >= r->ulx
            && at.ulx <= r->lrx && at.lry >= r->uly && at.uly <= r->lry) {
            return true;
        }
    }
    return false;
}

void fight_hud_note_hit(Object* victim, int damage, bool hit, bool critical)
{
    if (!fh_numbers_on || victim == NULL || FID_TYPE(victim->fid) != OBJ_TYPE_CRITTER || (!hit && damage <= 0)
        || map_is_loading() || victim->tile < 0 || victim->elevation != map_elevation
        || (victim->flags & OBJECT_HIDDEN) != 0 || (victim->data.critter.combat.results & DAM_DEAD) != 0) {
        return;
    }
    if (damage < 0) {
        damage = 0;
    }

    int x;
    int y;
    if (tile_coord(victim->tile, &x, &y, victim->elevation) == -1) {
        return;
    }

    if (fh_number_count == FH_NUM_MAX) {
        if (fh_numbers[0].painted) {
            tile_refresh_rect(&fh_numbers[0].last, fh_numbers[0].elevation);
        }
        memmove(&fh_numbers[0], &fh_numbers[1], sizeof(FhNumber) * (FH_NUM_MAX - 1));
        fh_number_count--;
    }

    char text[16];
    snprintf(text, sizeof(text), critical ? "%d!" : "%d", damage);

    // How hard the blow was, for this body: the share of its whole health. Drawn like vanilla's floating text (2026-12-15,
    // his Nejvíce vanilla friendly): the one font every floating line uses, vanilla's own black outline, one size for
    // all; only the colour says how hard -- under a tenth white, to a quarter yellow, to a half orange, then red, and
    // the blow that kills red too. The armour took it all: grey. A critical hit keeps its "!".
    int maxHp = stat_level(victim, STAT_MAXIMUM_HIT_POINTS);
    int share = maxHp > 0 ? damage * 100 / maxHp : 0;
    bool kill = damage > 0 && damage >= critter_get_hits(victim);
    int font = 101;
    int color;
    if (damage == 0) {
        color = colorTable[FH_RGB(22, 22, 22)];
    } else if (kill || share >= 50) {
        color = colorTable[FH_RGB(31, 4, 2)];
    } else if (share >= 25) {
        color = colorTable[FH_RGB(31, 18, 2)];
    } else if (share >= 10) {
        color = colorTable[FH_RGB(31, 29, 8)];
    } else {
        color = colorTable[FH_RGB(31, 31, 31)];
    }

    int oldFont = text_curr();
    text_font(font);
    FhNumber* n = &fh_numbers[fh_number_count];
    memset(n, 0, sizeof(*n));
    n->crit = critical;
    // A critical's pulse is the same digits in the flash colour.
    int thick = 0;
    n->w = fh_thick_width(text, thick) + 2;
    n->h = text_height() + thick + 2;
    if (n->w > FH_NUM_W || n->h > FH_NUM_H) {
        text_font(oldFont);
        return;
    }
    fh_thick_text(n->px + n->w + 1, n->w, text, thick, color);
    if (critical) {
        int flash = color == colorTable[FH_RGB(31, 31, 31)] ? colorTable[FH_RGB(31, 29, 8)] : colorTable[FH_RGB(31, 31, 31)];
        fh_thick_text(n->px2 + n->w + 1, n->w, text, thick, flash);
    }
    text_font(oldFont);
    buf_outline(n->px, n->w, n->h, n->w, colorTable[FH_RGB(2, 2, 2)]);
    if (critical) {
        buf_outline(n->px2, n->w, n->h, n->w, colorTable[FH_RGB(2, 2, 2)]);
    }

    Rect body;
    obj_bound(victim, &body);
    n->victim = victim->id;
    n->tile = victim->tile;
    n->elevation = victim->elevation;
    n->dx = (body.ulx + body.lrx) / 2 - n->w / 2 - x;
    n->dy = body.uly - n->h / 2 - y;
    n->born = get_time();

    // A second blow on the same body: the number before it makes room upward.
    for (int i = 0; i < fh_number_count; i++) {
        if (fh_numbers[i].victim == n->victim && elapsed_time(fh_numbers[i].born) < FH_NUM_MS) {
            fh_numbers[i].dy -= n->h;
        }
    }
    fh_number_count++;
    trace_event(TRACE_COMBAT, "hit-number", "who=%d pid=%d text=%s share=%d kill=%d font=%d crit=%d w=%d", victim->id,
        victim->pid, text, share, kill ? 1 : 0, font, critical ? 1 : 0, n->w);
}

static void fh_numbers_tick()
{
    int kept = 0;
    for (int i = 0; i < fh_number_count; i++) {
        FhNumber* n = &fh_numbers[i];
        Rect now;
        bool shown = fh_number_rect(n, &now);
        bool gone = elapsed_time(n->born) >= FH_NUM_MS || n->elevation != map_elevation;
        if (gone) {
            if (n->painted && n->elevation == map_elevation) {
                tile_refresh_rect(&n->last, map_elevation);
            }
            // The view may have moved under it since: where it lies now as well.
            if (shown) {
                n->h = 0;
                tile_refresh_rect(&now, map_elevation);
            }
            continue;
        }
        if (kept != i) {
            fh_numbers[kept] = *n;
            n = &fh_numbers[kept];
        }
        kept++;
        bool pulse = fh_number_pulse(n);
        if (shown && (!n->painted || now.ulx != n->last.ulx || now.uly != n->last.uly || pulse != n->lastPulse)) {
            Rect area = now;
            if (n->painted) {
                rect_min_bound(&now, &n->last, &area);
            }
            n->last = now;
            n->painted = true;
            n->lastPulse = pulse;
            tile_refresh_rect(&area, map_elevation);
        }
    }
    fh_number_count = kept;
}

static void fh_numbers_render(Rect* rect, int elevation)
{
    for (int i = 0; i < fh_number_count; i++) {
        FhNumber* n = &fh_numbers[i];
        Rect at;
        if (n->elevation != elevation || elapsed_time(n->born) >= FH_NUM_MS || !fh_number_rect(n, &at)
            || at.lrx < rect->ulx || at.ulx > rect->lrx || at.lry < rect->uly || at.uly > rect->lry) {
            continue;
        }
        const unsigned char* bits = fh_number_pulse(n) ? n->px2 : n->px;
        for (int py = 0; py < n->h; py++) {
            for (int px = 0; px < n->w; px++) {
                int c = bits[py * n->w + px];
                if (c != 0) {
                    tile_overlay_line(rect, at.ulx + px, at.uly + py, at.ulx + px, at.uly + py, c);
                }
            }
        }
    }
}

// --- HOW FAR HIS AP REACH ------------------------------------------------------------------------
//
// On his turn in a turn-based fight, two lines on the ground: the bright one round the hexes he can walk to and
// still attack from with what is in his hand, the dim one round all he can walk to. A side closed by a wall or a
// body gets no line: it is not his AP that ends there.

#define FH_EDGE_MAX 1600
#define FH_REACH_RECHECK_MS 500 // a blocker can go without his tile or AP changing (an enemy dies, a door opens)

typedef struct FhEdge {
    short x0;
    short y0;
    short x1;
    short y1;
    bool attack;
} FhEdge;

static bool fh_reach_on = false;
static int fh_reach_tile = -1;
static int fh_reach_elevation = 0;
static int fh_reach_key[5];
static unsigned int fh_reach_at = 0;
static FhEdge fh_edges[FH_EDGE_MAX];
static FhEdge fh_edges_new[FH_EDGE_MAX];
static int fh_edge_count = 0;
static Rect fh_reach_box; // of the lines, from the tile's spot
static Rect fh_reach_last;
static bool fh_reach_painted = false;
static unsigned char fh_reach_dist[HEX_GRID_SIZE]; // steps + 1; 0 = not reached

static bool fh_screen_open()
{
    return map_is_loading() || gamepad_ui_menu_active() || inven_any_open() || dialog_active() || options_is_open();
}

static bool fh_reach_rect(Rect* out)
{
    int x;
    int y;
    if (fh_reach_elevation != map_elevation || fh_edge_count == 0
        || tile_coord(fh_reach_tile, &x, &y, fh_reach_elevation) == -1) {
        return false;
    }
    out->ulx = x + fh_reach_box.ulx;
    out->uly = y + fh_reach_box.uly;
    out->lrx = x + fh_reach_box.lrx;
    out->lry = y + fh_reach_box.lry;
    return true;
}

static void fh_reach_erase()
{
    Rect now;
    bool shown = fh_reach_rect(&now);
    fh_reach_on = false;
    fh_edge_count = 0;
    if (fh_reach_painted && fh_reach_elevation == map_elevation) {
        Rect area = fh_reach_last;
        if (shown) {
            rect_min_bound(&fh_reach_last, &now, &area);
        }
        tile_refresh_rect(&area, map_elevation);
    }
    fh_reach_painted = false;
}

// The lines for `tile`, into fh_edges_new; how many.
static int fh_reach_build(int tile, int elevation, int ap, int freeMove, int perHex, int attackCost, int* hexes, int* attackHexes)
{
    static int queue[HEX_GRID_SIZE];
    // The sides of a 32 x 16 hex, from its tile's spot, by the rotation that leads over each.
    static const signed char sides[ROTATION_COUNT][4] = {
        { 16, 0, 31, 4 },
        { 31, 4, 31, 12 },
        { 31, 12, 16, 16 },
        { 16, 16, 0, 12 },
        { 0, 12, 0, 4 },
        { 0, 4, 16, 0 },
    };

    memset(fh_reach_dist, 0, sizeof(fh_reach_dist));
    int head = 0;
    int tail = 0;
    queue[tail++] = tile;
    fh_reach_dist[tile] = 1;
    int attackSteps = -1; // the most steps that still leave an attack
    int most = 0;
    for (int d = 0; d < 250; d++) {
        int paid = d * perHex - freeMove;
        int left = ap - (paid > 0 ? paid : 0);
        if (left < 0) {
            break;
        }
        most = d;
        if (left >= attackCost) {
            attackSteps = d;
        }
    }

    while (head < tail) {
        int t = queue[head++];
        int steps = fh_reach_dist[t] - 1;
        if (steps >= most) {
            continue;
        }
        for (int r = 0; r < ROTATION_COUNT; r++) {
            int n = tile_num_in_direction(t, r, 1);
            if (n < 0 || n >= HEX_GRID_SIZE || n == t || fh_reach_dist[n] != 0
                || obj_blocking_at(obj_dude, n, elevation) != NULL) {
                continue;
            }
            fh_reach_dist[n] = (unsigned char)(steps + 2);
            queue[tail++] = n;
        }
    }

    int cx;
    int cy;
    if (tile_coord(tile, &cx, &cy, elevation) == -1) {
        return 0;
    }
    int count = 0;
    *hexes = tail;
    *attackHexes = 0;
    for (int i = 0; i < tail; i++) {
        int t = queue[i];
        bool attack = fh_reach_dist[t] - 1 <= attackSteps;
        if (attack) {
            (*attackHexes)++;
        }
        int x;
        int y;
        if (tile_coord(t, &x, &y, elevation) == -1) {
            continue;
        }
        for (int r = 0; r < ROTATION_COUNT && count < FH_EDGE_MAX; r++) {
            int n = tile_num_in_direction(t, r, 1);
            if (n < 0 || n >= HEX_GRID_SIZE || n == t) {
                continue;
            }
            bool reached = fh_reach_dist[n] != 0;
            if (reached && (!attack || fh_reach_dist[n] - 1 <= attackSteps)) {
                continue; // the same ground on both sides
            }
            if (!reached && obj_blocking_at(obj_dude, n, elevation) != NULL) {
                continue;
            }
            FhEdge* e = &fh_edges_new[count++];
            memset(e, 0, sizeof(*e));
            e->x0 = (short)(x - cx + sides[r][0]);
            e->y0 = (short)(y - cy + sides[r][1]);
            e->x1 = (short)(x - cx + sides[r][2]);
            e->y1 = (short)(y - cy + sides[r][3]);
            e->attack = attack;
        }
    }
    return count;
}

static void fh_reach_tick()
{
    bool want = combat_rt_tb_fight() && obj_dude != NULL && combat_whose_turn() == obj_dude && intface_is_enabled()
        && !fh_screen_open() && !critter_is_dead(obj_dude) && obj_dude->tile >= 0 && obj_dude->elevation == map_elevation;
    if (!want) {
        if (fh_reach_on) {
            fh_reach_erase();
        }
        return;
    }

    int hitMode;
    bool aiming;
    int attackCost = INT_MAX; // nothing to attack with in his hand
    if (intface_get_attack(&hitMode, &aiming) != -1) {
        attackCost = item_mp_cost(obj_dude, hitMode, aiming);
    }
    int perHex = critter_compute_ap_from_distance(obj_dude, 1);
    if (perHex < 1) {
        perHex = 1;
    }
    int key[5] = { obj_dude->tile, obj_dude->data.critter.combat.ap, combat_free_move, perHex, attackCost };
    if (!fh_reach_on || memcmp(key, fh_reach_key, sizeof(key)) != 0 || elapsed_time(fh_reach_at) >= FH_REACH_RECHECK_MS) {
        bool keyChanged = !fh_reach_on || memcmp(key, fh_reach_key, sizeof(key)) != 0;
        memcpy(fh_reach_key, key, sizeof(key));
        fh_reach_at = get_time();
        int hexes = 0;
        int attackHexes = 0;
        int count = fh_reach_build(key[0], obj_dude->elevation, key[1], key[2], perHex, attackCost, &hexes, &attackHexes);
        if (!fh_reach_on || key[0] != fh_reach_tile || count != fh_edge_count
            || memcmp(fh_edges, fh_edges_new, sizeof(FhEdge) * count) != 0) {
            fh_reach_erase();
            fh_reach_on = true;
            fh_reach_tile = key[0];
            fh_reach_elevation = obj_dude->elevation;
            memcpy(fh_edges, fh_edges_new, sizeof(FhEdge) * count);
            fh_edge_count = count;
            fh_reach_box.ulx = fh_reach_box.uly = INT_MAX;
            fh_reach_box.lrx = fh_reach_box.lry = INT_MIN;
            for (int i = 0; i < count; i++) {
                const FhEdge* e = &fh_edges[i];
                int left = e->x0 < e->x1 ? e->x0 : e->x1;
                int right = e->x0 < e->x1 ? e->x1 : e->x0;
                int top = e->y0 < e->y1 ? e->y0 : e->y1;
                int bottom = e->y0 < e->y1 ? e->y1 : e->y0;
                if (left < fh_reach_box.ulx) fh_reach_box.ulx = left;
                if (right > fh_reach_box.lrx) fh_reach_box.lrx = right;
                if (top < fh_reach_box.uly) fh_reach_box.uly = top;
                if (bottom > fh_reach_box.lry) fh_reach_box.lry = bottom;
            }
        }
        if (keyChanged) {
            trace_event(TRACE_COMBAT, "tb-reach", "tile=%d ap=%d free=%d cost=%d hexes=%d attack=%d lines=%d", key[0],
                key[1], key[2], attackCost == INT_MAX ? -1 : attackCost, hexes, attackHexes, count);
        }
    }

    Rect now;
    if (!fh_reach_rect(&now)) {
        return;
    }
    if (!fh_reach_painted || now.ulx != fh_reach_last.ulx || now.uly != fh_reach_last.uly) {
        if (fh_reach_painted) {
            tile_refresh_rect(&fh_reach_last, map_elevation);
        }
        fh_reach_last = now;
        fh_reach_painted = true;
        tile_refresh_rect(&now, map_elevation);
    }
}

static void fh_reach_render(Rect* rect, int elevation)
{
    int cx;
    int cy;
    if (!fh_reach_on || elevation != fh_reach_elevation || tile_coord(fh_reach_tile, &cx, &cy, elevation) == -1) {
        return;
    }
    int attack = colorTable[FH_RGB(8, 31, 8)];
    int walk = colorTable[FH_RGB(13, 22, 12)];
    // The bright line last: the two share hex sides where a step costs the attack.
    for (int pass = 0; pass < 2; pass++) {
        for (int i = 0; i < fh_edge_count; i++) {
            const FhEdge* e = &fh_edges[i];
            if (e->attack == (pass == 1)) {
                tile_overlay_line(rect, cx + e->x0, cy + e->y0, cx + e->x1, cy + e->y1, pass == 1 ? attack : walk);
            }
        }
    }
}

// --- WHO IS NEXT ---------------------------------------------------------------------------------
//
// A turn-based fight's strip at the top of the screen: the one whose turn it is, then the rest in their order, each
// as the top of its own sprite. Green edge = his side, red = not.

#define FH_CELL 28
#define FH_CELL_GAP 2
#define FH_ORDER_SHOWN 10

static int fh_order_win = -1;
static int fh_order_sig[FH_ORDER_SHOWN * 2 + 2];

static void fh_order_hide()
{
    if (fh_order_win != -1) {
        win_delete(fh_order_win);
        fh_order_win = -1;
    }
}

static int fh_order_fid(Object* critter)
{
    return art_id(OBJ_TYPE_CRITTER, critter->fid & 0xFFF, ANIM_STAND, (critter->fid & 0xF000) >> 12, critter->rotation + 1);
}

static void fh_order_face(unsigned char* buf, int pitch, int x, int y, int size, Object* critter)
{
    CacheEntry* handle;
    Art* art = art_ptr_lock(fh_order_fid(critter), &handle);
    if (art == NULL) {
        return;
    }
    int rotation = ROTATION_SE;
    int w = art_frame_width(art, 0, rotation);
    int h = art_frame_length(art, 0, rotation);
    unsigned char* src = art_frame_data(art, 0, rotation);
    if (src != NULL && w > 0 && h > 0) {
        // Centred on the head: the middle of what the top rows hold. A low body (a rat) stands on the cell's floor.
        int rows = h < 12 ? h : 12;
        int sum = 0;
        int count = 0;
        for (int sy = 0; sy < rows; sy++) {
            for (int sx = 0; sx < w; sx++) {
                if (src[sy * w + sx] != 0) {
                    sum += sx;
                    count++;
                }
            }
        }
        int mid = h < size || count == 0 ? w / 2 : sum / count;
        int top = h < size ? h - size : -1;
        for (int dy = 0; dy < size; dy++) {
            for (int dx = 0; dx < size; dx++) {
                int sx = mid - size / 2 + dx;
                int sy = top + dy;
                if (sx >= 0 && sy >= 0 && sx < w && sy < h && src[sy * w + sx] != 0) {
                    buf[(y + dy) * pitch + x + dx] = src[sy * w + sx];
                }
            }
        }
    }
    art_ptr_unlock(handle);
}

static void fh_order_tick()
{
    Object* order[64];
    int total = combat_rt_tb_fight() && !fh_screen_open() ? combat_tb_order(order, 64) : 0;
    if (total < 2) {
        fh_order_hide();
        return;
    }
    int shown = total < FH_ORDER_SHOWN ? total : FH_ORDER_SHOWN;

    int sig[FH_ORDER_SHOWN * 2 + 2] = { 0 };
    sig[0] = total;
    for (int i = 0; i < shown; i++) {
        sig[2 + i * 2] = order[i]->id;
        sig[3 + i * 2] = fh_order_fid(order[i]) ^ (order[i]->data.critter.combat.team << 1);
    }
    if (fh_order_win != -1 && memcmp(sig, fh_order_sig, sizeof(sig)) == 0) {
        return;
    }

    int width = shown * (FH_CELL + FH_CELL_GAP) + FH_CELL_GAP;
    int height = FH_CELL + FH_CELL_GAP * 2;
    if (fh_order_win == -1 || sig[0] != fh_order_sig[0]) {
        fh_order_hide();
        fh_order_win = win_add((screenGetWidth() - width) / 2, 2, width, height, colorTable[0],
            WINDOW_MOVE_ON_TOP | WINDOW_DONT_MOVE_TOP);
        if (fh_order_win == -1) {
            return;
        }
    }
    memcpy(fh_order_sig, sig, sizeof(sig));

    unsigned char* buf = win_get_buf(fh_order_win);
    if (buf == NULL) {
        return;
    }
    buf_fill(buf, width, height, width, colorTable[0]);
    int oldFont = text_curr();
    text_font(101);
    for (int i = 0; i < shown; i++) {
        int x = FH_CELL_GAP + i * (FH_CELL + FH_CELL_GAP);
        int y = FH_CELL_GAP;
        buf_fill(buf + y * width + x, FH_CELL, FH_CELL, width, colorTable[FH_RGB(5, 5, 4)]);
        if (i == shown - 1 && total > shown) {
            char more[8];
            snprintf(more, sizeof(more), "+%d", total - shown + 1);
            text_to_buf(buf + (y + (FH_CELL - text_height()) / 2) * width + x + (FH_CELL - text_width(more)) / 2, more,
                FH_CELL, width, colorTable[FH_RGB(24, 24, 20)]);
            break;
        }
        fh_order_face(buf, width, x + 1, y + 1, FH_CELL - 2, order[i]);
        bool his = order[i] == obj_dude || order[i]->data.critter.combat.team == obj_dude->data.critter.combat.team;
        int edge = his ? (i == 0 ? FH_RGB(8, 31, 8) : FH_RGB(5, 15, 5)) : (i == 0 ? FH_RGB(31, 7, 5) : FH_RGB(17, 4, 3));
        draw_box(buf, width, x, y, x + FH_CELL - 1, y + FH_CELL - 1, colorTable[edge]);
        if (i == 0) {
            // The one on turn: a double edge.
            draw_box(buf, width, x - 1, y - 1, x + FH_CELL, y + FH_CELL, colorTable[edge]);
        }
    }
    text_font(oldFont);
    win_draw(fh_order_win);
    trace_event(TRACE_COMBAT, "tb-order", "n=%d now=%s pid=%d next=%d", total, order[0] == obj_dude ? "DUDE" : "NPC",
        order[0]->pid, order[1]->pid);
}

// --- THE THREE TOGETHER --------------------------------------------------------------------------

static void fight_hud_tick()
{
    if (map_is_loading()) {
        return; // fight_hud_reset has forgotten it all; there is no world to ask
    }
    fh_numbers_tick();
    fh_reach_tick();
    fh_order_tick();
}

void fight_hud_render(Rect* rect, int elevation)
{
    fh_reach_render(rect, elevation);
    fh_numbers_render(rect, elevation);
}

void fight_hud_reset()
{
    fh_number_count = 0;
    fh_reach_on = false;
    fh_reach_painted = false;
    fh_edge_count = 0;
    fh_order_hide();
}

void fight_hud_init()
{
    int numbers = 1;
    config_get_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_HIT_NUMBERS_KEY, &numbers);
    fh_numbers_on = numbers != 0;
    fight_hud_reset();
    add_bk_process(fight_hud_tick, "fight-hud");
}

void fight_hud_set_numbers(bool on)
{
    fh_numbers_on = on;
}

bool fight_hud_get_numbers()
{
    return fh_numbers_on;
}

} // namespace fallout
