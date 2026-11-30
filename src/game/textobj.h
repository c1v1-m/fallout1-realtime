#ifndef FALLOUT_GAME_TEXTOBJ_H_
#define FALLOUT_GAME_TEXTOBJ_H_

#include "game/object_types.h"
#include "plib/gnw/rect.h"

namespace fallout {

int text_object_init(unsigned char* windowBuffer, int width, int height);
int text_object_reset();
void text_object_exit();
void text_object_disable();
void text_object_enable();
int text_object_is_enabled();
void text_object_set_base_delay(double value);
unsigned int text_object_get_base_delay();
void text_object_set_line_delay(double value);
unsigned int text_object_get_line_delay();
int text_object_create(Object* object, char* string, int font, int color, int a5, Rect* rect);
void text_object_render(Rect* rect);
int text_object_count();
void text_object_remove(Object* object);

// One floating line as text_object_render draws it, for a view that draws the map itself (F8): its
// picture (index 0 transparent), the hex it was said on and its offset from that hex's top-left on
// the screen; unbounded = no speaker (it stands where the screen had it). -1 past the last one.
int text_object_get(int index, const unsigned char** data, int* width, int* height, int* tile, int* sx, int* sy, bool* unbounded);

} // namespace fallout

#endif /* FALLOUT_GAME_TEXTOBJ_H_ */
