#ifndef FALLOUT_GAME_MODS_CLIP_H_
#define FALLOUT_GAME_MODS_CLIP_H_

#include <stddef.h>

namespace fallout {

// The MODS page's little films (his idea 2026-12-15: „k nastavení v pravé části ui animaci, co dané nastavení dělá“):
// a row with one shows, beside it, what its current value does in the game. Recorded from the game itself by the
// self-played tests (`clip`), packed into mods_clip_data.h by .claude/tools/autotest/pack-clips.js. See mods_clip.cc.

// Is there a film for this key ("dodge-1": the row's name and its value)?
bool mods_clip_has(const char* key);
// The size of that film's picture, without the frame round it.
bool mods_clip_size(const char* key, int* width, int* height);
// Its picture as it is now, with a frame, into a window's buffer at x, y. Another key starts that film from the top.
void mods_clip_draw(const char* key, unsigned char* buf, int pitch, int x, int y, int frameColor);
// Nothing on screen any more: the next draw starts from the top.
void mods_clip_stop();
// The film on screen moved on a picture: draw again.
bool mods_clip_tick();

} // namespace fallout

#endif /* FALLOUT_GAME_MODS_CLIP_H_ */
