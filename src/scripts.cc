#include "scripts.h"

#include <assert.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "actions.h"
#include "animation.h"
#include "art.h"
#include "automap.h"
#include "combat.h"
#include "critter.h"
#include "debug.h"
#include "dialog.h"
#include "elevator.h"
#include "endgame.h"
#include "export.h"
#include "game.h"
#include "game_dialog.h"
#include "game_mouse.h"
#include "game_movie.h"
#include "game_sound.h"
#include "game_version.h"
#include "input.h"
#include "memory.h"
#include "message.h"
#include "mod_config.h"
#include "object.h"
#include "party_member.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "proto.h"
#include "proto_instance.h"
#include "queue.h"
#include "random.h"
#include "scan_unimplemented.h"
#include "settings.h"
#include "sfall_arrays.h"
#include "sfall_global_scripts.h"
#include "stat.h"
#include "svga.h"
#include "tile.h"
#include "window.h"
#include "window_manager.h"
#include "window_manager_private.h"
#include "worldmap.h"

namespace fallout {

#define DIR_SEPARATOR '/'
#define SCRIPT_LIST_EXTENT_SIZE 16

// SFALL: Increase number of message lists for scripted dialogs.
// CE: In Sfall this increase is configurable with `BoostScriptDialogLimit`.
#define SCRIPT_DIALOG_MESSAGE_LIST_CAPACITY 10000

// added for script localization
static char gScriptLanguage[32];
static bool gScriptLanguageInitialized = false;

typedef struct ScriptsListEntry {
    char name[16];
    int local_vars_num;
} ScriptsListEntry;

typedef struct ScriptListExtent {
    Script scripts[SCRIPT_LIST_EXTENT_SIZE];
    // Number of scripts in the extent
    int length;
    struct ScriptListExtent* next;
} ScriptListExtent;

typedef struct ScriptList {
    ScriptListExtent* head;
    ScriptListExtent* tail;
    // Number of extents in the script list.
    int length;
    int nextScriptId;
} ScriptList;

static Program* scriptsCreateProgramByName(const char* name);
static void _doBkProcesses();
static void _script_chk_critters();
static void _script_chk_timed_events();
static int scriptsClearPendingRequests();
static int scriptLocateProcs(Script* scr);
static int scriptsLoadScriptsList();
static int scriptsFreeScriptsList();
static int scriptsGetFileName(int scriptIndex, char* name, size_t size);
static int _scr_header_load();
static int scriptWrite(Script* scr, File* stream);
static int scriptListExtentWrite(ScriptListExtent* a1, File* stream);
static int scriptRead(Script* scr, File* stream);
static int scriptListExtentRead(ScriptListExtent* a1, File* stream);
static int scriptGetNewId(int scriptType);
static int scriptsRemoveLocalVars(Script* script);
static int scriptsGetMessageList(int a1, MessageList** out_message_list);

// 0x50D6B8
static char _Error_2[] = "Error";

// 0x50D6C0
static char byte_50D6C0[] = "";

// Number of lines in scripts.lst
//
// 0x51C6AC
static int _num_script_indexes = 0;

// 0x51C6B0
static int gScriptsEnumerationScriptIndex = 0;

// 0x51C6B4
static ScriptListExtent* gScriptsEnumerationScriptListExtent = nullptr;

// 0x51C6B8
static int gScriptsEnumerationElevation = 0;

// 0x51C6BC
static bool _scr_SpatialsEnabled = true;

// 0x51C6C0
static ScriptList gScriptLists[SCRIPT_TYPE_COUNT];

// 0x51C710
static const char* gScriptsBasePath = "scripts\\";

// 0x51C714
static bool gScriptsEnabled = false;

// 0x51C718
static int _script_engine_run_critters = 0;

// 0x51C71C
static int _script_engine_game_mode = 0;

// Game time in ticks (1/10 second).
//
// 0x51C720
static unsigned int gGameTime = 302400;

// 0x51C724
static const int gGameTimeDaysPerMonth[12] = {
    31, // Jan
    28, // Feb
    31, // Mar
    30, // Apr
    31, // May
    30, // Jun
    31, // Jul
    31, // Aug
    30, // Sep
    31, // Oct
    30, // Nov
    31, // Dec
};

// 0x51C758
const char* gScriptProcNames[SCRIPT_PROC_COUNT] = {
    "no_p_proc",
    "start",
    "spatial_p_proc",
    "description_p_proc",
    "pickup_p_proc",
    "drop_p_proc",
    "use_p_proc",
    "use_obj_on_p_proc",
    "use_skill_on_p_proc",
    "none_x_bad",
    "none_x_bad",
    "talk_p_proc",
    "critter_p_proc",
    "combat_p_proc",
    "damage_p_proc",
    "map_enter_p_proc",
    "map_exit_p_proc",
    "create_p_proc",
    "destroy_p_proc",
    "none_x_bad",
    "none_x_bad",
    "look_at_p_proc",
    "timed_event_p_proc",
    "map_update_p_proc",
    "push_p_proc",
    "is_dropping_p_proc",
    "combat_is_starting_p_proc",
    "combat_is_over_p_proc",
};

// scripts.lst
//
// 0x51C7C8
static ScriptsListEntry* gScriptsListEntries = nullptr;

// 0x51C7CC
static int gScriptsListEntriesLength = 0;

// 0x51C7D4
static int _cur_id = 4;

// 0x51C7DC
static int _count_ = 0;

// 0x51C7E0
static int _last_time__ = 0;

// 0x51C7E4
static int _last_light_time = 0;

// 0x51C7E8
static Object* _scrQueueTestObj = nullptr;

// 0x51C7EC
static int _scrQueueTestValue = 0;

// 0x51C7F0
static char* _err_str = _Error_2;

// 0x51C7F4
static char* _blank_str = byte_50D6C0;

// 0x664954
static unsigned int gScriptsRequests;

// 0x664958
static CombatStartData gScriptsRequestedCSD;

// 0x664980
static CombatStartData gScriptsCSD;

// 0x6649A8
static int gScriptsRequestedElevatorType;

// 0x6649AC
static int gScriptsRequestedElevatorLevel;

// 0x6649B0
static int gScriptsRequestedExplosionTile;

// 0x6649B4
static int gScriptsRequestedExplosionElevation;

// 0x6649B8
static int gScriptsRequestedExplosionMinDamage;

// 0x6649BC
static int gScriptsRequestedExplosionMaxDamage;

// 0x6649C0
static Object* gScriptsRequestedDialogWith;

// 0x6649C4
static Object* gScriptsRequestedLootingBy;

// 0x6649C8
static Object* gScriptsRequestedLootingFrom;

// 0x6649CC
static Object* gScriptsRequestedStealingBy;

// 0x6649D0
static Object* gScriptsRequestedStealingFrom;

// 0x6649D4
static MessageList _script_dialog_msgs[SCRIPT_DIALOG_MESSAGE_LIST_CAPACITY];

// scr.msg
//
// 0x667724
static MessageList gScrMessageList;

// 0x667748
static int _lasttime;

// 0x66774C
static bool _set;

// 0x667750
static char _tempStr1[20];

// Returns game time in ticks (1/10 second).
//
// 0x4A3330
unsigned int gameTimeGetTime()
{
    return gGameTime;
}

// 0x4A3338
void gameTimeGetDate(int* monthPtr, int* dayPtr, int* yearPtr)
{
    int year = (gGameTime / GAME_TIME_TICKS_PER_DAY + settings.mod_settings.start_day) / 365 + settings.mod_settings.start_year;
    int month = settings.mod_settings.start_month;
    int day = (gGameTime / GAME_TIME_TICKS_PER_DAY + settings.mod_settings.start_day) % 365;

    while (1) {
        int daysInMonth = gGameTimeDaysPerMonth[month];
        if (day < daysInMonth) {
            break;
        }

        month++;
        day -= daysInMonth;

        if (month == 12) {
            year++;
            month = 0;
        }
    }

    if (dayPtr != nullptr) {
        *dayPtr = day + 1;
    }

    if (monthPtr != nullptr) {
        *monthPtr = month + 1;
    }

    if (yearPtr != nullptr) {
        *yearPtr = year;
    }
}

// Returns game hour/minute in military format (hhmm).
//
// Examples:
// - 8:00 A.M. -> 800
// - 3:00 P.M. -> 1500
// - 11:59 P.M. -> 2359
//
// game_time_hour
// 0x4A33C8
int gameTimeGetHour()
{
    return 100 * ((gGameTime / 600) / 60 % 24) + (gGameTime / 600) % 60;
}

// Returns time string (h:mm)
//
// 0x4A3420
char* gameTimeGetTimeString()
{
    // 0x66772C
    static char hour_str[7];

    snprintf(hour_str, sizeof(hour_str), "%d:%02d", (gGameTime / 600) / 60 % 24, (gGameTime / 600) % 60);
    return hour_str;
}

// TODO: Make unsigned.
//
// 0x4A347C
void gameTimeSetTime(unsigned int time)
{
    if (time == 0) {
        time = 1;
    }

    gGameTime = time;
}

// 0x4A34CC
void gameTimeAddTicks(int ticks)
{
    gGameTime += ticks;

    int v1 = 0;

    unsigned int year = gGameTime / GAME_TIME_TICKS_PER_YEAR;
    if (year >= 13) {
        endgameSetupDeathEnding(ENDGAME_DEATH_ENDING_REASON_TIMEOUT);
        _game_user_wants_to_quit = 2;
    }

    // FIXME: This condition will never be true.
    if (v1) {
        gameTimeEventProcess(nullptr, nullptr);
    }
}

// 0x4A3518
void gameTimeAddSeconds(int seconds)
{
    // NOTE: Uninline.
    gameTimeAddTicks(seconds * 10);
}

// 0x4A3570
int gameTimeScheduleUpdateEvent()
{
    int v1 = 10 * (60 * (60 - (gGameTime / 600) % 60 - 1) + 3600 * (24 - (gGameTime / 600) / 60 % 24 - 1) + 60);
    if (queueAddEvent(v1, nullptr, nullptr, EVENT_TYPE_GAME_TIME) == -1) {
        return -1;
    }

    if (gMapHeader.name[0] != '\0') {
        if (queueAddEvent(600, nullptr, nullptr, EVENT_TYPE_MAP_UPDATE_EVENT) == -1) {
            return -1;
        }
    }

    return 0;
}

// 0x4A3620
int gameTimeEventProcess(Object* obj, void* data)
{
    int movie_index;
    int stopProcess;

    movie_index = -1;

    debugPrint("\nQUEUE PROCESS: Midnight!");

    if (gameMovieIsPlaying()) {
        return 0;
    }

    objectUnjamAll();

    if (IS_FALLOUT_1()) {
        // F1 ENDGAME - water chip countdown. Mirrors gtime_q_process from
        // F1's scripts.cc. Runs once per in-game day, from the midnight
        // queue handler.
        int waterChipFound = gameGetGlobalVar(F1_GVAR_FIND_WATER_CHIP);
        int water = gameGetGlobalVar(F1_GVAR_VAULT_WATER);

        if (waterChipFound != 2 && water > 0) {
            water -= 1;
            gameSetGlobalVar(F1_GVAR_VAULT_WATER, water);

            if (!_gdialogActive()) {
                if (water <= 100 && !gameMovieIsSeen(gMovieBoil1)) {
                    movie_index = gMovieBoil1;
                } else if (water <= 50 && !gameMovieIsSeen(gMovieBoil2)) {
                    movie_index = gMovieBoil2;
                } else if (water == 0) {
                    movie_index = gMovieBoil3;
                }
            }
        }

        if (movie_index != -1) {
            int flags = (movie_index == gMovieBoil3)
                ? GAME_MOVIE_FADE_IN | GAME_MOVIE_STOP_MUSIC
                : GAME_MOVIE_FADE_IN | GAME_MOVIE_FADE_OUT | GAME_MOVIE_STOP_MUSIC;

            gameMoviePlay(movie_index, flags);
            tileWindowRefresh();

            if (movie_index == gMovieBoil3) {
                _game_user_wants_to_quit = 2;
            } else {
                movie_index = -1;
            }
        }
    } else {
        if (!_gdialogActive()) {
            _scriptsCheckGameEvents(&movie_index, -1);
        }
    }

    stopProcess = critterCheckRadiationEvent(gDude);

    queueClearByEventType(EVENT_TYPE_GAME_TIME, nullptr);
    gameTimeScheduleUpdateEvent();

    if (movie_index != -1) {
        stopProcess = 1;
    }

    return stopProcess;
}

// 0x4A3690
int _scriptsCheckGameEvents(int* moviePtr, int window)
{
    int movie = -1;
    int movieFlags = GAME_MOVIE_FADE_IN | GAME_MOVIE_FADE_OUT | GAME_MOVIE_PAUSE_MUSIC;
    bool endgame = false;
    bool adjustRep = false;

    int day = gGameTime / GAME_TIME_TICKS_PER_DAY;

    // FISSION: The artimer/Afailed movie sequence is Fallout 2's Enclave
    // storyline (Arroyo destroyed, Vault 13 taken, etc.). It loads F2-only
    // backdrop maps by index - notably map 149, which does not exist in F1's
    // converted maps.txt and previously caused a "MAPS\.MAP" black screen.
    // In F1 mode, none of these cutscenes should fire.
    if (!IS_FALLOUT_1()) {
        if (gameGetGlobalVar(GVAR_ENEMY_ARROYO)) {
            movie = gMovieAfailed;
            movieFlags = GAME_MOVIE_FADE_IN | GAME_MOVIE_STOP_MUSIC;
            endgame = true;
        } else {
            if (day >= settings.mod_settings.movie_timer_artimer4 || gameGetGlobalVar(GVAR_FALLOUT_2) >= 3) {
                movie = gMovieArtimer4;
                if (!gameMovieIsSeen(gMovieArtimer4)) {
                    adjustRep = true;
                    wmAreaSetVisibleState(CITY_ARROYO, 0, 1);
                    wmAreaSetVisibleState(CITY_DESTROYED_ARROYO, 1, 1);
                    wmAreaMarkVisitedState(CITY_DESTROYED_ARROYO, 2);
                }
            } else if (day >= settings.mod_settings.movie_timer_artimer3 && gameGetGlobalVar(GVAR_FALLOUT_2) != 3) {
                adjustRep = true;
                movie = gMovieArtimer3;
            } else if (day >= settings.mod_settings.movie_timer_artimer2 && gameGetGlobalVar(GVAR_FALLOUT_2) != 3) {
                adjustRep = true;
                movie = gMovieArtimer2;
            } else if (day >= settings.mod_settings.movie_timer_artimer1 && gameGetGlobalVar(GVAR_FALLOUT_2) != 3) {
                adjustRep = true;
                movie = gMovieArtimer1;
            }
        }

        if (movie != -1) {
            if (gameMovieIsSeen(movie)) {
                movie = -1;
            } else {
                if (window != -1) {
                    windowHide(window);
                }

                gameMoviePlay(movie, movieFlags);

                if (window != -1) {
                    windowShow(window);
                }

                if (adjustRep) {
                    int rep = gameGetGlobalVar(GVAR_TOWN_REP_ARROYO);
                    gameSetGlobalVar(GVAR_TOWN_REP_ARROYO, rep - 15);
                }
            }
        }

        if (endgame) {
            _game_user_wants_to_quit = 2;
        }
    }

    // tileWindowRefresh runs in both modes when not ending the game.
    // In F1 mode we never enter the endgame branch, so this is always safe.
    if (!endgame) {
        tileWindowRefresh();
    }

    if (moviePtr != nullptr) {
        *moviePtr = movie;
    }

    return 0;
}

// 0x4A382C
int mapUpdateEventProcess(Object* obj, void* data)
{
    scriptsExecMapUpdateScripts(SCRIPT_PROC_MAP_UPDATE);

    queueClearByEventType(EVENT_TYPE_MAP_UPDATE_EVENT, nullptr);

    if (gMapHeader.name[0] == '\0') {
        return 0;
    }

    if (queueAddEvent(600, nullptr, nullptr, EVENT_TYPE_MAP_UPDATE_EVENT) != -1) {
        return 0;
    }

    return -1;
}

// new_obj_id
// 0x4A386C
int scriptsNewObjectId()
{
    Object* ptr;

    do {
        _cur_id++;
        ptr = objectFindFirst();

        while (ptr) {
            if (_cur_id == ptr->id) {
                break;
            }

            ptr = objectFindNext();
        }
    } while (ptr);

    if (_cur_id >= 18000) {
        debugPrint("\n    ERROR: new_obj_id() !!!! Picked PLAYER ID!!!!");
    }

    _cur_id++;

    return _cur_id;
}

// 0x4A390C
int scriptGetSid(Program* program)
{
    for (int type = 0; type < SCRIPT_TYPE_COUNT; type++) {
        ScriptListExtent* extent = gScriptLists[type].head;
        while (extent != nullptr) {
            for (int index = 0; index < extent->length; index++) {
                Script* script = &(extent->scripts[index]);
                if (script->program == program) {
                    return script->sid;
                }
            }
            extent = extent->next;
        }
    }

    return -1;
}

// 0x4A39AC
Object* scriptGetSelf(Program* program)
{
    int sid = scriptGetSid(program);

    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        return nullptr;
    }

