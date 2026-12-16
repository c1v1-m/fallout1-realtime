#include "game/loadsave.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>
#include <string>
#include <vector>

#include <SDL.h>

#include "game/anim.h"
#include "game/automap.h"
#include "game/bmpdlog.h"
#include "game/combat.h"
#include "game/combatai.h"
#include "game/combat_rt.h" // the per-companion medic opt-out chunk
#include "game/gamepad_ui.h"
#include "game/critter.h"
#include "game/cycle.h"
#include "game/death_rewind.h"
#include "game/display.h"
#include "game/editor.h"
#include "game/game.h"
#include "game/game_trace.h"
#include "game/gconfig.h"
#include "game/gmouse.h"
#include "game/gmovie.h"
#include "game/gsound.h"
#include "game/intface.h"
#include "game/item.h"
#include "game/map.h"
#include "game/object.h"
#include "game/options.h"
#include "game/party.h"
#include "game/perk.h"
#include "game/pipboy.h"
#include "game/proto.h"
#include "game/queue.h"
#include "game/roll.h"
#include "game/scripts.h"
#include "game/skill.h"
#include "game/stat.h"
#include "game/tile.h"
#include "game/trait.h"
#include "game/version.h"
#include "game/wordwrap.h"
#include "game/worldmap.h"
#include "platform_compat.h"
#include "plib/color/color.h"
#include "plib/gnw/button.h"
#include "plib/gnw/debug.h"
#include "plib/gnw/gnw.h"
#include "plib/gnw/grbuf.h"
#include "plib/gnw/input.h"
#include "plib/gnw/winmain.h"
#include "plib/gnw/memory.h"
#include "plib/gnw/mouse.h"
#include "plib/gnw/svga.h"
#include "plib/gnw/text.h"

namespace fallout {

#define LOAD_SAVE_SIGNATURE "FALLOUT SAVE FILE"
#define LOAD_SAVE_DESCRIPTION_LENGTH 30
// ⚠️ BUMPED FROM 27 TO 28 (2026-09-09). The new pair sits SECOND TO LAST, immediately before the
// trailing DummyFunc/EndLoad, so it appends to the end of the file: the last save handler writes
// nothing, so every save ever written ends where intface_save left off. Loading an OLD save
// therefore reaches our loader at EOF, which reports "not in this save" and keeps the defaults --
// see combat_rt_medic_optout_load. A NEW save read by an OLD build stops after intface_load and
// ignores the trailing bytes. Both directions keep working; that is the whole reason for the
// position.
#define LOAD_SAVE_HANDLER_COUNT 28

#define LSGAME_MSG_NAME "LSGAME.MSG"

#define LS_WINDOW_WIDTH 640
#define LS_WINDOW_HEIGHT 480

#define LS_PREVIEW_WIDTH 224
#define LS_PREVIEW_HEIGHT 133
#define LS_PREVIEW_SIZE ((LS_PREVIEW_WIDTH) * (LS_PREVIEW_HEIGHT))

#define LS_COMMENT_WINDOW_X 169
#define LS_COMMENT_WINDOW_Y 116

typedef int LoadGameHandler(DB_FILE* stream);
typedef int SaveGameHandler(DB_FILE* stream);

typedef enum LoadSaveWindowType {
    LOAD_SAVE_WINDOW_TYPE_SAVE_GAME,
    LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_SAVE_SLOT,
    LOAD_SAVE_WINDOW_TYPE_LOAD_GAME,
    LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU,
    LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_LOAD_SLOT,
} LoadSaveWindowType;

typedef enum LoadSaveSlotState {
    SLOT_STATE_EMPTY,
    SLOT_STATE_OCCUPIED,
    SLOT_STATE_ERROR,
    SLOT_STATE_UNSUPPORTED_VERSION,
} LoadSaveSlotState;

typedef enum LoadSaveScrollDirection {
    LOAD_SAVE_SCROLL_DIRECTION_NONE,
    LOAD_SAVE_SCROLL_DIRECTION_UP,
    LOAD_SAVE_SCROLL_DIRECTION_DOWN,
} LoadSaveScrollDirection;

typedef struct LoadSaveSlotData {
    char signature[24];
    short versionMinor;
    short versionMajor;
    // TODO: The type is probably char, but it's read with the same function as
    // reading unsigned chars, which in turn probably result of collapsing
    // reading functions.
    unsigned char versionRelease;
    char characterName[32];
    char description[LOAD_SAVE_DESCRIPTION_LENGTH];
    short fileMonth;
    short fileDay;
    short fileYear;
    int fileTime;
    short gameMonth;
    short gameDay;
    short gameYear;
    int gameTime;
    short elevation;
    short map;
    char fileName[16];
} LoadSaveSlotData;

typedef enum LoadSaveFrm {
    LOAD_SAVE_FRM_BACKGROUND,
    LOAD_SAVE_FRM_BOX,
    LOAD_SAVE_FRM_PREVIEW_COVER,
    LOAD_SAVE_FRM_RED_BUTTON_PRESSED,
    LOAD_SAVE_FRM_RED_BUTTON_NORMAL,
    LOAD_SAVE_FRM_ARROW_DOWN_NORMAL,
    LOAD_SAVE_FRM_ARROW_DOWN_PRESSED,
    LOAD_SAVE_FRM_ARROW_UP_NORMAL,
    LOAD_SAVE_FRM_ARROW_UP_PRESSED,
    LOAD_SAVE_FRM_COUNT,
} LoadSaveFrm;

static int QuickSnapShot();
static int LSGameStart(int windowType);
static int LSGameEnd(int windowType);
static int SaveSlot();
static int LoadSlot(int slot);
static void GetTimeDate(short* day, short* month, short* year, int* hour);
static int SaveHeader(int slot);
static int LoadHeader(int slot);
static int GetSlotList();
static void ShowSlotList(int a1);
static void DrawInfoBox(int a1);
static int LoadTumbSlot(int a1);
static int GetComment(int a1);
static int get_input_str2(int win, int doneKeyCode, int cancelKeyCode, char* description, int maxLength, int x, int y, int textColor, int backgroundColor, int flags);
static int DummyFunc(DB_FILE* stream);
static int PrepLoad(DB_FILE* stream);
static int EndLoad(DB_FILE* stream);
static int GameMap2Slot(DB_FILE* stream);
static int SlotMap2Game(DB_FILE* stream);
static int mygets(char* dest, DB_FILE* stream);
static int copy_file(const char* a1, const char* a2);
static int SaveBackup();
static int RestoreSave();
static int LoadObjDudeCid(DB_FILE* stream);
static int SaveObjDudeCid(DB_FILE* stream);
static int EraseSave();

// 0x46D930
static const int lsgrphs[LOAD_SAVE_FRM_COUNT] = {
    237, // lsgame.frm - load/save game
    238, // lsgbox.frm - load/save game
    239, // lscover.frm - load/save game
    9, // lilreddn.frm - little red button down
    8, // lilredup.frm - little red button up
    181, // dnarwoff.frm - character editor
    182, // dnarwon.frm - character editor
    199, // uparwoff.frm - character editor
    200, // uparwon.frm - character editor
};

// 0x50595C
static int slot_cursor = 0;
// THE PLAYER'S OWN SLOTS (2026-12-16, his Build 7, 8 and 9): slots 1-5 belong to the automatic saves (Quick save,
// Autosave 1-3, the quest autosave), so a save by hand there is overwritten by the next one. The Save screen opens on
// the slot he last saved to by hand from 6 on, else the first empty one from 6 on, else slot 6; he can still move up.
#define LSG_OWN_SLOT_FIRST 5
static int lsg_last_own_slot = -1;


// Private copies of the red Done/Cancel button art with the gamepad hint letter
// (A / B) baked in, so GNW_button_refresh draws the letter as part of the button
// (drawing onto the window buffer doesn't survive -- the refresh re-blits the
// button over it). Allocated in LSGameStart when a controller is present, freed in
// LSGameEnd. NULL = no hint (mouse/keyboard, or allocation failed).
static unsigned char* ls_done_button_up = NULL;
static unsigned char* ls_cancel_button_up = NULL;

// Gamepad navigation for the load/save slot list. Edge-detected D-pad / left stick
// step the selection one slot at a time; A confirms, B cancels. Returns a keycode
// to inject into the modal loop (as if typed) or -1 when the pad produced no edge.
// gamepad_ui_tick does not run inside these modal loops, so the pad is read directly
// here (same pattern as the world map), which is how the controller drives the
// load/save screen without relying on the (now hidden) cursor.
static int ls_gamepad_keycode()
{
    static bool prevUp = false;
    static bool prevDown = false;
    static bool prevA = false;
    static bool prevB = false;

    SDL_GameController* pad = gamepad_ui_get_controller();
    if (pad == NULL) {
        prevUp = prevDown = prevA = prevB = false;
        return -1;
    }

    SDL_GameControllerUpdate();

    bool upNow = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_UP) != 0
        || SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) < -16000;
    bool downNow = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_DPAD_DOWN) != 0
        || SDL_GameControllerGetAxis(pad, SDL_CONTROLLER_AXIS_LEFTY) > 16000;
    bool aNow = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_A) != 0;
    bool bNow = SDL_GameControllerGetButton(pad, SDL_CONTROLLER_BUTTON_B) != 0;

    // ⚠️ A CONFIRMATION BOX JUST RAN ITS OWN INPUT LOOP -- our edges describe the world from before
    // it, so adopt the live state and emit nothing this poll.
    //
    // Without this, answering the "overwrite this save?" box with B closed the WHOLE save screen:
    // the box consumed that B as its "no", returned, and the same still-held B rose-edged here as
    // ESCAPE. His report: pressing B did not cancel, it dropped the entire menu -- and the question
    // was still waiting the next time he opened the screen, because nothing had actually been saved.
    static unsigned int lastEpoch = 0;
    unsigned int epoch = gamepad_ui_input_epoch();
    if (epoch != lastEpoch) {
        lastEpoch = epoch;
        prevUp = upNow;
        prevDown = downNow;
        prevA = aNow;
        prevB = bNow;
        return -1;
    }

    // A -> Enter, B -> Escape: the slot loops map KEY_RETURN to their confirm (500)
    // and handle KEY_ESCAPE as cancel, and the save-description text-entry loop
    // (get_input_str2) checks KEY_RETURN / KEY_ESCAPE directly -- so one helper drives
    // confirm/cancel in every load/save sub-loop.
    int keyCode = -1;
    if (upNow && !prevUp) {
        keyCode = KEY_ARROW_UP;
    } else if (downNow && !prevDown) {
        keyCode = KEY_ARROW_DOWN;
    } else if (aNow && !prevA) {
        keyCode = KEY_RETURN;
    } else if (bNow && !prevB) {
        keyCode = KEY_ESCAPE;
    }

    prevUp = upNow;
    prevDown = downNow;
    prevA = aNow;
    prevB = bNow;

    return keyCode;
}

// Auto-hide the load/save cursor for a console feel when a controller is present:
// it starts hidden and only reappears while the right stick (or the real mouse) is
// actively moving it, then fades back out after LS_CURSOR_IDLE_MS of no movement.
// Uses the blank MOUSE_CURSOR_NONE shape rather than mouse_hide(), which would gate
// the mouse_info hook off and stop the right stick from ever revealing it again.
// Slot navigation runs separately (ls_gamepad_keycode), so the hidden cursor costs
// nothing; without a controller the cursor stays always-on (mouse/keyboard use).
#define LS_CURSOR_IDLE_MS 2000

static void ls_tick_cursor(bool* shown, int* lastX, int* lastY, unsigned int* lastMove)
{
    int x;
    int y;
    mouse_get_position(&x, &y);

    if (x != *lastX || y != *lastY) {
        *lastMove = get_time();
        if (!*shown) {
            gmouse_set_cursor(MOUSE_CURSOR_ARROW);
            *shown = true;
        }
    } else if (*shown && elapsed_time(*lastMove) >= LS_CURSOR_IDLE_MS) {
        gmouse_set_cursor(MOUSE_CURSOR_NONE);
        *shown = false;
    }

    *lastX = x;
    *lastY = y;
}

// 0x505960
static bool quick_done = false;

// 0x505964
static bool bk_enable = false;

// 0x505968
static int map_backup_count = -1;

// 0x50596C
static int automap_db_flag = 0;

// 0x505970
static char* patches = NULL;

// 0x505974
static char emgpath[] = "\\FALLOUT\\CD\\DATA\\SAVEGAME";

// 0x505990
static SaveGameHandler* master_save_list[LOAD_SAVE_HANDLER_COUNT] = {
    DummyFunc,
    SaveObjDudeCid,
    scr_game_save,
    GameMap2Slot,
    scr_game_save,
    obj_save_dude,
    critter_save,
    critter_kill_count_save,
    skill_save,
    roll_save,
    perk_save,
    combat_save,
    combat_ai_save,
    stat_save,
    item_save,
    queue_save,
    trait_save,
    automap_save,
    save_options,
    editor_save,
    save_world_map,
    save_pipboy,
    gmovie_save,
    skill_use_slot_save,
    partyMemberSave,
    intface_save,
    combat_rt_medic_optout_save,
    DummyFunc,
};

// 0x5059FC
static LoadGameHandler* master_load_list[LOAD_SAVE_HANDLER_COUNT] = {
    PrepLoad,
    LoadObjDudeCid,
    scr_game_load,
    SlotMap2Game,
    scr_game_load2,
    obj_load_dude,
    critter_load,
    critter_kill_count_load,
    skill_load,
    roll_load,
    perk_load,
    combat_load,
    combat_ai_load,
    stat_load,
    item_load,
    queue_load,
    trait_load,
    automap_load,
    load_options,
    editor_load,
    load_world_map,
    load_pipboy,
    gmovie_load,
    skill_use_slot_load,
    partyMemberLoad,
    intface_load,
    combat_rt_medic_optout_load,
    EndLoad,
};

// 0x505A68
static int loadingGame = 0;

// 0x612260
static Size ginfo[LOAD_SAVE_FRM_COUNT];

// lsgame.msg
//
// 0x6122A8
static MessageList lsgame_msgfl;

// 0x6122B0
static LoadSaveSlotData LSData[10];

// 0x612800
static int LSstatus[10];

static int lsg_own_slot_pick()
{
    if (lsg_last_own_slot >= LSG_OWN_SLOT_FIRST && lsg_last_own_slot < 10) {
        return lsg_last_own_slot;
    }
    for (int i = LSG_OWN_SLOT_FIRST; i < 10; i++) {
        if (LSstatus[i] == SLOT_STATE_EMPTY) {
            return i;
        }
    }
    return LSG_OWN_SLOT_FIRST;
}

// 0x612828
static unsigned char* thumbnail_image[2];

// 0x612D44
static MessageListItem lsgmesg;

// 0x612D54
static int dbleclkcntr;

// 0x612D58
static int lsgwin;

// 0x612D5C
static unsigned char* lsbmp[LOAD_SAVE_FRM_COUNT];

// 0x612D80
static unsigned char* snapshot;

// 0x612830
static char str2[COMPAT_MAX_PATH];

// 0x612934
static char str0[COMPAT_MAX_PATH];

// 0x612A38
static char str1[COMPAT_MAX_PATH];

// 0x612B3C
static char str[COMPAT_MAX_PATH];

// 0x612DB0
static unsigned char* lsgbuf;

// 0x612C40
static char gmpath[COMPAT_MAX_PATH];

// 0x612D50
static DB_FILE* flptr;

// 0x612D84
static int ls_error_code;

// 0x612D88
static int fontsave;

// 0x612D8C
static CacheEntry* grphkey[LOAD_SAVE_FRM_COUNT];

// 0x46D954
void InitLoadSave()
{
    quick_done = false;
    slot_cursor = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        debug_printf("\nLOADSAVE: Error reading patches config variable! Using default.\n");
        patches = emgpath;
    }

    MapDirErase("MAPS\\", "SAV");
}

// 0x46D9B0
void ResetLoadSave()
{
    MapDirErase("MAPS\\", "SAV");
}

