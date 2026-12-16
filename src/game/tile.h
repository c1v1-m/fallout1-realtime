#ifndef FALLOUT_GAME_TILE_H_
#define FALLOUT_GAME_TILE_H_

#include "game/map.h"
#include "game/object_types.h"
#include "plib/gnw/rect.h"

namespace fallout {

#define TILE_SET_CENTER_REFRESH_WINDOW 0x01
#define TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS 0x02

typedef void(TileWindowRefreshProc)(Rect* rect);
typedef void(TileWindowRefreshElevationProc)(Rect* rect, int elevation);

extern int off_tile[2][6];

extern int tile_center_tile;

int tile_init(TileData** a1, int squareGridWidth, int squareGridHeight, int hexGridWidth, int hexGridHeight, unsigned char* buf, int windowWidth, int windowHeight, int windowPitch, TileWindowRefreshProc* windowRefreshProc);
void tile_set_border(int windowWidth, int windowHeight, int hexGridWidth, int hexGridHeight);
void tile_reset();
void tile_exit();
void tile_disable_refresh();
void tile_enable_refresh();
void tile_refresh_rect(Rect* rect, int elevation);
void tile_refresh_display();
// Frame-pacing meter: redraws since the last call (count, pixels, ms), then zeroed.
void tile_take_refresh_stats(int* count, long long* pixels, double* ms);
int tile_take_full_refreshes();
int tile_set_center(int tile, int flags);
int tile_set_center_offset(int tile, int flags, int offsetX, int offsetY);
// map_scroll: undo a scroll step the HRP map edge stopped (see tile_edge_clamp_view).
void tile_view_save();
void tile_view_restore();
void tile_toggle_roof(int a1);
int tile_roof_visible();
// Debug overlay: draw a red ring at the given hex-tile radius around obj_dude (0 = off)
// to visualize a tile distance in-world. See tile_render_debug_ring.
void tile_debug_ring_set(int radius);

// Something drawn over the world after it is composited, clipped to the rect being refreshed (combat_rt's
// bullet tracers). The callback draws with tile_overlay_line; call tile_refresh_rect to move it.
typedef void (*TileOverlayFn)(Rect* rect, int elevation);
void tile_set_overlay(TileOverlayFn fn);
void tile_overlay_line(Rect* clip, int x0, int y0, int x1, int y1, int color);

// One pixel of a 15-bit colour laid over what is already there, alpha 0..256 (256 = solid): a see-through
// tracer (2026-12-16). The palette's nearest colour to the mix.
void tile_overlay_blend(Rect* clip, int x, int y, int rgb, int alpha);
int tile_debug_ring_get();

int tile_coord(int tile, int* x, int* y, int elevation);
int tile_num(int x, int y, int elevation, bool ignoreBounds = false);
int tile_dist(int a1, int a2);
bool tile_in_front_of(int tile1, int tile2);
bool tile_to_right_of(int tile1, int tile2);
int tile_num_in_direction(int tile, int rotation, int distance);
int tile_dir(int a1, int a2);
int tile_num_beyond(int from, int to, int distance);
void tile_enable_scroll_blocking();
void tile_disable_scroll_blocking();
bool tile_get_scroll_blocking();
void tile_enable_scroll_limiting();
void tile_disable_scroll_limiting();
bool tile_get_scroll_limiting();
int square_coord(int squareTile, int* coordX, int* coordY, int elevation);
int square_coord_roof(int squareTile, int* screenX, int* screenY, int elevation);
int square_num(int screenX, int screenY, int elevation);
int square_num_roof(int screenX, int screenY, int elevation);
void square_xy(int screenX, int screenY, int elevation, int* coordX, int* coordY);
void square_xy_roof(int screenX, int screenY, int elevation, int* coordX, int* coordY);
void square_render_roof(Rect* rect, int elevation);
void tile_fill_roof(int x, int y, int elevation, bool on);
void square_render_floor(Rect* rect, int elevation);
bool square_roof_intersect(int x, int y, int elevation);
void grid_toggle();
void grid_on();
void grid_off();
int get_grid_flag();
void grid_render(Rect* rect, int elevation);
void grid_draw(int tile, int elevation);
void draw_grid(int tile, int elevation, Rect* rect);
void floor_draw(int fid, int x, int y, Rect* rect);
int tile_make_line(int currentCenterTile, int newCenterTile, int* tiles, int tilesCapacity);
int tile_scroll_to(int tile, int flags);

void tile_update_bounds_base();
void tile_update_bounds_rect();
int tile_inside_bound(Rect* rect);
bool tile_point_inside_bound(int x, int y);
void bounds_render(Rect* rect, int elevation);

} // namespace fallout

#endif /* FALLOUT_GAME_TILE_H_ */