    if (script->owner != nullptr) {
        return script->owner;
    }

    if (SID_TYPE(sid) != SCRIPT_TYPE_SPATIAL) {
        return nullptr;
    }

    Object* object;
    int fid = buildFid(OBJ_TYPE_INTERFACE, 3, 0, 0, 0);
    objectCreateWithFidPid(&object, fid, -1);
    objectHide(object, nullptr);
    _obj_toggle_flat(object, nullptr);
    object->sid = sid;

    // NOTE: Redundant, we've already obtained script earlier. Probably
    // inlining.
    Script* v1;
    if (scriptGetScript(sid, &v1) == -1) {
        // FIXME: this is clearly an error, but I guess it's never reached since
        // we've already obtained script for given sid earlier.
        return (Object*)-1;
    }

    object->id = scriptsNewObjectId();
    v1->ownerId = object->id;
    v1->owner = object;

    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        Script* spatialScript = scriptGetFirstSpatialScript(elevation);
        while (spatialScript != nullptr) {
            if (spatialScript == script) {
                objectSetLocation(object, builtTileGetTile(script->sp.built_tile), elevation, nullptr);
                return object;
            }
            spatialScript = scriptGetNextSpatialScript();
        }
    }

    return object;
}

// 0x4A3B0C
int scriptSetObjects(int sid, Object* source, Object* target)
{
    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        return -1;
    }

    script->source = source;
    script->target = target;

    return 0;
}

// 0x4A3B34
void scriptSetFixedParam(int sid, int value)
{
    Script* script;
    if (scriptGetScript(sid, &script) != -1) {
        script->fixedParam = value;
    }
}

// 0x4A3B54
int scriptSetActionBeingUsed(int sid, int value)
{
    Script* scr;

    if (scriptGetScript(sid, &scr) == -1) {
        return -1;
    }

    scr->actionBeingUsed = value;

    return 0;
}

// 0x4A3B74
static Program* scriptsCreateProgramByName(const char* name)
{
    char path[COMPAT_MAX_PATH];
    Program* program = nullptr;

    // Try localized path first
    if (gScriptLanguageInitialized) {
        snprintf(path, sizeof(path), "%sscripts%c%s%c%s.int",
            _cd_path_base, DIR_SEPARATOR, gScriptLanguage, DIR_SEPARATOR, name);

        // check if file exists
        File* testFile = fileOpen(path, "rb");
        if (testFile != nullptr) {
            fileClose(testFile);
            program = programCreateByPath(path);
            if (program != nullptr) {
                return program;
            }
        }
    }

    // Fall back to default path if localized doesn't exist
    snprintf(path, sizeof(path), "%s%s%s.int",
        _cd_path_base, gScriptsBasePath, name);

    return programCreateByPath(path);
}

// 0x4A3C2C
static void _doBkProcesses()
{
    if (!_set) {
        _lasttime = _get_bk_time();
        _set = 1;
    }

    int v0 = _get_bk_time();
    if (gScriptsEnabled) {
        _lasttime = v0;

        // NOTE: There is a loop at 0x4A3C64, consisting of one iteration, going
        // downwards from 1.
        for (int index = 0; index < 1; index++) {
            _updatePrograms();
        }
    }

    scriptWindowUpdateAll();

    if (gScriptsEnabled && _script_engine_run_critters) {
        // SFALL: Fix to prevent the execution of critter_p_proc and game events
        // when playing movies.
        if (!_gdialogActive() && !gameMovieIsPlaying()) {
            _script_chk_critters();
            _script_chk_timed_events();
        }
    }
}

// 0x4A3CA0
static void _script_chk_critters()
{
    if (!_gdialogActive() && !isInCombat()) {
        ScriptList* scriptList = &(gScriptLists[SCRIPT_TYPE_CRITTER]);

        // Count total critter scripts
        int scriptsCount = 0;
        ScriptListExtent* extent = scriptList->head;
        while (extent != nullptr) {
            scriptsCount += extent->length;
            extent = extent->next;
        }

        if (scriptsCount == 0) return; // nothing to do

        // Advance round?robin counter
        _count_ = (_count_ + 1) % scriptsCount;

        // Find the extent containing the chosen script
        int remaining = _count_;
        extent = scriptList->head;
        while (extent != nullptr && remaining >= extent->length) {
            remaining -= extent->length;
            extent = extent->next;
        }

        if (extent != nullptr) {
            Script* script = &(extent->scripts[remaining]);

            int proc = isInCombat() ? SCRIPT_PROC_COMBAT : SCRIPT_PROC_CRITTER;
            scriptExecProc(script->sid, proc);
        }
    }
}

// TODO: Check.
//
// 0x4A3D84
static void _script_chk_timed_events()
{
    int v0 = _get_bk_time();

    int v1 = false;
    if (!isInCombat()) {
        v1 = true;
    }

    if (gameGetState() != GAME_STATE_4) {
        if (getTicksBetween(v0, _last_light_time) >= 30000) {
            _last_light_time = v0;
            scriptsExecMapUpdateScripts(SCRIPT_PROC_MAP_UPDATE);
        }
    } else {
        v1 = false;
    }

    if (getTicksBetween(v0, _last_time__) >= 100) {
        _last_time__ = v0;
        if (!isInCombat()) {
            gGameTime += 1;
        }
        v1 = true;
    }

    if (v1) {
        while (!queueIsEmpty()) {
            if (gameTimeGetTime() < queueGetNextEventTime()) {
                break;
            }

            queueProcessEvents();
        }
    }
}

// 0x4A3E30
void _scrSetQueueTestVals(Object* a1, int a2)
{
    _scrQueueTestObj = a1;
    _scrQueueTestValue = a2;
}

// 0x4A3E3C
int _scrQueueRemoveFixed(Object* obj, void* data)
{
    ScriptEvent* scriptEvent = (ScriptEvent*)data;
    return obj == _scrQueueTestObj && scriptEvent->fixedParam == _scrQueueTestValue;
}

// 0x4A3E60
int scriptAddTimerEvent(int sid, int delay, int param)
{
    ScriptEvent* scriptEvent = (ScriptEvent*)internal_malloc(sizeof(*scriptEvent));
    if (scriptEvent == nullptr) {
        return -1;
    }

    scriptEvent->sid = sid;
    scriptEvent->fixedParam = param;

    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        internal_free(scriptEvent);
        return -1;
    }

    if (queueAddEvent(delay, script->owner, scriptEvent, EVENT_TYPE_SCRIPT) == -1) {
        internal_free(scriptEvent);
        return -1;
    }

    return 0;
}

// 0x4A3EDC
int scriptEventWrite(File* stream, void* data)
{
    ScriptEvent* scriptEvent = (ScriptEvent*)data;

    if (fileWriteInt32(stream, scriptEvent->sid) == -1)
        return -1;
    if (fileWriteInt32(stream, scriptEvent->fixedParam) == -1)
        return -1;

    return 0;
}

// 0x4A3F04
int scriptEventRead(File* stream, void** dataPtr)
{
    ScriptEvent* scriptEvent = (ScriptEvent*)internal_malloc(sizeof(*scriptEvent));
    if (scriptEvent == nullptr) {
        return -1;
    }

    if (fileReadInt32(stream, &(scriptEvent->sid)) == -1)
        goto err;
    if (fileReadInt32(stream, &(scriptEvent->fixedParam)) == -1)
        goto err;

    *dataPtr = scriptEvent;

    return 0;

err:

    // there is a memory leak in original code, free is not called
    internal_free(scriptEvent);

    return -1;
}

// 0x4A3F4C
int scriptEventProcess(Object* obj, void* data)
{
    ScriptEvent* scriptEvent = (ScriptEvent*)data;

    Script* script;
    if (scriptGetScript(scriptEvent->sid, &script) == -1) {
        return 0;
    }

    script->fixedParam = scriptEvent->fixedParam;

    scriptExecProc(scriptEvent->sid, SCRIPT_PROC_TIMED);

    return 0;
}

// 0x4A3F80
static int scriptsClearPendingRequests()
{
    gScriptsRequests = 0;
    return 0;
}

// NOTE: Inlined.
//
// 0x4A3F90
int _scripts_clear_combat_requests(Script* script)
{
    if ((gScriptsRequests & SCRIPT_REQUEST_COMBAT) != 0 && gScriptsRequestedCSD.attacker == script->owner) {
        gScriptsRequests &= ~(SCRIPT_REQUEST_0x0400 | SCRIPT_REQUEST_COMBAT);
    }
    return 0;
}