// Headless save to an explicit slot (0-based) with a fixed description, no UI. Mirrors
// the non-interactive body of SaveGame()'s quick-save path. Used by autosave (on location
// change / quest completion) and the gamepad quick-save combo. Returns 1 on success, -1 on
// failure. SaveHeader fills the character name / date / map from the live game state, so we
// only need to point slot_cursor at the slot and set its description label.
int SaveGameSlot(int slot, const char* description)
{
    if (GNW95_editor_app) {
        return -1; // the 3D editor program never writes a save
    }
    if (slot < 0 || slot > 9) {
        return -1;
    }

    // ⚠️ NEVER SAVE A DEAD OR UNCONSCIOUS DUDE. main_game_loop ends the game the moment
    // combat.results carries DAM_DEAD or DAM_KNOCKED_OUT -- that check is VANILLA (being knocked
    // out IS game over for the player in Fallout 1). The flag is part of the saved state, so a
    // save taken in that moment can never be loaded: every load drops straight into the death
    // scene and back to the menu.
    //
    // Vanilla could not hit this because it has no headless saves -- the auto/quick save scheme
    // is ours, and it fires on quest and location changes without asking whether the player is
    // still on his feet. It produced exactly that unloadable save (SLOT05 "Autosave: Quest",
    // 2026-08-29), and CONTINUE then picked it as the newest every single time: menu -> death
    // screen -> menu, with no way forward.
    if (obj_dude != NULL
        && (obj_dude->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT)) != 0) {
        debug_printf("\nLOADSAVE: refusing to save a dead/unconscious dude (slot %d)\n", slot);
        return -1;
    }

    ls_error_code = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        patches = emgpath;
    }

    slot_cursor = slot;

    // Pull any existing header (mirrors the quick path), then stamp our own label.
    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    strcat(gmpath, "SAVE.DAT");
    flptr = db_fopen(gmpath, "rb");
    if (flptr != NULL) {
        LoadHeader(slot_cursor);
        db_fclose(flptr);
    }

    strncpy(LSData[slot_cursor].description, description != NULL ? description : "", LOAD_SAVE_DESCRIPTION_LENGTH - 1);
    LSData[slot_cursor].description[LOAD_SAVE_DESCRIPTION_LENGTH - 1] = '\0';

    thumbnail_image[1] = NULL;
    int rc = QuickSnapShot();
    if (rc == 1) {
        // ⚠️ NOT VANILLA'S QUICK PATH HERE (2026-11-08). There a failed SaveSlot leaves the snapshot's 1
        // standing, so a save that wrote nothing still "succeeds" (and F6 says so). Nobody read this
        // answer until the quick save began to print vanilla's success line on it. 0 = written, -1 = not.
        rc = SaveSlot();
    }

    if (thumbnail_image[1] != NULL) {
        mem_free(snapshot);
    }

    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    // The line Fallout 2 Realtime traces here. A failed save shows no message (the quick save only
    // buzzes), so this is where a trace tells which way it went.
    trace_event(TRACE_STATE, "save-slot", "slot=%d desc=%s rc=%d", slot + 1, description != NULL ? description : "", rc);
    return rc != -1 ? 1 : -1;
}


// --- A SLOT THAT STEAM CLOUD DELIVERED WHOLE, OR NOT (from Fallout 2 Realtime 53b6c61, 2026-12-14) -------------
//
// Steam Cloud syncs SAVEGAME between his PC and his Deck, and a slot is ~40 files. Steam commits an upload in lots
// of 100 files at most, and another device that syncs between two lots gets a new SAVE.DAT with old maps: in
// Fallout 2 that lost him a companion for good („Vic se ztratil“). Here such a slot did not even load when a
// companion was missing from the old map (partyMemberLoad).
//
// Two answers, and a third in party.cc (every companion whole in SAVE.DAT):
//  1. FEWER FILES CHANGE. Vanilla writes every map of the slot anew on every save, and Steam uploads anything with
//     a new mtime. After a successful save an unchanged map gets its old file back (same bytes, same mtime), so a
//     save is a handful of files: one lot (lsgKeepUnchangedMaps).
//  2. A TORN SLOT IS SEEN. SAVE.DAT ends with a list of the slot's other files, each with its size and CRC-32 -- a
//     trailer behind everything any loader reads, so an older build never sees it. Before a load the files are
//     checked against it (lsgSlotIntegrity): Continue does not take a torn slot, the load screen asks first. A
//     save written before this has no list and is taken as it is.
#define LS_MANIFEST_TAG 0x52544D46 // 'RTMF'
#define LS_MANIFEST_VERSION 1
#define LS_MANIFEST_MAX_FILES 1024
// A file this save wrote but cannot find any more: listed with a size no file has, so the slot reads torn.
#define LS_MANIFEST_MISSING 0xFFFFFFFFu

typedef struct LsManifestEntry {
    std::string name;
    unsigned int size;
    unsigned int crc;
} LsManifestEntry;

// The slot's files written by this save, relative to its folder (filled by GameMap2Slot).
static std::vector<std::string> gLsSlotFiles;

// ⚠️ KEEP A FILE ONLY WHERE THE CLOUD HAS IT (review 2026-11-04). "The new bytes equal the old file" is not
// enough: a slot loaded TORN holds the other device's stale maps, and keeping them (old mtime, never uploaded)
// would leave that device torn for good. A file is kept only when the slot's previous SAVE.DAT -- SAVE.BAK while
// this save runs -- lists it with exactly these bytes: then the previous save wrote it and it went up with that
// save. Upper-cased names; read at the start of GameMap2Slot.
static std::vector<LsManifestEntry> gLsOldManifest;

static void lsgSlotDir(int slot, char* dest, size_t size)
{
    snprintf(dest, size, "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot + 1);
}

static std::string lsgUpper(const std::string& s)
{
    std::string out = s;
    for (char& c : out) {
        c = (char)toupper((unsigned char)c);
    }
    return out;
}

// CRC-32, the same as zlib's (Fallout 1 carries no zlib): start from 0xFFFFFFFF, invert at the end.
static unsigned int lsgCrc32(unsigned int crc, const unsigned char* buf, size_t length)
{
    static unsigned int table[256];
    if (table[1] == 0) {
        for (unsigned int i = 0; i < 256; i++) {
            unsigned int c = i;
            for (int k = 0; k < 8; k++) {
                c = (c & 1) != 0 ? 0xEDB88320u ^ (c >> 1) : c >> 1;
            }
            table[i] = c;
        }
    }
    for (size_t i = 0; i < length; i++) {
        crc = table[(crc ^ buf[i]) & 0xFF] ^ (crc >> 8);
    }
    return crc;
}

static bool lsgFileCrc(const char* path, unsigned int* sizeOut, unsigned int* crcOut)
{
    FILE* f = compat_fopen(path, "rb");
    if (f == NULL) {
        return false;
    }
    unsigned int crc = 0xFFFFFFFFu;
    unsigned int total = 0;
    unsigned char buf[16384];
    size_t n;
    while ((n = fread(buf, 1, sizeof(buf), f)) > 0) {
        crc = lsgCrc32(crc, buf, n);
        total += (unsigned int)n;
    }
    fclose(f);
    *sizeOut = total;
    *crcOut = ~crc;
    return true;
}

static bool lsgFilesEqual(const char* a, const char* b)
{
    FILE* fa = compat_fopen(a, "rb");
    if (fa == NULL) {
        return false;
    }
    FILE* fb = compat_fopen(b, "rb");
    if (fb == NULL) {
        fclose(fa);
        return false;
    }
    bool equal = true;
    unsigned char ba[8192];
    unsigned char bb[8192];
    while (equal) {
        size_t na = fread(ba, 1, sizeof(ba), fa);
        size_t nb = fread(bb, 1, sizeof(bb), fb);
        if (na != nb || memcmp(ba, bb, na) != 0) {
            equal = false;
        } else if (na == 0) {
            break;
        }
    }
    fclose(fa);
    fclose(fb);
    return equal;
}

// `src` over `dst` in ONE step (review 2026-11-04: two renames left a moment with no file at all).
static bool lsgReplaceFile(const char* src, const char* dst)
{
    return compat_replace_file(src, dst) == 0;
}

static unsigned int lsgGetU32(const unsigned char* p)
{
    return ((unsigned int)p[0] << 24) | ((unsigned int)p[1] << 16) | ((unsigned int)p[2] << 8) | (unsigned int)p[3];
}

static void lsgPutU32(std::vector<unsigned char>& out, unsigned int value)
{
    out.push_back((unsigned char)(value >> 24));
    out.push_back((unsigned char)(value >> 16));
    out.push_back((unsigned char)(value >> 8));
    out.push_back((unsigned char)value);
}

// The list at the end of a SAVE.DAT (or SAVE.BAK). False when it has none, or it does not add up.
static bool lsgReadManifest(const char* savePath, std::vector<LsManifestEntry>& out)
{
    out.clear();

    FILE* f = compat_fopen(savePath, "rb");
    if (f == NULL) {
        return false;
    }

    std::vector<unsigned char> payload;
    unsigned char footer[8];
    bool read = fseek(f, -8, SEEK_END) == 0 && fread(footer, 1, 8, f) == 8 && lsgGetU32(footer + 4) == LS_MANIFEST_TAG;
    if (read) {
        unsigned int length = lsgGetU32(footer);
        read = length >= 8 && length < 1024 * 1024 && fseek(f, -(long)(8 + length), SEEK_END) == 0;
        if (read) {
            payload.resize(length);
            read = fread(payload.data(), 1, length, f) == length;
        }
    }
    fclose(f);
    if (!read || lsgGetU32(payload.data()) != LS_MANIFEST_VERSION) {
        return false;
    }

    unsigned int count = lsgGetU32(payload.data() + 4);
    if (count > LS_MANIFEST_MAX_FILES) {
        return false;
    }
    size_t at = 8;
    for (unsigned int i = 0; i < count; i++) {
        if (at + 1 > payload.size()) {
            out.clear();
            return false;
        }
        size_t nameLen = payload[at];
        if (nameLen == 0 || at + 1 + nameLen + 8 > payload.size()) {
            out.clear();
            return false;
        }
        LsManifestEntry entry;
        entry.name.assign((const char*)payload.data() + at + 1, nameLen);
        entry.size = lsgGetU32(payload.data() + at + 1 + nameLen);
        entry.crc = lsgGetU32(payload.data() + at + 1 + nameLen + 4);
        at += 1 + nameLen + 8;
        out.push_back(entry);
    }
    return true;
}

// The previous save's list (SAVE.BAK), for the keep rule above.
static void lsgLoadOldManifest(int slot)
{
    char dir[COMPAT_MAX_PATH];
    lsgSlotDir(slot, dir, sizeof(dir));
    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s", dir, "SAVE.BAK");
    lsgReadManifest(path, gLsOldManifest);
    for (LsManifestEntry& entry : gLsOldManifest) {
        entry.name = lsgUpper(entry.name);
    }
}

// Does the previous save's list have `name` with exactly the bytes of `path`?
static bool lsgOldManifestHas(const std::string& name, const char* path)
{
    std::string upper = lsgUpper(name);
    for (const LsManifestEntry& entry : gLsOldManifest) {
        if (entry.name == upper) {
            unsigned int size;
            unsigned int crc;
            return lsgFileCrc(path, &size, &crc) && size == entry.size && crc == entry.crc;
        }
    }
    return false;
}

// After a SUCCESSFUL save, before the .BAK files go: a map file whose new bytes equal its backup, where the
// previous save listed that backup so, gets the backup back with its old mtime. Done only now because a failed
// save's RestoreSave counts the .BAK files.
static void lsgKeepUnchangedMaps(int slot)
{
    char dir[COMPAT_MAX_PATH];
    lsgSlotDir(slot, dir, sizeof(dir));

    int kept = 0;
    int changed = 0;
    int unlisted = 0;
    for (const std::string& name : gLsSlotFiles) {
        size_t len = name.size();
        if (len < 5 || compat_stricmp(name.c_str() + len - 4, ".SAV") != 0) {
            continue;
        }

        char sav[COMPAT_MAX_PATH];
        char bak[COMPAT_MAX_PATH];
        snprintf(sav, sizeof(sav), "%s%s", dir, name.c_str());
        strmfe(bak, sav, "BAK");

        if (!lsgFilesEqual(sav, bak)) {
            changed++;
            continue;
        }
        if (!lsgOldManifestHas(name, bak)) {
            unlisted++; // same bytes, but not what the last save here wrote: the new file goes up
            continue;
        }
        if (lsgReplaceFile(bak, sav)) {
            kept++;
        }
    }

    trace_event(TRACE_STATE, "save-keep-unchanged", "slot=%d kept=%d changed=%d unlisted=%d", slot + 1, kept, changed, unlisted);
}

// The list, appended to the slot's SAVE.DAT once every other file is final.
static void lsgWriteSlotManifest(int slot)
{
    char dir[COMPAT_MAX_PATH];
    lsgSlotDir(slot, dir, sizeof(dir));

    std::vector<unsigned char> payload;
    lsgPutU32(payload, LS_MANIFEST_VERSION);
    size_t countAt = payload.size();
    lsgPutU32(payload, 0);

    unsigned int count = 0;
    unsigned int missing = 0;
    for (const std::string& name : gLsSlotFiles) {
        if (count >= LS_MANIFEST_MAX_FILES || name.empty() || name.size() > 255) {
            continue;
        }
        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "%s%s", dir, name.c_str());
        unsigned int size;
        unsigned int crc;
        if (!lsgFileCrc(path, &size, &crc)) {
            // This save wrote it and it is gone: listed as no file can be, so the slot never reads whole.
            size = LS_MANIFEST_MISSING;
            crc = LS_MANIFEST_MISSING;
            missing++;
        }
        payload.push_back((unsigned char)name.size());
        payload.insert(payload.end(), name.begin(), name.end());
        lsgPutU32(payload, size);
        lsgPutU32(payload, crc);
        count++;
    }
    payload[countAt] = (unsigned char)(count >> 24);
    payload[countAt + 1] = (unsigned char)(count >> 16);
    payload[countAt + 2] = (unsigned char)(count >> 8);
    payload[countAt + 3] = (unsigned char)count;

    std::vector<unsigned char> footer;
    lsgPutU32(footer, (unsigned int)payload.size());
    lsgPutU32(footer, LS_MANIFEST_TAG);

    char savePath[COMPAT_MAX_PATH];
    snprintf(savePath, sizeof(savePath), "%s%s", dir, "SAVE.DAT");
    FILE* f = compat_fopen(savePath, "ab");
    if (f == NULL) {
        trace_event(TRACE_WARN, "save-manifest", "slot=%d error=open", slot + 1);
        return;
    }
    bool ok = fwrite(payload.data(), 1, payload.size(), f) == payload.size()
        && fwrite(footer.data(), 1, footer.size(), f) == footer.size();
    fclose(f);
    trace_event(ok && missing == 0 ? TRACE_STATE : TRACE_WARN, "save-manifest", "slot=%d files=%u missing=%u ok=%d",
        slot + 1, count, missing, ok ? 1 : 0);
}

enum {
    LS_SLOT_TORN = -1,
    LS_SLOT_UNKNOWN = 0, // no list (an older save, or the list itself unreadable): taken as it is
    LS_SLOT_WHOLE = 1,
};

// Is every file the slot's SAVE.DAT lists there, as it was written? `bad` gets the first one that is not.
static int lsgSlotIntegrity(int slot, char* bad, size_t badSize, int* badCount, int* fileCount)
{
    if (bad != NULL && badSize > 0) {
        bad[0] = '\0';
    }
    *badCount = 0;
    *fileCount = 0;

    char dir[COMPAT_MAX_PATH];
    lsgSlotDir(slot, dir, sizeof(dir));
    char savePath[COMPAT_MAX_PATH];
    snprintf(savePath, sizeof(savePath), "%s%s", dir, "SAVE.DAT");

    std::vector<LsManifestEntry> entries;
    if (!lsgReadManifest(savePath, entries)) {
        return LS_SLOT_UNKNOWN;
    }

    for (const LsManifestEntry& entry : entries) {
        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "%s%s", dir, entry.name.c_str());
        unsigned int size = 0;
        unsigned int crc = 0;
        bool same = lsgFileCrc(path, &size, &crc) && size == entry.size && crc == entry.crc;
        (*fileCount)++;
        if (!same) {
            if (*badCount == 0 && bad != NULL && badSize > 0) {
                snprintf(bad, badSize, "%s", entry.name.c_str());
            }
            (*badCount)++;
        }
    }

    return *badCount > 0 ? LS_SLOT_TORN : LS_SLOT_WHOLE;
}

