#include "game/death_rewind.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <algorithm>
#include <vector>

#include <SDL.h>

#include "game/config.h"
#include "game/critter.h"
#include "game/display.h"
#include "game/game.h"
#include "game/game_trace.h"
#include "game/gamepad_ui.h"
#include "game/gconfig.h"
#include "game/gmouse.h"
#include "game/loadsave.h"
#include "game/map.h"
#include "game/object.h"
#include "plib/color/color.h"
#include "plib/gnw/gnw.h"
#include "plib/gnw/input.h"
#include "plib/gnw/mouse.h"
#include "plib/gnw/svga.h"
#include "plib/gnw/text.h"

#if FALLOUT_RT_GAME == 2
#include <cycle.h>
#else
#include "game/cycle.h"
#endif

namespace fallout {

#if FALLOUT_RT_GAME == 2
#define cycle_is_enabled colorCycleEnabled
#define cycle_disable colorCycleDisable
#define cycle_enable colorCycleEnable
#define mouse_hidden cursorIsHidden
#define mouse_hide mouseHideCursor
#define obj_turn_on objectShow
#define isLoadingGame _isLoadingGame
#define gmouse_3d_is_on gameMouseObjectsIsVisible
#define gmouse_3d_off gameMouseObjectsHide
#endif

// --- THE REWIND -----------------------------------------------------------------------------------------------
//
// His idea of 2026-10-20, by his word of 2026-12-14 „jen takovej funny deathscreen, třeba při 10“: the death plays
// out, and every 10th time the run goes backwards on the screen like a tape, 1.25x, or 2x while X is held („jako
// v arcade“), B skips. It ends where CONTINUE would have taken him: the save loads. Off unless he turns it on.
//
// WHAT IS RECORDED: the finished 8-bit picture with its palette, at half resolution („VHS styl“), 15 a second, from
// the load (or the save) on -- only in a run whose death would be a tenth one, so it costs nothing the other nine
// times. The pause menu, the inventory and other modal screens are left out, so the tape has no
// dead air. Out of room (REWIND_MAX_BYTES), every other picture goes and the rate halves: a long run stays whole.

#define REWIND_SAMPLE_MS 66
#define REWIND_MAX_BYTES (240u * 1024u * 1024u) // ~2300 pictures of 853x480: 2.5 minutes at the full rate
#define REWIND_DEATHS 10
#define REWIND_HOLD_MS 800 // the last picture stands this long before the tape runs
#define REWIND_SPEED 1.25
#define REWIND_SPEED_FAST 2.0

typedef struct RewindFrame {
    double at; // ms of play since the save
    unsigned char* data; // the palette (256 SDL_Color), then width * height pixels
} RewindFrame;

static bool rewind_enabled = false; // MODS "Wild Wasteland", cfg wild_wasteland: off until he says otherwise

static int rewind_slot = -1; // the save the run started from
static int rewind_deaths = 0; // cfg wild_wasteland_deaths; counted while the row is on
static bool rewind_running = false; // a run is on, not the menu
static bool rewind_playing = false;

static std::vector<RewindFrame> rewind_frames;
static int rewind_width = 0; // of a recorded picture
static int rewind_height = 0;
static double rewind_time = 0.0;
static double rewind_interval = REWIND_SAMPLE_MS;
static Uint32 rewind_last_tick = 0;

static void rewind_clear()
{
    for (RewindFrame& frame : rewind_frames) {
        free(frame.data);
    }
    rewind_frames.clear();
    rewind_time = 0.0;
    rewind_interval = REWIND_SAMPLE_MS;
    rewind_last_tick = 0;
}

// The next death is a tenth one: the only run that is recorded.
static bool rewind_due()
{
    return rewind_enabled && rewind_slot != -1 && rewind_deaths % REWIND_DEATHS == REWIND_DEATHS - 1;
}

// Every other picture out, at half the rate from here on.
static void rewind_thin()
{
    size_t kept = 0;
    for (size_t i = 0; i < rewind_frames.size(); i++) {
        if ((i & 1) == 0) {
            rewind_frames[kept++] = rewind_frames[i];
        } else {
            free(rewind_frames[i].data);
        }
    }
    rewind_frames.resize(kept);
    rewind_interval *= 2.0;
    trace_event(TRACE_STATE, "rewind-thin", "frames=%d interval=%.0f run=%.1fs", (int)kept, rewind_interval,
        rewind_time / 1000.0);
}

// From renderPresent, before the picture goes up: every present of the game, the turn-based fight's loop and the
// world map's included.
static void rewind_record()
{
    if (!rewind_running || rewind_playing || !rewind_due() || gSdlSurface == NULL
        || gSdlSurface->format->palette == NULL || obj_dude == NULL || isLoadingGame() || gamepad_ui_menu_active()) {
        rewind_last_tick = 0;
        return;
    }

    Uint32 now = SDL_GetTicks();
    if (rewind_last_tick != 0) {
        rewind_time += std::min<Uint32>(now - rewind_last_tick, 250);
    }
    rewind_last_tick = now;
    if (!rewind_frames.empty() && rewind_time - rewind_frames.back().at < rewind_interval) {
        return;
    }

    int width = gSdlSurface->w / 2;
    int height = gSdlSurface->h / 2;
    if (width != rewind_width || height != rewind_height) {
        double at = rewind_time;
        rewind_clear();
        rewind_time = at;
        rewind_last_tick = now;
        rewind_width = width;
        rewind_height = height;
    }

    size_t paletteSize = sizeof(SDL_Color) * 256;
    size_t size = paletteSize + (size_t)width * height;
    if ((rewind_frames.size() + 1) * size > REWIND_MAX_BYTES) {
        rewind_thin();
    }
    unsigned char* data = (unsigned char*)malloc(size);
    if (data == NULL) {
        rewind_thin();
        return;
    }

    memcpy(data, gSdlSurface->format->palette->colors, paletteSize);
    unsigned char* dest = data + paletteSize;
    for (int y = 0; y < height; y++) {
        const unsigned char* src = (const unsigned char*)gSdlSurface->pixels + gSdlSurface->pitch * (y * 2);
        for (int x = 0; x < width; x++) {
            *dest++ = src[x * 2];
        }
    }

    RewindFrame frame;
    frame.at = rewind_time;
    frame.data = data;
    rewind_frames.push_back(frame);
}

void death_rewind_checkpoint(int slot, const char* why)
{
    svga_frame_hook = rewind_record;

    rewind_slot = slot;
    rewind_clear();
    rewind_running = true;
    trace_event(TRACE_STATE, "rewind-checkpoint", "slot=%d why=%s deaths=%d on=%d", slot + 1, why, rewind_deaths,
        rewind_enabled ? 1 : 0);
}

void death_rewind_end_run()
{
    rewind_clear();
    rewind_running = false;
    rewind_slot = -1; // a new game has no save to go back to yet
}

void death_rewind_set_enabled(bool enabled)
{
    rewind_enabled = enabled;
    if (!enabled) {
        rewind_clear();
    }
}

bool death_rewind_get_enabled()
{
    return rewind_enabled;
}

void death_rewind_set_deaths(int count)
{
    rewind_deaths = std::max(0, count);
}

// --- PLAYBACK -------------------------------------------------------------------------------------------------

static void rewind_text(const char* text, int x, int y, int color)
{
    unsigned char* pixels = (unsigned char*)gSdlSurface->pixels;
    int pitch = gSdlSurface->pitch;
    if (x < 1 || y < 1 || x + text_width(text) + 2 > gSdlSurface->w || y + text_height() + 2 > gSdlSurface->h) {
        return;
    }
    text_to_buf(pixels + pitch * (y + 1) + x + 1, text, gSdlSurface->w - x - 1, pitch, colorTable[0]);
    text_to_buf(pixels + pitch * y + x, text, gSdlSurface->w - x, pitch, color);
}

static void rewind_draw(const RewindFrame& frame, double played, bool fast)
{
    size_t paletteSize = sizeof(SDL_Color) * 256;
    const unsigned char* src = frame.data + paletteSize;
    int screenWidth = gSdlSurface->w;
    int screenHeight = gSdlSurface->h;

    // A worn tape: one band of lines a little out of place, wandering up the picture.
    int bandHeight = 18;
    int bandTop = rewind_height - (int)(played * 0.09) % (rewind_height + bandHeight);

    for (int y = 0; y < screenHeight; y++) {
        unsigned char* dest = (unsigned char*)gSdlSurface->pixels + gSdlSurface->pitch * y;
        int line = std::min(y / 2, rewind_height - 1);
        int shift = 0;
        if (line >= bandTop && line < bandTop + bandHeight) {
            shift = (line * 7 + (int)(played / 40.0) * 5) % 9 - 4;
        }
        const unsigned char* row = src + (size_t)line * rewind_width;
        for (int x = 0; x < screenWidth; x++) {
            int from = std::max(0, std::min(x / 2 + shift, rewind_width - 1));
            dest[x] = row[from];
        }
    }

    int font = text_curr();
    text_font(101);
    int green = colorTable[992];
    int top = 12;
    // ◄◄, drawn: the fonts have no such sign.
    for (int arrow = 0; arrow < 2; arrow++) {
        for (int column = 0; column < 7; column++) {
            for (int dy = -column; dy <= column; dy++) {
                int px = 14 + arrow * 8 + column;
                int py = top + 6 + dy;
                if (px < screenWidth && py >= 0 && py < screenHeight) {
                    ((unsigned char*)gSdlSurface->pixels)[gSdlSurface->pitch * py + px] = green;
                }
            }
        }
    }
    rewind_text(fast ? "REWIND x2" : "REWIND", 36, top + 7 - text_height() / 2, green);
    const char* keys = "X Faster   B Skip";
    rewind_text(keys, screenWidth - text_width(keys) - 14, top + 7 - text_height() / 2, green);
    text_font(103);
    const char* joke = "BE KIND, REWIND";
    rewind_text(joke, (screenWidth - text_width(joke)) / 2, screenHeight / 8, colorTable[21469]);
    text_font(font);

    SDL_SetPaletteColors(gSdlSurface->format->palette, (const SDL_Color*)frame.data, 0, 256);
    SDL_BlitSurface(gSdlSurface, NULL, gSdlTextureSurface, NULL);
}

// The whole run backwards. False only when the game is being quit.
static bool rewind_run_tape()
{
    if (rewind_frames.empty()) {
        return true;
    }

    rewind_playing = true;
    size_t index = rewind_frames.size() - 1;
    double start = rewind_frames.back().at;
    double at = start;
    double played = 0.0;
    Uint32 last = SDL_GetTicks();
    bool skipped = false;
    bool armed = false; // the button that answered the box is let go first
    trace_event(TRACE_FLOW, "rewind-play", "frames=%d run=%.1fs interval=%.0f", (int)rewind_frames.size(), start / 1000.0,
        rewind_interval);

    while (at > rewind_frames.front().at && game_user_wants_to_quit != 1) {
        int key = get_input();

        SDL_GameController* pad = gamepad_ui_get_controller();
        const Uint8* keys = SDL_GetKeyboardState(NULL);
        bool fast = keys[SDL_SCANCODE_X] != 0
            || (pad != NULL && SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_X) != 0);
        bool skip = key == KEY_ESCAPE || (pad != NULL && SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_B) != 0);
        armed = armed || !skip;
        if (skip && armed) {
            skipped = true;
            break;
        }