// 0x4A3FB4
int scriptsHandleRequests()
{
    if (gScriptsRequests == 0) {
        return 0;
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_COMBAT) != 0) {
        if (!_action_explode_running()) {
            // entering combat
            gScriptsRequests &= ~(SCRIPT_REQUEST_0x0400 | SCRIPT_REQUEST_COMBAT);
            memcpy(&gScriptsCSD, &gScriptsRequestedCSD, sizeof(gScriptsCSD));

            if ((gScriptsRequests & SCRIPT_REQUEST_0x40) != 0) {
                gScriptsRequests &= ~SCRIPT_REQUEST_0x40;
                _combat(nullptr);
            } else {
                _combat(&gScriptsCSD);
                memset(&gScriptsCSD, 0, sizeof(gScriptsCSD));
            }
        }
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_TOWN_MAP) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_TOWN_MAP;
        wmTownMap();
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_WORLD_MAP) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_WORLD_MAP;
        wmWorldMap();
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_ELEVATOR) != 0) {
        int map = gMapHeader.index;
        int elevation = gScriptsRequestedElevatorLevel;
        int tile = -1;

        gScriptsRequests &= ~SCRIPT_REQUEST_ELEVATOR;

        if (elevatorSelectLevel(gScriptsRequestedElevatorType, &map, &elevation, &tile) != -1) {
            automapSaveCurrent();

            if (map == gMapHeader.index) {
                if (elevation == gElevation) {
                    reg_anim_clear(gDude);
                    objectSetRotation(gDude, ROTATION_SE, nullptr);
                    objectAttemptPlacement(gDude, tile, elevation, 0);
                } else {
                    Object* elevatorDoors = objectFindFirstAtElevation(gDude->elevation);
                    while (elevatorDoors != nullptr) {
                        int pid = elevatorDoors->pid;
                        if (PID_TYPE(pid) == OBJ_TYPE_SCENERY
                            && (pid == PROTO_ID_BROTHERHOOD_DOOR || pid == PROTO_ID_ELEVATOR_DOOR || pid == PROTO_ID_ELEVATOR_DOOR_ALT)
                            && tileDistanceBetween(elevatorDoors->tile, gDude->tile) <= 4) {
                            break;
                        }
                        elevatorDoors = objectFindNextAtElevation();
                    }

                    reg_anim_clear(gDude);
                    objectSetRotation(gDude, ROTATION_SE, nullptr);
                    objectAttemptPlacement(gDude, tile, elevation, 0);

                    if (elevatorDoors != nullptr) {
                        objectSetFrame(elevatorDoors, 0, nullptr);
                        objectSetLocation(elevatorDoors, elevatorDoors->tile, elevatorDoors->elevation, nullptr);
                        elevatorDoors->flags &= ~OBJECT_OPEN_DOOR;
                        elevatorDoors->data.scenery.door.openFlags &= ~0x01;
                        _obj_rebuild_all_light();
                    } else {
                        debugPrint("\nWarning: Elevator: Couldn't find old elevator doors!");
                    }
                }
            } else {
                Object* elevatorDoors = objectFindFirstAtElevation(gDude->elevation);
                while (elevatorDoors != nullptr) {
                    int pid = elevatorDoors->pid;
                    if (PID_TYPE(pid) == OBJ_TYPE_SCENERY
                        && (pid == PROTO_ID_BROTHERHOOD_DOOR || pid == PROTO_ID_ELEVATOR_DOOR || pid == PROTO_ID_ELEVATOR_DOOR_ALT)
                        && tileDistanceBetween(elevatorDoors->tile, gDude->tile) <= 4) {
                        break;
                    }
                    elevatorDoors = objectFindNextAtElevation();
                }

                if (elevatorDoors != nullptr) {
                    objectSetFrame(elevatorDoors, 0, nullptr);
                    objectSetLocation(elevatorDoors, elevatorDoors->tile, elevatorDoors->elevation, nullptr);
                    elevatorDoors->flags &= ~OBJECT_OPEN_DOOR;
                    elevatorDoors->data.scenery.door.openFlags &= ~0x01;
                    _obj_rebuild_all_light();
                } else {
                    debugPrint("\nWarning: Elevator: Couldn't find old elevator doors!");
                }

                MapTransition transition;
                memset(&transition, 0, sizeof(transition));

                transition.map = map;
                transition.elevation = elevation;
                transition.tile = tile;
                transition.rotation = ROTATION_SE;

                mapSetTransition(&transition);
            }
        }
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_EXPLOSION) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_EXPLOSION;
        actionExplode(gScriptsRequestedExplosionTile, gScriptsRequestedExplosionElevation, gScriptsRequestedExplosionMinDamage, gScriptsRequestedExplosionMaxDamage, nullptr, 1);
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_DIALOG) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_DIALOG;
        gameDialogEnter(gScriptsRequestedDialogWith, 0);
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_ENDGAME) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_ENDGAME;
        endgamePlaySlideshow();
        endgamePlayMovie();
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_LOOTING) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_LOOTING;
        inventoryOpenLooting(gScriptsRequestedLootingBy, gScriptsRequestedLootingFrom);
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_STEALING) != 0) {
        gScriptsRequests &= ~SCRIPT_REQUEST_STEALING;
        inventoryOpenStealing(gScriptsRequestedStealingBy, gScriptsRequestedStealingFrom);
    }

    DeleteAllTempArrays();

    return 0;
}

// 0x4A43A0
int _scripts_check_state_in_combat()
{
    if ((gScriptsRequests & SCRIPT_REQUEST_ELEVATOR) != 0) {
        int map = gMapHeader.index;
        int elevation = gScriptsRequestedElevatorLevel;
        int tile = -1;

        if (elevatorSelectLevel(gScriptsRequestedElevatorType, &map, &elevation, &tile) != -1) {
            automapSaveCurrent();

            if (map == gMapHeader.index) {
                if (elevation == gElevation) {
                    reg_anim_clear(gDude);
                    objectSetRotation(gDude, ROTATION_SE, nullptr);
                    objectAttemptPlacement(gDude, tile, elevation, 0);
                } else {
                    Object* elevatorDoors = objectFindFirstAtElevation(gDude->elevation);
                    while (elevatorDoors != nullptr) {
                        int pid = elevatorDoors->pid;
                        if (PID_TYPE(pid) == OBJ_TYPE_SCENERY
                            && (pid == PROTO_ID_BROTHERHOOD_DOOR || pid == PROTO_ID_ELEVATOR_DOOR || pid == PROTO_ID_ELEVATOR_DOOR_ALT)
                            && tileDistanceBetween(elevatorDoors->tile, gDude->tile) <= 4) {
                            break;
                        }
                        elevatorDoors = objectFindNextAtElevation();
                    }

                    reg_anim_clear(gDude);
                    objectSetRotation(gDude, ROTATION_SE, nullptr);
                    objectAttemptPlacement(gDude, tile, elevation, 0);

                    if (elevatorDoors != nullptr) {
                        objectSetFrame(elevatorDoors, 0, nullptr);
                        objectSetLocation(elevatorDoors, elevatorDoors->tile, elevatorDoors->elevation, nullptr);
                        elevatorDoors->flags &= ~OBJECT_OPEN_DOOR;
                        elevatorDoors->data.scenery.door.openFlags &= ~0x01;
                        _obj_rebuild_all_light();
                    } else {
                        debugPrint("\nWarning: Elevator: Couldn't find old elevator doors!");
                    }
                }
            } else {
                MapTransition transition;
                memset(&transition, 0, sizeof(transition));

                transition.map = map;
                transition.elevation = elevation;
                transition.tile = tile;
                transition.rotation = ROTATION_SE;

                mapSetTransition(&transition);
            }
        }
    }

    if ((gScriptsRequests & SCRIPT_REQUEST_LOOTING) != 0) {
        inventoryOpenLooting(gScriptsRequestedLootingBy, gScriptsRequestedLootingFrom);
    }

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    return 0;
}

// 0x4A457C
int scriptsRequestCombat(CombatStartData* combat)
{
    if ((gScriptsRequests & SCRIPT_REQUEST_0x0400) != 0) {
        return -1;
    }

    if (combat) {
        memcpy(&gScriptsRequestedCSD, combat, sizeof(gScriptsRequestedCSD));
    } else {
        gScriptsRequests |= SCRIPT_REQUEST_0x40;
    }

    gScriptsRequests |= SCRIPT_REQUEST_COMBAT;

    return 0;
}

// Likely related to random encounter, ala scriptsRequestRandomEncounter RELEASE
//
// 0x4A45D4
void _scripts_request_combat_locked(CombatStartData* combat)
{
    if (combat != nullptr) {
        memcpy(&gScriptsRequestedCSD, combat, sizeof(gScriptsRequestedCSD));
    } else {
        gScriptsRequests |= SCRIPT_REQUEST_0x40;
    }

    gScriptsRequests |= (SCRIPT_REQUEST_0x0400 | SCRIPT_REQUEST_COMBAT);
}

// 0x4A461C
void scripts_request_townmap()
{
    if (isInCombat()) {
        _game_user_wants_to_quit = 1;
    }

    gScriptsRequests |= SCRIPT_REQUEST_TOWN_MAP;
}

// request_world_map()
// 0x4A4644
void scriptsRequestWorldMap()
{
    if (isInCombat()) {
        _game_user_wants_to_quit = 1;
    }

    gScriptsRequests |= SCRIPT_REQUEST_WORLD_MAP;
}

// scripts_request_elevator
// 0x4A466C
int scriptsRequestElevator(Object* a1, int a2)
{
    int elevatorType = a2;
    int elevatorLevel = gElevation;

    int tile = a1->tile;
    if (tile == -1) {
        debugPrint("\nError: scripts_request_elevator! Bad tile num");
        return -1;
    }

    // In the following code we are looking for an elevator. 5 tiles in each direction
    tile = tile - (HEX_GRID_WIDTH * 5) - 5; // left upper corner

    Object* obj;
    for (int y = -5; y < 5; y++) {
        for (int x = -5; x < 5; x++) {
            obj = objectFindFirstAtElevation(a1->elevation);
            while (obj != nullptr) {
                if (tile == obj->tile && obj->pid == PROTO_ID_ELEVATOR_STUB) {
                    break;
                }

                obj = objectFindNextAtElevation();
            }

            if (obj != nullptr) {
                break;
            }

            tile += 1;
        }

        if (obj != nullptr) {
            break;
        }

        tile += HEX_GRID_WIDTH - 10;
    }

    if (obj != nullptr) {
        elevatorType = obj->data.scenery.elevator.type;
        elevatorLevel = obj->data.scenery.elevator.level;
    }

    if (elevatorType == -1) {
        return -1;
    }

    gScriptsRequests |= SCRIPT_REQUEST_ELEVATOR;
    gScriptsRequestedElevatorType = elevatorType;
    gScriptsRequestedElevatorLevel = elevatorLevel;

    return 0;
}

// 0x4A4730
int scriptsRequestExplosion(int tile, int elevation, int minDamage, int maxDamage)
{
    gScriptsRequests |= SCRIPT_REQUEST_EXPLOSION;
    gScriptsRequestedExplosionTile = tile;
    gScriptsRequestedExplosionElevation = elevation;
    gScriptsRequestedExplosionMinDamage = minDamage;
    gScriptsRequestedExplosionMaxDamage = maxDamage;
    return 0;
}

// 0x4A4754
void scriptsRequestDialog(Object* obj)
{
    gScriptsRequestedDialogWith = obj;
    gScriptsRequests |= SCRIPT_REQUEST_DIALOG;
}

// 0x4A4770
void scriptsRequestEndgame()
{
    gScriptsRequests |= SCRIPT_REQUEST_ENDGAME;
}

// 0x4A477C
int scriptsRequestLooting(Object* a1, Object* a2)
{
    gScriptsRequestedLootingBy = a1;
    gScriptsRequestedLootingFrom = a2;
    gScriptsRequests |= SCRIPT_REQUEST_LOOTING;
    return 0;
}

// 0x4A479C
int scriptsRequestStealing(Object* a1, Object* a2)
{
    gScriptsRequestedStealingBy = a1;
    gScriptsRequestedStealingFrom = a2;
    gScriptsRequests |= SCRIPT_REQUEST_STEALING;
    return 0;
}

void _script_make_path(char* path)
{
    // First try localized scripts directory if language is set
    if (gScriptLanguageInitialized) {
        snprintf(path, COMPAT_MAX_PATH, "%sscripts%c%s%c",
            _cd_path_base, DIR_SEPARATOR, gScriptLanguage, DIR_SEPARATOR);
        return; // Return the localized path and let fileOpen handle if it doesn't exist
    }

    // Fall back to standard scripts path
    snprintf(path, COMPAT_MAX_PATH, "%s%s", _cd_path_base, gScriptsBasePath);
}

// exec_script_proc
// 0x4A4810
int scriptExecProc(int sid, int proc)
{
    assert(proc >= 0 && proc < SCRIPT_PROC_COUNT);

    if (!gScriptsEnabled) {
        return -1;
    }

    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        return -1;
    }

    script->scriptOverrides = 0;

    bool programLoaded = false;
    if ((script->flags & SCRIPT_FLAG_LOADED) == 0) {
        clock();

        char name[16];
        if (scriptsGetFileName(script->index & 0xFFFFFF, name, sizeof(name)) == -1) {
            return -1;
        }

        char* pch = strchr(name, '.');
        if (pch != nullptr) {
            *pch = '\0';
        }

        script->program = scriptsCreateProgramByName(name);
        if (script->program == nullptr) {
            debugPrint("\nError: exec_script_proc: script load failed!");
            return -1;
        }

        programLoaded = true;
        script->flags |= SCRIPT_FLAG_LOADED;
    }

    Program* program = script->program;
    if (program == nullptr) {
        return -1;
    }

    if ((program->flags & 0x0124) != 0) {
        return 0;
    }

    if (script->target == nullptr) {
        script->target = script->owner;
    }

    script->flags |= SCRIPT_FLAG_EXECUTED;

    if (programLoaded) {
        scriptLocateProcs(script);

        script->action = 0;
        // NOTE: Uninline.
        runProgram(program);
        programInterpret(program, -1);
    }

    // CE: Fix for the start procedure not being called correctly if the required standard script procedure is missing.
    int procedureIndex = script->procs[proc];
    if (procedureIndex == 0) {
        procedureIndex = script->procs[SCRIPT_PROC_START];
        if (procedureIndex == 0) {
            procedureIndex = -1;
        }
    }

    if (procedureIndex == -1) {
        // **FIX: Only set source to nullptr if the script still exists**
        if (scriptGetScript(sid, &script) != -1) {
            script->source = nullptr;
        }
        return -1;
    }

    script->action = proc;

    programExecuteProcedure(program, procedureIndex);

    // **FIX: After execution, re-fetch the script pointer.**
    // If it was removed during execution, skip writing to it.
    if (scriptGetScript(sid, &script) != -1) {
        script->source = nullptr;
    }

    return 0;
}