// The check with its trace line; LS_SLOT_*.
static int lsgCheckSlot(int slot, const char* why)
{
    char bad[COMPAT_MAX_PATH];
    int badCount;
    int fileCount;
    int rc = lsgSlotIntegrity(slot, bad, sizeof(bad), &badCount, &fileCount);
    trace_event(rc == LS_SLOT_TORN ? TRACE_WARN : TRACE_STATE, "slot-check", "slot=%d why=%s result=%s files=%d bad=%d first=%s",
        slot + 1, why, rc == LS_SLOT_TORN ? "torn" : (rc == LS_SLOT_WHOLE ? "whole" : "unknown"), fileCount, badCount,
        bad[0] != '\0' ? bad : "-");
    return rc;
}

// "Load it anyway?" for a torn slot -- or, from Continue, "load <that one> instead?". True = yes. Terse, like
// every line the game adds. Shown over a running game too (F7), so the world stops and the pointer shows, as
// for the quit box (game_quit_with_confirm).
static bool lsgAskLoadTorn(const char* insteadDescription, bool insteadChecked)
{
    bool isoWasEnabled = map_disable_bk_processes();
    bool gameMouseWasVisible = isoWasEnabled && gmouse_3d_is_on();
    if (gameMouseWasVisible) {
        gmouse_3d_off();
    }
    bool cursorWasHidden = mouse_hidden();
    if (cursorWasHidden) {
        mouse_show();
    }
    int oldCursor = gmouse_get_cursor();
    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    char line[96];
    if (insteadDescription != NULL) {
        snprintf(line, sizeof(line), insteadChecked ? "Load the last whole one, %s?" : "Load an older one, %s?",
            insteadDescription[0] != '\0' ? insteadDescription : "no name");
    } else {
        snprintf(line, sizeof(line), "%s", "Load it anyway?");
    }
    const char* body[] = {
        "Steam Cloud has not copied it all.",
        line,
    };
    gsound_play_sfx_file("iisxxxx1");
    bool yes = dialog_out("Save not complete.", body, 2, 169, 116, colorTable[32328], NULL, colorTable[32328],
                   DIALOG_BOX_LARGE | DIALOG_BOX_YES_NO)
        != 0;

    gmouse_set_cursor(oldCursor);
    if (cursorWasHidden) {
        mouse_hide();
    }
    if (gameMouseWasVisible) {
        gmouse_3d_on();
    }
    if (isoWasEnabled) {
        map_enable_bk_processes();
    }
    return yes;
}

// CE: headless "resume the most recent save" -- the read counterpart of SaveGameSlot, written for
// the main menu's CONTINUE button. Picks the newest occupied slot and loads it with no load screen
// in between.
//
// Returns 1 on success, 0 when there is NOTHING to resume (no occupied slot -- the caller decides
// how to say so, since a menu and an in-game caller want different noises), -1 on a real failure.
int LoadGameNewest()
{
    ls_error_code = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        patches = emgpath;
    }

    // ⚠️ GetSlotList is not optional here: it is what fills LSstatus AND, through LoadHeader,
    // LSData[].fileTime. Without it the "which is newest" question has no data to answer from.
    int slotListRc = GetSlotList();
    trace_event(TRACE_FLOW, "continue-enter", "getSlotList=%d", slotListRc); // STRIP with continue-diag
    if (slotListRc == -1) {
        return -1;
    }

    // ⚠️ NEWEST IS DECIDED BY THE FILE'S OWN mtime, NOT BY THE SAVE HEADER. LSData[].fileTime
    // looks like the obvious field and is useless: vanilla fills it in GetTimeDate as
    // `local->tm_hour + local->tm_min` -- hour PLUS minute, not hour*60+minute -- so 23:05 gives
    // 28 while 10:59 gives 69, and it carries no date at all. Sorting on it picked essentially a
    // random slot: the player got SLOT10 when his newest save was the quick save.
    // The vanilla field is left alone because the load screen displays it and old saves carry it.
    int best = -1;
    long long bestTime = 0;
    long long slotTimes[10] = { 0 };
    for (int index = 0; index < 10; index++) {
        // Only OCCUPIED: an empty, corrupt or older-version slot is not something to resume into,
        // and silently loading a different slot than "the newest" would be worse than refusing.
        if (LSstatus[index] != SLOT_STATE_OCCUPIED) {
            continue;
        }

        // `patches` is the real on-disk root (same composition SaveSlot uses), so this is the
        // actual save file, not a db_ path that could resolve into MASTER.DAT.
        char savePath[COMPAT_MAX_PATH];
        snprintf(savePath, sizeof(savePath), "%s\\%s\\%s%.2d\\%s",
            patches, "SAVEGAME", "SLOT", index + 1, "SAVE.DAT");

        long long mtime = compat_file_mtime(savePath);
        trace_event(TRACE_FLOW, "continue-slot", "slot=%d status=%d mtime=%lld path=%s",
            index + 1, LSstatus[index], mtime, savePath); // STRIP with continue-diag
        if (mtime == 0) {
            continue; // cannot be stat-ed -- do not let an unknown age win by accident
        }
        slotTimes[index] = mtime;
        if (best == -1 || mtime > bestTime) {
            best = index;
            bestTime = mtime;
        }
    }

    // TEMP DIAG ("Continue nefunguje", 2026-08-29). Answers, in one line each, the three
    // things guessing cannot separate: did the scan run, what did it see per slot, and what did
    // it pick. STRIP with continue-diag.
    trace_event(TRACE_FLOW, "continue-pick", "best=%d bestTime=%lld patches=%s",
        best, bestTime, patches != NULL ? patches : "(null)");

    if (best == -1) {
        return 0;
    }

    // Not a slot Steam Cloud delivered only in part (see LS_MANIFEST_TAG). The newest torn: say so,
    // and offer the newest checked-whole one by name -- else the newest one with no list to check, said as
    // much -- or, when there is none, this one anyway. No = back to the menu, so the other device can finish its
    // upload first. Newest first, so the search stops at the first that will do.
    if (lsgCheckSlot(best, "continue") == LS_SLOT_TORN) {
        int order[10];
        int orderCount = 0;
        for (int index = 0; index < 10; index++) {
            if (index != best && slotTimes[index] != 0) {
                order[orderCount++] = index;
            }
        }
        std::sort(order, order + orderCount, [&](int a, int b) { return slotTimes[a] > slotTimes[b]; });

        int older = -1;
        int unchecked = -1;
        for (int i = 0; i < orderCount && older == -1; i++) {
            int rc = lsgCheckSlot(order[i], "continue-older");
            if (rc == LS_SLOT_WHOLE) {
                older = order[i];
            } else if (rc == LS_SLOT_UNKNOWN && unchecked == -1) {
                unchecked = order[i];
            }
        }
        bool olderChecked = older != -1;
        if (older == -1) {
            older = unchecked;
        }

        if (!lsgAskLoadTorn(older != -1 ? LSData[older].description : NULL, olderChecked)) {
            trace_event(TRACE_FLOW, "continue-torn", "slot=%d older=%d choice=menu", best + 1, older + 1);
            return 0;
        }
        trace_event(TRACE_FLOW, "continue-torn", "slot=%d older=%d choice=%s", best + 1, older + 1, older != -1 ? "older" : "anyway");
        if (older != -1) {
            best = older;
        }
    }

    slot_cursor = best;

    // The same black cover the quick-load path puts up: LoadSlot tears the map down and rebuilds
    // it, and without something over the screen you watch it happen.
    int windowX = (screenGetWidth() - LS_WINDOW_WIDTH) / 2;
    int windowY = (screenGetHeight() - LS_WINDOW_HEIGHT) / 2;
    int window = win_add(windowX, windowY, LS_WINDOW_WIDTH, LS_WINDOW_HEIGHT, 256,
        WINDOW_MODAL | WINDOW_DONT_MOVE_TOP);
    if (window != -1) {
        unsigned char* windowBuffer = win_get_buf(window);
        buf_fill(windowBuffer, LS_WINDOW_WIDTH, LS_WINDOW_HEIGHT, LS_WINDOW_WIDTH, colorTable[0]);
        win_draw(window);
        renderPresent();
    }

    int rc = LoadSlot(slot_cursor);

    if (window != -1) {
        win_delete(window);
    }

    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    return rc != -1 ? 1 : -1;
}

// One given slot (0-based), with no screen: the self-played tests (autotest `loadslot`) start from a
// copy of the player's own save, so a report is reproduced in HIS state -- map variables, the dude's
// saved combat bits, the party -- not in a scenario's approximation of it.
int LoadGameSlot(int slot)
{
    ls_error_code = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        patches = emgpath;
    }

    if (slot < 0 || slot >= 10 || GetSlotList() == -1 || LSstatus[slot] != SLOT_STATE_OCCUPIED) {
        return -1;
    }

    slot_cursor = slot;
    lsgCheckSlot(slot_cursor, "slot"); // traced only: the tests load what they are told to
    int rc = LoadSlot(slot_cursor);
    gmouse_set_cursor(MOUSE_CURSOR_ARROW);
    return rc;
}

// Save-slot layout for the auto/quick save scheme (0-based; shown as SLOT01.. on the
// load screen). The location autosave is a ROTATING RING of 3 slots so the last three
// visited locations are kept ("Autosave 1/2/3"), not one overwritten slot.
//   slot 0       = quick save        (SLOT01)
//   slots 1..3   = location autosave ring "Autosave 1/2/3" (SLOT02..04)
//   slot 4       = last quest autosave (SLOT05)
#define QUICKSAVE_SLOT 0
#define LOCATION_AUTOSAVE_SLOT_FIRST 1
#define LOCATION_AUTOSAVE_SLOT_COUNT 3
#define QUEST_AUTOSAVE_SLOT 4

// Set when a savegame was just loaded, so the location-change autosave in the main loop
// skips the immediate map change a load causes (else loading would instantly autosave over
// the just-loaded state). Read-and-cleared by LoadSaveConsumeJustLoaded().
static bool ls_just_loaded = false;

bool LoadSaveConsumeJustLoaded()
{
    bool v = ls_just_loaded;
    ls_just_loaded = false;
    return v;
}

// Autosave on entering a new location. Rotates through LOCATION_AUTOSAVE_SLOT_COUNT slots
// (a ring) so the last few locations are preserved instead of one overwritten slot. The
// label matches the slot position so "Autosave 1/2/3" stay stable on the load screen; the
// cursor just picks which one this call overwrites (oldest in rotation). The cursor resets
// per session (starts at Autosave 1), which is fine -- it still keeps the last 3 in a run.
int AutoSaveLocation()
{
    static int locationCursor = 0;

    int slot = LOCATION_AUTOSAVE_SLOT_FIRST + locationCursor;
    char description[32];
    snprintf(description, sizeof(description), "Autosave %d", locationCursor + 1);

    locationCursor = (locationCursor + 1) % LOCATION_AUTOSAVE_SLOT_COUNT;

    return SaveGameSlot(slot, description);
}

// Autosave on quest progress (its own dedicated slot, separate from location).
int AutoSaveQuest()
{
    return SaveGameSlot(QUEST_AUTOSAVE_SLOT, "Autosave: Quest");
}

// Quick save to the dedicated quick-save slot (the pad's START hold). It says how that went: F6's own
// line on success (misc.msg 5), the error buzz when nothing was written -- as Fallout 2 Realtime does.
// Until 2026-11-08 a hold said nothing either way (from the list he got for „napadají tě nějaké QOL a
// maličkosti?“). Printed after the save, so the line is not in the slot's thumbnail.
int QuickSaveGame()
{
    int rc = SaveGameSlot(QUICKSAVE_SLOT, "Quick Save");
    if (rc == 1) {
        MessageListItem messageListItem;
        // Quick save game successfully saved.
        char* msg = getmsg(&misc_message_file, &messageListItem, 5);
        display_print(msg);
    } else {
        gsound_play_sfx_file("iisxxxx1");
    }
    return rc;
}

