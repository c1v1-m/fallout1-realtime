#ifndef FALLOUT_GAME_DEATH_REWIND_H_
#define FALLOUT_GAME_DEATH_REWIND_H_

namespace fallout {

// MODS "Wild Wasteland" (2026-12-14): every 10th death is a tape of the run, rewound to the save it started from.
// A joke of a death screen, see death_rewind.cc.

// The save the run starts from: `slot` (0-based) was just loaded or written.
void death_rewind_checkpoint(int slot, const char* why);
// The run is over, whichever way: back to the menu.
void death_rewind_end_run();
// The dude is dead and his death has played. True = rewound, the save is loaded and the game goes on.
bool death_rewind_play();

void death_rewind_set_enabled(bool enabled);
bool death_rewind_get_enabled();
// Deaths so far, kept in the cfg (wild_wasteland_deaths) from one evening to the next.
void death_rewind_set_deaths(int count);

} // namespace fallout

#endif /* FALLOUT_GAME_DEATH_REWIND_H_ */