// Locate built-in procs for given script.
//
// 0x4A49D0
static int scriptLocateProcs(Script* script)
{
    for (int proc = 0; proc < SCRIPT_PROC_COUNT; proc++) {
        int index = programFindProcedure(script->program, gScriptProcNames[proc]);
        if (index == -1) {
            index = SCRIPT_PROC_NO_PROC;
        }
        script->procs[proc] = index;
    }

    return 0;
}

// 0x4A4A08
bool scriptHasProc(int sid, int proc)
{
    Script* scr;

    if (scriptGetScript(sid, &scr) == -1) {
        return 0;
    }

    return scr->procs[proc] != SCRIPT_PROC_NO_PROC;
}

static int scriptsGetStableIndex(const char* scriptName, int vanillaCount)
{
    // Normalize name to lowercase for consistent hashing
    char normalized[14];
    strncpy(normalized, scriptName, 13);
    normalized[13] = '\0';
    for (char* p = normalized; *p; p++) {
        *p = tolower(*p);
    }

    // Hash calculation
    uint64_t hashValue = 0;
    for (char* ptr = normalized; *ptr; ptr++) {
        int digitValue;
        if (*ptr >= '0' && *ptr <= '9') {
            digitValue = *ptr - '0';
        } else if (*ptr >= 'a' && *ptr <= 'z') {
            digitValue = *ptr - 'a' + 10;
        } else {
            continue;
        }
        hashValue = hashValue * 36 + digitValue;
    }

    // Use range from vanillaCount to 4095 for mod scripts
    return vanillaCount + (hashValue % (4096 - vanillaCount));
}

// 0x4A4D50
// Function to generate scripts list report
static void generateScriptsListReport(int vanillaCount, bool collisionOccurred, char collisionDetails[][256])
{
    char scriptsListPath[COMPAT_MAX_PATH];
    snprintf(scriptsListPath, sizeof(scriptsListPath), "%sdata%clists%cscripts_list.txt", _cd_path_base, DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* scriptsListFile = compat_fopen(scriptsListPath, "wt");
    if (!scriptsListFile) {
        return;
    }

    // Write concise header
    const char* header = "==============================================================================\n"
                         "                  FISSION - SCRIPTS ASSET REPORT\n"
                         "==============================================================================\n"
                         "This report shows how scripts are loaded - essential for mod debugging and\n"
                         "finding script IDs for mod development.\n\n"

                         "Key Features:\n"
                         "- Vanilla scripts: Protected in lower slots\n"
                         "- Mod scripts: Your content in remaining slots via filename hashing\n\n"

                         "Usage Notes:\n"
                         "- Use these script indices when referencing scripts in:\n"
                         "  • Critter prototypes (.pro files)\n"
                         "  • Map objects (.map files)\n"
                         "  • Other script references\n"
                         "- Script positions are STABLE between game sessions\n"
                         "- Mod script positions use filename hash for consistency\n"
                         "==============================================================================\n\n";

    fputs(header, scriptsListFile);

    // Write timestamp
    time_t now = time(0);
    struct tm* t = localtime(&now);
    fprintf(scriptsListFile, "Report Generated: %04d-%02d-%02d %02d:%02d:%02d\n\n",
        t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
        t->tm_hour, t->tm_min, t->tm_sec);

    // Calculate statistics
    int totalCount = 0;
    int actualVanillaCount = 0;
    int actualModCount = 0;
    int maxIndex = 0;
    int firstModIndex = -1;
    int lastModIndex = -1;

    // Count all scripts and find mod script range
    for (int i = 0; i < gScriptsListEntriesLength; i++) {
        if (gScriptsListEntries[i].name[0] != '\0') {
            totalCount++;
            if (i > maxIndex) maxIndex = i;

            // Determine if this is vanilla or mod
            if (i < vanillaCount) {
                actualVanillaCount++;
            } else {
                actualModCount++;
                if (firstModIndex == -1) firstModIndex = i;
                lastModIndex = i;
            }
        }
    }

    // Write summary information in horizontal style to match art_list.txt
    fprintf(scriptsListFile,
        "Total Scripts: %d | Vanilla: %d | Mods: %d\n"
        "Array Size: %d entries (0-%d) | Max Used Index: %d\n",
        totalCount,
        actualVanillaCount,
        actualModCount,
        gScriptsListEntriesLength, gScriptsListEntriesLength - 1,
        maxIndex);

    // Slot ranges section (now 1-based for user convenience)
    fputs("------------------------------------------------------------\n"
          "Slot Ranges (1-based):\n",
        scriptsListFile);

    if (actualModCount > 0) {
        fprintf(scriptsListFile,
            "  Vanilla: 1-%d\n"
            "  Mods: %d-%d\n",
            vanillaCount,
            firstModIndex + 1, lastModIndex + 1);
    } else {
        fprintf(scriptsListFile,
            "  Vanilla: 1-%d\n"
            "  Mods: (none)\n",
            vanillaCount);
    }
    fputs("------------------------------------------------------------\n", scriptsListFile);

    // Vanilla scripts section (1-based indices)
    if (actualVanillaCount > 0) {
        fputs("VANILLA SCRIPTS:\n", scriptsListFile);
        for (int i = 0; i < vanillaCount; i++) {
            if (gScriptsListEntries[i].name[0] != '\0') {
                fprintf(scriptsListFile, "  %4d: %s (local_vars=%d)\n",
                    i + 1, // - 1-based
                    gScriptsListEntries[i].name,
                    gScriptsListEntries[i].local_vars_num);
            }
        }
        fputs("\n", scriptsListFile);
    }

    // Mod scripts section (1-based indices)
    if (actualModCount > 0) {
        fputs("MOD SCRIPTS:\n", scriptsListFile);
        for (int i = vanillaCount; i < gScriptsListEntriesLength; i++) {
            if (gScriptsListEntries[i].name[0] != '\0') {
                fprintf(scriptsListFile, "  %4d: %s (local_vars=%d)\n",
                    i + 1, // - 1-based
                    gScriptsListEntries[i].name,
                    gScriptsListEntries[i].local_vars_num);
            }
        }
        fputs("\n", scriptsListFile);
    } else {
        fputs("MOD SCRIPTS:\n", scriptsListFile);
        fputs("  (no mod scripts found)\n\n", scriptsListFile);
    }

    // Add collision details section if there were collisions
    if (collisionOccurred) {
        fputs("  --- CONFLICT DETAILS ---\n", scriptsListFile);
        for (int i = 0; i < 4096; i++) {
            if (collisionDetails[i][0] != '\0') {
                // Collision details remain 0-based internally, but we can also show as 1-based if desired
                fprintf(scriptsListFile, "  # %4d: %s\n", i + 1, collisionDetails[i]);
            }
        }
        fputs("\n", scriptsListFile);
    }

    // Important notes footer
    fputs("=== IMPORTANT NOTES ===\n", scriptsListFile);

    if (collisionOccurred) {
        fputs("WARNING: Hash collisions detected!\n", scriptsListFile);
        fputs("Some mod scripts were not loaded due to hash conflicts.\n", scriptsListFile);
        fputs("Fix by renaming script files to resolve conflicts.\n\n", scriptsListFile);
    }

    fputs("- Script positions are STABLE - they won't change between game sessions\n", scriptsListFile);
    fputs("- Mod script positions are determined by filename hash for consistency\n", scriptsListFile);
    fputs("- Reference these exact numbers in your .pro, .map, and other files\n", scriptsListFile);
    fputs("- Hash collisions are NOT resolved - conflicting scripts are skipped\n", scriptsListFile);
    fputs("  (unlike art assets, scripts cannot be safely overwritten)\n", scriptsListFile);

    fclose(scriptsListFile);
}

static int scriptsLoadScriptsList()
{
    char path[COMPAT_MAX_PATH];
    _script_make_path(path);

    // Try to open scripts.lst from localized path first
    char basePath[COMPAT_MAX_PATH];
    File* stream = nullptr;

    // Try localized path first
    if (gScriptLanguageInitialized) {
        strcpy(basePath, path); // Localized path
        strcat(basePath, "scripts.lst");
        stream = fileOpen(basePath, "rt");
    }

    // Fall back to default path if localized version doesn't exist
    if (stream == nullptr) {
        char defaultPath[COMPAT_MAX_PATH];
        snprintf(defaultPath, sizeof(defaultPath), "%s%s", _cd_path_base, gScriptsBasePath);
        strcat(defaultPath, "scripts.lst");
        stream = fileOpen(defaultPath, "rt");
    }

    if (stream == nullptr) {
        return -1;
    }

    char string[260];
    while (fileReadString(string, 260, stream)) {
        gScriptsListEntriesLength++;

        ScriptsListEntry* entries = (ScriptsListEntry*)internal_realloc(gScriptsListEntries, sizeof(*entries) * gScriptsListEntriesLength);
        if (entries == nullptr) {
            fileClose(stream);
            return -1;
        }

        gScriptsListEntries = entries;

        ScriptsListEntry* entry = &(entries[gScriptsListEntriesLength - 1]);
        entry->local_vars_num = 0;

        char* substr = strstr(string, ".int");
        if (substr != nullptr) {
            int length = substr - string;
            if (length > 13) {
                fileClose(stream);
                return -1;
            }

            strncpy(entry->name, string, 13);
            entry->name[length] = '\0';
        }

        if (strstr(string, "#") != nullptr) {
            substr = strstr(string, "local_vars=");
            if (substr != nullptr) {
                entry->local_vars_num = atoi(substr + 11);
            }
        }
    }
    fileClose(stream);

    // Store vanilla count before loading mods
    int vanillaCount = gScriptsListEntriesLength;

    // Initialize collision tracking
    bool collisionOccurred = false;
    static char collisionDetails[4096][256] = { { 0 } }; // For tracking collisions

    // same pattern used in art.cc for .dat compatibility - very finicky
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern),
        "%sscripts%cscripts_*.lst",
        _cd_path_base,
        DIR_SEPARATOR);

    char** foundModFiles = nullptr;
    int modFileCount = fileNameListInitInLoadOrder(searchPattern, &foundModFiles);

    if (modFileCount > 0) {

        for (int i = 0; i < modFileCount; i++) {
            // Skip base scripts.lst since we already loaded it
            if (strcmp(foundModFiles[i], "scripts.lst") == 0) {
                continue;
            }

            // Build path exactly like art.cc
            char filePath[COMPAT_MAX_PATH];
            snprintf(filePath, sizeof(filePath),
                "%sscripts%c%s",
                _cd_path_base,
                DIR_SEPARATOR,
                foundModFiles[i]);

            File* supplementaryStream = fileOpen(filePath, "rt");
            if (supplementaryStream == nullptr) {
                continue;
            }

            // Process supplementary script list files
            char supplementaryString[260];
            while (fileReadString(supplementaryString, 260, supplementaryStream)) {
                ScriptsListEntry entry;
                memset(&entry, 0, sizeof(ScriptsListEntry)); // Clear entire struct

                // Parse script name and local_vars (same as base scripst.lst file)
                char* substr = strstr(supplementaryString, ".int");
                if (substr != nullptr) {
                    int length = substr - supplementaryString;
                    if (length > 13) {
                        fileClose(supplementaryStream);
                        break;
                    }

                    strncpy(entry.name, supplementaryString, 13);
                    entry.name[length] = '\0';
                }

                if (strstr(supplementaryString, "#") != nullptr) {
                    substr = strstr(supplementaryString, "local_vars=");
                    if (substr != nullptr) {
                        entry.local_vars_num = atoi(substr + 11);
                    }
                }

                // Skip empty entries
                if (entry.name[0] == '\0') {
                    continue;
                }

                // Use stable hashed indices for mod scripts
                int hashedId = scriptsGetStableIndex(entry.name, vanillaCount);

                // Ensure we have enough space (but don't exceed 4096) - MUST BE FIRST!
                if (hashedId >= gScriptsListEntriesLength) {
                    int newLength = (hashedId + 1) < 4096 ? (hashedId + 1) : 4096;
                    ScriptsListEntry* newEntries = (ScriptsListEntry*)internal_realloc(gScriptsListEntries, sizeof(*newEntries) * newLength);
                    if (newEntries == nullptr) {
                        fileClose(supplementaryStream);
                        break;
                    }

                    // Initialize new entries - clear entire struct to avoid garbage
                    for (int j = gScriptsListEntriesLength; j < newLength; j++) {
                        memset(&newEntries[j], 0, sizeof(ScriptsListEntry));
                    }

                    gScriptsListEntries = newEntries;
                    gScriptsListEntriesLength = newLength;
                }

                // A repeated script name is the same logical asset. The later
                // mod in mods_order.txt replaces its metadata at the stable slot.
                if (gScriptsListEntries[hashedId].name[0] != '\0'
                    && compat_stricmp(gScriptsListEntries[hashedId].name, entry.name) == 0) {
                    gScriptsListEntries[hashedId] = entry;
                    debugPrint("\n  Overrode script '%s' at slot %d from %s", entry.name, hashedId, foundModFiles[i]);
                    continue;
                }

                // A different script name at the same hash is a real collision.
                if (gScriptsListEntries[hashedId].name[0] != '\0') {
                    // Collision detected - show popup and skip
                    collisionOccurred = true;

                    // Store collision details for reporting
                    if (hashedId < 4096) {
                        snprintf(collisionDetails[hashedId], sizeof(collisionDetails[hashedId]),
                            "COLLISION: %s (existing) vs %s (new)",
                            gScriptsListEntries[hashedId].name, entry.name);
                    }

                    // Show error message for collision (similar to area assets)
                    char errorMsg[512];
                    snprintf(errorMsg, sizeof(errorMsg),
                        "SCRIPT SLOT COLLISION DETECTED!\n\n"
                        "New script: %s\n"
                        "Target slot: %d\n"
                        "Existing script: %s\n\n"
                        "To resolve: Rename your script file to change its namespace.\n\n"
                        "The script '%s' will NOT be loaded.",
                        entry.name, hashedId, gScriptsListEntries[hashedId].name, entry.name);
                    showMesageBox(errorMsg);

                    debugPrint("\n  Collision: skipping script '%s' (slot %d occupied by '%s')",
                        entry.name, hashedId, gScriptsListEntries[hashedId].name);
                    continue; // Skip this script entirely
                }

                // Add the entry at the calculated position
                gScriptsListEntries[hashedId] = entry;
            }
            fileClose(supplementaryStream);
        }
        fileNameListFree(&foundModFiles, modFileCount);
    }

    // Generate the report using the separate function
    generateScriptsListReport(vanillaCount, collisionOccurred, collisionDetails);

    return 0;
}