// 0x46D9C4
int SaveGame(int mode)
{
    if (GNW95_editor_app) {
        return -1; // the 3D editor program never writes a save
    }

    // ⚠️ The same rule as SaveGameSlot, for the save SCREEN and F6: not with the dude dead or out (from
    // Fallout 2 Realtime, „šlo savovat nebo loadovat při death screen“). The flag would be in the save, and
    // every load of it would go straight back to the death scene. 0 = nothing saved, as a cancel.
    if (obj_dude != NULL && (obj_dude->data.critter.combat.results & (DAM_DEAD | DAM_KNOCKED_OUT)) != 0) {
        trace_event(TRACE_WARN, "save-refused", "mode=%d why=dude-down", mode);
        return 0;
    }

    MessageListItem messageListItem;

    ls_error_code = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        debug_printf("\nLOADSAVE: Error reading patches config variable! Using default.\n");
        patches = emgpath;
    }

    if (mode == LOAD_SAVE_MODE_QUICK && quick_done) {
        snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
        strcat(gmpath, "SAVE.DAT");

        flptr = db_fopen(gmpath, "rb");
        if (flptr != NULL) {
            LoadHeader(slot_cursor);
            db_fclose(flptr);
        }

        thumbnail_image[1] = NULL;
        int v6 = QuickSnapShot();
        if (v6 == 1) {
            int v7 = SaveSlot();
            if (v7 != -1) {
                v6 = v7;
            }
        }

        if (thumbnail_image[1] != NULL) {
            mem_free(snapshot);
        }

        gmouse_set_cursor(MOUSE_CURSOR_ARROW);

        if (v6 != -1) {
            return 1;
        }

        if (!message_init(&lsgame_msgfl)) {
            return -1;
        }

        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "%s%s", msg_path, "LSGAME.MSG");
        if (!message_load(&lsgame_msgfl, path)) {
            return -1;
        }

        gsound_play_sfx_file("iisxxxx1");

        // Error saving game!
        strcpy(str0, getmsg(&lsgame_msgfl, &messageListItem, 132));
        // Unable to save game.
        strcpy(str1, getmsg(&lsgame_msgfl, &messageListItem, 133));

        const char* body[] = {
            str1,
        };
        dialog_out(str0, body, 1, 169, 116, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_LARGE);

        message_exit(&lsgame_msgfl);

        return -1;
    }

    quick_done = false;

    int windowType = mode == LOAD_SAVE_MODE_QUICK
        ? LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_SAVE_SLOT
        : LOAD_SAVE_WINDOW_TYPE_SAVE_GAME;
    if (LSGameStart(windowType) == -1) {
        debug_printf("\nLOADSAVE: ** Error loading save game screen data! **\n");
        return -1;
    }

    if (GetSlotList() == -1) {
        win_draw(lsgwin);

        gsound_play_sfx_file("iisxxxx1");

        // Error loading save game list!
        strcpy(str0, getmsg(&lsgame_msgfl, &messageListItem, 106));
        // Save game directory:
        strcpy(str1, getmsg(&lsgame_msgfl, &messageListItem, 107));

        snprintf(str2, sizeof(str2), "\"%s\\\"", "SAVEGAME");

        // TODO: Check.
        strcpy(str2, getmsg(&lsgame_msgfl, &messageListItem, 108));

        const char* body[] = {
            str1,
            str2,
        };
        dialog_out(str0, body, 2, 169, 116, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_LARGE);

        LSGameEnd(0);

        return -1;
    }

    if (mode == LOAD_SAVE_MODE_NORMAL) {
        slot_cursor = lsg_own_slot_pick();
        trace_event(TRACE_FLOW, "save-own-slot", "slot=%d state=%d last=%d", slot_cursor + 1, LSstatus[slot_cursor],
            lsg_last_own_slot + 1);
    }

    switch (LSstatus[slot_cursor]) {
    case SLOT_STATE_EMPTY:
    case SLOT_STATE_ERROR:
    case SLOT_STATE_UNSUPPORTED_VERSION:
        buf_to_buf(thumbnail_image[1],
            LS_PREVIEW_WIDTH,
            LS_PREVIEW_HEIGHT,
            LS_PREVIEW_WIDTH,
            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
            LS_WINDOW_WIDTH);
        break;
    default:
        LoadTumbSlot(slot_cursor);
        buf_to_buf(thumbnail_image[0],
            LS_PREVIEW_WIDTH,
            LS_PREVIEW_HEIGHT,
            LS_PREVIEW_WIDTH,
            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
            LS_WINDOW_WIDTH);
        break;
    }

    ShowSlotList(0);
    DrawInfoBox(slot_cursor);
    win_draw(lsgwin);
    renderPresent();

    dbleclkcntr = 24;

    // Cursor auto-hide (controller only): start hidden, reveal on movement.
    bool lsCursorPad = gamepad_ui_get_controller() != NULL;
    bool lsCursorShown = true;
    int lsCursorX = 0;
    int lsCursorY = 0;
    unsigned int lsCursorMove = get_time();
    if (lsCursorPad) {
        mouse_get_position(&lsCursorX, &lsCursorY);
        gmouse_set_cursor(MOUSE_CURSOR_NONE);
        lsCursorShown = false;
    }

    int rc = -1;
    int doubleClickSlot = -1;
    while (rc == -1) {
        sharedFpsLimiter.mark();

        unsigned int tick = get_time();
        int keyCode = get_input();
        bool selectionChanged = false;
        int scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_NONE;

        convertMouseWheelToArrowKey(&keyCode);

        {
            int padKey = ls_gamepad_keycode();
            if (keyCode == -1 && padKey != -1) {
                keyCode = padKey;
            }
        }

        if (lsCursorPad) {
            ls_tick_cursor(&lsCursorShown, &lsCursorX, &lsCursorY, &lsCursorMove);
        }

        if (keyCode == KEY_ESCAPE || keyCode == 501 || game_user_wants_to_quit != 0) {
            rc = 0;
        } else {
            switch (keyCode) {
            // The ten slots WRAP: up from the first lands on the tenth, down from the tenth on
            // the first. Vanilla clamped, which is fine when you are aiming a mouse at the row
            // you want but wrong on a stick -- reaching slot 10 from slot 1 was nine presses
            // in the only direction the list would move.
            case KEY_ARROW_UP:
                slot_cursor -= 1;
                if (slot_cursor < 0) {
                    slot_cursor = 9;
                }
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_ARROW_DOWN:
                slot_cursor += 1;
                if (slot_cursor > 9) {
                    slot_cursor = 0;
                }
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_HOME:
                slot_cursor = 0;
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_END:
                slot_cursor = 9;
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case 506:
                scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_UP;
                break;
            case 504:
                scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_DOWN;
                break;
            case 502:
                if (1) {
                    int mouseX;
                    int mouseY;
                    mouseGetPositionInWindow(lsgwin, &mouseX, &mouseY);

                    slot_cursor = (mouseY - 79) / (3 * text_height() + 4);
                    if (slot_cursor < 0) {
                        slot_cursor = 0;
                    }
                    if (slot_cursor > 9) {
                        slot_cursor = 9;
                    }

                    selectionChanged = true;

                    if (slot_cursor == doubleClickSlot) {
                        keyCode = 500;
                        gsound_play_sfx_file("ib1p1xx1");
                    }

                    doubleClickSlot = slot_cursor;
                    scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_NONE;
                }
                break;
            case KEY_CTRL_Q:
            case KEY_CTRL_X:
            case KEY_F10:
                game_quit_with_confirm();

                if (game_user_wants_to_quit != 0) {
                    rc = 0;
                }
                break;
            case KEY_PLUS:
            case KEY_EQUAL:
                IncGamma();
                break;
            case KEY_MINUS:
            case KEY_UNDERSCORE:
                DecGamma();
                break;
            case KEY_RETURN:
                keyCode = 500;
                break;
            }
        }

        if (keyCode == 500) {
            if (LSstatus[slot_cursor] == SLOT_STATE_OCCUPIED) {
                rc = 1;
                // Save game already exists, overwrite?
                const char* title = getmsg(&lsgame_msgfl, &lsgmesg, 131);
                if (dialog_out(title, NULL, 0, 169, 131, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_YES_NO) == 0) {
                    rc = -1;
                }
            } else {
                rc = 1;
            }

            selectionChanged = true;
            scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_NONE;
        }

        if (scrollDirection) {
            unsigned int scrollVelocity = 4;
            bool isScrolling = false;
            int scrollCounter = 0;
            do {
                sharedFpsLimiter.mark();

                unsigned int start = get_time();
                scrollCounter += 1;

                if ((!isScrolling && scrollCounter == 1) || (isScrolling && scrollCounter > 14.4)) {
                    isScrolling = true;

                    if (scrollCounter > 14.4) {
                        scrollVelocity += 1;
                        if (scrollVelocity > 24) {
                            scrollVelocity = 24;
                        }
                    }

                    if (scrollDirection == LOAD_SAVE_SCROLL_DIRECTION_UP) {
                        slot_cursor -= 1;
                        if (slot_cursor < 0) {
                            slot_cursor = 0;
                        }
                    } else {
                        slot_cursor += 1;
                        if (slot_cursor > 9) {
                            slot_cursor = 9;
                        }
                    }

                    // TODO: Does not check for unsupported version error like
                    // other switches do.
                    switch (LSstatus[slot_cursor]) {
                    case SLOT_STATE_EMPTY:
                    case SLOT_STATE_ERROR:
                        buf_to_buf(thumbnail_image[1],
                            LS_PREVIEW_WIDTH,
                            LS_PREVIEW_HEIGHT,
                            LS_PREVIEW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                            LS_WINDOW_WIDTH);
                        break;
                    default:
                        LoadTumbSlot(slot_cursor);
                        buf_to_buf(thumbnail_image[0],
                            LS_PREVIEW_WIDTH,
                            LS_PREVIEW_HEIGHT,
                            LS_PREVIEW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                            LS_WINDOW_WIDTH);
                        break;
                    }

                    ShowSlotList(LOAD_SAVE_WINDOW_TYPE_SAVE_GAME);
                    DrawInfoBox(slot_cursor);
                    win_draw(lsgwin);
                }

                if (scrollCounter > 14.4) {
                    while (elapsed_time(start) < 1000 / scrollVelocity) { }
                } else {
                    while (elapsed_time(start) < 1000 / 24) { }
                }

                keyCode = get_input();

                renderPresent();
                sharedFpsLimiter.throttle();
            } while (keyCode != 505 && keyCode != 503);
        } else {
            if (selectionChanged) {
                switch (LSstatus[slot_cursor]) {
                case SLOT_STATE_EMPTY:
                case SLOT_STATE_ERROR:
                case SLOT_STATE_UNSUPPORTED_VERSION:
                    buf_to_buf(thumbnail_image[1],
                        LS_PREVIEW_WIDTH,
                        LS_PREVIEW_HEIGHT,
                        LS_PREVIEW_WIDTH,
                        lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                        LS_WINDOW_WIDTH);
                    break;
                default:
                    LoadTumbSlot(slot_cursor);
                    buf_to_buf(thumbnail_image[0],
                        LS_PREVIEW_WIDTH,
                        LS_PREVIEW_HEIGHT,
                        LS_PREVIEW_WIDTH,
                        lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                        LS_WINDOW_WIDTH);
                    break;
                }

                DrawInfoBox(slot_cursor);
                ShowSlotList(LOAD_SAVE_WINDOW_TYPE_SAVE_GAME);
            }

            win_draw(lsgwin);

            dbleclkcntr -= 1;
            if (dbleclkcntr == 0) {
                dbleclkcntr = 24;
                doubleClickSlot = -1;
            }

            while (elapsed_time(tick) < 1000 / 24) {
            }
        }

        if (rc == 1) {
            if (mode == LOAD_SAVE_MODE_NORMAL && slot_cursor >= LSG_OWN_SLOT_FIRST) {
                lsg_last_own_slot = slot_cursor;
            }
            int v50 = GetComment(slot_cursor);
            if (v50 == -1) {
                gmouse_set_cursor(MOUSE_CURSOR_ARROW);
                gsound_play_sfx_file("iisxxxx1");
                debug_printf("\nLOADSAVE: ** Error getting save file comment **\n");

                // Error saving game!
                strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 132));
                // Unable to save game.
                strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 133));

                const char* body[1] = {
                    str1,
                };
                dialog_out(str0, body, 1, 169, 116, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_LARGE);
                rc = -1;
            } else if (v50 == 0) {
                gmouse_set_cursor(MOUSE_CURSOR_ARROW);
                rc = -1;
            } else if (v50 == 1) {
                if (SaveSlot() == -1) {
                    gmouse_set_cursor(MOUSE_CURSOR_ARROW);
                    gsound_play_sfx_file("iisxxxx1");

                    // Error saving game!
                    strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 132));
                    // Unable to save game.
                    strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 133));

                    rc = -1;

                    const char* body[1] = {
                        str1,
                    };
                    dialog_out(str0, body, 1, 169, 116, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_LARGE);

                    if (GetSlotList() == -1) {
                        win_draw(lsgwin);
                        gsound_play_sfx_file("iisxxxx1");

                        // Error loading save agme list!
                        strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 106));
                        // Save game directory:
                        strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 107));

                        snprintf(str2, sizeof(str2), "\"%s\\\"", "SAVEGAME");

                        char text[260];
                        // Doesn't exist or is corrupted.
                        strcpy(text, getmsg(&lsgame_msgfl, &lsgmesg, 107));

                        const char* body[2] = {
                            str1,
                            str2,
                        };
                        dialog_out(str0, body, 2, 169, 116, colorTable[32328], NULL, colorTable[32328], DIALOG_BOX_LARGE);

                        LSGameEnd(0);

                        return -1;
                    }

                    switch (LSstatus[slot_cursor]) {
                    case SLOT_STATE_EMPTY:
                    case SLOT_STATE_ERROR:
                    case SLOT_STATE_UNSUPPORTED_VERSION:
                        buf_to_buf(thumbnail_image[1],
                            LS_PREVIEW_WIDTH,
                            LS_PREVIEW_HEIGHT,
                            LS_PREVIEW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                            LS_WINDOW_WIDTH);
                        break;
                    default:
                        LoadTumbSlot(slot_cursor);
                        buf_to_buf(thumbnail_image[0],
                            LS_PREVIEW_WIDTH,
                            LS_PREVIEW_HEIGHT,
                            LS_PREVIEW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                            LS_WINDOW_WIDTH);
                        break;
                    }

                    ShowSlotList(LOAD_SAVE_WINDOW_TYPE_SAVE_GAME);
                    DrawInfoBox(slot_cursor);
                    win_draw(lsgwin);
                    dbleclkcntr = 24;
                }
            }
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    LSGameEnd(LOAD_SAVE_WINDOW_TYPE_SAVE_GAME);

    tile_refresh_display();

    if (mode == LOAD_SAVE_MODE_QUICK) {
        if (rc == 1) {
            quick_done = true;
        }
    }

    return rc;
}

// 0x46E6C8
static int QuickSnapShot()
{
    snapshot = (unsigned char*)mem_malloc(LS_PREVIEW_SIZE);
    if (snapshot == NULL) {
        return -1;
    }

    bool gameMouseWasVisible = gmouse_3d_is_on();
    if (gameMouseWasVisible) {
        gmouse_3d_off();
    }

    mouse_hide();
    tile_refresh_display();
    mouse_show();

    if (gameMouseWasVisible) {
        gmouse_3d_on();
    }

    int isoWindowWidth = win_width(display_win);
    int isoWindowHeight = win_height(display_win);
    unsigned char* windowBuf = win_get_buf(display_win)
        + isoWindowWidth * (isoWindowHeight - ORIGINAL_ISO_WINDOW_HEIGHT) / 2
        + (isoWindowWidth - ORIGINAL_ISO_WINDOW_WIDTH) / 2;
    cscale(windowBuf,
        ORIGINAL_ISO_WINDOW_WIDTH,
        ORIGINAL_ISO_WINDOW_HEIGHT,
        isoWindowWidth,
        snapshot,
        LS_PREVIEW_WIDTH,
        LS_PREVIEW_HEIGHT,
        LS_PREVIEW_WIDTH);

    thumbnail_image[1] = snapshot;

    return 1;
}

