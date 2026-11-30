#include "game/gconfig.h"

#include <stdio.h>
#include <string.h>

#include "game/game_trace.h"
#include "platform_compat.h"
#include "plib/gnw/memory.h" // mem_free, for a command-line key taken out of a save

namespace fallout {

// A flag indicating if `game_config` was initialized.
//
// 0x504FD8
static bool gconfig_initialized = false;

// fallout.cfg
//
// 0x58CC20
Config game_config;

// NOTE: There are additional 4 bytes following this array at 0x58EA7C, which
// probably means it's size is 264 bytes.
//
// 0x58CC48
static char gconfig_file_name[COMPAT_MAX_PATH];

// ⚠️ A COMMAND-LINE VALUE ([section]key=value) IS FOR THIS RUN ONLY (2026-11-24). A self-played test sets
// MODS "Combat" Turn-based that way (run.js `cfg` lines and --cfg), and every save writes the WHOLE config:
// the first MODS close, fire-mode cycle or aimed-part bind would have made the test's value the folder's
// setting for every later run -- and the same for a player who launched with one. So each override is
// remembered with the value it hid, and a save writes that value in its place -- unless the game has
// changed the key since (then it is a choice made in the game, and it is kept).
#define GCONFIG_MAX_OVERRIDES 32

typedef struct GconfigOverride {
    char section[64];
    char key[64];
    char value[260]; // as the command line set it (read back from the config)
    char hidden[260]; // what it replaced
    bool hadHidden; // false: the key did not exist before the command line added it
} GconfigOverride;

static GconfigOverride gconfig_overrides[GCONFIG_MAX_OVERRIDES];
static int gconfig_override_count = 0;

// Finds every [section]key=value argument the way config_cmd_line_parse reads them, and records what the
// config holds for that key before the override lands.
static void gconfig_note_overrides(int argc, char** argv)
{
    gconfig_override_count = 0;
    for (int arg = 0; arg < argc && gconfig_override_count < GCONFIG_MAX_OVERRIDES; arg++) {
        const char* open = strchr(argv[arg], '[');
        if (open == NULL) {
            continue;
        }
        const char* close = strchr(open + 1, ']');
        const char* equals = close != NULL ? strchr(close + 1, '=') : NULL;
        if (close == NULL || equals == NULL) {
            continue;
        }

        GconfigOverride* o = &(gconfig_overrides[gconfig_override_count]);
        size_t sectionLen = (size_t)(close - (open + 1));
        // The key, trimmed as config_split_line trims it.
        const char* keyStart = close + 1;
        const char* keyEnd = equals;
        while (keyStart < keyEnd && (*keyStart == ' ' || *keyStart == '\t')) {
            keyStart++;
        }
        while (keyEnd > keyStart && (keyEnd[-1] == ' ' || keyEnd[-1] == '\t')) {
            keyEnd--;
        }
        size_t keyLen = (size_t)(keyEnd - keyStart);
        if (sectionLen == 0 || sectionLen >= sizeof(o->section) || keyLen == 0 || keyLen >= sizeof(o->key)) {
            continue;
        }
        memcpy(o->section, open + 1, sectionLen);
        o->section[sectionLen] = '\0';
        memcpy(o->key, keyStart, keyLen);
        o->key[keyLen] = '\0';

        char* hidden = NULL;
        o->hadHidden = config_get_string(&game_config, o->section, o->key, &hidden) && hidden != NULL;
        snprintf(o->hidden, sizeof(o->hidden), "%s", o->hadHidden ? hidden : "");
        o->value[0] = '\0';
        gconfig_override_count++;
    }
}

// After config_cmd_line_parse: what each override became.
static void gconfig_read_overrides()
{
    for (int i = 0; i < gconfig_override_count; i++) {
        GconfigOverride* o = &(gconfig_overrides[i]);
        char* now = NULL;
        if (config_get_string(&game_config, o->section, o->key, &now) && now != NULL) {
            snprintf(o->value, sizeof(o->value), "%s", now);
        }
    }
}

// Removes a key the command line added (there was nothing for it to hide).
static void gconfig_remove_key(const char* sectionKey, const char* key)
{
    int sectionIndex = assoc_search(&game_config, sectionKey);
    if (sectionIndex == -1) {
        return;
    }
    ConfigSection* section = (ConfigSection*)game_config.list[sectionIndex].data;
    int index = assoc_search(section, key);
    if (index == -1) {
        return;
    }
    char** value = (char**)section->list[index].data;
    mem_free(*value);
    *value = NULL;
    assoc_delete(section, key);
}

// The save itself, with every override still in force swapped for what it hid and put back after.
static bool gconfig_save_without_overrides()
{
    bool swapped[GCONFIG_MAX_OVERRIDES];
    for (int i = 0; i < gconfig_override_count; i++) {
        GconfigOverride* o = &(gconfig_overrides[i]);
        char* now = NULL;
        swapped[i] = config_get_string(&game_config, o->section, o->key, &now) && now != NULL
            && strcmp(now, o->value) == 0;
        if (!swapped[i]) {
            continue;
        }
        if (o->hadHidden) {
            config_set_string(&game_config, o->section, o->key, o->hidden);
        } else {
            gconfig_remove_key(o->section, o->key);
        }
    }

    bool ok = config_save(&game_config, gconfig_file_name, false);

    // What stayed out of the file, for a test to see (a Turn-based run's realtime_combat=0): one
    // key:run=<this run's value>:file=<what the file got, - for no line> per override.
    char held[256];
    held[0] = '\0';
    for (int i = 0; i < gconfig_override_count; i++) {
        if (swapped[i]) {
            GconfigOverride* o = &(gconfig_overrides[i]);
            config_set_string(&game_config, o->section, o->key, o->value);
            size_t len = strlen(held);
            snprintf(held + len, sizeof(held) - len, "%s%s:run=%s:file=%s", len != 0 ? " " : "", o->key, o->value,
                o->hadHidden ? o->hidden : "-");
        }
    }
    if (held[0] != '\0') {
        trace_event(TRACE_FLOW, "cfg-save", "held %s", held);
    }

    return ok;
}

// Inits main game config.
//
// `isMapper` is a flag indicating whether we're initing config for a main
// game, or a mapper. This value is `false` for the game itself.
//
// `argc` and `argv` are command line arguments. The engine assumes there is
// at least 1 element which is executable path at index 0. There is no
// additional check for `argc`, so it will crash if you pass NULL, or an empty
// array into `argv`.
//
// The executable path from `argv` is used resolve path to `fallout.cfg`,
// which should be in the same folder. This function provide defaults if
// `fallout.cfg` is not present, or cannot be read for any reason.
//
// Finally, this function merges key-value pairs from `argv` if any, see
// `config_cmd_line_parse` for expected format.
//
// 0x43D690
bool gconfig_init(bool isMapper, int argc, char** argv)
{
    char* sep;

    if (gconfig_initialized) {
        return false;
    }

    if (!config_init(&game_config)) {
        return false;
    }

    // Initialize defaults.
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_EXECUTABLE_KEY, "game");
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_DAT_KEY, "master.dat");
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_MASTER_PATCHES_KEY, "data");
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_CRITTER_DAT_KEY, "critter.dat");
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_CRITTER_PATCHES_KEY, "data");
    config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_LANGUAGE_KEY, ENGLISH);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_SCROLL_LOCK_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_INTERRUPT_WALK_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_ART_CACHE_SIZE_KEY, 8);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_COLOR_CYCLING_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_HASHING_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_SPLASH_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_FREE_SPACE_KEY, 20480);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_GAME_DIFFICULTY_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_COMBAT_DIFFICULTY_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_VIOLENCE_LEVEL_KEY, 3);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_TARGET_HIGHLIGHT_KEY, 2);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ITEM_HIGHLIGHT_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RUNNING_BURNING_GUY_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_COMBAT_MESSAGES_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_COMBAT_TAUNTS_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_LANGUAGE_FILTER_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RUNNING_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_SUBTITLES_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_COMBAT_SPEED_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_PLAYER_SPEED_KEY, 0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ANIM_SPEED_KEY, 1.0);
    // ⚠️ THE TUNED BALANCE (synced 2026-10-10). The realtime levers below were tuned in play, but
    // only ever in his own build/Release/fallout.cfg -- these defaults were still the first-pass
    // numbers, so the first release build (a fresh cfg) attacked at base 1.0 / factor 0.09, the
    // pairing he had already called "moc rychlé" in August. Every value here must match what he
    // plays; when a lever is retuned in his cfg, bring it here too. See balance-schemes.
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MOVE_SPEED_KEY, 1.3);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_WEAPON_SWAP_STAT_FACTOR_KEY, 0.09);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ANIM_ATTACK_STAT_FACTOR_KEY, 0.09);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_AP_REGEN_KEY, 0.666667);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_AP_REGEN_AGILITY_FACTOR_KEY, 0.05);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ATTACK_COOLDOWN_BASE_KEY, 2.6);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ATTACK_COOLDOWN_STAT_FACTOR_KEY, 0.12);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RUN_AP_COST_KEY, 8.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RUN_AP_ENDURANCE_FACTOR_KEY, 0.4);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RUN_RESUME_AP_KEY, 3);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_WALK_AP_COST_KEY, 2.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_NEAR_MULT_KEY, 1.2); // 1.4 until 2026-11-17 (his „dej 1,2 i do F1“)
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_FAR_MULT_KEY, 1.0); // 0.6 until 2026-11-18, 0.8 until 2026-11-19 (his „dej mi 1.2 a 1“)
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_FALLOFF_TILES_KEY, 12);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_NEAR_MULT_MOVING_KEY, 0.4);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_FAR_MULT_MOVING_KEY, 0.7);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REGEN_MOVING_NPC_KEY, 0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_COMBAT_SPEED_AP_MAX_KEY, 2.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_FLINCH_DT_FACTOR_KEY, 2.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_SEQ_INITIATIVE_POWER_KEY, 2.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_INITIATIVE_SPAN_KEY, 1.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_POST_DIALOG_GRACE_KEY, 1.5);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_KNOCKDOWN_DWELL_KEY, 1.7);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_ATTACK_COOLDOWN_SKILL_FACTOR_KEY, 0.15);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_SFX_BURST_DUCK_KEY, 0.0); // neutral since the sound rework: vanilla mixing
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_RANGED_POINT_HOLD_KEY, 2.0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_GUARD_JOIN_AGGRESSION_KEY, 20);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MEDIC_ENABLED_KEY, 1);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MEDIC_HP_FRACTION_KEY, 0.5);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MEDIC_ALLY_TILES_KEY, 3);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MEDIC_COOLDOWN_KEY, 6.0);
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_REALTIME_COMBAT_KEY, 1); // MODS "Combat": Realtime
#ifdef FALLOUT_RELEASE
    // The public build records nothing unless asked (trace_log=1 in fallout.cfg, for a bug report).
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_TRACE_LOG_KEY, 0);
#else
    config_set_value(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_TRACE_LOG_KEY, 1);