// NOTE: Inlined.
//
// 0x4A4EFC
static int scriptsFreeScriptsList()
{
    if (gScriptsListEntries != nullptr) {
        internal_free(gScriptsListEntries);
        gScriptsListEntries = nullptr;
    }

    gScriptsListEntriesLength = 0;

    return 0;
}

// 0x4A4F28
int _scr_find_str_run_info(int scriptIndex, int* a2, int sid)
{
    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        return -1;
    }

    script->localVarsCount = gScriptsListEntries[scriptIndex].local_vars_num;

    return 0;
}

// 0x4A4F68
static int scriptsGetFileName(int scriptIndex, char* name, size_t size)
{
    snprintf(name, size, "%s.int", gScriptsListEntries[scriptIndex].name);
    return 0;
}

int scriptsGetListLength()
{
    return gScriptsListEntriesLength;
}

bool scriptsIsValidScriptIndex(int scriptIndex)
{
    return scriptIndex >= 0 && scriptIndex < gScriptsListEntriesLength;
}

// scr_set_dude_script
// 0x4A4F90
int scriptsSetDudeScript()
{
    if (scriptsClearDudeScript() == -1) {
        return -1;
    }

    if (gDude == nullptr) {
        debugPrint("Error in scr_set_dude_script: obj_dude uninitialized!");
        return -1;
    }

    Proto* proto;
    if (protoGetProto(0x1000000, &proto) == -1) {
        debugPrint("Error in scr_set_dude_script: can't find obj_dude proto!");
        return -1;
    }

    proto->critter.sid = 0x4000000;

    objectSetScriptFromProto(gDude, &(gDude->sid));

    Script* script;
    if (scriptGetScript(gDude->sid, &script) == -1) {
        debugPrint("Error in scr_set_dude_script: can't find obj_dude script!");
        return -1;
    }

    script->flags |= (SCRIPT_FLAG_NO_SAVE | SCRIPT_FLAG_NO_REMOVE);

    return 0;
}

// scr_clear_dude_script
// 0x4A5044
int scriptsClearDudeScript()
{
    if (gDude == nullptr) {
        debugPrint("\nError in scr_clear_dude_script: obj_dude uninitialized!");
        return -1;
    }

    if (gDude->sid != -1) {
        Script* script;
        if (scriptGetScript(gDude->sid, &script) != -1) {
            script->flags &= ~(SCRIPT_FLAG_NO_SAVE | SCRIPT_FLAG_NO_REMOVE);
        }

        scriptRemove(gDude->sid);

        gDude->sid = -1;
    }

    return 0;
}

// Initialize script language support
void scriptsInitLanguage()
{
    const char* language = settings.system.language.c_str();
    if (compat_stricmp(language, "english") != 0) {
        strcpy(gScriptLanguage, language);
        gScriptLanguageInitialized = true;

        // Debug output to verify localization is working
        debugPrint("Scripts localization enabled for language: %s\n", gScriptLanguage);
    }
}

// scr_init
// 0x4A50A8
int scriptsInit()
{
    if (!messageListInit(&gScrMessageList)) {
        return -1;
    }

    // Initialize script language support
    scriptsInitLanguage();

    for (int index = 0; index < SCRIPT_DIALOG_MESSAGE_LIST_CAPACITY; index++) {
        if (!messageListInit(&(_script_dialog_msgs[index]))) {
            return -1;
        }
    }

    _scr_remove_all();
    _interpretOutputFunc(_win_debug);
    interpreterRegisterOpcodeHandlers();
    _scr_header_load();

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    _partyMemberClear();

    if (scriptsLoadScriptsList() == -1) {
        return -1;
    }

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_SCRIPT, &gScrMessageList);

    checkScriptsOpcodes();

    return 0;
}

// 0x4A5120
int _scr_reset()
{
    _scr_remove_all();

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    _partyMemberClear();

    return 0;
}

// 0x4A5138
int _scr_game_init()
{
    int i;
    char path[COMPAT_MAX_PATH];

    if (!messageListInit(&gScrMessageList)) {
        debugPrint("\nError initing script message file!");
        return -1;
    }

    for (i = 0; i < SCRIPT_DIALOG_MESSAGE_LIST_CAPACITY; i++) {
        if (!messageListInit(&(_script_dialog_msgs[i]))) {
            debugPrint("\nERROR IN SCRIPT_DIALOG_MSGS!");
            return -1;
        }
    }

    snprintf(path, sizeof(path), "%s%s", asc_5186C8, "script.msg");
    if (!messageListLoad(&gScrMessageList, path)) {
        debugPrint("\nError loading script message file!");
        return -1;
    }

    gScriptsEnabled = true;
    _script_engine_game_mode = 1;
    gGameTime = 1;
    gameTimeSetTime(302400);
    tickersAdd(_doBkProcesses);

    if (scriptsSetDudeScript() == -1) {
        return -1;
    }

    _scr_SpatialsEnabled = true;

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_SCRIPT, &gScrMessageList);

    return 0;
}

// 0x4A5240
int scriptsReset()
{
    debugPrint("\nScripts: [Game Reset]");
    _scr_game_exit();
    _scr_game_init();
    _partyMemberClear();
    _scr_remove_all_force();
    return scriptsSetDudeScript();
}

// 0x4A5274
int scriptsExit()
{
    gScriptsEnabled = false;
    _script_engine_run_critters = 0;

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_SCRIPT, nullptr);
    if (!messageListFree(&gScrMessageList)) {
        debugPrint("\nError exiting script message file!");
        return -1;
    }

    _scr_remove_all();
    _scr_remove_all_force();
    _interpretClose();
    programListFree();

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    // NOTE: Uninline.
    scriptsFreeScriptsList();

    return 0;
}

// scr_message_free
// 0x4A52F4
int _scr_message_free()
{
    for (int index = 0; index < SCRIPT_DIALOG_MESSAGE_LIST_CAPACITY; index++) {
        MessageList* messageList = &(_script_dialog_msgs[index]);
        if (messageList->entries_num != 0) {
            if (!messageListFree(messageList)) {
                debugPrint("\nERROR in scr_message_free!");
                return -1;
            }

            if (!messageListInit(messageList)) {
                debugPrint("\nERROR in scr_message_free!");
                return -1;
            }
        }
    }

    return 0;
}

// 0x4A535C
int _scr_game_exit()
{
    _script_engine_game_mode = 0;
    gScriptsEnabled = false;
    _script_engine_run_critters = 0;
    _scr_message_free();
    _scr_remove_all();
    programListFree();
    tickersRemove(_doBkProcesses);
    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_SCRIPT, nullptr);
    messageListFree(&gScrMessageList);
    if (scriptsClearDudeScript() == -1) {
        return -1;
    }

    // NOTE: Uninline.
    scriptsClearPendingRequests();

    return 0;
}

// scr_enable
// 0x4A53A8
int scriptsEnable()
{
    if (!_script_engine_game_mode) {
        return -1;
    }

    _script_engine_run_critters = 1;
    gScriptsEnabled = true;
    return 0;
}

// scr_disable
// 0x4A53D0
int scriptsDisable()
{
    gScriptsEnabled = false;
    return 0;
}

// 0x4A53E0
void _scr_enable_critters()
{
    _script_engine_run_critters = 1;
}

// 0x4A53F0
void _scr_disable_critters()
{
    _script_engine_run_critters = 0;
}

// 0x4A5400
int scriptsSaveGameGlobalVars(File* stream)
{
    // Save only the vanilla GVARs
    return fileWriteInt32List(stream, gGameGlobalVars, gGameGlobalVarsVanillaCount);
}

int scriptsLoadGameGlobalVars(File* stream)
{
    // Load only the vanilla GVARs (the array must already be large enough)
    return fileReadInt32List(stream, gGameGlobalVars, gGameGlobalVarsVanillaCount);
}

// NOTE: For unknown reason save game files contains two identical sets of game
// global variables (saved with [scriptsSaveGameGlobalVars]). The first set is
// read with [scriptsLoadGameGlobalVars], the second set is simply thrown away
// using this function.
//
// 0x4A5448
int scriptsSkipGameGlobalVars(File* stream)
{
    int* vars = (int*)internal_malloc(sizeof(*vars) * gGameGlobalVarsLength);
    if (vars == nullptr) {
        return -1;
    }

    if (fileReadInt32List(stream, vars, gGameGlobalVarsLength) == -1) {
        // FIXME: Leaks vars.
        return -1;
    }

    internal_free(vars);

    return 0;
}

// 0x4A5490
static int _scr_header_load()
{
    _num_script_indexes = 0;

    char path[COMPAT_MAX_PATH];
    _script_make_path(path);
    strcat(path, "scripts.lst");

    File* stream = fileOpen(path, "rt");
    if (stream == nullptr) {
        return -1;
    }

    while (1) {
        int ch = fileReadChar(stream);
        if (ch == -1) {
            break;
        }

        if (ch == '\n') {
            _num_script_indexes++;
        }
    }

    _num_script_indexes++;

    fileClose(stream);

    for (int scriptType = 0; scriptType < SCRIPT_TYPE_COUNT; scriptType++) {
        ScriptList* scriptList = &(gScriptLists[scriptType]);
        scriptList->head = nullptr;
        scriptList->tail = nullptr;
        scriptList->length = 0;
        scriptList->nextScriptId = 0;
    }

    return 0;
}

// 0x4A5590
static int scriptWrite(Script* scr, File* stream)
{
    if (fileWriteInt32(stream, scr->sid) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->field_4) == -1)
        return -1;

    switch (SID_TYPE(scr->sid)) {
    case SCRIPT_TYPE_SPATIAL:
        if (fileWriteInt32(stream, scr->sp.built_tile) == -1)
            return -1;
        if (fileWriteInt32(stream, scr->sp.radius) == -1)
            return -1;
        break;
    case SCRIPT_TYPE_TIMED:
        if (fileWriteInt32(stream, scr->tm.time) == -1)
            return -1;
        break;
    }

    if (fileWriteInt32(stream, scr->flags) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->index) == -1)
        return -1;
    // NOTE: Original code writes `scr->program` pointer which is meaningless.
    if (fileWriteInt32(stream, 0) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->ownerId) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->localVarsOffset) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->localVarsCount) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->returnValue) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->action) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->fixedParam) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->actionBeingUsed) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->scriptOverrides) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->field_48) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->howMuch) == -1)
        return -1;
    if (fileWriteInt32(stream, scr->field_50) == -1)
        return -1;

    return 0;
}

// 0x4A5704
static int scriptListExtentWrite(ScriptListExtent* a1, File* stream)
{
    for (int index = 0; index < SCRIPT_LIST_EXTENT_SIZE; index++) {
        Script* script = &(a1->scripts[index]);
        if (scriptWrite(script, stream) != 0) {
            return -1;
        }
    }

    if (fileWriteInt32(stream, a1->length) != 0) {
        return -1;
    }

    // NOTE: Original code writes `a1->next` pointer which is meaningless.
    if (fileWriteInt32(stream, 0) != 0) {
        return -1;
    }

    return 0;
}