// 0x46E754
int LoadGame(int mode)
{
    MessageListItem messageListItem;

    const char* body[] = {
        str1,
        str2,
    };

    ls_error_code = 0;

    if (!config_get_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, &patches)) {
        debug_printf("\nLOADSAVE: Error reading patches config variable! Using default.\n");
        patches = emgpath;
    }

    if (mode == LOAD_SAVE_MODE_QUICK && quick_done) {
        // The quick load asks first about a slot Steam Cloud has not delivered whole.
        if (lsgCheckSlot(slot_cursor, "quick") == LS_SLOT_TORN && !lsgAskLoadTorn(NULL, false)) {
            return 0;
        }

        int quickSaveWindowX = (screenGetWidth() - LS_WINDOW_WIDTH) / 2;
        int quickSaveWindowY = (screenGetHeight() - LS_WINDOW_HEIGHT) / 2;
        int window = win_add(quickSaveWindowX,
            quickSaveWindowY,
            LS_WINDOW_WIDTH,
            LS_WINDOW_HEIGHT,
            256,
            WINDOW_MODAL | WINDOW_DONT_MOVE_TOP);
        if (window != -1) {
            unsigned char* windowBuffer = win_get_buf(window);
            buf_fill(windowBuffer, LS_WINDOW_WIDTH, LS_WINDOW_HEIGHT, LS_WINDOW_WIDTH, colorTable[0]);
            win_draw(window);
            renderPresent();
        }

        if (LoadSlot(slot_cursor) != -1) {
            if (window != -1) {
                win_delete(window);
            }
            gmouse_set_cursor(MOUSE_CURSOR_ARROW);
            return 1;
        }

        if (!message_init(&lsgame_msgfl)) {
            return -1;
        }

        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "%s\\%s", msg_path, "LSGAME.MSG");
        if (!message_load(&lsgame_msgfl, path)) {
            return -1;
        }

        if (window != -1) {
            win_delete(window);
        }

        gmouse_set_cursor(MOUSE_CURSOR_ARROW);
        gsound_play_sfx_file("iisxxxx1");
        strcpy(str0, getmsg(&lsgame_msgfl, &messageListItem, 134));
        strcpy(str1, getmsg(&lsgame_msgfl, &messageListItem, 135));
        dialog_out(str0, body, 1, 169, 116, colorTable[32328], 0, colorTable[32328], DIALOG_BOX_LARGE);

        message_exit(&lsgame_msgfl);
        map_new_map();
        game_user_wants_to_quit = 2;

        return -1;
    }

    quick_done = false;

    int windowType;
    switch (mode) {
    case LOAD_SAVE_MODE_FROM_MAIN_MENU:
        windowType = LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU;
        break;
    case LOAD_SAVE_MODE_NORMAL:
        windowType = LOAD_SAVE_WINDOW_TYPE_LOAD_GAME;
        break;
    case LOAD_SAVE_MODE_QUICK:
        windowType = LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_LOAD_SLOT;
        break;
    default:
        assert(false && "Should be unreachable");
    }

    if (LSGameStart(windowType) == -1) {
        debug_printf("\nLOADSAVE: ** Error loading save game screen data! **\n");
        return -1;
    }

    if (GetSlotList() == -1) {
        gmouse_set_cursor(MOUSE_CURSOR_ARROW);
        win_draw(lsgwin);
        renderPresent();
        gsound_play_sfx_file("iisxxxx1");
        strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 106));
        strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 107));
        snprintf(str2, sizeof(str2), "\"%s\\\"", "SAVEGAME");
        dialog_out(str0, body, 2, 169, 116, colorTable[32328], 0, colorTable[32328], DIALOG_BOX_LARGE);
        LSGameEnd(windowType);
        return -1;
    }

    switch (LSstatus[slot_cursor]) {
    case SLOT_STATE_EMPTY:
    case SLOT_STATE_ERROR:
    case SLOT_STATE_UNSUPPORTED_VERSION:
        buf_to_buf(lsbmp[LOAD_SAVE_FRM_PREVIEW_COVER],
            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].height,
            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
            lsgbuf + LS_WINDOW_WIDTH * 39 + 340,
            LS_WINDOW_WIDTH);
        break;
    default:
        LoadTumbSlot(slot_cursor);
        buf_to_buf(thumbnail_image[0],
            LS_PREVIEW_WIDTH,
            LS_PREVIEW_HEIGHT,
            LS_PREVIEW_WIDTH,
            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
            LS_WINDOW_WIDTH);
        break;
    }

    ShowSlotList(2);
    DrawInfoBox(slot_cursor);
    win_draw(lsgwin);
    dbleclkcntr = 24;

    // Cursor auto-hide (controller only): start hidden, reveal on movement.
    bool lsCursorPad = gamepad_ui_get_controller() != NULL;
    bool lsCursorShown = true;
    int lsCursorX = 0;
    int lsCursorY = 0;
    unsigned int lsCursorMove = get_time();
    if (lsCursorPad) {
        mouse_get_position(&lsCursorX, &lsCursorY);
        gmouse_set_cursor(MOUSE_CURSOR_NONE);
        lsCursorShown = false;
    }

    int rc = -1;
    int doubleClickSlot = -1;
    while (rc == -1) {
        sharedFpsLimiter.mark();

        unsigned int time = get_time();
        int keyCode = get_input();
        bool selectionChanged = false;
        int scrollDirection = 0;

        convertMouseWheelToArrowKey(&keyCode);

        {
            int padKey = ls_gamepad_keycode();
            if (keyCode == -1 && padKey != -1) {
                keyCode = padKey;
            }
        }

        if (lsCursorPad) {
            ls_tick_cursor(&lsCursorShown, &lsCursorX, &lsCursorY, &lsCursorMove);
        }

        if (keyCode == KEY_ESCAPE || keyCode == 501 || game_user_wants_to_quit != 0) {
            rc = 0;
        } else {
            switch (keyCode) {
            // Wraps, same as the save screen above -- see the note there.
            case KEY_ARROW_UP:
                if (--slot_cursor < 0) {
                    slot_cursor = 9;
                }
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_ARROW_DOWN:
                if (++slot_cursor > 9) {
                    slot_cursor = 0;
                }
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_HOME:
                slot_cursor = 0;
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case KEY_END:
                slot_cursor = 9;
                selectionChanged = true;
                doubleClickSlot = -1;
                break;
            case 506:
                scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_UP;
                break;
            case 504:
                scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_DOWN;
                break;
            case 502:
                if (1) {
                    int mouseX;
                    int mouseY;
                    mouseGetPositionInWindow(lsgwin, &mouseX, &mouseY);

                    int clickedSlot = (mouseY - 79) / (3 * text_height() + 4);
                    if (clickedSlot < 0) {
                        clickedSlot = 0;
                    } else if (clickedSlot > 9) {
                        clickedSlot = 9;
                    }

                    slot_cursor = clickedSlot;
                    if (clickedSlot == doubleClickSlot) {
                        keyCode = 500;
                        gsound_play_sfx_file("ib1p1xx1");
                    }

                    selectionChanged = true;
                    scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_NONE;
                    doubleClickSlot = slot_cursor;
                }
                break;
            case KEY_MINUS:
            case KEY_UNDERSCORE:
                DecGamma();
                break;
            case KEY_EQUAL:
            case KEY_PLUS:
                IncGamma();
                break;
            case KEY_RETURN:
                keyCode = 500;
                break;
            case KEY_CTRL_Q:
            case KEY_CTRL_X:
            case KEY_F10:
                game_quit_with_confirm();
                if (game_user_wants_to_quit != 0) {
                    rc = 0;
                }
                break;
            }
        }

        if (keyCode == 500) {
            if (LSstatus[slot_cursor] != SLOT_STATE_EMPTY) {
                rc = 1;
            } else {
                rc = -1;
            }

            selectionChanged = true;
            scrollDirection = LOAD_SAVE_SCROLL_DIRECTION_NONE;
        }

        if (scrollDirection != LOAD_SAVE_SCROLL_DIRECTION_NONE) {
            unsigned int scrollVelocity = 4;
            bool isScrolling = false;
            int scrollCounter = 0;
            do {
                sharedFpsLimiter.mark();

                unsigned int start = get_time();
                scrollCounter += 1;

                if ((!isScrolling && scrollCounter == 1) || (isScrolling && scrollCounter > 14.4)) {
                    isScrolling = true;

                    if (scrollCounter > 14.4) {
                        scrollVelocity += 1;
                        if (scrollVelocity > 24) {
                            scrollVelocity = 24;
                        }
                    }

                    if (scrollDirection == LOAD_SAVE_SCROLL_DIRECTION_UP) {
                        slot_cursor -= 1;
                        if (slot_cursor < 0) {
                            slot_cursor = 0;
                        }
                    } else {
                        slot_cursor += 1;
                        if (slot_cursor > 9) {
                            slot_cursor = 9;
                        }
                    }

                    switch (LSstatus[slot_cursor]) {
                    case SLOT_STATE_EMPTY:
                    case SLOT_STATE_ERROR:
                    case SLOT_STATE_UNSUPPORTED_VERSION:
                        buf_to_buf(lsbmp[LOAD_SAVE_FRM_PREVIEW_COVER],
                            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].height,
                            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                            lsgbuf + LS_WINDOW_WIDTH * 39 + 340,
                            LS_WINDOW_WIDTH);
                        break;
                    default:
                        LoadTumbSlot(slot_cursor);
                        buf_to_buf(lsbmp[LOAD_SAVE_FRM_BACKGROUND] + LS_WINDOW_WIDTH * 39 + 340,
                            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                            ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].height,
                            LS_WINDOW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 39 + 340,
                            LS_WINDOW_WIDTH);
                        buf_to_buf(thumbnail_image[0],
                            LS_PREVIEW_WIDTH,
                            LS_PREVIEW_HEIGHT,
                            LS_PREVIEW_WIDTH,
                            lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                            LS_WINDOW_WIDTH);
                        break;
                    }

                    ShowSlotList(2);
                    DrawInfoBox(slot_cursor);
                    win_draw(lsgwin);
                }

                if (scrollCounter > 14.4) {
                    while (elapsed_time(start) < 1000 / scrollVelocity) { }
                } else {
                    while (elapsed_time(start) < 1000 / 24) { }
                }

                keyCode = get_input();

                renderPresent();
                sharedFpsLimiter.throttle();
            } while (keyCode != 505 && keyCode != 503);
        } else {
            if (selectionChanged) {
                switch (LSstatus[slot_cursor]) {
                case SLOT_STATE_EMPTY:
                case SLOT_STATE_ERROR:
                case SLOT_STATE_UNSUPPORTED_VERSION:
                    buf_to_buf(lsbmp[LOAD_SAVE_FRM_PREVIEW_COVER],
                        ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                        ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].height,
                        ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                        lsgbuf + LS_WINDOW_WIDTH * 39 + 340,
                        LS_WINDOW_WIDTH);
                    break;
                default:
                    LoadTumbSlot(slot_cursor);
                    buf_to_buf(lsbmp[LOAD_SAVE_FRM_BACKGROUND] + LS_WINDOW_WIDTH * 39 + 340,
                        ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].width,
                        ginfo[LOAD_SAVE_FRM_PREVIEW_COVER].height,
                        LS_WINDOW_WIDTH,
                        lsgbuf + LS_WINDOW_WIDTH * 39 + 340,
                        LS_WINDOW_WIDTH);
                    buf_to_buf(thumbnail_image[0],
                        LS_PREVIEW_WIDTH,
                        LS_PREVIEW_HEIGHT,
                        LS_PREVIEW_WIDTH,
                        lsgbuf + LS_WINDOW_WIDTH * 58 + 366,
                        LS_WINDOW_WIDTH);
                    break;
                }

                DrawInfoBox(slot_cursor);
                ShowSlotList(2);
            }

            win_draw(lsgwin);

            dbleclkcntr -= 1;
            if (dbleclkcntr == 0) {
                dbleclkcntr = 24;
                doubleClickSlot = -1;
            }

            while (elapsed_time(time) < 1000 / 24) { }
        }

        if (rc == 1) {
            switch (LSstatus[slot_cursor]) {
            case SLOT_STATE_UNSUPPORTED_VERSION:
                gsound_play_sfx_file("iisxxxx1");
                strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 134));
                strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 136));
                strcpy(str2, getmsg(&lsgame_msgfl, &lsgmesg, 135));
                dialog_out(str0, body, 2, 169, 116, colorTable[32328], 0, colorTable[32328], DIALOG_BOX_LARGE);
                rc = -1;
                break;
            case SLOT_STATE_ERROR:
                gsound_play_sfx_file("iisxxxx1");
                strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 134));
                strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 136));
                dialog_out(str0, body, 1, 169, 116, colorTable[32328], 0, colorTable[32328], DIALOG_BOX_LARGE);
                rc = -1;
                break;
            default:
                // A slot Steam Cloud has not delivered whole is loaded only when he says so.
                if (lsgCheckSlot(slot_cursor, "screen") == LS_SLOT_TORN && !lsgAskLoadTorn(NULL, false)) {
                    rc = -1;
                    break;
                }
                if (LoadSlot(slot_cursor) == -1) {
                    gmouse_set_cursor(MOUSE_CURSOR_ARROW);
                    gsound_play_sfx_file("iisxxxx1");
                    strcpy(str0, getmsg(&lsgame_msgfl, &lsgmesg, 134));
                    strcpy(str1, getmsg(&lsgame_msgfl, &lsgmesg, 135));
                    dialog_out(str0, body, 1, 169, 116, colorTable[32328], 0, colorTable[32328], DIALOG_BOX_LARGE);
                    map_new_map();
                    game_user_wants_to_quit = 2;
                    rc = -1;
                }
                break;
            }
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    LSGameEnd(mode == LOAD_SAVE_MODE_FROM_MAIN_MENU
            ? LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU
            : LOAD_SAVE_WINDOW_TYPE_LOAD_GAME);

    if (mode == LOAD_SAVE_MODE_QUICK) {
        if (rc == 1) {
            quick_done = true;
        }
    }

    return rc;
}

