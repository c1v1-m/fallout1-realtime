#ifndef FALLOUT_GAME_FIGHT_HUD_H_
#define FALLOUT_GAME_FIGHT_HUD_H_

#include "game/object_types.h"
#include "plib/gnw/rect.h"

namespace fallout {

// What a fight shows over the world (2026-12-14, his „Zkusíme to“ / „jj“): the HIT NUMBERS in every fight (MODS
// "Hit numbers"), and in a turn-based one how far his AP reach on his turn and the strip of who is next.

// Reads the cfg and starts the tick (combat_rt_init).
void fight_hud_init();

// Forgets everything drawn: the map is being left or loaded.
void fight_hud_reset();

// A blow landed on `victim`: combat.cc, before the damage is taken. 0 = the armour stopped it.
void fight_hud_note_hit(Object* victim, int damage, bool hit, bool critical);

// The tile overlay's part (combat_rt's rt_world_overlay).
void fight_hud_render(Rect* rect, int elevation);

// Does a hit number lie over this screen rect now? The use prompt gives way to it (his "cisla jsou za rukou
// promptu pro loot a neni cislo videt").
bool fight_hud_number_over(const Rect* r);

void fight_hud_set_numbers(bool on);
bool fight_hud_get_numbers();

} // namespace fallout

#endif /* FALLOUT_GAME_FIGHT_HUD_H_ */