// 0x4A5768
int scriptSaveAll(File* stream)
{
    for (int scriptType = 0; scriptType < SCRIPT_TYPE_COUNT; scriptType++) {
        ScriptList* scriptList = &(gScriptLists[scriptType]);

        int scriptCount = scriptList->length * SCRIPT_LIST_EXTENT_SIZE;
        if (scriptList->tail != nullptr) {
            scriptCount += scriptList->tail->length - SCRIPT_LIST_EXTENT_SIZE;
        }

        ScriptListExtent* scriptExtent = scriptList->head;
        ScriptListExtent* lastScriptExtent = nullptr;
        while (scriptExtent != nullptr) {
            for (int index = 0; index < scriptExtent->length; index++) {
                Script* script = &(scriptExtent->scripts[index]);

                lastScriptExtent = scriptList->tail;
                if ((script->flags & SCRIPT_FLAG_NO_SAVE) != 0) {
                    scriptCount--;

                    int backwardsIndex = lastScriptExtent->length - 1;
                    if (lastScriptExtent == scriptExtent && backwardsIndex <= index) {
                        break;
                    }

                    while (lastScriptExtent != scriptExtent || backwardsIndex > index) {
                        Script* backwardsScript = &(lastScriptExtent->scripts[backwardsIndex]);
                        if ((backwardsScript->flags & SCRIPT_FLAG_NO_SAVE) == 0) {
                            break;
                        }

                        backwardsIndex--;

                        if (backwardsIndex < 0) {
                            ScriptListExtent* previousScriptExtent = scriptList->head;
                            while (previousScriptExtent->next != lastScriptExtent) {
                                previousScriptExtent = previousScriptExtent->next;
                            }

                            lastScriptExtent = previousScriptExtent;
                            backwardsIndex = lastScriptExtent->length - 1;
                        }
                    }

                    if (lastScriptExtent != scriptExtent || backwardsIndex > index) {
                        Script temp;
                        memcpy(&temp, script, sizeof(Script));
                        memcpy(script, &(lastScriptExtent->scripts[backwardsIndex]), sizeof(Script));
                        memcpy(&(lastScriptExtent->scripts[backwardsIndex]), &temp, sizeof(Script));

                        scriptCount++;
                    }
                }
            }
            scriptExtent = scriptExtent->next;
        }

        if (fileWriteInt32(stream, scriptCount) == -1) {
            return -1;
        }

        if (scriptCount > 0) {
            ScriptListExtent* scriptExtent = scriptList->head;
            while (scriptExtent != lastScriptExtent) {
                if (scriptListExtentWrite(scriptExtent, stream) == -1) {
                    return -1;
                }
                scriptExtent = scriptExtent->next;
            }

            if (lastScriptExtent != nullptr) {
                int index;
                for (index = 0; index < lastScriptExtent->length; index++) {
                    Script* script = &(lastScriptExtent->scripts[index]);
                    if ((script->flags & SCRIPT_FLAG_NO_SAVE) != 0) {
                        break;
                    }
                }

                if (index > 0) {
                    int length = lastScriptExtent->length;
                    lastScriptExtent->length = index;
                    if (scriptListExtentWrite(lastScriptExtent, stream) == -1) {
                        return -1;
                    }
                    lastScriptExtent->length = length;
                }
            }
        }
    }

    return 0;
}

// 0x4A5A1C
static int scriptRead(Script* scr, File* stream)
{
    int prg;

    if (fileReadInt32(stream, &(scr->sid)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->field_4)) == -1)
        return -1;

    switch (SID_TYPE(scr->sid)) {
    case SCRIPT_TYPE_SPATIAL:
        if (fileReadInt32(stream, &(scr->sp.built_tile)) == -1)
            return -1;
        if (fileReadInt32(stream, &(scr->sp.radius)) == -1)
            return -1;
        break;
    case SCRIPT_TYPE_TIMED:
        if (fileReadInt32(stream, &(scr->tm.time)) == -1)
            return -1;
        break;
    }

    if (fileReadInt32(stream, &(scr->flags)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->index)) == -1)
        return -1;
    if (fileReadInt32(stream, &(prg)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->ownerId)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->localVarsOffset)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->localVarsCount)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->returnValue)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->action)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->fixedParam)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->actionBeingUsed)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->scriptOverrides)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->field_48)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->howMuch)) == -1)
        return -1;
    if (fileReadInt32(stream, &(scr->field_50)) == -1)
        return -1;

    scr->program = nullptr;
    scr->owner = nullptr;
    scr->source = nullptr;
    scr->target = nullptr;

    for (int index = 0; index < SCRIPT_PROC_COUNT; index++) {
        scr->procs[index] = 0;
    }

    if (!(gMapHeader.flags & 1)) {
        scr->localVarsCount = 0;
    }

    scr->overriddenSelf = nullptr;

    return 0;
}

// 0x4A5BE8
static int scriptListExtentRead(ScriptListExtent* scriptExtent, File* stream)
{
    for (int index = 0; index < SCRIPT_LIST_EXTENT_SIZE; index++) {
        Script* scr = &(scriptExtent->scripts[index]);
        if (scriptRead(scr, stream) != 0) {
            return -1;
        }
    }

    if (fileReadInt32(stream, &(scriptExtent->length)) != 0) {
        return -1;
    }

    int next;
    if (fileReadInt32(stream, &(next)) != 0) {
        return -1;
    }

    return 0;
}

// 0x4A5C50
int scriptLoadAll(File* stream)
{
    for (int index = 0; index < SCRIPT_TYPE_COUNT; index++) {
        ScriptList* scriptList = &(gScriptLists[index]);

        int scriptsCount = 0;
        if (fileReadInt32(stream, &scriptsCount) == -1) {
            return -1;
        }

        if (scriptsCount != 0) {
            scriptList->length = scriptsCount / 16;

            if (scriptsCount % 16 != 0) {
                scriptList->length++;
            }

            ScriptListExtent* extent = (ScriptListExtent*)internal_malloc(sizeof(*extent));
            scriptList->head = extent;
            scriptList->tail = extent;
            if (extent == nullptr) {
                return -1;
            }

            if (scriptListExtentRead(extent, stream) != 0) {
                return -1;
            }

            for (int scriptIndex = 0; scriptIndex < extent->length; scriptIndex++) {
                Script* script = &(extent->scripts[scriptIndex]);
                script->owner = nullptr;
                script->source = nullptr;
                script->target = nullptr;
                script->program = nullptr;
                script->flags &= ~SCRIPT_FLAG_LOADED;
            }

            extent->next = nullptr;

            ScriptListExtent* prevExtent = extent;
            for (int extentIndex = 1; extentIndex < scriptList->length; extentIndex++) {
                ScriptListExtent* extent = (ScriptListExtent*)internal_malloc(sizeof(*extent));
                if (extent == nullptr) {
                    return -1;
                }

                if (scriptListExtentRead(extent, stream) != 0) {
                    return -1;
                }

                for (int scriptIndex = 0; scriptIndex < extent->length; scriptIndex++) {
                    Script* script = &(extent->scripts[scriptIndex]);
                    script->owner = nullptr;
                    script->source = nullptr;
                    script->target = nullptr;
                    script->program = nullptr;
                    script->flags &= ~SCRIPT_FLAG_LOADED;
                }

                prevExtent->next = extent;

                extent->next = nullptr;
                prevExtent = extent;
            }

            scriptList->tail = prevExtent;
        } else {
            scriptList->head = nullptr;
            scriptList->tail = nullptr;
            scriptList->length = 0;
        }
    }

    return 0;
}

// scr_ptr
// 0x4A5E34
int scriptGetScript(int sid, Script** scriptPtr)
{
    *scriptPtr = nullptr;

    if (sid == -1) {
        return -1;
    }

    if (sid == 0xCCCCCCCC) {
        debugPrint("\nERROR: scr_ptr called with UN-SET id #!!!!");
        return -1;
    }

    ScriptList* scriptList = &(gScriptLists[SID_TYPE(sid)]);
    ScriptListExtent* scriptListExtent = scriptList->head;

    while (scriptListExtent != nullptr) {
        for (int index = 0; index < scriptListExtent->length; index++) {
            Script* script = &(scriptListExtent->scripts[index]);
            if (script->sid == sid) {
                *scriptPtr = script;
                return 0;
            }
        }
        scriptListExtent = scriptListExtent->next;
    }

    return -1;
}

bool scriptGetBaseName(int sid, char* dest, int destSize)
{
    if (sid == -1) return false;
    Script* scr;
    if (scriptGetScript(sid, &scr) != 0) return false;
    if (scr->program == nullptr) return false;
    const char* full = scr->program->name;
    if (full == nullptr) return false;

    // Find basename after last slash or backslash
    const char* base = strrchr(full, '/');
    const char* base2 = strrchr(full, '\\');
    if (base2 > base) base = base2;
    if (base)
        base++;
    else
        base = full;

    // Remove .int extension
    const char* dot = strrchr(base, '.');
    size_t len = dot ? (dot - base) : strlen(base);
    if (len + 1 > (size_t)destSize) return false;
    strncpy(dest, base, len);
    dest[len] = '\0';
    return true;
}

// 0x4A5ED8
static int scriptGetNewId(int scriptType)
{
    int scriptId = gScriptLists[scriptType].nextScriptId++;
    int v1 = scriptType << 24;

    while (scriptId < 32000) {
        Script* script;
        if (scriptGetScript(v1 | scriptId, &script) == -1) {
            break;
        }
        scriptId++;
    }

    return scriptId;
}

// 0x4A5F28
int scriptAdd(int* sidPtr, int scriptType)
{
    ScriptList* scriptList = &(gScriptLists[scriptType]);
    ScriptListExtent* scriptListExtent = scriptList->tail;
    if (scriptList->head != nullptr) {
        // There is at least one extent available, which means tail is also set.
        if (scriptListExtent->length == SCRIPT_LIST_EXTENT_SIZE) {
            ScriptListExtent* newExtent = scriptListExtent->next = (ScriptListExtent*)internal_malloc(sizeof(*newExtent));
            if (newExtent == nullptr) {
                return -1;
            }

            newExtent->length = 0;
            newExtent->next = nullptr;

            scriptList->tail = newExtent;
            scriptList->length++;

            scriptListExtent = newExtent;
        }
    } else {
        // Script head
        scriptListExtent = (ScriptListExtent*)internal_malloc(sizeof(ScriptListExtent));
        if (scriptListExtent == nullptr) {
            return -1;
        }

        scriptListExtent->length = 0;
        scriptListExtent->next = nullptr;

        scriptList->head = scriptListExtent;
        scriptList->tail = scriptListExtent;
        scriptList->length = 1;
    }

    int sid = scriptGetNewId(scriptType) | (scriptType << 24);

    *sidPtr = sid;

    Script* scr = &(scriptListExtent->scripts[scriptListExtent->length]);
    scr->sid = sid;
    scr->sp.built_tile = -1;
    scr->sp.radius = -1;
    scr->flags = 0;
    scr->index = -1;
    scr->program = nullptr;
    scr->localVarsOffset = -1;
    scr->localVarsCount = 0;
    scr->returnValue = 0;
    scr->action = 0;
    scr->fixedParam = 0;
    scr->owner = nullptr;
    scr->source = nullptr;
    scr->target = nullptr;
    scr->actionBeingUsed = -1;
    scr->scriptOverrides = 0;
    scr->field_48 = 0;
    scr->howMuch = 0;
    scr->field_50 = 0;

    for (int index = 0; index < SCRIPT_PROC_COUNT; index++) {
        scr->procs[index] = SCRIPT_PROC_NO_PROC;
    }

    scr->overriddenSelf = nullptr;

    scriptListExtent->length++;

    return 0;
}

// scr_remove_local_vars
// 0x4A60D4
static int scriptsRemoveLocalVars(Script* script)
{
    if (script == nullptr) {
        return -1;
    }

    if (script->localVarsCount != 0) {
        int oldMapLocalVarsCount = gMapLocalVarsLength;
        if (oldMapLocalVarsCount > 0 && script->localVarsOffset >= 0) {
            gMapLocalVarsLength -= script->localVarsCount;

            if (oldMapLocalVarsCount - script->localVarsCount != script->localVarsOffset && script->localVarsOffset != -1) {
                memmove(gMapLocalVars + script->localVarsOffset,
                    gMapLocalVars + (script->localVarsOffset + script->localVarsCount),
                    sizeof(*gMapLocalVars) * (oldMapLocalVarsCount - script->localVarsCount - script->localVarsOffset));

                gMapLocalVars = (int*)internal_realloc(gMapLocalVars, sizeof(*gMapLocalVars) * gMapLocalVarsLength);
                if (gMapLocalVars == nullptr) {
                    debugPrint("\nError in mem_realloc in scr_remove_local_vars!\n");
                }

                for (int index = 0; index < SCRIPT_TYPE_COUNT; index++) {
                    ScriptList* scriptList = &(gScriptLists[index]);
                    ScriptListExtent* extent = scriptList->head;
                    while (extent != nullptr) {
                        for (int index = 0; index < extent->length; index++) {
                            Script* other = &(extent->scripts[index]);
                            if (other->localVarsOffset > script->localVarsOffset) {
                                other->localVarsOffset -= script->localVarsCount;
                            }
                        }
                        extent = extent->next;
                    }
                }
            }
        }
    }

    return 0;
}