// 0x46F3D0
static int LSGameStart(int windowType)
{
    fontsave = text_curr();
    text_font(103);

    bk_enable = false;
    if (!message_init(&lsgame_msgfl)) {
        return -1;
    }

    snprintf(str, sizeof(str), "%s%s", msg_path, LSGAME_MSG_NAME);
    if (!message_load(&lsgame_msgfl, str)) {
        return -1;
    }

    snapshot = (unsigned char*)mem_malloc(61632);
    if (snapshot == NULL) {
        message_exit(&lsgame_msgfl);
        text_font(fontsave);
        return -1;
    }

    thumbnail_image[0] = snapshot;
    thumbnail_image[1] = snapshot + LS_PREVIEW_SIZE;

    if (windowType != LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU) {
        bk_enable = map_disable_bk_processes();
    }

    cycle_disable();

    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    if (windowType == LOAD_SAVE_WINDOW_TYPE_SAVE_GAME || windowType == LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_SAVE_SLOT) {
        bool gameMouseWasVisible = gmouse_3d_is_on();
        if (gameMouseWasVisible) {
            gmouse_3d_off();
        }

        mouse_hide();
        tile_refresh_display();
        mouse_show();

        if (gameMouseWasVisible) {
            gmouse_3d_on();
        }

        int isoWindowWidth = win_width(display_win);
        int isoWindowHeight = win_height(display_win);
        unsigned char* windowBuf = win_get_buf(display_win)
            + isoWindowWidth * (isoWindowHeight - ORIGINAL_ISO_WINDOW_HEIGHT) / 2
            + (isoWindowWidth - ORIGINAL_ISO_WINDOW_WIDTH) / 2;
        cscale(windowBuf,
            ORIGINAL_ISO_WINDOW_WIDTH,
            ORIGINAL_ISO_WINDOW_HEIGHT,
            isoWindowWidth,
            thumbnail_image[1],
            LS_PREVIEW_WIDTH,
            LS_PREVIEW_HEIGHT,
            LS_PREVIEW_WIDTH);
    }

    for (int index = 0; index < LOAD_SAVE_FRM_COUNT; index++) {
        int fid = art_id(OBJ_TYPE_INTERFACE, lsgrphs[index], 0, 0, 0);
        lsbmp[index] = art_lock(fid,
            &(grphkey[index]),
            &(ginfo[index].width),
            &(ginfo[index].height));

        if (lsbmp[index] == NULL) {
            while (--index >= 0) {
                art_ptr_unlock(grphkey[index]);
            }
            mem_free(snapshot);
            message_exit(&lsgame_msgfl);
            text_font(fontsave);

            if (windowType != LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU) {
                if (bk_enable) {
                    map_enable_bk_processes();
                }
            }

            cycle_enable();
            gmouse_set_cursor(MOUSE_CURSOR_ARROW);
            return -1;
        }
    }

    int lsWindowX = (screenGetWidth() - LS_WINDOW_WIDTH) / 2;
    int lsWindowY = (screenGetHeight() - LS_WINDOW_HEIGHT) / 2;
    lsgwin = win_add(lsWindowX,
        lsWindowY,
        LS_WINDOW_WIDTH,
        LS_WINDOW_HEIGHT,
        256,
        WINDOW_MODAL | WINDOW_MOVE_ON_TOP);
    if (lsgwin == -1) {
        // FIXME: Leaking frms.
        mem_free(snapshot);
        message_exit(&lsgame_msgfl);
        text_font(fontsave);

        if (windowType != LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU) {
            if (bk_enable) {
                map_enable_bk_processes();
            }
        }

        cycle_enable();
        gmouse_set_cursor(MOUSE_CURSOR_ARROW);
        return -1;
    }

    lsgbuf = win_get_buf(lsgwin);
    memcpy(lsgbuf, lsbmp[LOAD_SAVE_FRM_BACKGROUND], LS_WINDOW_WIDTH * LS_WINDOW_HEIGHT);

    int messageId;
    switch (windowType) {
    case LOAD_SAVE_WINDOW_TYPE_SAVE_GAME:
        // SAVE GAME
        messageId = 102;
        break;
    case LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_SAVE_SLOT:
        // PICK A QUICK SAVE SLOT
        messageId = 103;
        break;
    case LOAD_SAVE_WINDOW_TYPE_LOAD_GAME:
    case LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU:
        // LOAD GAME
        messageId = 100;
        break;
    case LOAD_SAVE_WINDOW_TYPE_PICK_QUICK_LOAD_SLOT:
        // PICK A QUICK LOAD SLOT
        messageId = 101;
        break;
    default:
        assert(false && "Should be unreachable");
    }

    char* msg;

    msg = getmsg(&lsgame_msgfl, &lsgmesg, messageId);
    text_to_buf(lsgbuf + LS_WINDOW_WIDTH * 27 + 48, msg, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, colorTable[18979]);

    // DONE
    msg = getmsg(&lsgame_msgfl, &lsgmesg, 104);
    text_to_buf(lsgbuf + LS_WINDOW_WIDTH * 348 + 410, msg, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, colorTable[18979]);

    // CANCEL
    msg = getmsg(&lsgame_msgfl, &lsgmesg, 105);
    text_to_buf(lsgbuf + LS_WINDOW_WIDTH * 348 + 515, msg, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, colorTable[18979]);

    int btn;

    // CE: When a controller is present, bake an "A" / "B" hint into a private copy of
    // the red button art so the player sees which pad button is Done / Cancel. The
    // letter must be part of the button image (GNW_button_refresh re-blits it every
    // frame), so we copy the FRM and draw onto the copy -- never onto shared art.
    unsigned char* doneButtonUp = lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL];
    unsigned char* cancelButtonUp = lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL];
    if (gamepad_ui_get_controller() != NULL) {
        int redW = ginfo[LOAD_SAVE_FRM_RED_BUTTON_NORMAL].width;
        int redH = ginfo[LOAD_SAVE_FRM_RED_BUTTON_NORMAL].height;
        int redSize = redW * redH;

        ls_done_button_up = (unsigned char*)mem_malloc(redSize);
        ls_cancel_button_up = (unsigned char*)mem_malloc(redSize);
        if (ls_done_button_up != NULL && ls_cancel_button_up != NULL) {
            memcpy(ls_done_button_up, lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL], redSize);
            memcpy(ls_cancel_button_up, lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL], redSize);

            int oldHintFont = text_curr();
            text_font(100);
            int hintY = (redH - text_height()) / 2;
            text_to_buf(ls_done_button_up + redW * hintY + (redW - text_width("A")) / 2,
                "A", redW, redW, colorTable[32767]);
            text_to_buf(ls_cancel_button_up + redW * hintY + (redW - text_width("B")) / 2,
                "B", redW, redW, colorTable[32767]);
            text_font(oldHintFont);

            doneButtonUp = ls_done_button_up;
            cancelButtonUp = ls_cancel_button_up;
        }
    }

    btn = win_register_button(lsgwin,
        391,
        349,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].height,
        -1,
        -1,
        -1,
        500,
        doneButtonUp,
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn != -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    btn = win_register_button(lsgwin,
        495,
        349,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].height,
        -1,
        -1,
        -1,
        501,
        cancelButtonUp,
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn != -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    btn = win_register_button(lsgwin,
        35,
        58,
        ginfo[LOAD_SAVE_FRM_ARROW_UP_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_ARROW_UP_PRESSED].height,
        -1,
        505,
        506,
        505,
        lsbmp[LOAD_SAVE_FRM_ARROW_UP_NORMAL],
        lsbmp[LOAD_SAVE_FRM_ARROW_UP_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn != -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    btn = win_register_button(lsgwin,
        35,
        ginfo[LOAD_SAVE_FRM_ARROW_UP_PRESSED].height + 58,
        ginfo[LOAD_SAVE_FRM_ARROW_DOWN_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_ARROW_DOWN_PRESSED].height,
        -1,
        503,
        504,
        503,
        lsbmp[LOAD_SAVE_FRM_ARROW_DOWN_NORMAL],
        lsbmp[LOAD_SAVE_FRM_ARROW_DOWN_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn != -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    win_register_button(lsgwin, 55, 87, 230, 353, -1, -1, -1, 502, NULL, NULL, NULL, BUTTON_FLAG_TRANSPARENT);
    text_font(101);

    // The modal loop below reads the pad directly to step slots one at a time; tell
    // the shared gamepad hook to stop left-stick-snapping the cursor to buttons.
    gamepad_ui_set_self_nav(true);

    // ⚠️ AND THROW AWAY THE PRESS THAT OPENED THIS SCREEN. ls_gamepad_keycode holds its A/B edges
    // in statics that outlive the screen, so the A still held from picking SAVE GAME in the pause
    // menu rose-edged on the FIRST poll here and went straight in as KEY_RETURN -- one press,
    // and the screen had already confirmed the highlighted slot. Bumping the epoch makes that
    // first poll adopt the live pad state and emit nothing, which is exactly what it already does
    // after a confirmation box (bmpdlog.cc) for exactly the same reason. Entering a screen is the
    // same situation as returning from one: the edges describe a world from before it existed.
    gamepad_ui_bump_input_epoch();

    return 0;
}

// 0x46F910
static int LSGameEnd(int windowType)
{
    gamepad_ui_set_self_nav(false);

    win_delete(lsgwin);

    // Free the A/B hint button-art copies (win_delete dropped the buttons that
    // referenced them).
    if (ls_done_button_up != NULL) {
        mem_free(ls_done_button_up);
        ls_done_button_up = NULL;
    }
    if (ls_cancel_button_up != NULL) {
        mem_free(ls_cancel_button_up);
        ls_cancel_button_up = NULL;
    }
    text_font(fontsave);
    message_exit(&lsgame_msgfl);

    for (int index = 0; index < LOAD_SAVE_FRM_COUNT; index++) {
        art_ptr_unlock(grphkey[index]);
    }

    mem_free(snapshot);

    if (windowType != LOAD_SAVE_WINDOW_TYPE_LOAD_GAME_FROM_MAIN_MENU) {
        if (bk_enable) {
            map_enable_bk_processes();
        }
    }

    cycle_enable();
    gmouse_set_cursor(MOUSE_CURSOR_ARROW);

    return 0;
}

// 0x46F978
static int SaveSlotBody();

// The save itself, with a heal still coming in written as finished (combat_rt_heal_lend_for_save).
static int SaveSlot()
{
    combat_rt_heal_lend_for_save();
    int rc = SaveSlotBody();
    combat_rt_heal_return_after_save();
    return rc;
}

static int SaveSlotBody()
{
    ls_error_code = 0;
    map_backup_count = -1;
    gmouse_set_cursor(MOUSE_CURSOR_WAIT_PLANET);

    gsound_background_pause();

    snprintf(gmpath, sizeof(gmpath), "%s\\%s", patches, "SAVEGAME");
    compat_mkdir(gmpath);

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    compat_mkdir(gmpath);

    if (SaveBackup() == -1) {
        debug_printf("\nLOADSAVE: Warning, can't backup save file!\n");
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    strcat(gmpath, "SAVE.DAT");

    debug_printf("\nLOADSAVE: Save name: %s\n", gmpath);

    flptr = db_fopen(gmpath, "wb");
    if (flptr == NULL) {
        debug_printf("\nLOADSAVE: ** Error opening save game for writing! **\n");
        RestoreSave();
        snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
        MapDirErase(gmpath, "BAK");
        partyMemberUnPrepSave();
        gsound_background_unpause();
        return -1;
    }

    long pos = db_ftell(flptr);
    if (SaveHeader(slot_cursor) == -1) {
        debug_printf("\nLOADSAVE: ** Error writing save game header! **\n");
        debug_printf("LOADSAVE: Save file header size written: %d bytes.\n", db_ftell(flptr) - pos);
        db_fclose(flptr);
        RestoreSave();
        snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
        MapDirErase(gmpath, "BAK");
        partyMemberUnPrepSave();
        gsound_background_unpause();
        return -1;
    }

    for (int index = 0; index < LOAD_SAVE_HANDLER_COUNT; index++) {
        long pos = db_ftell(flptr);
        SaveGameHandler* handler = master_save_list[index];
        if (handler(flptr) == -1) {
            debug_printf("\nLOADSAVE: ** Error writing save function #%d data! **\n", index);
            db_fclose(flptr);
            RestoreSave();
            snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
            MapDirErase(gmpath, "BAK");
            partyMemberUnPrepSave();
            gsound_background_unpause();
            return -1;
        }

        debug_printf("LOADSAVE: Save function #%d data size written: %d bytes.\n", index, db_ftell(flptr) - pos);
    }

    debug_printf("LOADSAVE: Total save data written: %ld bytes.\n", db_ftell(flptr));

    db_fclose(flptr);

    // The save is good: unchanged maps get their old files back, then SAVE.DAT gets the list of what the slot
    // holds (see LS_MANIFEST_TAG). Both before the .BAK files are erased.
    lsgKeepUnchangedMaps(slot_cursor);
    lsgWriteSlotManifest(slot_cursor);

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    MapDirErase(gmpath, "BAK");
    death_rewind_checkpoint(slot_cursor, "save");

    lsgmesg.num = 140;
    if (message_search(&lsgame_msgfl, &lsgmesg)) {
        display_print(lsgmesg.text);
    } else {
        debug_printf("\nError: Couldn't find LoadSave Message!");
    }

    gsound_background_unpause();

    return 0;
}

// 0x46FCC4
int isLoadingGame()
{
    return loadingGame;
}

// 0x46FCCC
// Set by SlotMap2Game when the save being restored was taken ON THE WORLD MAP, and consumed at
// the very end of LoadSlot. Not a save-file field -- see ls_saved_on_world_map.
static bool ls_resume_world_map = false;

// Was this save taken on the world map?
//
// SaveHeader builds the header's map file name as strmfe(map_data.name, "sav"), and map_data.name
// is EMPTY while the world map runs: map_save_in_game(true) writes the map out, clears the name and
// tears the map down (obj_remove_all / proto_remove_all / square_reset) on the way there. So the
// field reads ".sav" -- an extension with nothing in front of it, which no real map name can
// produce. That emptiness IS the flag, which is why this needs no new field and no change to the
// save format: a shifted stream is what made the TeamX patch eat every previous save.
static bool ls_saved_on_world_map(const char* mapFileName)
{
    return mapFileName == NULL || mapFileName[0] == 0 || mapFileName[0] == 46; // "" or ".sav"
}

// Bumped once per SUCCESSFUL load. A nested screen that runs its own modal loop samples this on
// entry and bails out the moment it changes: the game underneath it has just been replaced, so
// everything it keeps drawing is painted over a different save. The world map is the one that
// matters -- vanilla has no menu there at all, so only our pad can reach Load from inside it.
static unsigned int ls_load_serial = 0;

unsigned int LoadGameSerial()
{
    return ls_load_serial;
}

static int LoadSlot(int slot)
{
    gmouse_set_cursor(MOUSE_CURSOR_WAIT_PLANET);

    if (isInCombat()) {
        intface_end_window_close(false);
        combat_over_from_load();
        gmouse_set_cursor(MOUSE_CURSOR_WAIT_PLANET);
    }

    loadingGame = 1;

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    strcat(gmpath, "SAVE.DAT");

    LoadSaveSlotData* ptr = &(LSData[slot]);
    debug_printf("\nLOADSAVE: Load name: %s\n", ptr->description);

    flptr = db_fopen(gmpath, "rb");
    if (flptr == NULL) {
        debug_printf("\nLOADSAVE: ** Error opening load game file for reading! **\n");
        loadingGame = 0;
        return -1;
    }

    long pos = db_ftell(flptr);
    if (LoadHeader(slot) == -1) {
        debug_printf("\nLOADSAVE: ** Error reading save  game header! **\n");
        db_fclose(flptr);
        game_reset();
        loadingGame = 0;
        return -1;
    }

    debug_printf("LOADSAVE: Load file header size read: %d bytes.\n", db_ftell(flptr) - pos);

    for (int index = 0; index < LOAD_SAVE_HANDLER_COUNT; index += 1) {
        long pos = db_ftell(flptr);
        LoadGameHandler* handler = master_load_list[index];
        if (handler(flptr) == -1) {
            debug_printf("\nLOADSAVE: ** Error reading load function #%d data! **\n", index);
            // Into the TRACE too: the debug log is not kept, and "the save will not load" was
            // otherwise only a continue-rc=-1 with nothing saying WHICH chunk refused (11 is
            // combat_load -- see master_load_list for the rest).
            trace_event(TRACE_ERR, "load-handler-failed", "index=%d pos=%ld", index, pos);
            int v12 = db_ftell(flptr);
            debug_printf("LOADSAVE: Load function #%d data size read: %d bytes.\n", index, db_ftell(flptr) - pos);
            db_fclose(flptr);
            game_reset();
            loadingGame = 0;
            return -1;
        }

        debug_printf("LOADSAVE: Load function #%d data size read: %d bytes.\n", index, db_ftell(flptr) - pos);
    }

    debug_printf("LOADSAVE: Total load data read: %ld bytes.\n", db_ftell(flptr));
    db_fclose(flptr);

    snprintf(str, sizeof(str), "%s\\", "MAPS");
    MapDirErase(str, "BAK");
    proto_dude_update_gender();

    // Game Loaded.
    lsgmesg.num = 141;
    if (message_search(&lsgame_msgfl, &lsgmesg) == 1) {
        display_print(lsgmesg.text);
    } else {
        debug_printf("\nError: Couldn't find LoadSave Message!");
    }

    // The save was taken on the world map: arm the transition that brings it back up. Done HERE,
    // after every handler has succeeded, so a load that failed halfway cannot leave a world map
    // queued against the game the player is still in. map_check_state runs it from the main loop.
    if (ls_resume_world_map) {
        ls_resume_world_map = false;
        map_request_world_map();
    }

    loadingGame = 0;
    ls_just_loaded = true; // suppress the immediate location-change autosave in the main loop
    death_rewind_checkpoint(slot, "load"); // the tape of a tenth death starts here
    ls_load_serial += 1;

    return 0;
}

// 0x46FF38
static void GetTimeDate(short* day, short* month, short* year, int* hour)
{
    time_t now;
    struct tm* local;

    now = time(NULL);
    local = localtime(&now);

    *day = local->tm_mday;
    *month = local->tm_mon + 1;
    *year = local->tm_year + 1900;
    *hour = local->tm_hour + local->tm_min;
}

// 0x46FF80
static int SaveHeader(int slot)
{
    ls_error_code = 4;

    LoadSaveSlotData* ptr = &(LSData[slot]);
    strncpy(ptr->signature, LOAD_SAVE_SIGNATURE, 24);

    if (db_fwrite(ptr->signature, 1, 24, flptr) == -1) {
        return -1;
    }

    short temp[3];
    temp[0] = VERSION_MAJOR;
    temp[1] = VERSION_MINOR;

    ptr->versionMinor = temp[0];
    ptr->versionMajor = temp[1];

    if (db_fwriteInt16List(flptr, temp, 2) == -1) {
        return -1;
    }

    ptr->versionRelease = VERSION_RELEASE;
    if (db_fwriteByte(flptr, VERSION_RELEASE) == -1) {
        return -1;
    }

    char* characterName = critter_name(obj_dude);
    strncpy(ptr->characterName, characterName, 32);

    if (db_fwrite(ptr->characterName, 32, 1, flptr) != 1) {
        return -1;
    }

    if (db_fwrite(ptr->description, 30, 1, flptr) != 1) {
        return -1;
    }

    // NOTE: Uninline.
    int file_time;
    GetTimeDate(&(temp[0]), &(temp[1]), &(temp[2]), &file_time);

    ptr->fileDay = temp[0];
    ptr->fileMonth = temp[1];
    ptr->fileYear = temp[2];
    ptr->fileTime = file_time;

    if (db_fwriteInt16List(flptr, temp, 3) == -1) {
        return -1;
    }

    if (db_fwriteInt32(flptr, ptr->fileTime) == -1) {
        return -1;
    }

    int month;
    int day;
    int year;
    game_time_date(&month, &day, &year);

    temp[0] = month;
    temp[1] = day;
    temp[2] = year;
    ptr->gameTime = game_time();

    if (db_fwriteInt16List(flptr, temp, 3) == -1) {
        return -1;
    }

    if (db_fwriteInt32(flptr, ptr->gameTime) == -1) {
        return -1;
    }

    ptr->elevation = map_elevation;
    if (db_fwriteShort(flptr, ptr->elevation) == -1) {
        return -1;
    }

    ptr->map = map_get_index_number();
    if (db_fwriteShort(flptr, ptr->map) == -1) {
        return -1;
    }

    char mapName[128];
    strcpy(mapName, map_data.name);

    char* v1 = strmfe(str, mapName, "sav");
    strncpy(ptr->fileName, v1, 16);
    if (db_fwrite(ptr->fileName, 16, 1, flptr) != 1) {
        return -1;
    }

    if (db_fwrite(thumbnail_image[1], LS_PREVIEW_SIZE, 1, flptr) != 1) {
        return -1;
    }

    memset(mapName, 0, 128);
    if (db_fwrite(mapName, 1, 128, flptr) != 128) {
        return -1;
    }

    ls_error_code = 0;

    return 0;
}

// 0x470350
static int LoadHeader(int slot)
{
    ls_error_code = 3;

    LoadSaveSlotData* ptr = &(LSData[slot]);

    if (db_fread(ptr->signature, 1, 24, flptr) != 24) {
        return -1;
    }

    if (strncmp(ptr->signature, LOAD_SAVE_SIGNATURE, 18) != 0) {
        debug_printf("\nLOADSAVE: ** Invalid save file on load! **\n");
        ls_error_code = 2;
        return -1;
    }

    short v8[3];
    if (db_freadInt16List(flptr, v8, 2) == -1) {
        return -1;
    }

    ptr->versionMinor = v8[0];
    ptr->versionMajor = v8[1];

    if (db_freadByte(flptr, &(ptr->versionRelease)) == -1) {
        return -1;
    }

    if (db_fread(ptr->characterName, 32, 1, flptr) != 1) {
        return -1;
    }

    if (db_fread(ptr->description, 30, 1, flptr) != 1) {
        return -1;
    }

    if (db_freadInt16List(flptr, v8, 3) == -1) {
        return -1;
    }

    ptr->fileMonth = v8[0];
    ptr->fileDay = v8[1];
    ptr->fileYear = v8[2];

    if (db_freadInt32(flptr, &(ptr->fileTime)) == -1) {
        return -1;
    }

    if (db_freadInt16List(flptr, v8, 3) == -1) {
        return -1;
    }

    ptr->gameMonth = v8[0];
    ptr->gameDay = v8[1];
    ptr->gameYear = v8[2];

    if (db_freadInt32(flptr, &(ptr->gameTime)) == -1) {
        return -1;
    }

    if (db_freadInt16(flptr, &(ptr->elevation)) == -1) {
        return -1;
    }

    if (db_freadInt16(flptr, &(ptr->map)) == -1) {
        return -1;
    }

    if (db_fread(ptr->fileName, 1, 16, flptr) != 16) {
        return -1;
    }

    if (db_fseek(flptr, LS_PREVIEW_SIZE, SEEK_CUR) != 0) {
        return -1;
    }

    if (db_fseek(flptr, 128, 1) != 0) {
        return -1;
    }

    ls_error_code = 0;

    return 0;
}

// 0x4705C4
static int GetSlotList()
{
    dir_entry de;
    int index = 0;
    for (; index < 10; index += 1) {
        snprintf(str, sizeof(str), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", index + 1, "SAVE.DAT");

        if (db_dir_entry(str, &de) != 0) {
            LSstatus[index] = SLOT_STATE_EMPTY;
        } else {
            flptr = db_fopen(str, "rb");

            if (flptr == NULL) {
                debug_printf("\nLOADSAVE: ** Error opening save  game for reading! **\n");
                return -1;
            }

            if (LoadHeader(index) == -1) {
                if (ls_error_code == 1) {
                    debug_printf("LOADSAVE: ** save file #%d is an older version! **\n", slot_cursor);
                    LSstatus[index] = SLOT_STATE_UNSUPPORTED_VERSION;
                } else {
                    debug_printf("LOADSAVE: ** Save file #%d corrupt! **", index);
                    LSstatus[index] = SLOT_STATE_ERROR;
                }
            } else {
                LSstatus[index] = SLOT_STATE_OCCUPIED;
            }

            db_fclose(flptr);
        }
    }
    return index;
}

// 0x4706CC
static void ShowSlotList(int a1)
{
    buf_fill(lsgbuf + LS_WINDOW_WIDTH * 87 + 55, 230, 353, LS_WINDOW_WIDTH, lsgbuf[LS_WINDOW_WIDTH * 86 + 55] & 0xFF);

    int y = 87;
    for (int index = 0; index < 10; index += 1) {

        int color = index == slot_cursor ? colorTable[32747] : colorTable[992];
        const char* text = getmsg(&lsgame_msgfl, &lsgmesg, a1 != 0 ? 110 : 109);
        snprintf(str, sizeof(str), "[   %s %.2d:   ]", text, index + 1);
        text_to_buf(lsgbuf + LS_WINDOW_WIDTH * y + 55, str, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, color);

        y += text_height();
        switch (LSstatus[index]) {
        case SLOT_STATE_OCCUPIED:
            strcpy(str, LSData[index].description);
            break;
        case SLOT_STATE_EMPTY:
            // - EMPTY -
            text = getmsg(&lsgame_msgfl, &lsgmesg, 111);
            snprintf(str, sizeof(str), "       %s", text);
            break;
        case SLOT_STATE_ERROR:
            // - CORRUPT SAVE FILE -
            text = getmsg(&lsgame_msgfl, &lsgmesg, 112);
            snprintf(str, sizeof(str), "%s", text);
            color = colorTable[32328];
            break;
        case SLOT_STATE_UNSUPPORTED_VERSION:
            // - OLD VERSION -
            text = getmsg(&lsgame_msgfl, &lsgmesg, 113);
            snprintf(str, sizeof(str), " %s", text);
            color = colorTable[32328];
            break;
        }

        text_to_buf(lsgbuf + LS_WINDOW_WIDTH * y + 55, str, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, color);
        y += 2 * text_height() + 4;
    }
}

// 0x4708D4
static void DrawInfoBox(int a1)
{
    buf_to_buf(lsbmp[LOAD_SAVE_FRM_BACKGROUND] + LS_WINDOW_WIDTH * 254 + 396, 164, 60, LS_WINDOW_WIDTH, lsgbuf + LS_WINDOW_WIDTH * 254 + 396, 640);

    unsigned char* dest;
    const char* text;
    int color = colorTable[992];

    switch (LSstatus[a1]) {
    case SLOT_STATE_OCCUPIED:
        do {
            LoadSaveSlotData* ptr = &(LSData[a1]);
            text_to_buf(lsgbuf + LS_WINDOW_WIDTH * 254 + 396, ptr->characterName, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, color);

            int v4 = ptr->gameTime / 600;
            int minutes = v4 % 60;
            int v6 = 25 * (v4 / 60 % 24);
            int time = 4 * v6 + minutes;

            text = getmsg(&lsgame_msgfl, &lsgmesg, 116 + ptr->gameMonth);
            snprintf(str, sizeof(str), "%.2d %s %.4d   %.4d", ptr->gameDay, text, ptr->gameYear, time);

            int v2 = text_height();
            text_to_buf(lsgbuf + LS_WINDOW_WIDTH * (256 + v2) + 397, str, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, color);

            const char* v22 = map_get_elev_idx(ptr->map, ptr->elevation);
            const char* v9 = map_get_short_name(ptr->map);
            snprintf(str, sizeof(str), "%s %s", v9, v22);

            int y = v2 + 3 + v2 + 256;
            short beginnings[WORD_WRAP_MAX_COUNT];
            short count;
            if (word_wrap(str, 164, beginnings, &count) == 0) {
                for (int index = 0; index < count - 1; index += 1) {
                    char* beginning = str + beginnings[index];
                    char* ending = str + beginnings[index + 1];
                    char c = *ending;
                    *ending = '\0';
                    text_to_buf(lsgbuf + LS_WINDOW_WIDTH * y + 399, beginning, 164, LS_WINDOW_WIDTH, color);
                    y += v2 + 2;
                }
            }
        } while (0);
        return;
    case SLOT_STATE_EMPTY:
        // Empty.
        text = getmsg(&lsgame_msgfl, &lsgmesg, 114);
        dest = lsgbuf + LS_WINDOW_WIDTH * 262 + 404;
        break;
    case SLOT_STATE_ERROR:
        // Error!
        text = getmsg(&lsgame_msgfl, &lsgmesg, 115);
        dest = lsgbuf + LS_WINDOW_WIDTH * 262 + 404;
        color = colorTable[32328];
        break;
    case SLOT_STATE_UNSUPPORTED_VERSION:
        // Old version.
        text = getmsg(&lsgame_msgfl, &lsgmesg, 116);
        dest = lsgbuf + LS_WINDOW_WIDTH * 262 + 400;
        color = colorTable[32328];
        break;
    default:
        assert(false && "Should be unreachable");
    }

    text_to_buf(dest, text, LS_WINDOW_WIDTH, LS_WINDOW_WIDTH, color);
}

// 0x470C3C
static int LoadTumbSlot(int a1)
{
    DB_FILE* stream;
    int v2;

    v2 = LSstatus[slot_cursor];
    if (v2 != 0 && v2 != 2 && v2 != 3) {
        snprintf(str, sizeof(str), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", slot_cursor + 1, "SAVE.DAT");
        debug_printf(" Filename %s\n", str);

        stream = db_fopen(str, "rb");
        if (stream == NULL) {
            debug_printf("\nLOADSAVE: ** (A) Error reading thumbnail #%d! **\n", a1);
            return -1;
        }

        if (db_fseek(stream, 131, SEEK_SET) != 0) {
            debug_printf("\nLOADSAVE: ** (B) Error reading thumbnail #%d! **\n", a1);
            db_fclose(stream);
            return -1;
        }

        if (db_fread(thumbnail_image[0], LS_PREVIEW_SIZE, 1, stream) != 1) {
            debug_printf("\nLOADSAVE: ** (C) Error reading thumbnail #%d! **\n", a1);
            db_fclose(stream);
            return -1;
        }

        db_fclose(stream);
    }

    return 0;
}

// 0x470D50
static int GetComment(int a1)
{
    // Maintain original position in original resolution, otherwise center it.
    int commentWindowX = screenGetWidth() != 640
        ? (screenGetWidth() - ginfo[LOAD_SAVE_FRM_BOX].width) / 2
        : LS_COMMENT_WINDOW_X;
    int commentWindowY = screenGetHeight() != 480
        ? (screenGetHeight() - ginfo[LOAD_SAVE_FRM_BOX].height) / 2
        : LS_COMMENT_WINDOW_Y;
    int window = win_add(commentWindowX,
        commentWindowY,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        ginfo[LOAD_SAVE_FRM_BOX].height,
        256,
        WINDOW_MODAL | WINDOW_MOVE_ON_TOP);
    if (window == -1) {
        return -1;
    }

    unsigned char* windowBuffer = win_get_buf(window);
    memcpy(windowBuffer,
        lsbmp[LOAD_SAVE_FRM_BOX],
        ginfo[LOAD_SAVE_FRM_BOX].height * ginfo[LOAD_SAVE_FRM_BOX].width);

    text_font(103);

    const char* msg;

    // DONE
    msg = getmsg(&lsgame_msgfl, &lsgmesg, 104);
    text_to_buf(windowBuffer + ginfo[LOAD_SAVE_FRM_BOX].width * 57 + 56,
        msg,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        colorTable[18979]);

    // CANCEL
    msg = getmsg(&lsgame_msgfl, &lsgmesg, 105);
    text_to_buf(windowBuffer + ginfo[LOAD_SAVE_FRM_BOX].width * 57 + 181,
        msg,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        colorTable[18979]);

    // DESCRIPTION
    msg = getmsg(&lsgame_msgfl, &lsgmesg, 130);

    char title[260];
    strcpy(title, msg);

    int width = text_width(title);
    text_to_buf(windowBuffer + ginfo[LOAD_SAVE_FRM_BOX].width * 7 + (ginfo[LOAD_SAVE_FRM_BOX].width - width) / 2,
        title,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        ginfo[LOAD_SAVE_FRM_BOX].width,
        colorTable[18979]);

    text_font(101);

    int btn;

    // DONE
    btn = win_register_button(window,
        34,
        58,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].height,
        -1,
        -1,
        -1,
        507,
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL],
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn == -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    // CANCEL
    btn = win_register_button(window,
        160,
        58,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].width,
        ginfo[LOAD_SAVE_FRM_RED_BUTTON_PRESSED].height,
        -1,
        -1,
        -1,
        508,
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_NORMAL],
        lsbmp[LOAD_SAVE_FRM_RED_BUTTON_PRESSED],
        NULL,
        BUTTON_FLAG_TRANSPARENT);
    if (btn == -1) {
        win_register_button_sound_func(btn, gsound_red_butt_press, gsound_red_butt_release);
    }

    win_draw(window);

    char description[LOAD_SAVE_DESCRIPTION_LENGTH];
    if (LSstatus[slot_cursor] == SLOT_STATE_OCCUPIED) {
        strncpy(description, LSData[a1].description, LOAD_SAVE_DESCRIPTION_LENGTH);
    } else {
        memset(description, '\0', LOAD_SAVE_DESCRIPTION_LENGTH);
    }
    // CE (2026-12-16): an empty slot, or one saved with no words, starts with the place's name, so a pad player need
    // not type (A keeps it).
    if (description[0] == '\0') {
        // The town's short name, as the info box beside the list writes it ("Junktown").
        int mapIndex = map_get_index_number();
        const char* place = mapIndex >= 0 && mapIndex < MAP_COUNT ? map_get_short_name(mapIndex) : NULL;
        if (place != NULL) {
            strncpy(description, place, LOAD_SAVE_DESCRIPTION_LENGTH - 1);
            description[LOAD_SAVE_DESCRIPTION_LENGTH - 1] = '\0';
        }
    }
    trace_event(TRACE_FLOW, "save-comment", "slot=%d text=%s", a1 + 1, description);

    int rc;

    if (get_input_str2(window, 507, 508, description, LOAD_SAVE_DESCRIPTION_LENGTH - 1, 24, 35, colorTable[992], lsbmp[LOAD_SAVE_FRM_BOX][ginfo[1].width * 35 + 24], 0) == 0) {
        strncpy(LSData[a1].description, description, LOAD_SAVE_DESCRIPTION_LENGTH);
        LSData[a1].description[LOAD_SAVE_DESCRIPTION_LENGTH - 1] = '\0';
        rc = 1;
    } else {
        rc = 0;
    }

    win_delete(window);

    return rc;
}

// 0x471070
static int get_input_str2(int win, int doneKeyCode, int cancelKeyCode, char* description, int maxLength, int x, int y, int textColor, int backgroundColor, int flags)
{
    int cursorWidth = text_width("_") - 4;
    int windowWidth = win_width(win);
    int lineHeight = text_height();
    unsigned char* windowBuffer = win_get_buf(win);
    if (maxLength > 255) {
        maxLength = 255;
    }

    char text[256];
    strcpy(text, description);

    int textLength = strlen(text);
    text[textLength] = ' ';
    text[textLength + 1] = '\0';

    int nameWidth = text_width(text);

    buf_fill(windowBuffer + windowWidth * y + x, nameWidth, lineHeight, windowWidth, backgroundColor);
    text_to_buf(windowBuffer + windowWidth * y + x, text, windowWidth, windowWidth, textColor);

    win_draw(win);
    renderPresent();

    beginTextInput();

    int blinkCounter = 3;
    bool blink = false;

    int v1 = 0;

    int rc = 1;
    while (rc == 1) {
        sharedFpsLimiter.mark();

        int tick = get_time();

        int keyCode = get_input();
        if ((keyCode & 0x80000000) == 0) {
            v1++;
        }

        {
            int padKey = ls_gamepad_keycode();
            if (keyCode == -1 && padKey != -1) {
                keyCode = padKey;
            }
        }

        if (keyCode == doneKeyCode || keyCode == KEY_RETURN) {
            rc = 0;
        } else if (keyCode == cancelKeyCode || keyCode == KEY_ESCAPE) {
            rc = -1;
        } else {
            if ((keyCode == KEY_DELETE || keyCode == KEY_BACKSPACE) && textLength > 0) {
                buf_fill(windowBuffer + windowWidth * y + x, text_width(text), lineHeight, windowWidth, backgroundColor);

                // TODO: Probably incorrect, needs testing.
                if (v1 == 1) {
                    textLength = 1;
                }

                text[textLength - 1] = ' ';
                text[textLength] = '\0';
                text_to_buf(windowBuffer + windowWidth * y + x, text, windowWidth, windowWidth, textColor);
                textLength--;
            } else if ((keyCode >= KEY_FIRST_INPUT_CHARACTER && keyCode <= KEY_LAST_INPUT_CHARACTER) && textLength < maxLength) {
                if ((flags & 0x01) != 0) {
                    if (!isdoschar(keyCode)) {
                        break;
                    }
                }

                buf_fill(windowBuffer + windowWidth * y + x, text_width(text), lineHeight, windowWidth, backgroundColor);

                text[textLength] = keyCode & 0xFF;
                text[textLength + 1] = ' ';
                text[textLength + 2] = '\0';
                text_to_buf(windowBuffer + windowWidth * y + x, text, windowWidth, windowWidth, textColor);
                textLength++;

                win_draw(win);
            }
        }

        blinkCounter -= 1;
        if (blinkCounter == 0) {
            blinkCounter = 3;
            blink = !blink;

            int color = blink ? backgroundColor : textColor;
            buf_fill(windowBuffer + windowWidth * y + x + text_width(text) - cursorWidth, cursorWidth, lineHeight - 2, windowWidth, color);
            win_draw(win);
        }

        while (elapsed_time(tick) < 1000 / 24) {
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    endTextInput();

    if (rc == 0) {
        text[textLength] = '\0';
        strcpy(description, text);
    }

    return rc;
}

// 0x471444
static int DummyFunc(DB_FILE* stream)
{
    return 0;
}

// 0x471448
static int PrepLoad(DB_FILE* stream)
{
    game_reset();

    // ⚠️ Abandon a register_begin transaction that was still open when the load started.
    //
    // register_begin is one-at-a-time and refuses outright while `curr_anim_set != -1`. An
    // unclosed transaction therefore disables EVERY attack in the game -- the dude's and every
    // NPC's -- silently and permanently, because nothing ever comes along to close it. The
    // trace of it is unmistakable and was measured: 740 refusals in one session, the animation
    // table nearly empty, every busy-test reading zero, and the player unable to fight from the
    // moment they loaded ("first time I could attack, after the load I couldn't").
    //
    // Vanilla could not hit this: begin/end always completed inside one turn, and loading from
    // the main menu started from a clean animation system. Realtime plus a mid-session load can
    // leave one dangling, and neither game_reset() above nor anything else here clears it.
    //
    // Safe because an unclosed transaction has nothing running: register_end is what would have
    // made it live, so there is no animation to interrupt and no callback to flush.
    if (anim_discard_open_transaction()) {
        debug_printf("LOAD: discarded a stale open animation transaction\n");
    }

    // ⚠️ Abandon a QUEUED MAP TRANSITION that was still pending when the load started.
    //
    // Exactly the same shape as the animation transaction above, and it survives for the same
    // reason: `map_state` is a file-scope static in map.cc and NOTHING in game_reset() clears it
    // (there is no map_reset; KillOldMaps doesn't touch it, and only map_new_map -- the NEW GAME
    // path -- zeroes it). So a destination queued before the load is still queued after it, and the
    // first map_check_state() that runs on the restored game performs it.
    //
    // The symptom is the user's report: load a save, and you are standing in the city with the
    // WORLD MAP open in front of you. The stale map_state.map == -1 fires and pushes the town/world
    // map screen over the map that was just restored.
    //
    // Realtime is what makes this reachable at all. map_check_state only performs a transition
    // `if (!isInCombat())`, so a destination queued while combat was warm just sits there -- which
    // is precisely why map_has_pending_transition() had to exist for rt_update_map_exit. Vanilla
    // resolved a transition within the same turn it was queued, so it could never straddle a load.
    //
    // Safe: the pending transition is pure intent, nothing has been torn down for it yet, and the
    // save being loaded already records where the player actually is.
    if (map_has_pending_transition()) {
        map_clear_pending_transition();
        debug_printf("LOAD: discarded a stale pending map transition\n");
    }

    map_data.name[0] = '\0';
    ls_resume_world_map = false; // fresh per load; SlotMap2Game sets it if this save needs it
    set_game_time(LSData[slot_cursor].gameTime);
    return 0;
}

// 0x471474
static int EndLoad(DB_FILE* stream)
{
    // A companion neither the map nor the copy in SAVE.DAT has (a save from before the copy): the load fails, as
    // partyMemberLoad always made it fail. Dropping him without a word is how Fallout 2 lost one.
    if (partyMemberLoadUnresolved() > 0) {
        trace_event(TRACE_ERR, "party-load-unresolved", "n=%d", partyMemberLoadUnresolved());
        return -1;
    }

    PlayCityMapMusic();
    critter_pc_set_name(LSData[slot_cursor].characterName);
    intface_redraw();
    refresh_box_bar_win();
    tile_refresh_display();
    if (isInCombat()) {
        scripts_request_combat(NULL);
    }
    return 0;
}

// 0x4714BC
static int GameMap2Slot(DB_FILE* stream)
{
    if (partyMemberPrepSave() == -1) {
        return -1;
    }

    // What this save writes into the slot, for the list at the end of SAVE.DAT (lsgWriteSlotManifest), and what the
    // last save here listed (SAVE.BAK by now), for what may be kept as it is.
    gLsSlotFiles.clear();
    lsgLoadOldManifest(slot_cursor);

    if (map_save_in_game(false) == -1) {
        return -1;
    }

    snprintf(str0, sizeof(str0), "%s\\*.%s", "MAPS", "SAV");

    char** fileNameList;
    int fileNameListLength = db_get_file_list(str0, &fileNameList, NULL, 0);
    if (fileNameListLength == -1) {
        return -1;
    }

    if (db_fwriteInt(stream, fileNameListLength) == -1) {
        db_free_file_list(&fileNameList, NULL);
        return -1;
    }

    if (fileNameListLength == 0) {
        db_free_file_list(&fileNameList, NULL);
        return -1;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);

    if (MapDirErase(gmpath, "SAV") == -1) {
        db_free_file_list(&fileNameList, NULL);
        return -1;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    strmfe(str0, "AUTOMAP.DB", "SAV");
    strcat(gmpath, str0);
    compat_remove(gmpath);

    for (int index = 0; index < fileNameListLength; index += 1) {
        char* string = fileNameList[index];
        if (db_fwrite(string, strlen(string) + 1, 1, stream) == -1) {
            db_free_file_list(&fileNameList, NULL);
            return -1;
        }

        snprintf(str0, sizeof(str0), "%s\\%s", "MAPS", string);
        snprintf(str1, sizeof(str1), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", slot_cursor + 1, string);
        if (copy_file(str0, str1) == -1) {
            db_free_file_list(&fileNameList, NULL);
            return -1;
        }
        gLsSlotFiles.push_back(string);
    }

    db_free_file_list(&fileNameList, NULL);

    strmfe(str0, "AUTOMAP.DB", "SAV");
    gLsSlotFiles.push_back(str0);
    snprintf(str1, sizeof(str1), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", slot_cursor + 1, str0);
    snprintf(str0, sizeof(str0), "%s\\%s", "MAPS", "AUTOMAP.DB");

    if (copy_file(str0, str1) == -1) {
        return -1;
    }

    snprintf(str0, sizeof(str0), "%s\\%s", "MAPS", "AUTOMAP.DB");
    DB_FILE* automap_stream = db_fopen(str0, "rb");
    if (automap_stream == NULL) {
        return -1;
    }

    int automap_size = db_filelength(automap_stream);
    if (automap_size == -1) {
        db_fclose(automap_stream);
        return -1;
    }

    db_fclose(automap_stream);

    if (db_fwriteInt(stream, automap_size) == -1) {
        return -1;
    }

    if (partyMemberUnPrepSave() == -1) {
        return -1;
    }

    return 0;
}

// 0x4717E0
static int SlotMap2Game(DB_FILE* stream)
{
    int fileNameListLength;
    if (db_freadInt(stream, &fileNameListLength) == -1) {
        return -1;
    }

    if (fileNameListLength == 0) {
        return -1;
    }

    snprintf(str0, sizeof(str0), "%s\\", "MAPS");
    if (MapDirErase(str0, "SAV") == -1) {
        return -1;
    }

    snprintf(str0, sizeof(str0), "%s\\%s\\%s", patches, "MAPS", "AUTOMAP.DB");
    compat_remove(str0);

    for (int index = 0; index < fileNameListLength; index += 1) {
        char fileName[COMPAT_MAX_PATH];
        if (mygets(fileName, stream) == -1) {
            break;
        }

        snprintf(str0, sizeof(str0), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", slot_cursor + 1, fileName);
        snprintf(str1, sizeof(str1), "%s\\%s", "MAPS", fileName);

        if (copy_file(str0, str1) == -1) {
            debug_printf("LOADSAVE: returning 7\n");
            return -1;
        }
    }

    const char* automapFileName = strmfe(str1, "AUTOMAP.DB", "SAV");
    snprintf(str0, sizeof(str0), "%s\\%s%.2d\\%s", "SAVEGAME", "SLOT", slot_cursor + 1, automapFileName);
    snprintf(str1, sizeof(str1), "%s\\%s", "MAPS", "AUTOMAP.DB");
    if (copy_file(str0, str1) == -1) {
        return -1;
    }

    int saved_automap_size;
    if (db_freadInt(stream, &saved_automap_size) == -1) {
        return -1;
    }

    DB_FILE* automap_stream = db_fopen(str1, "rb");
    if (automap_stream == NULL) {
        return -1;
    }

    int automap_size = db_filelength(automap_stream);
    if (automap_size == -1) {
        db_fclose(automap_stream);
        return -1;
    }

    db_fclose(automap_stream);
    if (saved_automap_size != automap_size) {
        return -1;
    }

    // NOTHING TO LOAD, AND THAT IS THE CORRECT STATE. A save taken on the world map has no map to
    // come back to, and this call used to die on map_load_in_game(".sav") and report "Unable to
    // load game." -- while the save itself had been written happily, because map_save_in_game bails
    // out early on an empty name and reports success. Vanilla could not reach Save from the world
    // map at all; our pad can, so it was quietly producing saves that could never be opened.
    //
    // "No map + the dude still in the object table" is exactly the state the game runs in whenever
    // the world map is up (obj_remove_all spares him via OBJECT_NO_REMOVE), so skipping the load
    // lands on a state the engine already knows how to be in. PrepLoad has already cleared
    // map_data.name, and load_world_map (a later handler) restores world_xpos / world_ypos /
    // our_town, so the position comes back on its own.
    // TEMP DIAG: prints the header map name for EVERY load, so a save that should have been
    // recognised as a world-map one but was not is visible too. STRIP with wm-armed.
    trace_event(TRACE_FLOW, "load-map", "name=\"%s\" worldMap=%d",
        LSData[slot_cursor].fileName,
        ls_saved_on_world_map(LSData[slot_cursor].fileName) ? 1 : 0);

    if (ls_saved_on_world_map(LSData[slot_cursor].fileName)) {
        debug_printf("LOADSAVE: save was taken on the world map -- no map to restore");
        ls_resume_world_map = true;
        return 0;
    }

    if (map_load_in_game(LSData[slot_cursor].fileName) == -1) {
        debug_printf("LOADSAVE: returning 13\n");
        return -1;
    }

    return 0;
}

// 0x471A44
static int mygets(char* dest, DB_FILE* stream)
{
    int index = 14;
    while (true) {
        int c = db_fgetc(stream);
        if (c == -1) {
            return -1;
        }

        index -= 1;

        *dest = c & 0xFF;
        dest += 1;

        if (index == -1 || c == '\0') {
            break;
        }
    }

    if (index == 0) {
        return -1;
    }

    return 0;
}

// 0x471A88
static int copy_file(const char* a1, const char* a2)
{
    DB_FILE* stream1;
    DB_FILE* stream2;
    int length;
    int chunk_length;
    void* buf;
    int result;

    stream1 = NULL;
    stream2 = NULL;
    buf = NULL;
    result = -1;

    stream1 = db_fopen(a1, "rb");
    if (stream1 == NULL) {
        goto out;
    }

    length = db_filelength(stream1);
    if (length == -1) {
        goto out;
    }

    stream2 = db_fopen(a2, "wb");
    if (stream2 == NULL) {
        goto out;
    }

    buf = mem_malloc(0xFFFF);
    if (buf == NULL) {
        goto out;
    }

    while (length != 0) {
        chunk_length = std::min(length, 0xFFFF);

        if (db_fread(buf, chunk_length, 1, stream1) != 1) {
            break;
        }

        if (db_fwrite(buf, chunk_length, 1, stream2) != 1) {
            break;
        }

        length -= chunk_length;
    }

    if (length != 0) {
        goto out;
    }

    result = 0;

out:

    if (stream1 != NULL) {
        db_fclose(stream1);
    }

    if (stream2 != NULL) {
        db_fclose(stream2);
    }

    if (buf != NULL) {
        mem_free(buf);
    }

    return result;
}

// 0x471C3C
void KillOldMaps()
{
    snprintf(str, sizeof(str), "%s\\", "MAPS");
    MapDirErase(str, "SAV");
}

// 0x471C68
int MapDirErase(const char* relativePath, const char* extension)
{
    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s*.%s", relativePath, extension);

    char** fileList;
    int fileListLength = db_get_file_list(path, &fileList, NULL, 0);
    if (fileListLength == -1) {
        return -1;
    }

    while (--fileListLength >= 0) {
        snprintf(path, sizeof(path), "%s\\%s%s", patches, relativePath, fileList[fileListLength]);
        if (compat_remove(path) != 0) {
            db_free_file_list(&fileList, NULL);
            return -1;
        }
    }
    db_free_file_list(&fileList, NULL);

    return 0;
}

// 0x471CFC
int MapDirEraseFile(const char* a1, const char* a2)
{
    char path[COMPAT_MAX_PATH];

    snprintf(path, sizeof(path), "%s\\%s%s", patches, a1, a2);
    if (compat_remove(path) != 0) {
        return -1;
    }

    return 0;
}

// 0x471D38
static int SaveBackup()
{
    debug_printf("\nLOADSAVE: Backing up save slot files..\n");

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    strcpy(str0, gmpath);

    strcat(str0, "SAVE.DAT");

    strmfe(str1, str0, "BAK");

    // Vanilla asks db_fopen for this path, which puts the data folder in front of it a second time: it never finds
    // SAVE.DAT, so no save ever had a backup, and one that failed half way took the slot's old save with it
    // (RestoreSave). Asked for where it is (2026-12-14). A SAVE.BAK left by a crash would refuse the rename.
    FILE* stream1 = compat_fopen(str0, "rb");
    if (stream1 != NULL) {
        fclose(stream1);
        compat_remove(str1);
        if (compat_rename(str0, str1) != 0) {
            return -1;
        }
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    snprintf(str0, sizeof(str0), "%s*.%s", gmpath, "SAV");

    char** fileList;
    int fileListLength = db_get_file_list(str0, &fileList, NULL, 0);
    if (fileListLength == -1) {
        return -1;
    }

    map_backup_count = fileListLength;

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    for (int index = fileListLength - 1; index >= 0; index--) {
        strcpy(str0, gmpath);
        strcat(str0, fileList[index]);

        strmfe(str1, str0, "BAK");
        if (compat_rename(str0, str1) != 0) {
            db_free_file_list(&fileList, NULL);
            return -1;
        }
    }

    db_free_file_list(&fileList, NULL);

    debug_printf("\nLOADSAVE: %d map files backed up.\n", fileListLength);

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);

    char* v1 = strmfe(str2, "AUTOMAP.DB", "SAV");
    snprintf(str0, sizeof(str0), "%s\\%s", gmpath, v1);

    char* v2 = strmfe(str2, "AUTOMAP.DB", "BAK");
    snprintf(str1, sizeof(str1), "%s\\%s", gmpath, v2);

    automap_db_flag = 0;

    DB_FILE* stream2 = db_fopen(str0, "rb");
    if (stream2 != NULL) {
        db_fclose(stream2);

        if (copy_file(str0, str1) == -1) {
            return -1;
        }

        automap_db_flag = 1;
    }

    return 0;
}

// 0x47200C
static int RestoreSave()
{
    debug_printf("\nLOADSAVE: Restoring save file backup...\n");

    EraseSave();

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    strcpy(str0, gmpath);
    strcat(str0, "SAVE.DAT");
    strmfe(str1, str0, "BAK");
    compat_remove(str0);

    if (compat_rename(str1, str0) != 0) {
        EraseSave();
        return -1;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    snprintf(str0, sizeof(str0), "%s*.%s", gmpath, "BAK");

    char** fileList;
    int fileListLength = db_get_file_list(str0, &fileList, NULL, 0);
    if (fileListLength == -1) {
        return -1;
    }

    if (fileListLength != map_backup_count) {
        // FIXME: Probably leaks fileList.
        EraseSave();
        return -1;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);

    for (int index = fileListLength - 1; index >= 0; index--) {
        strcpy(str0, gmpath);
        strcat(str0, fileList[index]);
        strmfe(str1, str0, "SAV");
        compat_remove(str1);
        if (compat_rename(str0, str1) != 0) {
            // FIXME: Probably leaks fileList.
            EraseSave();
            return -1;
        }
    }

    db_free_file_list(&fileList, NULL);

    if (!automap_db_flag) {
        return 0;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    char* v1 = strmfe(str2, "AUTOMAP.DB", "BAK");
    strcpy(str0, gmpath);
    strcat(str0, v1);

    char* v2 = strmfe(str2, "AUTOMAP.DB", "SAV");
    strcpy(str1, gmpath);
    strcat(str1, v2);

    if (compat_rename(str0, str1) != 0) {
        EraseSave();
        return -1;
    }

    return 0;
}

// 0x472344
static int LoadObjDudeCid(DB_FILE* stream)
{
    int value;

    if (db_freadInt(stream, &value) == -1) {
        return -1;
    }

    obj_dude->cid = value;

    return 0;
}

// 0x472368
static int SaveObjDudeCid(DB_FILE* stream)
{
    return db_fwriteInt(stream, obj_dude->cid);
}

// 0x472388
static int EraseSave()
{
    debug_printf("\nLOADSAVE: Erasing save(bad) slot...\n");

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    strcpy(str0, gmpath);
    strcat(str0, "SAVE.DAT");
    compat_remove(str0);

    snprintf(gmpath, sizeof(gmpath), "%s\\%s%.2d\\", "SAVEGAME", "SLOT", slot_cursor + 1);
    snprintf(str0, sizeof(str0), "%s*.%s", gmpath, "SAV");

    char** fileList;
    int fileListLength = db_get_file_list(str0, &fileList, NULL, 0);
    if (fileListLength == -1) {
        return -1;
    }

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);
    for (int index = fileListLength - 1; index >= 0; index--) {
        strcpy(str0, gmpath);
        strcat(str0, fileList[index]);
        compat_remove(str0);
    }

    db_free_file_list(&fileList, NULL);

    snprintf(gmpath, sizeof(gmpath), "%s\\%s\\%s%.2d\\", patches, "SAVEGAME", "SLOT", slot_cursor + 1);

    char* v1 = strmfe(str1, "AUTOMAP.DB", "SAV");
    strcpy(str0, gmpath);
    strcat(str0, v1);

    compat_remove(str0);

    return 0;
}

} // namespace fallout