#endif
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_TEXT_BASE_DELAY_KEY, 3.5);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_TEXT_LINE_DELAY_KEY, 1.399994);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_BRIGHTNESS_KEY, 1.0);
    config_set_double(&game_config, GAME_CONFIG_PREFERENCES_KEY, GAME_CONFIG_MOUSE_SENSITIVITY_KEY, 1.0);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_INITIALIZE_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_DEVICE_KEY, -1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_PORT_KEY, -1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_IRQ_KEY, -1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_DMA_KEY, -1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_SOUNDS_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_MUSIC_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_SPEECH_KEY, 1);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_MASTER_VOLUME_KEY, 22281);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_MUSIC_VOLUME_KEY, 22281);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_SNDFX_VOLUME_KEY, 22281);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_SPEECH_VOLUME_KEY, 22281);
    config_set_value(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_CACHE_SIZE_KEY, 448);
    config_set_string(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_MUSIC_PATH1_KEY, "sound\\music\\");
    config_set_string(&game_config, GAME_CONFIG_SOUND_KEY, GAME_CONFIG_MUSIC_PATH2_KEY, "sound\\music\\");
    config_set_string(&game_config, GAME_CONFIG_DEBUG_KEY, GAME_CONFIG_MODE_KEY, "environment");
    config_set_value(&game_config, GAME_CONFIG_DEBUG_KEY, GAME_CONFIG_SHOW_TILE_NUM_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_DEBUG_KEY, GAME_CONFIG_SHOW_SCRIPT_MESSAGES_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_DEBUG_KEY, GAME_CONFIG_SHOW_LOAD_INFO_KEY, 0);
    config_set_value(&game_config, GAME_CONFIG_DEBUG_KEY, GAME_CONFIG_OUTPUT_MAP_DATA_INFO_KEY, 0);

    if (isMapper) {
        config_set_string(&game_config, GAME_CONFIG_SYSTEM_KEY, GAME_CONFIG_EXECUTABLE_KEY, "mapper");
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_OVERRIDE_LIBRARIAN_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_USE_ART_NOT_PROTOS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_REBUILD_PROTOS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_FIX_MAP_OBJECTS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_FIX_MAP_INVENTORY_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_IGNORE_REBUILD_ERRORS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_SHOW_PID_NUMBERS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_SAVE_TEXT_MAPS_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_RUN_MAPPER_AS_GAME_KEY, 0);
        config_set_value(&game_config, GAME_CONFIG_MAPPER_KEY, GAME_CONFIG_DEFAULT_F8_AS_GAME_KEY, 1);
    }

    // Make `fallout.cfg` file path.
    sep = strrchr(argv[0], '\\');
    if (sep != NULL) {
        *sep = '\0';
        snprintf(gconfig_file_name, sizeof(gconfig_file_name), "%s\\%s", argv[0], GAME_CONFIG_FILE_NAME);
        *sep = '\\';
    } else {
        strcpy(gconfig_file_name, GAME_CONFIG_FILE_NAME);
    }

    // Read contents of `fallout.cfg` into config. The values from the file
    // will override the defaults above.
    config_load(&game_config, gconfig_file_name, false);

    // Add key-values from command line, which overrides both defaults and
    // whatever was loaded from `fallout.cfg`. For this run only (gconfig_save_without_overrides).
    gconfig_note_overrides(argc, argv);
    config_cmd_line_parse(&game_config, argc, argv);
    gconfig_read_overrides();

    gconfig_initialized = true;

    return true;
}

// Saves game config into `fallout.cfg`.
//
// 0x43DD08
bool gconfig_save()
{
    if (!gconfig_initialized) {
        return false;
    }

    if (!gconfig_save_without_overrides()) {
        return false;
    }

    return true;
}

// Frees game config, optionally saving it.
//
// 0x43DD30
bool gconfig_exit(bool shouldSave)
{
    if (!gconfig_initialized) {
        return false;
    }

    bool result = true;

    if (shouldSave) {
        if (!gconfig_save_without_overrides()) {
            result = false;
        }
    }

    config_exit(&game_config);

    gconfig_initialized = false;

    return result;
}

} // namespace fallout