// scr_remove
// 0x4A61D4
int scriptRemove(int sid)
{
    if (sid == -1) {
        return -1;
    }

    ScriptList* scriptList = &(gScriptLists[SID_TYPE(sid)]);

    ScriptListExtent* scriptListExtent = scriptList->head;
    int index;
    while (scriptListExtent != nullptr) {
        for (index = 0; index < scriptListExtent->length; index++) {
            Script* script = &(scriptListExtent->scripts[index]);
            if (script->sid == sid) {
                break;
            }
        }

        if (index < scriptListExtent->length) {
            break;
        }

        scriptListExtent = scriptListExtent->next;
    }

    if (scriptListExtent == nullptr) {
        return -1;
    }

    Script* script = &(scriptListExtent->scripts[index]);
    if ((script->flags & SCRIPT_FLAG_NO_SPATIAL) != 0) {
        if (script->program != nullptr) {
            script->program = nullptr;
        }
    }

    if ((script->flags & SCRIPT_FLAG_NO_REMOVE) == 0) {
        // NOTE: Uninline.
        _scripts_clear_combat_requests(script);

        if (scriptsRemoveLocalVars(script) == -1) {
            debugPrint("\nERROR Removing local vars on scr_remove!!\n");
        }

        if (queueRemoveEventsByType(script->owner, EVENT_TYPE_SCRIPT) == -1) {
            debugPrint("\nERROR Removing Timed Events on scr_remove!!\n");
        }

        if (scriptListExtent == scriptList->tail && index + 1 == scriptListExtent->length) {
            // Removing last script in tail extent
            scriptListExtent->length -= 1;

            if (scriptListExtent->length == 0) {
                scriptList->length--;
                internal_free(scriptListExtent);

                if (scriptList->length != 0) {
                    ScriptListExtent* v13 = scriptList->head;
                    while (scriptList->tail != v13->next) {
                        v13 = v13->next;
                    }
                    v13->next = nullptr;
                    scriptList->tail = v13;
                } else {
                    scriptList->head = nullptr;
                    scriptList->tail = nullptr;
                }
            }
        } else {
            // Relocate last script from tail extent into this script's slot.
            memcpy(&(scriptListExtent->scripts[index]), &(scriptList->tail->scripts[scriptList->tail->length - 1]), sizeof(Script));

            // Decrement number of scripts in tail extent.
            scriptList->tail->length -= 1;

            // Check to see if this extent became empty.
            if (scriptList->tail->length == 0) {
                scriptList->length -= 1;

                // Find previous extent that is about to become a new tail for
                // this script list.
                ScriptListExtent* prev = scriptList->head;
                while (prev->next != scriptList->tail) {
                    prev = prev->next;
                }
                prev->next = nullptr;

                internal_free(scriptList->tail);
                scriptList->tail = prev;
            }
        }
    }

    return 0;
}

// 0x4A63E0
int _scr_remove_all()
{
    queueClearByEventType(EVENT_TYPE_SCRIPT, nullptr);
    _scr_message_free();

    for (int scriptType = 0; scriptType < SCRIPT_TYPE_COUNT; scriptType++) {
        ScriptList* scriptList = &(gScriptLists[scriptType]);

        ScriptListExtent* scriptListExtent = scriptList->head;
        while (scriptListExtent != nullptr) {
            int index = 0;
            while (scriptListExtent != nullptr && index < scriptListExtent->length) {
                Script* script = &(scriptListExtent->scripts[index]);

                if ((script->flags & SCRIPT_FLAG_NO_REMOVE) != 0) {
                    index++;
                } else {
                    if (index == 0 && scriptListExtent->length == 1) {
                        scriptListExtent = scriptListExtent->next;
                        scriptRemove(script->sid);
                    } else {
                        scriptRemove(script->sid);
                    }
                }
            }

            if (scriptListExtent != nullptr) {
                scriptListExtent = scriptListExtent->next;
            }
        }
    }

    gScriptsEnumerationScriptIndex = 0;
    gScriptsEnumerationScriptListExtent = nullptr;
    gScriptsEnumerationElevation = 0;
    gMapSid = -1;

    programListFree();
    _exportClearAllVariables();

    return 0;
}

// 0x4A64A8
int _scr_remove_all_force()
{
    queueClearByEventType(EVENT_TYPE_SCRIPT, nullptr);
    _scr_message_free();

    for (int type = 0; type < SCRIPT_TYPE_COUNT; type++) {
        ScriptList* scriptList = &(gScriptLists[type]);
        ScriptListExtent* extent = scriptList->head;
        while (extent != nullptr) {
            ScriptListExtent* next = extent->next;
            internal_free(extent);
            extent = next;
        }

        scriptList->head = nullptr;
        scriptList->tail = nullptr;
        scriptList->length = 0;
    }

    gScriptsEnumerationScriptIndex = 0;
    gScriptsEnumerationScriptListExtent = nullptr;
    gScriptsEnumerationElevation = 0;
    gMapSid = -1;
    programListFree();
    _exportClearAllVariables();

    return 0;
}

// 0x4A6524
Script* scriptGetFirstSpatialScript(int elevation)
{
    gScriptsEnumerationElevation = elevation;
    gScriptsEnumerationScriptIndex = 0;
    gScriptsEnumerationScriptListExtent = gScriptLists[SCRIPT_TYPE_SPATIAL].head;

    if (gScriptsEnumerationScriptListExtent == nullptr) {
        return nullptr;
    }

    Script* script = &(gScriptsEnumerationScriptListExtent->scripts[0]);
    if ((script->flags & SCRIPT_FLAG_NO_SPATIAL) != 0 || builtTileGetElevation(script->sp.built_tile) != elevation) {
        script = scriptGetNextSpatialScript();
    }

    return script;
}

// 0x4A6564
Script* scriptGetNextSpatialScript()
{
    ScriptListExtent* scriptListExtent = gScriptsEnumerationScriptListExtent;
    int scriptIndex = gScriptsEnumerationScriptIndex;

    if (scriptListExtent == nullptr) {
        return nullptr;
    }

    for (;;) {
        scriptIndex++;

        if (scriptIndex == SCRIPT_LIST_EXTENT_SIZE) {
            scriptListExtent = scriptListExtent->next;
            scriptIndex = 0;
        } else if (scriptIndex >= scriptListExtent->length) {
            scriptListExtent = nullptr;
        }

        if (scriptListExtent == nullptr) {
            break;
        }

        Script* script = &(scriptListExtent->scripts[scriptIndex]);
        if ((script->flags & SCRIPT_FLAG_NO_SPATIAL) == 0 && builtTileGetElevation(script->sp.built_tile) == gScriptsEnumerationElevation) {
            break;
        }
    }

    Script* script;
    if (scriptListExtent != nullptr) {
        script = &(scriptListExtent->scripts[scriptIndex]);
    } else {
        script = nullptr;
    }

    gScriptsEnumerationScriptIndex = scriptIndex;
    gScriptsEnumerationScriptListExtent = scriptListExtent;

    return script;
}

// 0x4A65F0
void _scr_spatials_enable()
{
    _scr_SpatialsEnabled = true;
}

// 0x4A6600
void _scr_spatials_disable()
{
    _scr_SpatialsEnabled = false;
}

// 0x4A6610
bool scriptsExecSpatialProc(Object* object, int tile, int elevation)
{
    if (object == gGameMouseBouncingCursor) {
        return false;
    }

    if (object == gGameMouseHexCursor) {
        return false;
    }

    if ((object->flags & OBJECT_HIDDEN) != 0 || (object->flags & OBJECT_FLAT) != 0) {
        return false;
    }

    if (tile < 10) {
        return false;
    }

    if (!_scr_SpatialsEnabled) {
        return false;
    }

    _scr_SpatialsEnabled = false;

    int builtTile = builtTileCreate(tile, elevation);

    for (Script* script = scriptGetFirstSpatialScript(elevation); script != nullptr; script = scriptGetNextSpatialScript()) {
        if (builtTile == script->sp.built_tile) {
            // NOTE: Uninline.
            scriptSetObjects(script->sid, object, nullptr);
        } else {
            if (script->sp.radius == 0) {
                continue;
            }

            int distance = tileDistanceBetween(builtTileGetTile(script->sp.built_tile), tile);
            if (distance > script->sp.radius) {
                continue;
            }

            // NOTE: Uninline.
            scriptSetObjects(script->sid, object, nullptr);
        }

        scriptExecProc(script->sid, SCRIPT_PROC_SPATIAL);
    }

    _scr_SpatialsEnabled = true;

    return true;
}

// scr_load_all_scripts
// 0x4A677C
int scriptsExecStartProc()
{
    for (int scriptListIndex = 0; scriptListIndex < SCRIPT_TYPE_COUNT; scriptListIndex++) {
        ScriptList* scriptList = &(gScriptLists[scriptListIndex]);
        ScriptListExtent* extent = scriptList->head;
        while (extent != nullptr) {
            for (int scriptIndex = 0; scriptIndex < extent->length; scriptIndex++) {
                Script* script = &(extent->scripts[scriptIndex]);
                scriptExecProc(script->sid, SCRIPT_PROC_START);
            }
            extent = extent->next;
        }
    }

    return 0;
}

// 0x4A67DC
void scriptsExecMapEnterProc()
{
    scriptsExecMapUpdateScripts(SCRIPT_PROC_MAP_ENTER);
}

// 0x4A67E4
void scriptsExecMapUpdateProc()
{
    scriptsExecMapUpdateScripts(SCRIPT_PROC_MAP_UPDATE);
}

// scr_exec_map_update_scripts
// 0x4A67EC
void scriptsExecMapUpdateScripts(int proc)
{
    // SFALL: Run global scripts.
    sfall_gl_scr_exec_map_update_scripts(proc);

    _scr_SpatialsEnabled = false;

    int fixedParam = 0;
    if (proc == SCRIPT_PROC_MAP_ENTER) {
        fixedParam = (gMapHeader.flags & 1) == 0;
    } else {
        scriptExecProc(gMapSid, proc);
    }

    int sidListCapacity = 0;
    for (int scriptType = 0; scriptType < SCRIPT_TYPE_COUNT; scriptType++) {
        ScriptList* scriptList = &(gScriptLists[scriptType]);
        ScriptListExtent* scriptListExtent = scriptList->head;
        while (scriptListExtent != nullptr) {
            sidListCapacity += scriptListExtent->length;
            scriptListExtent = scriptListExtent->next;
        }
    }

    if (sidListCapacity == 0) {
        return;
    }

    int* sidList = (int*)internal_malloc(sizeof(*sidList) * sidListCapacity);
    if (sidList == nullptr) {
        debugPrint("\nError: scr_exec_map_update_scripts: Out of memory for sidList!");
        return;
    }

    int sidListLength = 0;
    for (int scriptType = 0; scriptType < SCRIPT_TYPE_COUNT; scriptType++) {
        ScriptList* scriptList = &(gScriptLists[scriptType]);
        ScriptListExtent* scriptListExtent = scriptList->head;
        while (scriptListExtent != nullptr) {
            for (int scriptIndex = 0; scriptIndex < scriptListExtent->length; scriptIndex++) {
                Script* script = &(scriptListExtent->scripts[scriptIndex]);
                if (script->sid != gMapSid && script->procs[proc] > 0) {
                    sidList[sidListLength++] = script->sid;
                }
            }
            scriptListExtent = scriptListExtent->next;
        }
    }

    if (proc == SCRIPT_PROC_MAP_ENTER) {
        for (int index = 0; index < sidListLength; index++) {
            Script* script;
            if (scriptGetScript(sidList[index], &script) != -1) {
                script->fixedParam = fixedParam;
            }

            scriptExecProc(sidList[index], proc);
        }
    } else {
        for (int index = 0; index < sidListLength; index++) {
            scriptExecProc(sidList[index], proc);
        }
    }

    internal_free(sidList);

    _scr_SpatialsEnabled = true;
}

// 0x4A69A0
void scriptsExecMapExitProc()
{
    scriptsExecMapUpdateScripts(SCRIPT_PROC_MAP_EXIT);
}

// 0x4A6B64
static int scriptsGetMessageList(int a1, MessageList** messageListPtr)
{
    if (a1 == -1) {
        return -1;
    }

    int messageListIndex = a1 - 1;
    MessageList* messageList = &(_script_dialog_msgs[messageListIndex]);
    if (messageList->entries_num == 0) {
        char scriptName[20];
        scriptName[0] = '\0';
        scriptsGetFileName(messageListIndex & 0xFFFFFF, scriptName, sizeof(scriptName));

        char* pch = strrchr(scriptName, '.');
        if (pch != nullptr) {
            *pch = '\0';
        }

        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "dialog\\%s.msg", scriptName);

        if (!messageListLoad(messageList, path)) {
            debugPrint("\nError loading script dialog message file!");
            return -1;
        }

        if (!messageListFilterBadwords(messageList)) {
            debugPrint("\nError filtering script dialog message file!");
            return -1;
        }

        // SFALL: Gender-specific words.
        int gender = critterGetStat(gDude, STAT_GENDER);
        messageListFilterGenderWords(messageList, gender);
    }

    *messageListPtr = messageList;

    return 0;
}

// 0x4A6C50
char* _scr_get_msg_str(int messageListId, int messageId)
{
    return _scr_get_msg_str_speech(messageListId, messageId, 0);
}

// FISSION-VOCK ADD: [vock-features] TextScramble opt-in -- replaces roughly
// (1.0 - clarity) of the alphabetic characters in a float's text with
// noise, leaving spacing/punctuation untouched so word boundaries stay
// visible even when heavily garbled. clarity comes from
// gameSoundCalcFloatClarity(), which shares its falloff/obstruction shape
// with the float's audio but ramps over its own independent range (see
// TextScrambleDistancePerPerception in mod_config.h).
//
// Called from opFloatMessage() (interpreter_extra.cc) -- the float_msg
// opcode -- not from _scr_get_msg_str_speech()/message_str() below.
// message_str() is a generic string lookup every script calls for every
// purpose (dialogue text, look-at/examine descriptions via display_msg(),
// building strings never displayed at all), so it can't tell whether its
// result is about to become a floating bubble. float_msg() is the one
// place that's unambiguous: it's called with the exact object the text
// will float over, right before textObjectAdd() puts it on screen.
// Scrambling used to happen at message_str() time instead, gated only on
// "not the active dialogue's own line" -- which incorrectly scrambled any
// non-dialogue message_str() call, including plain look-at text printed to
// the console, since that's *also* "not the active dialogue's own line."
//
// Non-static (unlike its neighbors here) so interpreter_extra.cc can call
// it directly -- see scripts.h.
//
// Writes into a static scratch buffer rather than mutating the caller's
// string in place, since float_msg()'s string may be program-owned string
// table storage, not a copy safe to overwrite.
char* _scr_scramble_float_text(const char* text, double clarity)
{
    static char scrambled[MESSAGE_LIST_ITEM_FIELD_MAX_SIZE];

    // [vock-features] TextScrambleChars in game.cfg -- falls back to the
    // built-in pool if left empty, since an empty pool would leave nothing
    // for randomBetween() below to index into.
    const char* noise = settings.mod_settings.text_scramble_chars.c_str();
    int noiseLength = (int)strlen(noise);
    if (noiseLength == 0) {
        noise = MOD_CONFIG_DEFAULT_TEXT_SCRAMBLE_CHARS;
        noiseLength = (int)strlen(noise);
    }

    int garbleChance = (int)((1.0 - clarity) * 100.0);

    size_t length = strlen(text);
    if (length >= sizeof(scrambled)) {
        length = sizeof(scrambled) - 1;
    }

    for (size_t i = 0; i < length; i++) {
        char c = text[i];
        if (isalpha((unsigned char)c) && randomBetween(1, 100) <= garbleChance) {
            scrambled[i] = noise[randomBetween(0, noiseLength - 1)];
        } else {
            scrambled[i] = c;
        }
    }
    scrambled[length] = '\0';

    return scrambled;
}