        Uint32 now = SDL_GetTicks();
        double step = std::min<Uint32>(now - last, 100);
        last = now;
        played += step;
        if (played > REWIND_HOLD_MS) {
            at -= step * (fast ? REWIND_SPEED_FAST : REWIND_SPEED);
        }
        while (index > 0 && rewind_frames[index].at > at) {
            index--;
        }

        rewind_draw(rewind_frames[index], played, fast);
        renderPresent();

        Uint32 spent = SDL_GetTicks() - now;
        if (spent < 16) {
            SDL_Delay(16 - spent);
        }
    }

    trace_event(TRACE_FLOW, "rewind-done", "played=%.1fs left=%.1fs skipped=%d", played / 1000.0, at / 1000.0,
        skipped ? 1 : 0);
    rewind_playing = false;
    flush_input_buffer();
    return game_user_wants_to_quit != 1;
}

bool death_rewind_play()
{
    if (!rewind_enabled || !rewind_running || rewind_slot == -1) {
        return false;
    }

    bool due = rewind_due();
    rewind_deaths++;
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_WILD_WASTELAND_DEATHS_KEY, rewind_deaths);
    gconfig_save();
    trace_event(TRACE_FLOW, "rewind-death", "slot=%d deaths=%d frames=%d play=%d", rewind_slot + 1, rewind_deaths,
        (int)rewind_frames.size(), due ? 1 : 0);
    if (!due) {
        return false;
    }

    // The world stands still from here to the load: nothing may draw or act behind the tape.
    bool isoWasEnabled = map_disable_bk_processes();
    bool cycleWasEnabled = cycle_is_enabled();
    if (cycleWasEnabled) {
        cycle_disable();
    }
    if (gmouse_3d_is_on()) {
        gmouse_3d_off();
    }
    bool cursorWasHidden = mouse_hidden();
    if (!cursorWasHidden) {
        mouse_hide();
    }

    int slot = rewind_slot;
    SDL_Color colors[256];
    memcpy(colors, gSdlSurface->format->palette->colors, sizeof(colors));
    bool go = rewind_run_tape();

    // Black over everything while the save loads, as CONTINUE has it.
    int cover = win_add(0, 0, screenGetWidth(), screenGetHeight(), colorTable[0], WINDOW_MODAL | WINDOW_MOVE_ON_TOP);
    SDL_SetPaletteColors(gSdlSurface->format->palette, colors, 0, 256);
    SDL_BlitSurface(gSdlSurface, NULL, gSdlTextureSurface, NULL);
    if (cover != -1) {
        win_draw(cover);
    }
    renderPresent();
    rewind_clear();

    int rc = -1;
    if (go) {
        // Dying laid him flat and may have hidden him; the menu undoes that before a load (main_loadgame_new).
        obj_dude->flags &= ~OBJECT_FLAT;
        obj_turn_on(obj_dude, NULL);
        rc = LoadGameSlot(slot);
    }

    if (!cursorWasHidden) {
        mouse_show();
    }
    if (cover != -1) {
        win_delete(cover);
    }
    if (cycleWasEnabled) {
        cycle_enable();
    }
    if (isoWasEnabled) {
        map_enable_bk_processes();
    }

    trace_event(TRACE_FLOW, "rewind-back", "slot=%d rc=%d", slot + 1, rc);
    if (rc != 0) {
        return false;
    }

    char line[] = "That never happened.";
    display_print(line);
    return true;
}

} // namespace fallout