// message_str
// 0x4A6C5C
char* _scr_get_msg_str_speech(int messageListId, int messageId, int a3, Object* speaker)
{
    bool isDialogueOwner = speaker != nullptr && speaker == gGameDialogSpeaker;
    if (messageListId == 0 && messageId == 0) {
        return _blank_str;
    }

    if (messageListId == -1 && messageId == -1) {
        return _blank_str;
    }

    if (messageListId == -2 && messageId == -2) {
        MessageListItem messageListItem;
        return getmsg(&gProtoMessageList, &messageListItem, 650);
    }

    MessageList* messageList;
    if (scriptsGetMessageList(messageListId, &messageList) == -1) {
        debugPrint("\nERROR: message_str: can't find message file: List: %d!", messageListId);
        return nullptr;
    }

    // FISSION-VOCK FIX: This used to unconditionally force a3 (the "also play speech"
    // flag) to 0 whenever gGameDialogHeadFid wasn't a head fid, which is the
    // case for any message_str()/mstr() call outside of a real dialogue
    // window (float_msg, combat, timed_event_p_proc, talk_p_proc-only
    // flavor NPCs, etc), even though gGameDialogHeadFid has nothing to do
    // with whether the caller wants audio -- it only matters for whether we
    // can lip-sync against a head on screen. That distinction is now
    // handled below via gameDialogWindowActive(), so non-dialog speech (e.g.
    // voiced floats) is no longer silently dropped here.

    MessageListItem messageListItem;
    messageListItem.num = messageId;
    if (!messageListGetItem(messageList, &messageListItem)) {
        debugPrint("\nError: can't find message: List: %d, Num: %d!", messageListId, messageId);
        return _err_str;
    }

    // FISSION-VOCK FIX: gameDialogWindowActive() only tells us *some* dialogue window
    // is open right now -- it says nothing about whether *this* message
    // belongs to that dialogue. A window can be open with NPC Y while an
    // unrelated script (critter X's combat_p_proc, a timed_event_p_proc,
    // etc) calls message_str()/mstr() for its own, unrelated line in the
    // same tick. Without this check that unrelated line took the "always
    // voice + lip-sync against gGameDialogHeadFid" branch below regardless
    // of [enhancements] VockFeatures, and lip-synced the wrong head besides. Only
    // the script that actually owns the open dialogue (gGameDialogSpeaker)
    // should bypass the VockFeatures gate; every other caller -- including
    // ones that happen to run while some other NPC's window is open -- is a
    // float and must go through the gated branch like any other.
    bool inOwnDialogue = gameDialogWindowActive() && isDialogueOwner;

    // FISSION-VOCK ADD: [enhancements] VockFeatures is the master switch for the
    // whole VOCK feature set below (voiced audio, censor bleep, distance
    // text scramble). The individual toggles it gates -- FloatAudio,
    // FloatCensorBleep, TextScramble -- live in game.cfg [vock-features] and
    // are independent of each other: none of them implies any other.
    // inOwnDialogue lines never consult this gate at all, since a real
    // dialogue window's own line is always fully voiced/lip-synced.
    bool vockFeaturesGateOpen = settings.enhancements.vock_features && !settings.enhancements.strict_vanilla;

    // FISSION-VOCK FIX: resting through the Pip-Boy alarm clock runs queued
    // script events while time fast-forwards, so NPCs off-screen fire their
    // floats back to back. The text floats stay (vanilla behavior), but
    // voicing them -- or bleeping censored ones -- during the skip is noise.
    //
    // The world also keeps running behind dialogue opened from a timed event,
    // so other NPCs and global scripts can still float lines. Show their
    // text, but don't let them talk over the NPC the player is talking to.
    bool floatAudioAllowed = vockFeaturesGateOpen && !pipboyIsResting() && !gameDialogWindowActive();

    if (a3) {
        if (messageListItem.audio != nullptr && messageListItem.audio[0] != '\0') {
            if (messageListItem.flags & 0x01) {
                // Line text was badword-filtered: audio would not match what
                // is displayed, so bleep instead of playing the real line,
                // same as the in-dialog case below.
                if (inOwnDialogue) {
                    gameDialogStartLips(nullptr);
                } else if (floatAudioAllowed && settings.mod_settings.float_censor_bleep) {
                    // FISSION-VOCK FIX: gated on FloatCensorBleep specifically,
                    // not FloatAudio -- a filtered line never plays its real
                    // audio either way, so whether it bleeps instead is its
                    // own decision, independent of whether clean floats are
                    // voiced at all.
                    soundPlayFile("censor");
                }
            } else if (inOwnDialogue) {
                // FISSION-VOCK FIX: this used to check _gdialogActive(), which is true
                // for the whole duration of talk_p_proc even when the script
                // never opens a real dialogue window (e.g. simple flavor
                // NPCs whose talk_p_proc is just a float_msg()/message_str()
                // and a return -- see aceric.ssl's Node001/Node002). In that
                // case gGameDialogHeadFid is stale/invalid, so attempting
                // gameDialogStartLips() below would try to lip-sync against
                // a nonexistent head and fail (lipsLoad() finding no .LIP
                // file and mishandling it as "out of memory"). Checking
                // gameDialogWindowActive() instead (_gdialog_state ==
                // GAME_DIALOG_ACTIVE) only takes this branch when
                // start_gdialog() has actually created a window with a real
                // head to lip-sync against.
                gameDialogStartLips(messageListItem.audio);
            } else if (floatAudioAllowed && settings.mod_settings.float_audio) {
                // FISSION-VOCK FIX: message_str()/mstr() is also called from outside
                // gdialog (float_msg, combat, timed_event_p_proc, etc), or
                // from a script that isn't the one whose window is currently
                // open (see inOwnDialogue above). There is no head window to
                // lip-sync in that case, but the voice
                // file still exists and should be heard. Previously this
                // branch did nothing, so floats and other non-dialog lines
                // always played silently even when a voice file was present.
                // Play it as plain speech, no lip-sync. Volume (tied to
                // the Sound Effects Volume Preferences slider, scaled by
                // distance/Perception, and kept live-updated as the player
                // moves) is computed inside speechLoadFloat() -- see its
                // comment and _gsound_calc_float_volume() in game_sound.cc.
                //
                // FISSION-VOCK FIX: speechLoadFloat() plays from its own pool of slots
                // instead of the single gSpeechSound dialogue uses (see
                // speechLoadFloat()'s comment in game_sound.cc), so floats
                // from different NPCs -- e.g. combat barks from two critters
                // at once -- no longer cut each other off.
                speechLoadFloat(messageListItem.audio, speaker);
            }
        } else {
            debugPrint("Missing speech name: %d\n", messageListItem.num);
        }

        // FISSION-VOCK FIX: [vock-features] TextScramble no longer applies here --
        // message_str() is a generic lookup, not specifically for floats
        // (see opFloatMessage() in interpreter_extra.cc, which is where
        // scrambling now happens, and _scr_scramble_float_text()'s comment
        // in this file for why the move was needed).
    }

    return messageListItem.text;
}

// 0x4A6D64
int scriptGetLocalVar(int sid, int variable, ProgramValue& value)
{
    if (SID_TYPE(sid) == SCRIPT_TYPE_SYSTEM) {
        debugPrint("\nError! System scripts/Map scripts not allowed local_vars! ");

        _tempStr1[0] = '\0';
        scriptsGetFileName(sid & 0xFFFFFF, _tempStr1, sizeof(_tempStr1));

        debugPrint(":%s\n", _tempStr1);

        value.opcode = VALUE_TYPE_INT;
        value.integerValue = -1;
        return -1;
    }

    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        value.opcode = VALUE_TYPE_INT;
        value.integerValue = -1;
        return -1;
    }

    if (script->localVarsCount == 0) {
        // NOTE: Uninline.
        _scr_find_str_run_info(script->index, &(script->field_50), sid);
    }

    if (script->localVarsCount > 0) {
        if (script->localVarsOffset == -1) {
            script->localVarsOffset = mapAllocLocalVars(script->localVarsCount);
        }

        if (mapGetLocalVar(script->localVarsOffset + variable, value) == -1) {
            value.opcode = VALUE_TYPE_INT;
            value.integerValue = -1;
            return -1;
        }
    }

    return 0;
}

// 0x4A6E58
int scriptSetLocalVar(int sid, int variable, ProgramValue& value)
{
    Script* script;
    if (scriptGetScript(sid, &script) == -1) {
        return -1;
    }

    if (script->localVarsCount == 0) {
        // NOTE: Uninline.
        _scr_find_str_run_info(script->index, &(script->field_50), sid);
    }

    if (script->localVarsCount <= 0) {
        return -1;
    }

    if (script->localVarsOffset == -1) {
        script->localVarsOffset = mapAllocLocalVars(script->localVarsCount);
    }

    mapSetLocalVar(script->localVarsOffset + variable, value);

    return 0;
}

// Performs combat script and returns true if default action has been overriden
// by script.
//
// 0x4A6EFC
bool _scr_end_combat()
{
    if (gMapSid == 0 || gMapSid == -1) {
        return false;
    }

    int team = _combat_player_knocked_out_by();
    if (team == -1) {
        return false;
    }

    Script* before;
    if (scriptGetScript(gMapSid, &before) != -1) {
        before->fixedParam = team;
    }

    scriptExecProc(gMapSid, SCRIPT_PROC_COMBAT);

    bool success = false;

    Script* after;
    if (scriptGetScript(gMapSid, &after) != -1) {
        if (after->scriptOverrides != 0) {
            success = true;
        }
    }

    return success;
}

// 0x4A6F70
int _scr_explode_scenery(Object* a1, int tile, int radius, int elevation)
{
    int scriptExtentsCount = gScriptLists[SCRIPT_TYPE_SPATIAL].length + gScriptLists[SCRIPT_TYPE_ITEM].length;
    if (scriptExtentsCount == 0) {
        return 0;
    }

    int* scriptIds = (int*)internal_malloc(sizeof(*scriptIds) * scriptExtentsCount * SCRIPT_LIST_EXTENT_SIZE);
    if (scriptIds == nullptr) {
        return -1;
    }

    ScriptListExtent* extent;
    int scriptsCount = 0;

    _scr_SpatialsEnabled = false;

    extent = gScriptLists[SCRIPT_TYPE_ITEM].head;
    while (extent != nullptr) {
        for (int index = 0; index < extent->length; index++) {
            Script* script = &(extent->scripts[index]);
            if (script->procs[SCRIPT_PROC_DAMAGE] <= 0 && script->program == nullptr) {
                scriptExecProc(script->sid, SCRIPT_PROC_START);
            }

            if (script->procs[SCRIPT_PROC_DAMAGE] > 0) {
                Object* self = script->owner;
                if (self != nullptr) {
                    if (self->elevation == elevation && tileDistanceBetween(self->tile, tile) <= radius) {
                        scriptIds[scriptsCount] = script->sid;
                        scriptsCount += 1;
                    }
                }
            }
        }
        extent = extent->next;
    }

    extent = gScriptLists[SCRIPT_TYPE_SPATIAL].head;
    while (extent != nullptr) {
        for (int index = 0; index < extent->length; index++) {
            Script* script = &(extent->scripts[index]);
            if (script->procs[SCRIPT_PROC_DAMAGE] <= 0 && script->program == nullptr) {
                scriptExecProc(script->sid, SCRIPT_PROC_START);
            }

            if (script->procs[SCRIPT_PROC_DAMAGE] > 0
                && builtTileGetElevation(script->sp.built_tile) == elevation
                && tileDistanceBetween(builtTileGetTile(script->sp.built_tile), tile) <= radius) {
                scriptIds[scriptsCount] = script->sid;
                scriptsCount += 1;
            }
        }
        extent = extent->next;
    }

    for (int index = 0; index < scriptsCount; index++) {
        Script* script;
        int sid = scriptIds[index];

        if (scriptGetScript(sid, &script) != -1) {
            script->fixedParam = 20;
        }

        // TODO: Obtaining script twice, probably some inlining.
        if (scriptGetScript(sid, &script) != -1) {
            script->source = nullptr;
            script->target = a1;
        }

        scriptExecProc(sid, SCRIPT_PROC_DAMAGE);
    }

    // TODO: Redundant, we already know `scriptIds` is not NULL.
    if (scriptIds != nullptr) {
        internal_free(scriptIds);
    }

    _scr_SpatialsEnabled = true;

    return 0;
}

} // namespace fallout
