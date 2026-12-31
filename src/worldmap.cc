#include "worldmap.h"

#include <assert.h>
#include <ctype.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>

#include "animation.h"
#include "art.h"
#include "automap.h"
#include "color.h"
#include "combat.h"
#include "combat_ai.h"
#include "critter.h"
#include "cycle.h"
#include "db.h"
#include "dbox.h"
#include "debug.h"
#include "display_monitor.h"
#include "draw.h"
#include "elevator.h"
#include "game.h"
#include "game_mouse.h"
#include "game_movie.h"
#include "game_sound.h"
#include "game_vars.h"
#include "game_version.h"
#include "hash.h"
#include "input.h"
#include "interface.h"
#include "item.h"
#include "kb.h"
#include "memory.h"
#include "mod_config.h"
#include "mouse.h"
#include "object.h"
#include "offsets.h"
#include "palette.h"
#include "party_member.h"
#include "perk.h"
#include "proto.h"
#include "proto_instance.h"
#include "queue.h"
#include "random.h"
#include "scripts.h"
#include "settings.h"
#include "sfall_global_scripts.h"
#include "skill.h"
#include "stat.h"
#include "string_parsers.h"
#include "svga.h"
#include "text_font.h"
#include "tile.h"
#include "window_manager.h"

namespace fallout {

#define DIR_SEPARATOR '/'

#define CITY_NAME_SIZE (40)
#define TILE_WALK_MASK_NAME_SIZE (40)
#define ENTRANCE_LIST_CAPACITY (10)

// Up from 6 to handle `Tartar 3rd Floor 2` and `Livos Living Rooms` sfx
// configuration in Olympus.
#define MAP_AMBIENT_SOUND_EFFECTS_CAPACITY (7)
#define MAP_STARTING_POINTS_CAPACITY (15)

#define SUBTILE_GRID_WIDTH (7)
#define SUBTILE_GRID_HEIGHT (6)

#define ENCOUNTER_ENTRY_SPECIAL (0x01)

#define ENCOUNTER_SUBINFO_DEAD (0x01)

#define ENCOUNTER_TABLE_MSG_OFFSET 100

#define WM_WINDOW_DIAL_X (532)
#define WM_WINDOW_DIAL_Y (48)

#define WM_TOWN_LIST_SCROLL_UP_X (480)
#define WM_TOWN_LIST_SCROLL_UP_Y (137)

#define WM_TOWN_LIST_SCROLL_DOWN_X (WM_TOWN_LIST_SCROLL_UP_X)
#define WM_TOWN_LIST_SCROLL_DOWN_Y (152)

#define WM_WINDOW_GLOBE_OVERLAY_X (495)
#define WM_WINDOW_GLOBE_OVERLAY_Y (330)

#define WM_WINDOW_CAR_X (514)
#define WM_WINDOW_CAR_Y (336)

#define WM_WINDOW_CAR_OVERLAY_X (499)
#define WM_WINDOW_CAR_OVERLAY_Y (330)

#define WM_WINDOW_CAR_FUEL_BAR_X (500)
#define WM_WINDOW_CAR_FUEL_BAR_Y (339)
#define WM_WINDOW_CAR_FUEL_BAR_HEIGHT (70)

#define WM_TOWN_WORLD_SWITCH_X (519)
#define WM_TOWN_WORLD_SWITCH_Y (439)

#define WM_TILE_WIDTH (350)
#define WM_TILE_HEIGHT (300)

#define WM_SUBTILE_SIZE (50)

#define WM_WINDOW_WIDTH (640)
#define WM_WINDOW_HEIGHT (480)

#define WM_VIEW_X (22)
#define WM_VIEW_Y (21)
#define WM_VIEW_WIDTH (450)
#define WM_VIEW_HEIGHT (443)

// Generated 'Fallback' worldmap location labels
#define WM_FALLBACK_LABEL_WIDTH 82
#define WM_FALLBACK_LABEL_HEIGHT 18

#define WM_FALLBACK_GLYPH_WIDTH 8
#define WM_FALLBACK_GLYPH_HEIGHT 10
#define WM_FALLBACK_GLYPH_COUNT 37

#define WM_FALLBACK_LABEL_BACKGROUND_COUNT 10

#define WM_FALLBACK_LABEL_BACKGROUND_ART_ID 6436
#define WM_FALLBACK_LABEL_ALPHA_ART_ID 7742

// Testing: force generated labels even when custom label art exists.
// Add a setting override later
#define WM_FORCE_FALLBACK_LABELS 0

// Number of destinations supported by one 480-pixel town label scroller background.
static const int WM_TABS_DESTINATIONS_PER_SECTION = 18;

typedef enum EncounterFormationType {
    ENCOUNTER_FORMATION_TYPE_SURROUNDING,
    ENCOUNTER_FORMATION_TYPE_STRAIGHT_LINE,
    ENCOUNTER_FORMATION_TYPE_DOUBLE_LINE,
    ENCOUNTER_FORMATION_TYPE_WEDGE,
    ENCOUNTER_FORMATION_TYPE_CONE,
    ENCOUNTER_FORMATION_TYPE_HUDDLE,
    ENCOUNTER_FORMATION_TYPE_COUNT,
} EncounterFormationType;

typedef enum EncounterFrequencyType {
    ENCOUNTER_FREQUENCY_TYPE_NONE,
    ENCOUNTER_FREQUENCY_TYPE_RARE,
    ENCOUNTER_FREQUENCY_TYPE_UNCOMMON,
    ENCOUNTER_FREQUENCY_TYPE_COMMON,
    ENCOUNTER_FREQUENCY_TYPE_FREQUENT,
    ENCOUNTER_FREQUENCY_TYPE_FORCED,
    ENCOUNTER_FREQUENCY_TYPE_COUNT,
} EncounterFrequencyType;

typedef enum EncounterSceneryType {
    ENCOUNTER_SCENERY_TYPE_NONE,
    ENCOUNTER_SCENERY_TYPE_LIGHT,
    ENCOUNTER_SCENERY_TYPE_NORMAL,
    ENCOUNTER_SCENERY_TYPE_HEAVY,
    ENCOUNTER_SCENERY_TYPE_COUNT,
} EncounterSceneryType;

typedef enum EncounterSituation {
    ENCOUNTER_SITUATION_NOTHING,
    ENCOUNTER_SITUATION_AMBUSH,
    ENCOUNTER_SITUATION_FIGHTING,
    ENCOUNTER_SITUATION_AND,
    ENCOUNTER_SITUATION_COUNT,
} EncounterSituation;

typedef enum EncounterLogicalOperator {
    ENCOUNTER_LOGICAL_OPERATOR_NONE,
    ENCOUNTER_LOGICAL_OPERATOR_AND,
    ENCOUNTER_LOGICAL_OPERATOR_OR,
} EncounterLogicalOperator;

typedef enum EncounterConditionType {
    ENCOUNTER_CONDITION_TYPE_NONE = 0,
    ENCOUNTER_CONDITION_TYPE_GLOBAL = 1,
    ENCOUNTER_CONDITION_TYPE_NUMBER_OF_CRITTERS = 2,
    ENCOUNTER_CONDITION_TYPE_RANDOM = 3,
    ENCOUNTER_CONDITION_TYPE_PLAYER = 4,
    ENCOUNTER_CONDITION_TYPE_DAYS_PLAYED = 5,
    ENCOUNTER_CONDITION_TYPE_TIME_OF_DAY = 6,
} EncounterConditionType;

typedef enum EncounterConditionalOperator {
    ENCOUNTER_CONDITIONAL_OPERATOR_NONE,
    ENCOUNTER_CONDITIONAL_OPERATOR_EQUAL,
    ENCOUNTER_CONDITIONAL_OPERATOR_NOT_EQUAL,
    ENCOUNTER_CONDITIONAL_OPERATOR_LESS_THAN,
    ENCOUNTER_CONDITIONAL_OPERATOR_GREATER_THAN,
    ENCOUNTER_CONDITIONAL_OPERATOR_COUNT,
} EncounterConditionalOperator;

typedef enum EncounterRatioMode {
    ENCOUNTER_RATIO_MODE_USE_RATIO,
    ENCOUNTER_RATIO_MODE_SINGLE,
} EncounterRatioMode;

typedef enum Daytime {
    DAY_PART_MORNING,
    DAY_PART_AFTERNOON,
    DAY_PART_NIGHT,
    DAY_PART_COUNT,
} Daytime;

typedef enum LockState {
    LOCK_STATE_UNLOCKED,
    LOCK_STATE_LOCKED,
} LockState;

typedef enum SubtileState {
    SUBTILE_STATE_UNKNOWN,
    SUBTILE_STATE_KNOWN,
    SUBTILE_STATE_VISITED,
} SubtileState;

typedef enum SubtileFill {
    SUBTILE_FILL_NONE,
    SUBTILE_FILL_N,
    SUBTILE_FILL_S,
    SUBTILE_FILL_E,
    SUBTILE_FILL_W,
    SUBTILE_FILL_NW,
    SUBTILE_FILL_NE,
    SUBTILE_FILL_SW,
    SUBTILE_FILL_SE,
    SUBTILE_FILL_COUNT,
} SubtileFill;

typedef enum WorldMapEncounterFrm {
    WORLD_MAP_ENCOUNTER_FRM_RANDOM_BRIGHT,
    WORLD_MAP_ENCOUNTER_FRM_RANDOM_DARK,
    WORLD_MAP_ENCOUNTER_FRM_SPECIAL_BRIGHT,
    WORLD_MAP_ENCOUNTER_FRM_SPECIAL_DARK,
    WORLD_MAP_ENCOUNTER_FRM_COUNT,
} WorldMapEncounterFrm;

typedef enum WorldmapArrowFrm {
    WORLDMAP_ARROW_FRM_NORMAL,
    WORLDMAP_ARROW_FRM_PRESSED,
    WORLDMAP_ARROW_FRM_COUNT,
} WorldmapArrowFrm;

typedef enum CitySize {
    CITY_SIZE_SMALL,
    CITY_SIZE_MEDIUM,
    CITY_SIZE_LARGE,
    CITY_SIZE_COUNT,
} CitySize;

typedef struct EntranceInfo {
    int state;
    int x;
    int y;
    int map;
    int elevation;
    int tile;
    int rotation;
} EntranceInfo;

typedef struct CityInfo {
    char name[CITY_NAME_SIZE];
    int areaId;
    int x;
    int y;
    int size;
    int state;
    int lockState;
    int visitedState;
    int mapFid;
    int labelFid;
    int labelSrcY;
    int entrancesLength;
    EntranceInfo entrances[ENTRANCE_LIST_CAPACITY];
    int firstEntranceOffset; // global offset within mod's message block (-1 = not used)
} CityInfo;

// separate array for mod names (indexed by area index)
static char gAreaModNames[TOTAL_AREA_MAX][40] = { 0 };

typedef struct MapAmbientSoundEffectInfo {
    char name[40];
    int chance;
} MapAmbientSoundEffectInfo;

typedef struct MapStartPointInfo {
    int elevation;
    int tile;
    int rotation;
} MapStartPointInfo;

typedef struct MapInfo {
    char lookupName[40];
    int field_28;
    int field_2C;
    char mapFileName[40];
    char music[40];
    int flags;
    int ambientSoundEffectsLength;
    MapAmbientSoundEffectInfo ambientSoundEffects[MAP_AMBIENT_SOUND_EFFECTS_CAPACITY];
    int startPointsLength;
    MapStartPointInfo startPoints[MAP_STARTING_POINTS_CAPACITY];
    int overrideScriptIndex;
} MapInfo;

typedef struct Terrain {
    char lookupName[40];
    int difficulty;
    int mapsLength;
    int maps[20];
} Terrain;

typedef struct EncounterConditionEntry {
    int type;
    int conditionalOperator;
    int param;
    int value;
} EncounterConditionEntry;

typedef struct EncounterCondition {
    int entriesLength;
    EncounterConditionEntry entries[3];
    int logicalOperators[2];
} EncounterCondition;

typedef struct EncounterTableSubEntry {
    int minimumCount;
    int maximumCount;
    int encounterIndex;
    int situation;
} EncounterTableSubEntry;

typedef struct EncounterTableEntry {
    int flags;
    int map;
    int scenery;
    int chance;
    int counter;
    EncounterCondition condition;
    int subEntiesLength;
    EncounterTableSubEntry subEntries[6];
} EncounterTableEntry;

typedef struct EncounterTable {
    char lookupName[40];
    int index;
    int mapsLength;
    int maps[6];
    int field_48;
    int entriesLength;
    EncounterTableEntry entries[41];
    int msgBaseId; // base message ID for this table's mod (0 for vanilla)
    int localModIndex; // sequential index within mod file (or vanilla table index)
} EncounterTable;

typedef struct EncounterItem {
    int pid;
    int minimumQuantity;
    int maximumQuantity;
    bool isEquipped;
} EncounterItem;

typedef struct EncounterEntry {
    char field_0[40];
    int field_28;
    int ratioMode;
    int ratio;
    int pid;
    int flags;
    int distance;
    int tile;
    int itemsLength;
    EncounterItem items[10];
    int team;
    int scriptIdx;
    EncounterCondition condition;
} EncounterEntry;

typedef struct Encounter {
    char name[40];
    int position;
    int spacing;
    int distance;
    int entriesLength;
    EncounterEntry entries[10];
} Encounter;

typedef struct SubtileInfo {
    int terrain;
    int fill;
    int encounterChance[DAY_PART_COUNT];
    int encounterType;
    int state;
} SubtileInfo;

// A worldmap tile is 7x6 area, thus consisting of 42 individual subtiles.
typedef struct TileInfo {
    int fid;
    CacheEntry* handle;
    unsigned char* data;
    char walkMaskName[TILE_WALK_MASK_NAME_SIZE];
    unsigned char* walkMaskData;
    int encounterDifficultyModifier;
    SubtileInfo subtiles[SUBTILE_GRID_HEIGHT][SUBTILE_GRID_WIDTH];
} TileInfo;

typedef struct CitySizeDescription {
    int fid;
    FrmImage frmImage;
} CitySizeDescription;

typedef struct WmGenData {
    bool mousePressed;
    bool didMeetFrankHorrigan;

    int currentAreaId;
    int worldPosX;
    int worldPosY;
    SubtileInfo* currentSubtile;

    int dword_672E18;

    bool isWalking;
    int walkDestinationX;
    int walkDestinationY;
    int walkDistance;
    int walkLineDelta;
    int walkLineDeltaMainAxisStep;
    int walkLineDeltaCrossAxisStep;
    int walkWorldPosMainAxisStepX;
    int walkWorldPosCrossAxisStepX;
    int walkWorldPosMainAxisStepY;
    int walkWorldPosCrossAxisStepY;

    bool encounterIconIsVisible;
    int encounterMapId;
    int encounterTableId;
    int encounterEntryId;
    int encounterCursorId;

    int oldWorldPosX;
    int oldWorldPosY;

    bool isInCar;
    int currentCarAreaId;
    int carFuel;

    CacheEntry* carImageFrmHandle;
    Art* carImageFrm;
    int carImageFrmWidth;
    int carImageFrmHeight;
    int carImageCurrentFrameIndex;

    FrmImage hotspotNormalFrmImage;
    FrmImage hotspotPressedFrmImage;

    FrmImage destinationMarkerFrmImage;
    FrmImage locationMarkerFrmImage;

    FrmImage encounterCursorFrmImages[WORLD_MAP_ENCOUNTER_FRM_COUNT];

    int viewportMaxX;
    int viewportMaxY;

    FrmImage tabsBackgroundFrmImage;
    int tabsOffsetY;

    FrmImage tabsBorderFrmImage;

    CacheEntry* dialFrmHandle;
    int dialFrmWidth;
    int dialFrmHeight;
    int dialFrmCurrentFrameIndex;
    Art* dialFrm;

    FrmImage carOverlayFrmImage;
    FrmImage globeOverlayFrmImage;

    int oldTabsOffsetY;
    int tabsScrollingDelta;

    FrmImage redButtonNormalFrmImage;
    FrmImage redButtonPressedFrmImage;

    FrmImage scrollUpButtonFrmImages[WORLDMAP_ARROW_FRM_COUNT];
    FrmImage scrollDownButtonFrmImages[WORLDMAP_ARROW_FRM_COUNT];

    FrmImage monthsFrmImage;
    FrmImage numbersFrmImage;

    int oldFont;
} WmGenData;

// CE/SFALL: control world map time via script
float gScriptWorldMapMulti = 1.0f;
void wmSetScriptWorldMapMulti(float value)
{
    gScriptWorldMapMulti = value;
}

// FIDs and capability flags for world map interface elements.
// Selected at runtime by |wmElements()| based on which game is running.
typedef struct WorldmapElements {
    // FIDs. -1 = element does not exist for this game.
    int backgroundFid;
    int citySizeFid[CITY_SIZE_COUNT];
    int hotspotNormalFid;
    int hotspotPressedFid;
    int destinationMarkerFid;
    int locationMarkerFid;
    int encounterCursorFid[WORLD_MAP_ENCOUNTER_FRM_COUNT];
    int tabsBackgroundFid;
    int tabsBorderFid;
    int dialFid;
    int carOverlayFid;
    int globeOverlayFid;
    int redButtonNormalFid;
    int redButtonPressedFid;
    int monthsFid;
    int numbersFid;
    int scrollUpFid[WORLDMAP_ARROW_FRM_COUNT];
    int scrollDownFid[WORLDMAP_ARROW_FRM_COUNT];
    int carMovieFid;
    int labelRowHeight;
    int widescreenBorderFid[4];
    // Base message ID for the "Short City names" block in map.msg.
    // F1: 500, F2: 1500.

    // Which elements are drawn/created for this game.
    bool hasTownTabs;
    bool hasDayNightDial;
    bool hasCar;
    bool hasGlobeOverlay;
    bool hasScrollButtons;
    bool hasQuickDestinations;
    bool hasTownWorldSwitchButton;
    bool hasWidescreenBorder;
    bool hasCitySizeCircles;
    bool hasDateDisplay;
    bool useF1Chrome;
} WorldmapElements;

// F1 CE's cityXgvar[]. Each of F1's twelve towns becomes "known" on the
// worldmap when its corresponding game global is set to 1 by a script.
// Order matches F1's TOWN_* enum, which is the same order as our
// city.txt and F1_MAP_LIST.
//
// FISSION compiles against F2's global enum, but F1 scripts were compiled
// against F1's indices. When F1 scripts run under FISSION they write into
// game_global_vars[] using F1's indices; this table reads them back by
// the same indices. Guarded by IS_FALLOUT_1() at the call site.
static const short f1CityXgvar[12] = {
    67, //  0 Vault 13
    70, //  1 Vault 15
    68, //  2 Shady Sands
    71, //  3 Junktown
    69, //  4 Raiders
    72, //  5 Necropolis
    73, //  6 The Hub
    74, //  7 Brotherhood
    78, //  8 Military Base
    76, //  9 The Glow
    75, // 10 Boneyard
    77, // 11 Cathedral
};

static const WorldmapElements gWorldmapElementsF2 = [] {
    WorldmapElements e {};

    e.backgroundFid = 136;
    e.citySizeFid[0] = 336;
    e.citySizeFid[1] = 337;
    e.citySizeFid[2] = 338;
    e.hotspotNormalFid = 168;
    e.hotspotPressedFid = 223;
    e.destinationMarkerFid = 139;
    e.locationMarkerFid = 138;
    e.encounterCursorFid[0] = 154;
    e.encounterCursorFid[1] = 155;
    e.encounterCursorFid[2] = 438;
    e.encounterCursorFid[3] = 439;
    e.tabsBackgroundFid = 364;
    e.tabsBorderFid = 367;
    e.dialFid = 365;
    e.carOverlayFid = 363;
    e.globeOverlayFid = 366;
    e.redButtonNormalFid = 8;
    e.redButtonPressedFid = 9;
    e.monthsFid = 129;
    e.numbersFid = 82;
    e.scrollUpFid[0] = 199;
    e.scrollUpFid[1] = 200;
    e.scrollDownFid[0] = 181;
    e.scrollDownFid[1] = 182;
    e.carMovieFid = 433;
    e.labelRowHeight = 18;
    e.widescreenBorderFid[0] = -1;
    e.widescreenBorderFid[1] = -1;
    e.widescreenBorderFid[2] = -1;
    e.widescreenBorderFid[3] = -1;

    e.hasTownTabs = true;
    e.hasDayNightDial = true;
    e.hasCar = true;
    e.hasGlobeOverlay = true;
    e.hasScrollButtons = true;
    e.hasQuickDestinations = true;
    e.hasTownWorldSwitchButton = true;
    e.hasWidescreenBorder = true;
    e.hasCitySizeCircles = true;
    e.hasDateDisplay = true;
    e.useF1Chrome = false;

    return e;
}();

static const WorldmapElements gWorldmapElementsFissionF1 = [] {
    WorldmapElements e {};

    e.backgroundFid = 469;
    e.citySizeFid[0] = 336;
    e.citySizeFid[1] = 337;
    e.citySizeFid[2] = 338;
    e.hotspotNormalFid = 168;
    e.hotspotPressedFid = 223;
    e.destinationMarkerFid = 139;
    e.locationMarkerFid = 138;
    e.encounterCursorFid[0] = 154;
    e.encounterCursorFid[1] = 155;
    e.encounterCursorFid[2] = 438;
    e.encounterCursorFid[3] = 439;
    e.tabsBackgroundFid = 364;
    e.tabsBorderFid = 367;
    e.dialFid = 365;
    e.carOverlayFid = 363;
    e.globeOverlayFid = 366;
    e.redButtonNormalFid = 8;
    e.redButtonPressedFid = 9;
    e.monthsFid = 129;
    e.numbersFid = 82;
    e.scrollUpFid[0] = 199;
    e.scrollUpFid[1] = 200;
    e.scrollDownFid[0] = 181;
    e.scrollDownFid[1] = 182;
    e.carMovieFid = 433;
    e.labelRowHeight = 18;
    e.widescreenBorderFid[0] = -1;
    e.widescreenBorderFid[1] = -1;
    e.widescreenBorderFid[2] = -1;
    e.widescreenBorderFid[3] = -1;

    e.hasTownTabs = true;
    e.hasDayNightDial = true;
    e.hasCar = true;
    e.hasGlobeOverlay = true;
    e.hasScrollButtons = true;
    e.hasQuickDestinations = true;
    e.hasTownWorldSwitchButton = true;
    e.hasWidescreenBorder = false;
    e.hasCitySizeCircles = true;
    e.hasDateDisplay = true;
    e.useF1Chrome = false;

    return e;
}();

static const WorldmapElements gWorldmapElementsVanillaF1 = [] {
    WorldmapElements e {};

    e.backgroundFid = 136;
    e.citySizeFid[0] = 336;
    e.citySizeFid[1] = 337;
    e.citySizeFid[2] = 338;
    e.hotspotNormalFid = 168;
    e.hotspotPressedFid = 223;
    e.destinationMarkerFid = 139;
    e.locationMarkerFid = 138;
    e.encounterCursorFid[0] = 154;
    e.encounterCursorFid[1] = 155;
    e.encounterCursorFid[2] = 438;
    e.encounterCursorFid[3] = 439;
    e.tabsBackgroundFid = 364;
    e.tabsBorderFid = 367;
    e.dialFid = 365;
    e.carOverlayFid = 363;
    e.globeOverlayFid = 366;
    e.redButtonNormalFid = 8;
    e.redButtonPressedFid = 9;
    e.monthsFid = 129;
    e.numbersFid = 82;
    e.scrollUpFid[0] = 199;
    e.scrollUpFid[1] = 200;
    e.scrollDownFid[0] = 181;
    e.scrollDownFid[1] = 182;
    e.carMovieFid = 433;
    e.labelRowHeight = 18;
    e.widescreenBorderFid[0] = -1;
    e.widescreenBorderFid[1] = -1;
    e.widescreenBorderFid[2] = -1;
    e.widescreenBorderFid[3] = -1;

    e.hasTownTabs = false;
    e.hasDayNightDial = false;
    e.hasCar = false;
    e.hasGlobeOverlay = false;
    e.hasScrollButtons = false;
    e.hasQuickDestinations = false;
    e.hasTownWorldSwitchButton = true;
    e.hasWidescreenBorder = false;
    e.hasCitySizeCircles = true;
    e.hasDateDisplay = true;
    e.useF1Chrome = true;

    return e;
}();
static inline const WorldmapElements* wmElements()
{
    if (!IS_FALLOUT_1()) {
        return &gWorldmapElementsF2;
    }

    // Fallout 1. FISSION interface by default; pure F1 interface only when
    // strict_vanilla is on and we're at the vanilla viewport (strict_vanilla
    // never overrides the widescreen view).
    if (settings.enhancements.strict_vanilla && !gameIsWidescreen()) {
        return &gWorldmapElementsVanillaF1;
    }

    return &gWorldmapElementsFissionF1;
}

static void wmSetFlags(int* flagsPtr, int flag, int value);
static int wmGenDataInit();
static int wmGenDataReset();
static int wmWorldMapSaveTempData();
static int wmWorldMapLoadTempData();
static int wmConfigInit();
static int wmReadEncounterType(Config* config, char* lookupName, char* sectionKey);
static int wmParseEncounterTableIndex(EncounterTableEntry* encounterTableEntry, char* string);
static int wmParseEncounterSubEncStr(EncounterTableEntry* encounterTableEntry, char** stringPtr);
static int wmParseFindSubEncTypeMatch(char* str, int* valuePtr);
static int wmFindEncBaseTypeMatch(char* str, int* valuePtr);
static int wmReadEncBaseType(char* name, int* valuePtr);
static int wmParseEncBaseSubTypeStr(EncounterEntry* encounterEntry, char** stringPtr);
static int wmEncBaseTypeSlotInit(Encounter* encounter);
static int wmEncBaseSubTypeSlotInit(EncounterEntry* encounterEntry);
static int wmEncounterSubEncSlotInit(EncounterTableSubEntry* encounterTableSubEntry);
static int wmEncounterTypeSlotInit(EncounterTableEntry* encounterTableEntry);
static int wmEncounterTableSlotInit(EncounterTable* encounterTable);
static int wmTileSlotInit(TileInfo* tile);
static int wmTerrainTypeSlotInit(Terrain* terrain);
static int wmConditionalDataInit(EncounterCondition* condition);
static int wmParseTerrainTypes(Config* config, char* string);
static int wmParseTerrainRndMaps(Config* config, Terrain* terrain);
static int wmParseSubTileInfo(TileInfo* tile, int row, int column, char* string);
static int wmParseFindEncounterTypeMatch(char* string, int* valuePtr);
static int wmParseFindTerrainTypeMatch(char* string, int* valuePtr);
static int wmParseEncounterItemType(char** stringPtr, EncounterItem* encounterItem, int* itemCountPtr, const char* delim);
static int wmParseItemType(char* string, EncounterItem* encounterItem);
static int wmParseConditional(char** stringPtr, const char* a2, EncounterCondition* condition);
static int wmParseSubConditional(char** stringPtr, const char* a2, int* typePtr, int* operatorPtr, int* paramPtr, int* valuePtr);
static int wmParseConditionalEval(char** stringPtr, int* conditionalOperatorPtr);
static int wmAreaSlotInit(CityInfo* area);
static int wmAreaInit();
static int wmParseFindMapIdxMatch(char* string, int* valuePtr);
static int wmEntranceSlotInit(EntranceInfo* entrance);
static int wmMapSlotInit(MapInfo* map);
static int wmMapInit();
static int wmRStartSlotInit(MapStartPointInfo* rsp);
static int wmMatchEntranceFromMap(int areaIdx, int mapIdx, int* entranceIdxPtr);
static int wmMatchEntranceElevFromMap(int areaIdx, int mapIdx, int elevation, int* entranceIdxPtr);
static int wmMatchAreaFromMap(int mapIdx, int* areaIdxPtr);
static int wmWorldMapFunc(int a1);
static int wmInterfaceCenterOnParty();
static void wmCheckGameEvents();
static int wmRndEncounterOccurred();
static int wmPartyFindCurSubTile();
static int wmFindCurSubTileFromPos(int x, int y, SubtileInfo** subtilePtr);
static int wmFindCurTileFromPos(int x, int y, TileInfo** tilePtr);
static int wmRndEncounterPick();
static int wmSetupCritterObjs(int encounterIndex, Object** critterPtr, int critterCount);
static int wmSetupRndNextTileNumInit(Encounter* encounter);
static int wmSetupRndNextTileNum(Encounter* encounter, EncounterEntry* encounterEntry, int* tilePtr);
static bool wmEvalConditional(EncounterCondition* encounterCondition, int* critterCountPtr);
static bool wmEvalSubConditional(int operand1, int condionalOperator, int operand2);
static bool wmGameTimeIncrement(int ticksToAdd);
static int wmGrabTileWalkMask(int tileIdx);
static bool wmWorldPosInvalid(int x, int y);
static void wmPartyInitWalking(int x, int y);
static void wmPartyWalkingStep();
static void wmCalcF1RollThreshold();
static void wmInterfaceScrollTabsStart(int delta);
static void wmInterfaceScrollTabsStop();
static void wmInterfaceScrollTabsUpdate();
static int wmInterfaceInit();
static int wmInterfaceExit();
static int wmInterfaceScroll(int dx, int dy, bool* successPtr);
static int wmInterfaceScrollPixel(int stepX, int stepY, int dx, int dy, bool* success, bool shouldRefresh);
static void wmMouseBkProc();
static int wmMarkSubTileOffsetVisited(int tile, int subtileX, int subtileY, int offsetX, int offsetY);
static int wmMarkSubTileOffsetKnown(int tile, int subtileX, int subtileY, int offsetX, int offsetY);
static int wmMarkSubTileOffsetVisitedFunc(int tile, int subtileX, int subtileY, int offsetX, int offsetY, int subtileState);
static void wmMarkSubTileRadiusVisited(int x, int y);
static int wmTileGrabArt(int tileIdx);
static int wmInterfaceRefresh();
static void wmInterfaceRefreshDate(bool shouldRefreshWindow);
static int wmMatchWorldPosToArea(int x, int y, int* areaIdxPtr);
static int wmInterfaceDrawCircleOverlay(CityInfo* cityInfo, CitySizeDescription* citySizeInfo, unsigned char* buffer, int x, int y);
static int wmInterfaceDrawCircleOverlaySafe(CityInfo* city, CitySizeDescription* citySizeDescription, unsigned char* dest, int x, int y);
static void wmInterfaceDrawSubTileRectFogged(unsigned char* dest, int width, int height, int pitch);
static int wmInterfaceDrawSubTileList(TileInfo* tileInfo, int column, int row, int x, int y, int a6);
static int wmDrawCursorStopped();
static bool wmCursorIsVisible();
static int wmGetAreaName(CityInfo* city, char* name);
static void wmMarkAllSubTiles(int state);
static int wmTownMapFunc(int* mapIdxPtr);
static int wmTownMapInit();
static int wmTownMapRefresh();
static int wmTownMapExit();
static int wmRefreshInterfaceOverlay(bool shouldRefreshWindow);
static void wmInterfaceRefreshCarFuel();
static int wmRefreshTabs();
static int wmRefreshTabsF1();
static int wmMakeTabsLabelList(int** quickDestinationsPtr, int* quickDestinationsLengthPtr);
static int wmTabsCompareNames(const void* a1, const void* a2);
static int wmFreeTabsLabelList(int** quickDestinationsListPtr, int* quickDestinationsLengthPtr);
static void wmRefreshInterfaceDial(bool shouldRefreshWindow);
static void wmInterfaceDialSyncTime(bool shouldRefreshWindow);
static int wmAreaFindFirstValidMap(int* mapIdxPtr, int* elevationPtr, int* tilePtr, int* rotationPtr);
static void wmFadeOut();
static void wmFadeIn();
static void wmFadeReset();
static void wmBlinkRndEncounterIcon(bool special);
static uint16_t wmHashLookupName(const char* lookupName);
static int wmMapLoadBaseFile(const char* filename);
static int wmMapLoadModFile(const char* filename);
static void wmMapLoadModFiles();
static void wmGenerateMapListDebug();

static void wmEncounterTableLoadModFiles();
static void wmTileLoadModFiles();
static void wmTileBuildCanvas();
static void wmAreaApplyOrigin();
static bool wmTileReadFromConfig(Config* config, const char* section, TileInfo* tile);
static bool wmTileReadBlock(Config* config, int* colPtr, int* rowPtr, int* widthPtr, int* heightPtr);
static void wmTileReportUnreachable();
static bool wmTileIsBlockFile(Config* config);

static void wmWriteEncounterTablesDebug(FILE* debugStream);
static void wmWriteNamedEncountersDebug(FILE* debugStream);
static void wmWriteTileOverridesDebug(FILE* debugStream);
static void wmGenerateWorldmapModsDebug();

static char _aErrorF2[] = "ERROR! F2";

// Per-mod map name offset (3 IDs per map, stored as offset = map_index_in_mod * 3)
int gModMapNameOffset[MOD_MAP_MAX];

// Per-mod area index (0,1,2,...)
int gModAreaIndex[MOD_AREA_MAX];

// 0x4BC860
static const int _can_rest_here[ELEVATION_COUNT] = {
    MAP_CAN_REST_ELEVATION_0,
    MAP_CAN_REST_ELEVATION_1,
    MAP_CAN_REST_ELEVATION_2,
};

// 0x4BC86C
static const int gDayPartEncounterFrequencyModifiers[DAY_PART_COUNT] = {
    40,
    30,
    0,
};

// 0x4BC878
static const char* gWorldmapEncDefaultMsg[2] = {
    "You detect something up ahead.",
    "Do you wish to encounter it?",
};

// 0x4BC880
static MessageListItem gWorldmapMessageListItem;

// 0x50EE44
static char _aCricket[] = "cricket";

// 0x50EE4C
static char _aCricket1[] = "cricket1";

// 0x51DD88
static const char* wmStateStrs[2] = {
    "off",
    "on"
};

// 0x51DD90
static const char* wmYesNoStrs[2] = {
    "no",
    "yes",
};

// 0x51DD98
static const char* wmFreqStrs[ENCOUNTER_FREQUENCY_TYPE_COUNT] = {
    "none",
    "rare",
    "uncommon",
    "common",
    "frequent",
    "forced",
};

// 0x51DDB0
static const char* wmFillStrs[SUBTILE_FILL_COUNT] = {
    "no_fill",
    "fill_n",
    "fill_s",
    "fill_e",
    "fill_w",
    "fill_nw",
    "fill_ne",
    "fill_sw",
    "fill_se",
};

// 0x51DDD4
static const char* wmSceneryStrs[ENCOUNTER_SCENERY_TYPE_COUNT] = {
    "none",
    "light",
    "normal",
    "heavy",
};

// 0x51DDE4
static Terrain* wmTerrainTypeList = nullptr;

// 0x51DDE8
static int wmMaxTerrainTypes = 0;

// 0x51DDEC
static TileInfo* wmTileInfoList = nullptr;

// 0x51DDF0
static int wmMaxTileNum = 0;

// The width of worldmap grid in tiles.
//
// There is no separate variable for grid height, instead its calculated as
// [wmMaxTileNum] / [gWorldmapTilesGridWidth].
//
// num_horizontal_tiles
// 0x51DDF4
static int wmNumHorizontalTiles = 0;

// Mods can add rectangles of tiles anywhere around the base map, including
// left of and above it. Mod files, scripts and saves always treat the top-left
// of the base map as (0, 0). In memory everything is shifted by the origin so
// that tile indexes are never negative.
#define WM_MAX_MAP_SIDE 32

static int wmBaseTileCount = 0;
static int wmBaseHorizontalTiles = 0;
static int wmOriginCol = 0;
static int wmOriginRow = 0;

static inline int wmOriginX() { return wmOriginCol * WM_TILE_WIDTH; }
static inline int wmOriginY() { return wmOriginRow * WM_TILE_HEIGHT; }

// 0x51DDF8
static CityInfo* wmAreaInfoList = nullptr;

// 0x51DDFC
static int wmMaxAreaNum = 0;

// 0x51DE00
static const char* wmAreaSizeStrs[CITY_SIZE_COUNT] = {
    "small",
    "medium",
    "large",
};

// 0x51DE0C
static MapInfo* wmMapInfoList = nullptr;

// 0x51DE10
static int wmMaxMapNum = 0;

// 0x51DE14
static int wmBkWin = -1;

// 0x51DE24
static unsigned char* wmBkWinBuf = nullptr;

// CE: Offscreen buffer for safe city overlay rendering
static unsigned char* wmOverlayOffscreenBuf = nullptr;
#define WM_OVERLAY_BUFFER_SIZE (200)

// 0x51DE2C
static int wmWorldOffsetX = 0;

// 0x51DE30
static int wmWorldOffsetY = 0;

// 0x51DE34
unsigned char* circleBlendTable = nullptr;

// 0x51DE38
static int wmInterfaceWasInitialized = 0;

// 0x51DE3C
static const char* wmEncOpStrs[ENCOUNTER_SITUATION_COUNT] = {
    "nothing",
    "ambush",
    "fighting",
    "and",
};

// 0x51DE4C
static const char* wmConditionalOpStrs[ENCOUNTER_CONDITIONAL_OPERATOR_COUNT] = {
    "_",
    "==",
    "!=",
    "<",
    ">",
};

// 0x51DE64
static const char* wmConditionalQualifierStrs[2] = {
    "and",
    "or",
};

// 0x51DE6C
static const char* wmFormationStrs[ENCOUNTER_FORMATION_TYPE_COUNT] = {
    "surrounding",
    "straight_line",
    "double_line",
    "wedge",
    "cone",
    "huddle",
};

#define MAX_TRAIL_LENGTH 1000

typedef struct {
    int x;
    int y;
} TrailDot;

static TrailDot gTrailDots[MAX_TRAIL_LENGTH];
static int gTrailDotCount = 0;
static int gTrailPatternCounter = 0;

// 0x51DE94
static int* wmLabelList = nullptr;

// 0x51DE98
static int wmLabelCount = 0;

// 0x51DE9C
static int wmTownMapCurArea = -1;

// 0x51DEA0
static unsigned int wmLastRndTime = 0;

// F1's encounter rate model: sub-steps of movement counted, roll
// fires every wm_day sub-steps (60 at Outdoorsman 0, 120 at Outdoorsman 100).
// Reset on worldmap entry, matching F1's `wmap_mile = 0` in world_map().
static int wmF1MilesSinceRoll = 0;
static int wmF1RollThreshold = 60;

// F1's `move_counter` from world_map(). Counts down across movement
// iterations to gate steps for mountain (every 2) and city (bonus every 5).
// Reset when walking starts.
static int wmF1MoveCounter = 0;

// 0x51DEA4
static int wmRndIndex = 0;

// 0x51DEA8
static int wmRndCallCount = 0;

// 0x51DEAC
static int _terrainCounter = 1;

// 0x51DEC8
static char* wmRemapSfxList[2] = {
    _aCricket,
    _aCricket1,
};

// 0x672DB8
static int wmRndTileDirs[2];

// 0x672DC0
static int wmRndCenterTiles[2];

// 0x672DC8
static int wmRndCenterRotations[2];

// 0x672DD0
static int wmRndRotOffsets[2];

// Buttons for city entrances.
//
// 0x672DD8
static int wmTownMapButtonId[ENTRANCE_LIST_CAPACITY];

// NOTE: There are no symbols in |mapper2.exe| for the range between |wmGenData|
// and |wmMsgFile| implying everything in between are fields of the large
// struct.
//
// 0x672E00
static WmGenData wmGenData;

// worldmap.msg
//
// 0x672FB0
static MessageList wmMsgFile;

// 0x672FB8
static int wmFreqValues[6];

// 0x672FD0
static int wmRndOriginalCenterTile;

// worldmap.txt
//
// 0x672FD4
static Config* pBaseWorldmapConfig;

// 0x672FD8
static int wmTownMapSubButtonIds[7];

static int wmF1TownButtonIds[12] = {
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
    -1,
};

// 0x672FF8
static CitySizeDescription wmSphereData[CITY_SIZE_COUNT];

bool gSuppressMapEnterScript = false;

// Fixed array sizes for worldmap encounter data (mod support)
#define TOTAL_ENCOUNTER_TABLE_MAX 2048
#define MOD_ENCOUNTER_TABLE_START 1024

#define TOTAL_NAMED_ENCOUNTER_MAX 2048
#define MOD_NAMED_ENCOUNTER_START 1024

// F1's fixed 12-button town layout. Buttons at x=508, each 15x15.
// Labels at x=531, each 82x18, drawn from the shared label strip (art 137)
// sliced at labelSrcY = index*18.
static const short wmF1BttnYtab[12] = {
    61,
    88,
    115,
    143,
    171,
    200,
    228,
    256,
    283,
    310,
    338,
    367,
};

#define WM_F1_BUTTON_X 508
#define WM_F1_BUTTON_SIZE 15
#define WM_F1_LABEL_X 531
#define WM_F1_LABEL_W 82
#define WM_F1_LABEL_H 18

// Fixed arrays for all encounter tables and named encounters
static EncounterTable wmFixedEncounterTableList[TOTAL_ENCOUNTER_TABLE_MAX];
static int wmVanillaEncounterTableCount = 0;
static EncounterTable* wmEncounterTableList = wmFixedEncounterTableList; // pointer for legacy code
static int wmMaxEncounterInfoTables = 0; // will hold vanilla count after loading

static Encounter wmFixedEncBaseTypeList[TOTAL_NAMED_ENCOUNTER_MAX];
static int wmVanillaEncBaseTypeCount = 0;
static Encounter* wmEncBaseTypeList = wmFixedEncBaseTypeList;
static int wmMaxEncBaseTypes = 0; // will hold vanilla count after loading

static int wmMaxNamedEncounterIndexUsed = -1;

static char gBaseMapOverrides[BASE_MAP_MAX][COMPAT_MAX_PATH] = { 0 };
static char gBaseAreaOverrides[BASE_AREA_MAX][COMPAT_MAX_PATH] = { 0 };

static double gGameTimeIncRemainder = 0.0;
static FrmImage _townFrmImage;
static FrmImage _townBackgroundFrmImage;
bool wmFaded = false;
static int wmForceEncounterMapId = -1;
static unsigned int wmForceEncounterFlags = 0;

static FrmImage _backgroundFrmImage;
static WorldmapOffsets gOffsets;

bool worldmapLoadOffsetsFromConfig(WorldmapOffsets* offsets, bool isWidescreen)
{
    return loadOffsetsFromConfig<WorldmapOffsets>(
        offsets,
        isWidescreen,
        "worldmap",
        gWorldmapOffsets640,
        gWorldmapOffsets800,
        applyConfigToWorldmapOffsets);
}

void worldmapWriteDefaultOffsetsToConfig(bool isWidescreen, const WorldmapOffsets* defaults)
{
    const char* section = isWidescreen ? "worldmap800" : "worldmap640";

    // Window
    configSetInt(&gGameConfig, section, "windowWidth", defaults->windowWidth);
    configSetInt(&gGameConfig, section, "windowHeight", defaults->windowHeight);

    // Viewport
    configSetInt(&gGameConfig, section, "viewX", defaults->viewX);
    configSetInt(&gGameConfig, section, "viewY", defaults->viewY);
    configSetInt(&gGameConfig, section, "viewWidth", defaults->viewWidth);
    configSetInt(&gGameConfig, section, "viewHeight", defaults->viewHeight);

    // UI Elements
    configSetInt(&gGameConfig, section, "dialX", defaults->dialX);
    configSetInt(&gGameConfig, section, "dialY", defaults->dialY);
    configSetInt(&gGameConfig, section, "scrollUpX", defaults->scrollUpX);
    configSetInt(&gGameConfig, section, "scrollUpY", defaults->scrollUpY);
    configSetInt(&gGameConfig, section, "scrollDownX", defaults->scrollDownX);
    configSetInt(&gGameConfig, section, "scrollDownY", defaults->scrollDownY);
    configSetInt(&gGameConfig, section, "globeOverlayX", defaults->globeOverlayX);
    configSetInt(&gGameConfig, section, "globeOverlayY", defaults->globeOverlayY);
    configSetInt(&gGameConfig, section, "carX", defaults->carX);
    configSetInt(&gGameConfig, section, "carY", defaults->carY);
    configSetInt(&gGameConfig, section, "carOverlayX", defaults->carOverlayX);
    configSetInt(&gGameConfig, section, "carOverlayY", defaults->carOverlayY);
    configSetInt(&gGameConfig, section, "carFuelBarX", defaults->carFuelBarX);
    configSetInt(&gGameConfig, section, "carFuelBarY", defaults->carFuelBarY);
    configSetInt(&gGameConfig, section, "carFuelBarHeight", defaults->carFuelBarHeight);
    configSetInt(&gGameConfig, section, "townWorldSwitchX", defaults->townWorldSwitchX);
    configSetInt(&gGameConfig, section, "townWorldSwitchY", defaults->townWorldSwitchY);

    // Scroll Area
    configSetInt(&gGameConfig, section, "scrollAreaX", defaults->scrollAreaX);
    configSetInt(&gGameConfig, section, "scrollAreaY", defaults->scrollAreaY);

    // Destination List
    configSetInt(&gGameConfig, section, "destListX", defaults->destListX);
    configSetInt(&gGameConfig, section, "destListFirstY", defaults->destListFirstY);
    configSetInt(&gGameConfig, section, "destListSpacing", defaults->destListSpacing);

    // Date Display
    configSetInt(&gGameConfig, section, "dateDisplayX", defaults->dateDisplayX);
    configSetInt(&gGameConfig, section, "dateDisplayY", defaults->dateDisplayY);
    configSetInt(&gGameConfig, section, "dateDisplayWidth", defaults->dateDisplayWidth);

    // Viewport Boundaries
    configSetInt(&gGameConfig, section, "viewportMaxX", defaults->viewportMaxX);
    configSetInt(&gGameConfig, section, "viewportMaxY", defaults->viewportMaxY);

    // City Name Drawing
    configSetInt(&gGameConfig, section, "cityNameMaxY", defaults->cityNameMaxY);

    // Subtile Drawing Boundaries
    configSetInt(&gGameConfig, section, "subtileViewportMaxX", defaults->subtileViewportMaxX);
    configSetInt(&gGameConfig, section, "subtileViewportMaxY", defaults->subtileViewportMaxY);

    // Town Map
    configSetInt(&gGameConfig, section, "townMapBgX", defaults->townMapBgX);
    configSetInt(&gGameConfig, section, "townMapBgY", defaults->townMapBgY);
    configSetInt(&gGameConfig, section, "townMapImageX", defaults->townMapImageX);
    configSetInt(&gGameConfig, section, "townMapImageY", defaults->townMapImageY);
    configSetInt(&gGameConfig, section, "townMapButtonXOffset", defaults->townMapButtonXOffset);
    configSetInt(&gGameConfig, section, "townMapButtonYOffset", defaults->townMapButtonYOffset);
    configSetInt(&gGameConfig, section, "townMapLabelXOffset", defaults->townMapLabelXOffset);
    configSetInt(&gGameConfig, section, "townMapLabelYOffset", defaults->townMapLabelYOffset);

    configSetInt(&gGameConfig, section, "townBackgroundWidth", defaults->townBackgroundWidth);
    configSetInt(&gGameConfig, section, "townBackgroundHeight", defaults->townBackgroundHeight);

    configSetInt(&gGameConfig, section, "mapcenterX", defaults->mapcenterX);
    configSetInt(&gGameConfig, section, "mapcenterY", defaults->mapcenterY);
}

const char* wmGetAreaNameById(int city)
{
    if (city < 0 || city >= wmMaxAreaNum) return _aErrorF2;
    if (wmAreaInfoList[city].name[0] == '\0') return _aErrorF2;
    return wmAreaInfoList[city].name;
}

int wmGetAreaMessageId(int city)
{
    if (city < 0 || city >= wmMaxAreaNum) return -1;
    return wmAreaInfoList[city].areaId;
}

int wmGetAreaVisitedState(int areaIndex)
{
    if (areaIndex < 0 || areaIndex >= TOTAL_AREA_MAX) return 0;
    return wmAreaInfoList[areaIndex].visitedState;
}

const char* wmGetAreaName(int areaIndex)
{
    if (areaIndex < 0 || areaIndex >= TOTAL_AREA_MAX) return "";
    return wmAreaInfoList[areaIndex].name;
}

const char* wmGetMapLookupName(int mapIndex)
{
    if (mapIndex < 0 || mapIndex >= TOTAL_MAP_MAX) return "";
    return wmMapInfoList[mapIndex].lookupName;
}

int wmGetAreaId(int areaIndex)
{
    if (areaIndex < 0 || areaIndex >= TOTAL_AREA_MAX) return 0;
    return wmAreaInfoList[areaIndex].areaId;
}

int wmGetAreaContainingMap(int mapIndex)
{
    int areaIndex;
    if (wmMatchAreaContainingMapIdx(mapIndex, &areaIndex) == 0) {
        return areaIndex;
    }
    return -1;
}

const char* wmGetAreaModName(int areaIndex)
{
    if (areaIndex < 0 || areaIndex >= TOTAL_AREA_MAX) {
        return "";
    }

    if (gAreaModNames[areaIndex][0] == '\0') {
        // This is a vanilla area
        return "";
    }

    return gAreaModNames[areaIndex];
}

// Generate a unique namespace for each mod file
static uint32_t wmGetModNamespace(const char* filename)
{
    // Use the filename itself to create a unique namespace
    char baseName[COMPAT_MAX_PATH];
    const char* lastSlash = strrchr(filename, DIR_SEPARATOR);
    const char* nameStart = lastSlash ? lastSlash + 1 : filename;

    // Remove extension if present
    strncpy(baseName, nameStart, sizeof(baseName) - 1);
    baseName[sizeof(baseName) - 1] = '\0';

    char* dot = strrchr(baseName, '.');
    if (dot) *dot = '\0';

    return fission_hash_string_ci(baseName);
}

// Calculate consistent slot for a map within a mod namespace
// No collision resolution - fail on collision
static uint16_t wmCalculateModMapSlot(const char* lookupName, uint32_t modNamespace, int mapIndexInMod)
{
    // Combine mod namespace with map-specific information
    char combinedKey[256];
    snprintf(combinedKey, sizeof(combinedKey), "%s|%u|%d", lookupName, modNamespace, mapIndexInMod);

    uint32_t hash = fission_hash_string_ci(combinedKey);
    uint16_t slot = MOD_MAP_START + (hash % (MOD_MAP_MAX - MOD_MAP_START));

    return slot;
}

// Calculate consistent slot for an encounter table within a mod namespace
static uint16_t wmCalculateEncounterTableSlot(const char* lookupName, uint32_t modNamespace, int localIndex)
{
    char combinedKey[256];
    snprintf(combinedKey, sizeof(combinedKey), "%s|%u|%d", lookupName, modNamespace, localIndex);
    uint32_t hash = fission_hash_string_ci(combinedKey);
    return MOD_ENCOUNTER_TABLE_START + (hash % (TOTAL_ENCOUNTER_TABLE_MAX - MOD_ENCOUNTER_TABLE_START));
}

// Calculate consistent slot for a named encounter within a mod namespace
static uint16_t wmCalculateNamedEncounterSlot(const char* name, uint32_t modNamespace, int localIndex)
{
    char combinedKey[256];
    snprintf(combinedKey, sizeof(combinedKey), "%s|%u|%d", name, modNamespace, localIndex);
    uint32_t hash = fission_hash_string_ci(combinedKey);
    return MOD_NAMED_ENCOUNTER_START + (hash % (TOTAL_NAMED_ENCOUNTER_MAX - MOD_NAMED_ENCOUNTER_START));
}

static inline bool cityIsValid(int city)
{
    return city >= 0 && city < wmMaxAreaNum;
}

// 0x4BC890
static void wmSetFlags(int* flagsPtr, int flag, int value)
{
    if (value) {
        *flagsPtr |= flag;
    } else {
        *flagsPtr &= ~flag;
    }
}

static void wmLoadModWorldmapMsgFiles()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "text%c%s%cgame%cworldmap_*.msg",
        DIR_SEPARATOR, settings.system.language.c_str(), DIR_SEPARATOR, DIR_SEPARATOR);

    char** msgFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &msgFiles);

    for (int i = 0; i < fileCount; i++) {
        // Extract mod name: worldmap_MyMod.msg ? "MyMod"
        char modName[64] = { 0 };
        const char* prefix = "worldmap_";
        const char* suffix = ".msg";
        if (strncmp(msgFiles[i], prefix, strlen(prefix)) == 0) {
            size_t nameLen = strlen(msgFiles[i]) - strlen(prefix) - strlen(suffix);
            if (nameLen > 0 && nameLen < sizeof(modName)) {
                strncpy(modName, msgFiles[i] + strlen(prefix), nameLen);
                modName[nameLen] = '\0';
            }
        }

        // Compute base ID for this mod's entrance block
        uint32_t baseId = generate_mod_block_base_id(MOD_BLOCK_WORLDMAP, modName, "worldmap");
        if (baseId == 0) {
            debugPrint("ERROR: Base ID is zero for worldmap mod '%s' (modName='%s'). Check MOD_BLOCK_WORLDMAP in gModBlockRanges.\n", msgFiles[i], modName);
            continue;
        }

        // Build relative path: "game/worldmap_xxx.msg" (messageListLoadWithBaseOffset will prepend text/language)
        char relativePath[COMPAT_MAX_PATH];
        snprintf(relativePath, sizeof(relativePath), "game%c%s", DIR_SEPARATOR, msgFiles[i]);

        if (!messageListLoadWithBaseOffset(&wmMsgFile, relativePath, baseId)) {
            debugPrint("ERROR: Failed to load worldmap mod file '%s' (base ID %u)\n", relativePath, baseId);
        } else {
            debugPrint("Loaded worldmap mod file '%s' with base ID %u\n", relativePath, baseId);
        }
    }

    if (fileCount > 0) fileNameListFree(&msgFiles, 0);
}

// 0x4BC89C
int wmWorldMap_init()
{
    char path[COMPAT_MAX_PATH];

    if (wmGenDataInit() == -1) {
        return -1;
    }

    if (!messageListInit(&wmMsgFile)) {
        return -1;
    }

    snprintf(path, sizeof(path), "%s%s", asc_5186C8, "worldmap.msg");

    if (!messageListLoad(&wmMsgFile, path)) {
        return -1;
    }

    // Load mod worldmap_*.msg files
    wmLoadModWorldmapMsgFiles();

    if (wmConfigInit() == -1) {
        return -1;
    }

    // Elevator definitions need the map lookup data loaded above.
    elevatorsLoadDefinitions();

    // F1 starts at Vault 13, F2 at Arroyo - but the convention is
    // the same: the game's start position is area 0's world_pos. Read it
    // from the loaded data instead of the hardcoded (173, 122) default,
    // which was F2's Arroyo position baked into wmGenDataInit.
    if (wmMaxAreaNum > 0 && wmAreaInfoList[0].name[0] != '\0') {
        wmGenData.worldPosX = wmAreaInfoList[0].x;
        wmGenData.worldPosY = wmAreaInfoList[0].y;
        debugPrint("\nwmWorldMap_init: start position set from area 0 -> (%d, %d)",
            wmGenData.worldPosX, wmGenData.worldPosY);
    } else {
        wmGenData.worldPosX += wmOriginX();
        wmGenData.worldPosY += wmOriginY();
    }

    wmGenData.viewportMaxX = WM_TILE_WIDTH * wmNumHorizontalTiles - gOffsets.viewWidth;
    wmGenData.viewportMaxY = WM_TILE_HEIGHT * (wmMaxTileNum / wmNumHorizontalTiles) - gOffsets.viewHeight;

    // Set circle color for Fallout 1 (darker)
    int circleColorIdx = COL_LIME_GREEN;
    if (IS_FALLOUT_1()) {
        circleColorIdx = COL_MEDIUM_GREEN;
    }
    circleBlendTable = _getColorBlendTable(_colorTable[circleColorIdx]);

    wmMarkSubTileRadiusVisited(wmGenData.worldPosX, wmGenData.worldPosY);
    wmWorldMapSaveTempData();

    // Center the initial viewport on the party. wmGenDataReset no
    // longer overwrites position, but the viewport (wmWorldOffsetX/Y) is only
    // centered by wmInterfaceCenterOnParty, which nothing calls on a fresh
    // worldmap entry.
    wmInterfaceCenterOnParty();

    // CE: City size fids should be initialized during startup. They are used
    // during 'wmTeleportToArea' to calculate worldmap position when jumping
    // from Temple to Arroyo - before giving a chance to |wmInterfaceInit| to
    // initialize it.
    for (int citySize = 0; citySize < CITY_SIZE_COUNT; citySize++) {
        CitySizeDescription* citySizeDescription = &(wmSphereData[citySize]);
        int fidIdx = wmElements()->citySizeFid[citySize];
        citySizeDescription->fid = (fidIdx != -1)
            ? buildFid(OBJ_TYPE_INTERFACE, fidIdx, 0, 0, 0)
            : -1;
    }

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_WORLDMAP, &wmMsgFile);

    return 0;
}

// 0x4BC984
static int wmGenDataInit()
{
    wmGenData.didMeetFrankHorrigan = false;
    wmGenData.currentAreaId = -1;
    // wmGenData.worldPosX = 173;
    // wmGenData.worldPosY = 122;
    wmGenData.currentSubtile = nullptr;
    wmGenData.dword_672E18 = 0;
    wmGenData.isWalking = false;
    wmGenData.walkDestinationX = -1;
    wmGenData.walkDestinationY = -1;
    wmGenData.walkDistance = 0;
    wmGenData.walkLineDelta = 0;
    wmGenData.walkLineDeltaMainAxisStep = 0;
    wmGenData.walkLineDeltaCrossAxisStep = 0;
    wmGenData.walkWorldPosMainAxisStepX = 0;
    wmGenData.walkWorldPosMainAxisStepY = 0;
    wmGenData.walkWorldPosCrossAxisStepY = 0;
    wmGenData.encounterIconIsVisible = false;
    wmGenData.encounterMapId = -1;
    wmGenData.encounterTableId = -1;
    wmGenData.encounterEntryId = -1;
    wmGenData.encounterCursorId = -1;
    wmGenData.oldWorldPosX = 0;
    wmGenData.oldWorldPosY = 0;
    wmGenData.isInCar = false;
    wmGenData.currentCarAreaId = -1;
    wmGenData.carFuel = CAR_FUEL_MAX;
    wmGenData.carImageFrmHandle = INVALID_CACHE_ENTRY;
    wmGenData.carImageFrmWidth = 0;
    wmGenData.carImageFrmHeight = 0;
    wmGenData.carImageCurrentFrameIndex = 0;
    wmGenData.mousePressed = false;
    wmGenData.walkWorldPosCrossAxisStepX = 0;
    wmGenData.carImageFrm = nullptr;

    wmGenData.viewportMaxY = 0;
    wmGenData.tabsOffsetY = 0;
    wmGenData.dialFrmHandle = INVALID_CACHE_ENTRY;
    wmGenData.dialFrm = nullptr;
    wmGenData.dialFrmWidth = 0;
    wmGenData.dialFrmHeight = 0;
    wmGenData.dialFrmCurrentFrameIndex = 0;
    wmGenData.oldTabsOffsetY = 0;
    wmGenData.tabsScrollingDelta = 0;
    wmGenData.viewportMaxX = 0;

    wmForceEncounterMapId = -1;
    wmForceEncounterFlags = 0;

    return 0;
}

// 0x4BCBFC
static int wmGenDataReset()
{
    wmGenData.didMeetFrankHorrigan = false;
    wmGenData.currentSubtile = nullptr;
    wmGenData.dword_672E18 = 0;
    wmGenData.isWalking = false;
    wmGenData.walkDistance = 0;
    wmGenData.walkLineDelta = 0;
    wmGenData.walkLineDeltaMainAxisStep = 0;
    wmGenData.walkLineDeltaCrossAxisStep = 0;
    wmGenData.walkWorldPosMainAxisStepX = 0;
    wmGenData.walkWorldPosMainAxisStepY = 0;
    wmGenData.walkWorldPosCrossAxisStepY = 0;
    wmGenData.encounterIconIsVisible = false;
    wmGenData.mousePressed = false;
    wmGenData.currentAreaId = -1;
    // wmGenData.worldPosX = 173;
    // wmGenData.worldPosY = 122;
    wmGenData.walkDestinationX = -1;
    wmGenData.walkDestinationY = -1;
    wmGenData.encounterMapId = -1;
    wmGenData.encounterTableId = -1;
    wmGenData.encounterEntryId = -1;
    wmGenData.encounterCursorId = -1;
    wmGenData.currentCarAreaId = -1;
    wmGenData.carFuel = CAR_FUEL_MAX;
    wmGenData.carImageFrmHandle = INVALID_CACHE_ENTRY;
    wmGenData.dialFrmHandle = INVALID_CACHE_ENTRY;
    wmGenData.walkWorldPosCrossAxisStepX = 0;
    wmGenData.oldWorldPosX = 0;
    wmGenData.oldWorldPosY = 0;
    wmGenData.isInCar = false;
    wmGenData.carImageFrmWidth = 0;
    wmGenData.carImageFrmHeight = 0;
    wmGenData.carImageCurrentFrameIndex = 0;
    wmGenData.tabsOffsetY = 0;
    wmGenData.dialFrm = nullptr;
    wmGenData.dialFrmWidth = 0;
    wmGenData.dialFrmHeight = 0;
    wmGenData.dialFrmCurrentFrameIndex = 0;
    wmGenData.oldTabsOffsetY = 0;
    wmGenData.tabsScrollingDelta = 0;
    wmGenData.carImageFrm = nullptr;

    wmMarkSubTileRadiusVisited(wmGenData.worldPosX, wmGenData.worldPosY);

    wmForceEncounterMapId = -1;
    wmForceEncounterFlags = 0;

    return 0;
}

static void wmBlitCityLabel(FrmImage& labelFrm, CityInfo* city,
    unsigned char* dest, int destPitch,
    int clipTop, int clipBottom)
{
    int labelH = wmElements()->labelRowHeight;
    int srcY = city->labelSrcY + clipTop;
    int srcH = labelH - clipTop - clipBottom;

    if (srcH <= 0) return;

    blitBufferToBuffer(
        labelFrm.getData() + labelFrm.getWidth() * srcY,
        labelFrm.getWidth(), srcH, labelFrm.getWidth(),
        dest, destPitch);
}

static void wmUppercaseLabelName(const char* source, char* dest, int destSize)
{
    int index = 0;

    if (destSize <= 0) {
        return;
    }

    while (source[index] != '\0' && index < destSize - 1) {
        dest[index] = (char)toupper((unsigned char)source[index]);
        index++;
    }

    dest[index] = '\0';
}

// Give each location name a deterministic rotation between -1.5 and +1.5 degrees.
static int wmGetFallbackLabelRotationMilliDegrees(const char* name)
{
    uint32_t hash = 2166136261u;

    while (*name != '\0') {
        hash ^= (uint8_t)(*name);
        hash *= 16777619u;
        name++;
    }

    return (int)(hash % 3001u) - 1500;
}

// Select one of the ten backgrounds using a deterministic name hash.
static int wmGetFallbackLabelBackground(const char* name)
{
    uint32_t hash = 0;

    while (*name != '\0') {
        hash = (hash * 31) + (uint8_t)(*name);
        name++;
    }

    return hash % WM_FALLBACK_LABEL_BACKGROUND_COUNT;
}

// Draw a generated location label.
// Completed letering is horizontally compressed if necessary,
// then rotated slightly around the centre of the label.
static int wmDrawFallbackCityLabel(
    CityInfo* city,
    unsigned char* dest,
    int destPitch,
    int clipTop,
    int clipBottom)
{
    char areaName[41];
    char upperName[41];
    char displayName[41];

    int nameLength;
    int textWidth;
    int scaledWidth;
    int scaledLeft;

    FrmImage backgroundFrm;
    FrmImage alphaFrm;

    // Temporary images.
    unsigned char textBuffer[40 * WM_FALLBACK_GLYPH_WIDTH * WM_FALLBACK_LABEL_HEIGHT];

    unsigned char scaledBuffer[WM_FALLBACK_LABEL_WIDTH * WM_FALLBACK_LABEL_HEIGHT];

    unsigned char rotatedBuffer[WM_FALLBACK_LABEL_WIDTH * WM_FALLBACK_LABEL_HEIGHT];

    // Validate clipping.
    if (clipTop < 0 || clipBottom < 0
        || clipTop + clipBottom >= WM_FALLBACK_LABEL_HEIGHT) {
        return -1;
    }

    // Get the actual location name.
    wmGetAreaName(city, areaName);
    areaName[39] = '\0';

    // Convret the complete name to uppercase.
    wmUppercaseLabelName(areaName, upperName, sizeof(upperName));

    // Choose the background.
    int backgroundIndex = wmGetFallbackLabelBackground(upperName);

    // Prepare the final displayed name.
    nameLength = (int)strlen(upperName);

    if (nameLength > 39) {
        nameLength = 39;
    }

    memcpy(displayName, upperName, nameLength);
    displayName[nameLength] = '\0';

    // Load the combined background image.
    int backgroundFid = buildFid(
        OBJ_TYPE_INTERFACE,
        WM_FALLBACK_LABEL_BACKGROUND_ART_ID,
        0, 0, 0);

    if (!backgroundFrm.lock(backgroundFid)) {
        return -1;
    }

    // Verify the background image.
    if (backgroundFrm.getWidth() < WM_FALLBACK_LABEL_WIDTH
        || backgroundFrm.getHeight()
            < WM_FALLBACK_LABEL_HEIGHT * WM_FALLBACK_LABEL_BACKGROUND_COUNT) {
        backgroundFrm.unlock();
        return -1;
    }

    // Calculate the selected background's source position.
    int backgroundSrcY = backgroundIndex * WM_FALLBACK_LABEL_HEIGHT + clipTop;

    int visibleHeight = WM_FALLBACK_LABEL_HEIGHT - clipTop - clipBottom;

    // Draw the selected background slice.
    blitBufferToBuffer(
        backgroundFrm.getData()
            + backgroundSrcY * backgroundFrm.getWidth(),
        WM_FALLBACK_LABEL_WIDTH,
        visibleHeight,
        backgroundFrm.getWidth(),
        dest,
        destPitch);

    backgroundFrm.unlock();

    if (nameLength <= 0) {
        return 0;
    }

    // Measure the complete name.
    textWidth = nameLength * WM_FALLBACK_GLYPH_WIDTH;

    // Try a slight horizontal squeeze before shortening the name.
    if (textWidth > WM_FALLBACK_LABEL_WIDTH) {
        float scale = (float)WM_FALLBACK_LABEL_WIDTH / (float)textWidth;

        if (scale < 0.92f) {
            memcpy(displayName, upperName, 9);
            displayName[9] = '-';
            displayName[10] = '\0';

            nameLength = 10;
            textWidth = nameLength * WM_FALLBACK_GLYPH_WIDTH;
        }
    }

    // Determine the final lettering width.
    scaledWidth = textWidth;

    if (scaledWidth > WM_FALLBACK_LABEL_WIDTH) {
        scaledWidth = WM_FALLBACK_LABEL_WIDTH;
    }

    scaledLeft = (WM_FALLBACK_LABEL_WIDTH - scaledWidth) / 2;

    int alphaFid = buildFid(
        OBJ_TYPE_INTERFACE,
        WM_FALLBACK_LABEL_ALPHA_ART_ID,
        0, 0, 0);

    if (!alphaFrm.lock(alphaFid)) {
        return -1;
    }

    // Verify dimensions.
    if (alphaFrm.getWidth()
            < WM_FALLBACK_GLYPH_WIDTH * WM_FALLBACK_GLYPH_COUNT
        || alphaFrm.getHeight() < WM_FALLBACK_GLYPH_HEIGHT) {
        alphaFrm.unlock();
        return -1;
    }

    unsigned char* alphaData = alphaFrm.getData();
    int alphaPitch = alphaFrm.getWidth();

    // Clear the temporary images.
    memset(textBuffer, 0, sizeof(textBuffer));
    memset(scaledBuffer, 0, sizeof(scaledBuffer));
    memset(rotatedBuffer, 0, sizeof(rotatedBuffer));

    // The source text image is exactly as wide as the complete name.
    int textPitch = textWidth;

    // Draw the complete name into the temporary image.
    for (int index = 0; index < nameLength; index++) {
        char ch = displayName[index];
        int glyphIndex = -1;

        if (ch >= 'A' && ch <= 'Z') {
            glyphIndex = ch - 'A';
        } else if (ch == '-') {
            glyphIndex = 26;
        } else if (ch >= '0' && ch <= '9') {
            glyphIndex = 27 + (ch - '0');
        }

        // Spaces and unsupported characters remain blank,
        // but still occupy their normal character position.
        // Shorten spaces?
        if (glyphIndex < 0) {
            continue;
        }

        int glyphSourceX = glyphIndex * WM_FALLBACK_GLYPH_WIDTH;

        unsigned char* glyphSource = alphaData + glyphSourceX;

        unsigned char* glyphDest = textBuffer
            + WM_FALLBACK_GLYPH_WIDTH * index
            + 4 * textPitch;

        blitBufferToBufferTrans(
            glyphSource,
            WM_FALLBACK_GLYPH_WIDTH,
            WM_FALLBACK_GLYPH_HEIGHT,
            alphaPitch,
            glyphDest,
            textPitch);
    }

    // Horizontally scale the lettering into the label-sized image.
    // If the text already fits, this simply centres it.
    // If it is slightly too wide, it is compressed.
    for (int y = 0; y < WM_FALLBACK_LABEL_HEIGHT; y++) {
        for (int x = 0; x < scaledWidth; x++) {
            int sourceX = (x * textWidth) / scaledWidth;

            unsigned char pixel = textBuffer[y * textPitch + sourceX];

            scaledBuffer[y * WM_FALLBACK_LABEL_WIDTH
                + scaledLeft + x]
                = pixel;
        }
    }

    // Calculate the stable rotation for this location.
    int rotationMilliDegrees = wmGetFallbackLabelRotationMilliDegrees(upperName);

    float angle = (float)rotationMilliDegrees * (3.14159265f / 180000.0f);

    float cosine = cosf(angle);
    float sine = sinf(angle);

    // Rotate the complete lettering around the label centre.
    float centreX = (WM_FALLBACK_LABEL_WIDTH - 1) * 0.5f;
    float centreY = (WM_FALLBACK_LABEL_HEIGHT - 1) * 0.5f;

    for (int y = 0; y < WM_FALLBACK_LABEL_HEIGHT; y++) {
        for (int x = 0; x < WM_FALLBACK_LABEL_WIDTH; x++) {
            float dx = x - centreX;
            float dy = y - centreY;

            float sourceX = cosine * dx + sine * dy + centreX;

            float sourceY = -sine * dx + cosine * dy + centreY;

            if (sourceX < 0.0f
                || sourceX >= WM_FALLBACK_LABEL_WIDTH
                || sourceY < 0.0f
                || sourceY >= WM_FALLBACK_LABEL_HEIGHT) {
                continue;
            }

            int sx = (int)(sourceX + 0.5f);
            int sy = (int)(sourceY + 0.5f);

            if (sx >= WM_FALLBACK_LABEL_WIDTH) {
                sx = WM_FALLBACK_LABEL_WIDTH - 1;
            }

            if (sy >= WM_FALLBACK_LABEL_HEIGHT) {
                sy = WM_FALLBACK_LABEL_HEIGHT - 1;
            }

            rotatedBuffer[y * WM_FALLBACK_LABEL_WIDTH + x] = scaledBuffer[sy * WM_FALLBACK_LABEL_WIDTH + sx];
        }
    }

    // Place the rotated lettering over the background.
    for (int y = clipTop;
         y < WM_FALLBACK_LABEL_HEIGHT - clipBottom;
         y++) {

        unsigned char* destRow = dest + (y - clipTop) * destPitch;

        unsigned char* sourceRow = rotatedBuffer + y * WM_FALLBACK_LABEL_WIDTH;

        for (int x = 0; x < WM_FALLBACK_LABEL_WIDTH; x++) {
            if (sourceRow[x] != 0) {
                destRow[x] = sourceRow[x];
            }
        }
    }

    alphaFrm.unlock();

    return 0;
}

// Draw a location label.
static int wmDrawCityLabel(
    CityInfo* city,
    unsigned char* dest,
    int destPitch,
    int clipTop,
    int clipBottom)
{
#if WM_FORCE_FALLBACK_LABELS

    return wmDrawFallbackCityLabel(
        city,
        dest,
        destPitch,
        clipTop,
        clipBottom);

#else

    // Try custom artwork first.
    if (city->labelFid != -1) {
        FrmImage labelFrm;

        if (labelFrm.lock(city->labelFid)) {
            wmBlitCityLabel(
                labelFrm,
                city,
                dest,
                destPitch,
                clipTop,
                clipBottom);

            labelFrm.unlock();

            return 0;
        }
    }

    // No custom artwork, or custom artwork could not be loaded.
    return wmDrawFallbackCityLabel(
        city,
        dest,
        destPitch,
        clipTop,
        clipBottom);

#endif
}

// 0x4BCE00
void wmWorldMap_exit()
{
    if (wmMapInfoList != nullptr) {
        internal_free(wmMapInfoList);
        wmMapInfoList = nullptr;
    }
    wmMaxMapNum = 0;

    if (wmTerrainTypeList != nullptr) {
        internal_free(wmTerrainTypeList);
        wmTerrainTypeList = nullptr;
    }

    if (wmTileInfoList) {
        internal_free(wmTileInfoList);
        wmTileInfoList = nullptr;
    }

    wmNumHorizontalTiles = 0;
    wmMaxTileNum = 0;

    wmMaxEncounterInfoTables = 0;
    wmVanillaEncounterTableCount = 0;
    wmMaxEncBaseTypes = 0;
    wmVanillaEncBaseTypeCount = 0;
    wmMaxNamedEncounterIndexUsed = -1;

    if (wmAreaInfoList != nullptr) {
        internal_free(wmAreaInfoList);
        wmAreaInfoList = nullptr;
    }

    wmMaxAreaNum = 0;

    if (wmMapInfoList != nullptr) {
        internal_free(wmMapInfoList);
    }

    wmMaxMapNum = 0;

    if (circleBlendTable != nullptr) {
        _freeColorBlendTable(_colorTable[COL_LIME_GREEN]);
        circleBlendTable = nullptr;
    }

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_WORLDMAP, nullptr);
    messageListFree(&wmMsgFile);
}

// 0x4BCEF8
int wmWorldMap_reset()
{
    wmWorldOffsetX = 0;
    wmWorldOffsetY = 0;

    // CE: Fix Pathfinder perk.
    gGameTimeIncRemainder = 0.0;

    wmWorldMapLoadTempData();
    wmMarkAllSubTiles(0);

    return wmGenDataReset();
}

// 0x4BCF28
int wmWorldMap_save(File* stream)
{
    int i;
    int j;
    int k;
    EncounterTable* encounter_table;
    EncounterTableEntry* encounter_entry;

    if (fileWriteBool(stream, wmGenData.didMeetFrankHorrigan) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.currentAreaId) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.worldPosX - wmOriginX()) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.worldPosY - wmOriginY()) == -1)
        return -1;
    if (fileWriteBool(stream, wmGenData.encounterIconIsVisible) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.encounterMapId) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.encounterTableId) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.encounterEntryId) == -1)
        return -1;
    if (fileWriteBool(stream, wmGenData.isInCar) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.currentCarAreaId) == -1)
        return -1;
    if (fileWriteInt32(stream, wmGenData.carFuel) == -1)
        return -1;
    if (fileWriteInt32(stream, wmMaxAreaNum) == -1)
        return -1;

    for (int areaIdx = 0; areaIdx < wmMaxAreaNum; areaIdx++) {
        CityInfo* cityInfo = &(wmAreaInfoList[areaIdx]);
        if (fileWriteInt32(stream, cityInfo->x - wmOriginX()) == -1)
            return -1;
        if (fileWriteInt32(stream, cityInfo->y - wmOriginY()) == -1)
            return -1;
        if (fileWriteInt32(stream, cityInfo->state) == -1)
            return -1;
        if (fileWriteInt32(stream, cityInfo->visitedState) == -1)
            return -1;
        if (fileWriteInt32(stream, cityInfo->entrancesLength) == -1)
            return -1;

        for (int entranceIdx = 0; entranceIdx < cityInfo->entrancesLength; entranceIdx++) {
            EntranceInfo* entrance = &(cityInfo->entrances[entranceIdx]);
            if (fileWriteInt32(stream, entrance->state) == -1)
                return -1;
        }
    }

    if (fileWriteInt32(stream, wmMaxTileNum) == -1)
        return -1;
    // Width, plus the origin in the upper bytes. Without left or up mods this
    // is just the width, as before.
    if (fileWriteInt32(stream, wmNumHorizontalTiles | (wmOriginCol << 8) | (wmOriginRow << 16)) == -1)
        return -1;

    for (int tileIndex = 0; tileIndex < wmMaxTileNum; tileIndex++) {
        TileInfo* tileInfo = &(wmTileInfoList[tileIndex]);

        for (int column = 0; column < SUBTILE_GRID_HEIGHT; column++) {
            for (int row = 0; row < SUBTILE_GRID_WIDTH; row++) {
                SubtileInfo* subtile = &(tileInfo->subtiles[column][row]);

                if (fileWriteInt32(stream, subtile->state) == -1)
                    return -1;
            }
        }
    }

    k = 0;
    for (i = 0; i < wmMaxEncounterInfoTables; i++) {
        encounter_table = &(wmEncounterTableList[i]);

        for (j = 0; j < encounter_table->entriesLength; j++) {
            encounter_entry = &(encounter_table->entries[j]);

            if (encounter_entry->counter != -1) {
                k++;
            }
        }
    }

    if (fileWriteInt32(stream, k) == -1)
        return -1;

    for (i = 0; i < wmMaxEncounterInfoTables; i++) {
        encounter_table = &(wmEncounterTableList[i]);

        for (j = 0; j < encounter_table->entriesLength; j++) {
            encounter_entry = &(encounter_table->entries[j]);

            if (encounter_entry->counter != -1) {
                if (fileWriteInt32(stream, i) == -1)
                    return -1;
                if (fileWriteInt32(stream, j) == -1)
                    return -1;
                if (fileWriteInt32(stream, encounter_entry->counter) == -1)
                    return -1;
            }
        }
    }

    return 0;
}

// 0x4BD28C
int wmWorldMap_load(File* stream)
{
    if (fileReadBool(stream, &(wmGenData.didMeetFrankHorrigan)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.currentAreaId)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.worldPosX)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.worldPosY)) == -1)
        return -1;
    wmGenData.worldPosX += wmOriginX();
    wmGenData.worldPosY += wmOriginY();
    if (fileReadBool(stream, &(wmGenData.encounterIconIsVisible)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.encounterMapId)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.encounterTableId)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.encounterEntryId)) == -1)
        return -1;
    if (fileReadBool(stream, &(wmGenData.isInCar)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.currentCarAreaId)) == -1)
        return -1;
    if (fileReadInt32(stream, &(wmGenData.carFuel)) == -1)
        return -1;

    int numCities;
    if (fileReadInt32(stream, &numCities) == -1)
        return -1;

    for (int areaIdx = 0; areaIdx < numCities; areaIdx++) {
        // Read saved data (must do this to advance file pointer)
        int x, y, state, visitedState;
        if (fileReadInt32(stream, &x) == -1) return -1;
        if (fileReadInt32(stream, &y) == -1) return -1;
        if (fileReadInt32(stream, &state) == -1) return -1;
        if (fileReadInt32(stream, &visitedState) == -1) return -1;

        int entranceCount;
        if (fileReadInt32(stream, &entranceCount) == -1) return -1;

        // Only process slots that are within our area array
        if (areaIdx < wmMaxAreaNum) {
            bool isBaseArea = (areaIdx < BASE_AREA_MAX);
            bool isModArea = (areaIdx >= BASE_AREA_MAX && gAreaModNames[areaIdx][0] != '\0');
            bool isOrphanedMod = (areaIdx >= BASE_AREA_MAX && gAreaModNames[areaIdx][0] == '\0');

            if (isOrphanedMod) {
                // This slot was previously a mod area but the mod is now missing.
                // Skip restoring data - keep the area in default (unknown) state.
                for (int j = 0; j < entranceCount; j++) {
                    int dummy;
                    if (fileReadInt32(stream, &dummy) == -1) return -1;
                }
                continue; // do not update this slot
            }

            CityInfo* city = &wmAreaInfoList[areaIdx];

            if (isModArea) {
                // Mod area still present: decide whether to restore progress
                bool hasProgress = (state != CITY_STATE_UNKNOWN || visitedState != 0);
                if (hasProgress) {
                    // Restore dynamic fields from save
                    city->x = x + wmOriginX();
                    city->y = y + wmOriginY();
                    city->state = state;
                    city->visitedState = visitedState;
                    int entrancesToCopy = (entranceCount > ENTRANCE_LIST_CAPACITY) ? ENTRANCE_LIST_CAPACITY : entranceCount;
                    for (int j = 0; j < entrancesToCopy; j++) {
                        int entranceState;
                        if (fileReadInt32(stream, &entranceState) == -1) return -1;
                        city->entrances[j].state = entranceState;
                    }
                    // Skip any remaining entrance data (if entranceCount > capacity)
                    for (int j = entrancesToCopy; j < entranceCount; j++) {
                        int dummy;
                        if (fileReadInt32(stream, &dummy) == -1) return -1;
                    }
                } else {
                    // No progress: keep mod's default configuration (do not overwrite)
                    // Still need to skip entrance data
                    for (int j = 0; j < entranceCount; j++) {
                        int dummy;
                        if (fileReadInt32(stream, &dummy) == -1) return -1;
                    }
                }
            } else if (isBaseArea) {
                // Base area: fully restore from save
                city->x = x + wmOriginX();
                city->y = y + wmOriginY();
                city->state = state;
                city->visitedState = visitedState;
                if (entranceCount > ENTRANCE_LIST_CAPACITY)
                    entranceCount = ENTRANCE_LIST_CAPACITY;
                city->entrancesLength = entranceCount;
                for (int j = 0; j < entranceCount; j++) {
                    if (fileReadInt32(stream, &city->entrances[j].state) == -1) return -1;
                }
            } else {
                // Fallback (should not happen) - skip entrance data
                for (int j = 0; j < entranceCount; j++) {
                    int dummy;
                    if (fileReadInt32(stream, &dummy) == -1) return -1;
                }
            }
        } else {
            // Slot index out of range, still need to skip entrance data
            for (int j = 0; j < entranceCount; j++) {
                int dummy;
                if (fileReadInt32(stream, &dummy) == -1) return -1;
            }
        }
    }

    int numTiles;
    if (fileReadInt32(stream, &numTiles) == -1)
        return -1;

    int numHorizontalTiles;
    if (fileReadInt32(stream, &numHorizontalTiles) == -1)
        return -1;

    int savedWidth = numHorizontalTiles & 0xFF;
    int savedOriginCol = (numHorizontalTiles >> 8) & 0xFF;
    int savedOriginRow = (numHorizontalTiles >> 16) & 0xFF;

    // The saved map may differ from the current one if mods were added or
    // removed, so match tiles by their position relative to the base map.
    for (int tileIndex = 0; tileIndex < numTiles; tileIndex++) {
        TileInfo* tile = nullptr;
        if (savedWidth > 0) {
            int col = tileIndex % savedWidth - savedOriginCol + wmOriginCol;
            int row = tileIndex / savedWidth - savedOriginRow + wmOriginRow;
            if (col >= 0 && col < wmNumHorizontalTiles && row >= 0 && row * wmNumHorizontalTiles + col < wmMaxTileNum) {
                tile = &(wmTileInfoList[row * wmNumHorizontalTiles + col]);
            }
        }

        for (int column = 0; column < SUBTILE_GRID_HEIGHT; column++) {
            for (int row = 0; row < SUBTILE_GRID_WIDTH; row++) {
                // Always read, even if the tile no longer exists
                int state;
                if (fileReadInt32(stream, &state) == -1)
                    return -1;

                if (tile != nullptr) {
                    tile->subtiles[column][row].state = state;
                }
            }
        }
    }

    // The party may have been saved on a part of the map that is now gone
    if (wmMaxAreaNum > 0 && wmNumHorizontalTiles > 0) {
        int x = wmGenData.worldPosX;
        int y = wmGenData.worldPosY;
        bool gone = x < 0 || y < 0
            || x >= WM_TILE_WIDTH * wmNumHorizontalTiles
            || y >= WM_TILE_HEIGHT * (wmMaxTileNum / wmNumHorizontalTiles);
        if (!gone) {
            gone = wmTileInfoList[y / WM_TILE_HEIGHT * wmNumHorizontalTiles + x / WM_TILE_WIDTH].fid == -1;
        }
        if (gone) {
            wmGenData.worldPosX = wmAreaInfoList[0].x;
            wmGenData.worldPosY = wmAreaInfoList[0].y;
            wmGenData.currentAreaId = 0;
        }
    }

    int numCounters;
    if (fileReadInt32(stream, &numCounters) == -1)
        return -1;

    for (int counterIdx = 0; counterIdx < numCounters; counterIdx++) {
        int encounterTableIdx;
        int encounterTableEntryIdx;

        if (fileReadInt32(stream, &encounterTableIdx) == -1)
            return -1;
        EncounterTable* encounterTable = &(wmEncounterTableList[encounterTableIdx]);

        if (fileReadInt32(stream, &encounterTableEntryIdx) == -1)
            return -1;
        EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[encounterTableEntryIdx]);

        if (fileReadInt32(stream, &(encounterTableEntry->counter)) == -1)
            return -1;
    }

    wmInterfaceCenterOnParty();

    return 0;
}

// 0x4BD678
static int wmWorldMapSaveTempData()
{
    File* stream = fileOpen("worldmap.dat", "wb");
    if (stream == nullptr) {
        return -1;
    }

    int rc = 0;
    if (wmWorldMap_save(stream) == -1) {
        rc = -1;
    }

    fileClose(stream);

    return rc;
}

// 0x4BD6B4
static int wmWorldMapLoadTempData()
{
    File* stream = fileOpen("worldmap.dat", "rb");
    if (stream == nullptr) {
        return -1;
    }

    int rc = 0;
    if (wmWorldMap_load(stream) == -1) {
        rc = -1;
    }

    fileClose(stream);

    return rc;
}

// 0x4BD6F0
static int wmConfigInit()
{
    if (wmAreaInit() == -1) {
        return -1;
    }

    Config config;
    if (!configInit(&config)) {
        return -1;
    }

    pBaseWorldmapConfig = nullptr;
    if (configRead(&config, GAME_DATA_PATH("worldmap.txt"), true)) {
        pBaseWorldmapConfig = &config;
        for (int index = 0; index < ENCOUNTER_FREQUENCY_TYPE_COUNT; index++) {
            if (!configGetInt(&config, "data", wmFreqStrs[index], &(wmFreqValues[index]))) {
                break;
            }
        }

        char* terrainTypes;
        configGetString(&config, "data", "terrain_types", &terrainTypes);
        wmParseTerrainTypes(&config, terrainTypes);

        for (int index = 0;; index++) {
            char section[40];
            snprintf(section, sizeof(section), "Encounter Table %d", index);

            char* lookupName;
            if (!configGetString(&config, section, "lookup_name", &lookupName)) {
                break;
            }

            if (wmReadEncounterType(&config, lookupName, section) == -1) {
                return -1;
            }
        }

        // Set the vanilla table count for save/load (mod tables are not saved)
        wmMaxEncounterInfoTables = wmVanillaEncounterTableCount;

        // Load mod encounter tables from worldmap_*.txt
        wmEncounterTableLoadModFiles();

        if (!configGetInt(&config, "Tile Data", "num_horizontal_tiles", &wmNumHorizontalTiles)) {
            showMesageBox("\nwmConfigInit::Error loading tile data!");
            return -1;
        }

        for (int tileIndex = 0; tileIndex < 9999; tileIndex++) {
            char section[40];
            snprintf(section, sizeof(section), "Tile %d", tileIndex);

            int artIndex;
            if (!configGetInt(&config, section, "art_idx", &artIndex)) {
                break;
            }

            wmMaxTileNum++;

            TileInfo* worldmapTiles = (TileInfo*)internal_realloc(wmTileInfoList, sizeof(*wmTileInfoList) * wmMaxTileNum);
            if (worldmapTiles == nullptr) {
                showMesageBox("\nwmConfigInit::Error loading tiles!");
                exit(1);
            }

            wmTileInfoList = worldmapTiles;

            TileInfo* tile = &(worldmapTiles[wmMaxTileNum - 1]);

            // NOTE: Uninline.
            wmTileSlotInit(tile);

            tile->fid = buildFid(OBJ_TYPE_INTERFACE, artIndex, 0, 0, 0);

            int encounterDifficulty;
            if (configGetInt(&config, section, "encounter_difficulty", &encounterDifficulty)) {
                tile->encounterDifficultyModifier = encounterDifficulty;
            }

            char* walkMaskName;
            if (configGetString(&config, section, "walk_mask_name", &walkMaskName)) {
                strncpy(tile->walkMaskName, walkMaskName, TILE_WALK_MASK_NAME_SIZE);
            }

            for (int column = 0; column < SUBTILE_GRID_HEIGHT; column++) {
                for (int row = 0; row < SUBTILE_GRID_WIDTH; row++) {
                    char key[40];
                    snprintf(key, sizeof(key), "%d_%d", row, column);

                    char* subtileProps;
                    if (!configGetString(&config, section, key, &subtileProps)) {
                        showMesageBox("\nwmConfigInit::Error loading tiles!");
                        exit(1);
                    }

                    if (wmParseSubTileInfo(tile, row, column, subtileProps) == -1) {
                        showMesageBox("\nwmConfigInit::Error loading tiles!");
                        exit(1);
                    }
                }
            }
        }

        // Size the map to fit all mod rectangles, then apply the mod files
        wmTileBuildCanvas();
        wmTileLoadModFiles();
        wmTileReportUnreachable();
        wmAreaApplyOrigin();

        // Generate combined worldmap mod data report
        wmGenerateWorldmapModsDebug();
    }

    pBaseWorldmapConfig = nullptr;
    configFree(&config);

    return 0;
}

// 0x4BD9F0
static int wmReadEncounterType(Config* config, char* lookupName, char* sectionKey)
{
    // Use fixed array for vanilla tables
    if (wmVanillaEncounterTableCount >= MOD_ENCOUNTER_TABLE_START) {
        showMesageBox("\nwmConfigInit::Error: Too many vanilla encounter tables!");
        exit(1);
    }

    EncounterTable* encounterTable = &wmFixedEncounterTableList[wmVanillaEncounterTableCount];
    wmVanillaEncounterTableCount++;

    // Update global pointers/counts for legacy code
    wmEncounterTableList = wmFixedEncounterTableList;
    wmMaxEncounterInfoTables = wmVanillaEncounterTableCount;

    wmEncounterTableSlotInit(encounterTable);
    encounterTable->index = wmVanillaEncounterTableCount - 1;
    encounterTable->msgBaseId = 3000; // vanilla base ID
    encounterTable->localModIndex = wmVanillaEncounterTableCount - 1;
    strncpy(encounterTable->lookupName, lookupName, 40);

    char* str;
    if (configGetString(config, sectionKey, "maps", &str)) {
        while (*str != '\0') {
            if (encounterTable->mapsLength >= 6) {
                break;
            }

            if (strParseStrFromFunc(&str, &(encounterTable->maps[encounterTable->mapsLength]), wmParseFindMapIdxMatch) == -1) {
                break;
            }

            encounterTable->mapsLength++;
        }
    }

    for (;;) {
        char key[40];
        snprintf(key, sizeof(key), "enc_%02d", encounterTable->entriesLength);

        char* str;
        if (!configGetString(config, sectionKey, key, &str)) {
            break;
        }

        if (encounterTable->entriesLength >= 40) {
            showMesageBox("\nwmConfigInit::Error: Encounter Table: Too many table indexes!!");
            exit(1);
        }

        if (wmParseEncounterTableIndex(&(encounterTable->entries[encounterTable->entriesLength]), str) == -1) {
            return -1;
        }

        encounterTable->entriesLength++;
    }

    return 0;
}

// Parse an encounter from a given config and section name into an already allocated Encounter structure.
// Returns 0 on success, -1 on failure.
static int wmParseEncounterFromConfig(Config* config, const char* sectionName, Encounter* encounter)
{
    // Initialize the encounter slot
    wmEncBaseTypeSlotInit(encounter);

    char key[40];
    snprintf(key, sizeof(key), "type_00");

    char* string;
    if (!configGetString(config, sectionName, key, &string)) {
        return -1;
    }

    while (1) {
        if (wmParseEncBaseSubTypeStr(&(encounter->entries[encounter->entriesLength]), &string) == -1) {
            return -1;
        }

        encounter->entriesLength++;

        snprintf(key, sizeof(key), "type_%02d", encounter->entriesLength);

        if (!configGetString(config, sectionName, key, &string)) {
            int team;
            configGetInt(config, sectionName, "team_num", &team);

            for (int index = 0; index < encounter->entriesLength; index++) {
                EncounterEntry* entry = &(encounter->entries[index]);
                if (PID_TYPE(entry->pid) == OBJ_TYPE_CRITTER) {
                    entry->team = team;
                }
            }

            if (configGetString(config, sectionName, "position", &string)) {
                strParseStrFromList(&string, &(encounter->position), wmFormationStrs, ENCOUNTER_FORMATION_TYPE_COUNT);
                strParseIntWithKey(&string, "spacing", &(encounter->spacing), ":");
                strParseIntWithKey(&string, "distance", &(encounter->distance), ":");
            }

            return 0;
        }
    }

    return -1;
}

// Parses a named encounter from a config section directly into a pre-allocated Encounter slot.
// Section name is expected to be e.g. "Encounter: MyEncounter".
static int wmParseEncounterFromConfigSection(Config* config, const char* sectionName, Encounter* outEncounter)
{
    // Initialize the slot
    wmEncBaseTypeSlotInit(outEncounter);

    // Extract name from "Encounter: Name"
    const char* nameStart = sectionName + 11;
    while (*nameStart == ' ')
        nameStart++;
    strncpy(outEncounter->name, nameStart, 39);
    outEncounter->name[39] = '\0';

    char key[40];
    snprintf(key, sizeof(key), "type_00");
    char* string;
    if (!configGetString(config, sectionName, key, &string)) {
        return -1;
    }

    while (1) {
        if (wmParseEncBaseSubTypeStr(&(outEncounter->entries[outEncounter->entriesLength]), &string) == -1) {
            return -1;
        }
        outEncounter->entriesLength++;

        snprintf(key, sizeof(key), "type_%02d", outEncounter->entriesLength);
        if (!configGetString(config, sectionName, key, &string)) {
            // All entries parsed - now apply team setting if present
            int team;
            configGetInt(config, sectionName, "team_num", &team);
            for (int i = 0; i < outEncounter->entriesLength; i++) {
                EncounterEntry* entry = &(outEncounter->entries[i]);
                if (PID_TYPE(entry->pid) == OBJ_TYPE_CRITTER) {
                    entry->team = team;
                }
            }
            // Optional formation data
            if (configGetString(config, sectionName, "position", &string)) {
                strParseStrFromList(&string, &(outEncounter->position), wmFormationStrs, ENCOUNTER_FORMATION_TYPE_COUNT);
                strParseIntWithKey(&string, "spacing", &(outEncounter->spacing), ":");
                strParseIntWithKey(&string, "distance", &(outEncounter->distance), ":");
            }
            return 0;
        }
    }
    return -1;
}

static int wmFindEncounterTableSlotByName(const char* lookupName)
{
    for (int index = 0; index < TOTAL_ENCOUNTER_TABLE_MAX; index++) {
        if (wmFixedEncounterTableList[index].lookupName[0] != '\0'
            && compat_stricmp(lookupName, wmFixedEncounterTableList[index].lookupName) == 0) {
            return index;
        }
    }

    return -1;
}

static int wmFindNamedEncounterSlotByName(const char* name)
{
    for (int index = 0; index <= wmMaxNamedEncounterIndexUsed; index++) {
        if (wmFixedEncBaseTypeList[index].name[0] != '\0'
            && compat_stricmp(name, wmFixedEncBaseTypeList[index].name) == 0) {
            return index;
        }
    }

    return -1;
}

static void wmEncounterTableLoadModFiles()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%cworldmap_*.txt", DIR_SEPARATOR);

    char** modFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &modFiles);
    if (fileCount <= 0) {
        return;
    }

    // Load named encounters from every mod before parsing any mod encounter
    // tables. This ensures table references resolve to the highest-priority
    // definition, independent of which mod's table happens to be parsed first.
    for (int i = 0; i < fileCount; i++) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, modFiles[i]);

        Config config;
        if (!configInit(&config)) {
            continue;
        }
        if (!configRead(&config, fullPath, true)) {
            configFree(&config);
            continue;
        }

        uint32_t modNamespace = wmGetModNamespace(fullPath);
        int namedIndexInMod = 0;
        int sectionCount = configGetSectionCount(&config);
        for (int secIdx = 0; secIdx < sectionCount; secIdx++) {
            char sectionKey[256];
            if (!configGetSectionKey(&config, secIdx, sectionKey, sizeof(sectionKey))) {
                continue;
            }
            if (strncmp(sectionKey, "Encounter: ", 11) != 0) {
                continue;
            }

            const char* nameStart = sectionKey + 11;
            while (*nameStart == ' ') {
                nameStart++;
            }

            char encounterName[40];
            strncpy(encounterName, nameStart, sizeof(encounterName) - 1);
            encounterName[sizeof(encounterName) - 1] = '\0';

            size_t nameLength = strlen(encounterName);
            while (nameLength > 0 && encounterName[nameLength - 1] == ' ') {
                encounterName[--nameLength] = '\0';
            }

            int localIndex = namedIndexInMod++;
            if (encounterName[0] == '\0') {
                continue;
            }

            // Reuse an existing logical name. If it is a vanilla encounter
            // that has not been referenced yet, load its base slot now so the
            // mod replaces the same slot used by existing vanilla tables.
            int targetSlot = wmFindNamedEncounterSlotByName(encounterName);
            if (targetSlot == -1) {
                wmReadEncBaseType(encounterName, &targetSlot);
            }

            if (targetSlot == -1) {
                targetSlot = wmCalculateNamedEncounterSlot(encounterName, modNamespace, localIndex);
                if (wmFixedEncBaseTypeList[targetSlot].name[0] != '\0'
                    && compat_stricmp(wmFixedEncBaseTypeList[targetSlot].name, encounterName) != 0) {
                    char errorMsg[512];
                    snprintf(errorMsg, sizeof(errorMsg),
                        "NAMED ENCOUNTER SLOT COLLISION!\nMod file: %s\nEncounter: %s\nTarget slot: %d\nExisting: %s",
                        fullPath, encounterName, targetSlot, wmFixedEncBaseTypeList[targetSlot].name);
                    showMesageBox(errorMsg);
                    continue;
                }
            }

            Encounter parsedEncounter;
            if (wmParseEncounterFromConfigSection(&config, sectionKey, &parsedEncounter) == 0) {
                strncpy(parsedEncounter.name, encounterName, sizeof(parsedEncounter.name) - 1);
                parsedEncounter.name[sizeof(parsedEncounter.name) - 1] = '\0';
                wmFixedEncBaseTypeList[targetSlot] = parsedEncounter;
                if (targetSlot > wmMaxNamedEncounterIndexUsed) {
                    wmMaxNamedEncounterIndexUsed = targetSlot;
                }
                debugPrint("Loaded named encounter '%s' from %s into slot %d\n",
                    encounterName, fullPath, targetSlot);
            } else {
                char errorMsg[256];
                snprintf(errorMsg, sizeof(errorMsg), "Failed to parse named encounter %s in %s", encounterName, fullPath);
                showMesageBox(errorMsg);
            }
        }

        configFree(&config);
    }

    // Parse encounter tables only after all named encounters have been
    // collected. Files are still processed low-to-high, so later definitions
    // replace earlier definitions in the same logical slot.
    for (int i = 0; i < fileCount; i++) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, modFiles[i]);

        char modName[64] = { 0 };
        const char* prefix = "worldmap_";
        const char* suffix = ".txt";
        if (strncmp(modFiles[i], prefix, strlen(prefix)) == 0) {
            size_t nameLen = strlen(modFiles[i]) - strlen(prefix) - strlen(suffix);
            if (nameLen > 0 && nameLen < sizeof(modName)) {
                strncpy(modName, modFiles[i] + strlen(prefix), nameLen);
                modName[nameLen] = '\0';
            }
        }
        uint32_t baseId = 0;
        if (modName[0] != '\0') {
            baseId = generate_mod_block_base_id(MOD_BLOCK_WORLDMAP, modName, "worldmap");
        }

        Config config;
        if (!configInit(&config)) {
            continue;
        }
        if (!configRead(&config, fullPath, true)) {
            configFree(&config);
            continue;
        }

        uint32_t modNamespace = wmGetModNamespace(fullPath);
        int tableIndexInMod = 0;
        for (int tableNum = 0; tableNum < 1000; tableNum++) {
            char section[64];
            snprintf(section, sizeof(section), "Encounter Table %d", tableNum);

            char* lookupName = nullptr;
            if (!configGetString(&config, section, "lookup_name", &lookupName)) {
                break;
            }

            int localIndex = tableIndexInMod++;
            int targetSlot = wmFindEncounterTableSlotByName(lookupName);
            if (targetSlot == -1) {
                targetSlot = wmCalculateEncounterTableSlot(lookupName, modNamespace, localIndex);
            }

            if (wmFixedEncounterTableList[targetSlot].lookupName[0] != '\0'
                && compat_stricmp(wmFixedEncounterTableList[targetSlot].lookupName, lookupName) != 0) {
                char errorMsg[512];
                snprintf(errorMsg, sizeof(errorMsg),
                    "ENCOUNTER TABLE SLOT COLLISION!\nMod file: %s\nTable: %s\nTarget slot: %d\nExisting: %s",
                    fullPath, lookupName, targetSlot, wmFixedEncounterTableList[targetSlot].lookupName);
                showMesageBox(errorMsg);
                continue;
            }

            EncounterTable parsedTable;
            wmEncounterTableSlotInit(&parsedTable);
            strncpy(parsedTable.lookupName, lookupName, sizeof(parsedTable.lookupName) - 1);
            parsedTable.lookupName[sizeof(parsedTable.lookupName) - 1] = '\0';
            parsedTable.index = targetSlot;
            parsedTable.msgBaseId = baseId;
            parsedTable.localModIndex = localIndex;

            char* mapsStr;
            if (configGetString(&config, section, "maps", &mapsStr)) {
                while (*mapsStr != '\0' && parsedTable.mapsLength < 6) {
                    if (strParseStrFromFunc(&mapsStr, &(parsedTable.maps[parsedTable.mapsLength]), wmParseFindMapIdxMatch) == -1) {
                        break;
                    }
                    parsedTable.mapsLength++;
                }
            }

            int entryIndex = 0;
            bool parseFailed = false;
            while (entryIndex < 40) {
                char key[16];
                snprintf(key, sizeof(key), "enc_%02d", entryIndex);
                char* encStr;
                if (!configGetString(&config, section, key, &encStr)) {
                    break;
                }
                if (wmParseEncounterTableIndex(&(parsedTable.entries[entryIndex]), encStr) == -1) {
                    debugPrint("Failed to parse %s in %s\n", key, fullPath);
                    parseFailed = true;
                    break;
                }
                entryIndex++;
            }
            parsedTable.entriesLength = entryIndex;
            if (!parseFailed) {
                wmFixedEncounterTableList[targetSlot] = parsedTable;
            }
        }

        configFree(&config);
    }

    fileNameListFree(&modFiles, 0);
}

// Load tile overrides from worldmap_*.txt files
static bool wmTileReadFromConfig(Config* config, const char* section, TileInfo* tile)
{
    int artIndex;
    if (!configGetInt(config, section, "art_idx", &artIndex)) {
        return false;
    }
    tile->fid = buildFid(OBJ_TYPE_INTERFACE, artIndex, 0, 0, 0);

    int encounterDifficulty;
    if (configGetInt(config, section, "encounter_difficulty", &encounterDifficulty)) {
        tile->encounterDifficultyModifier = encounterDifficulty;
    }

    char* walkMaskName;
    if (configGetString(config, section, "walk_mask_name", &walkMaskName)) {
        strncpy(tile->walkMaskName, walkMaskName, TILE_WALK_MASK_NAME_SIZE - 1);
        tile->walkMaskName[TILE_WALK_MASK_NAME_SIZE - 1] = '\0';
    }

    for (int column = 0; column < SUBTILE_GRID_HEIGHT; column++) {
        for (int row = 0; row < SUBTILE_GRID_WIDTH; row++) {
            char key[40];
            snprintf(key, sizeof(key), "%d_%d", row, column);

            char* subtileProps;
            if (!configGetString(config, section, key, &subtileProps)) {
                return false;
            }

            if (wmParseSubTileInfo(tile, row, column, subtileProps) == -1) {
                return false;
            }
        }
    }

    return true;
}

// A file with position or size is a rectangle: its tiles are numbered from 0
// and it never overrides base tiles, even if those keys are mistyped.
static bool wmTileIsBlockFile(Config* config)
{
    char* value;
    return configGetString(config, "Tile Data", "position", &value)
        || configGetString(config, "Tile Data", "size", &value);
}

// Reads "position=col,row" and "size=width,height" from [Tile Data].
static bool wmTileReadBlock(Config* config, int* colPtr, int* rowPtr, int* widthPtr, int* heightPtr)
{
    char* value;
    if (!configGetString(config, "Tile Data", "position", &value)
        || sscanf(value, " %d , %d", colPtr, rowPtr) != 2) {
        return false;
    }

    if (!configGetString(config, "Tile Data", "size", &value)
        || sscanf(value, " %d , %d", widthPtr, heightPtr) != 2) {
        return false;
    }

    return *colPtr >= -WM_MAX_MAP_SIDE && *colPtr <= WM_MAX_MAP_SIDE
        && *rowPtr >= -WM_MAX_MAP_SIDE && *rowPtr <= WM_MAX_MAP_SIDE
        && *widthPtr >= 1 && *widthPtr <= WM_MAX_MAP_SIDE
        && *heightPtr >= 1 && *heightPtr <= WM_MAX_MAP_SIDE;
}

// Returns true if the block fits, growing the bounds to include it.
static bool wmTileGrowBounds(int col, int row, int width, int height, int* left, int* top, int* right, int* bottom)
{
    int newLeft = col < *left ? col : *left;
    int newTop = row < *top ? row : *top;
    int newRight = col + width > *right ? col + width : *right;
    int newBottom = row + height > *bottom ? row + height : *bottom;

    if (newRight - newLeft > WM_MAX_MAP_SIDE || newBottom - newTop > WM_MAX_MAP_SIDE) {
        return false;
    }

    *left = newLeft;
    *top = newTop;
    *right = newRight;
    *bottom = newBottom;
    return true;
}

static void wmTileBuildCanvas()
{
    wmBaseTileCount = wmMaxTileNum;
    wmBaseHorizontalTiles = wmNumHorizontalTiles;
    wmOriginCol = 0;
    wmOriginRow = 0;

    if (wmBaseHorizontalTiles <= 0 || wmBaseTileCount < wmBaseHorizontalTiles) {
        return;
    }

    // Bounds in base map tile coordinates
    int left = 0;
    int top = 0;
    int right = wmBaseHorizontalTiles;
    int bottom = wmBaseTileCount / wmBaseHorizontalTiles;

    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%cworldmap_*.txt", DIR_SEPARATOR);

    char** modFiles = nullptr;
    int fileCount = fileNameListInit(searchPattern, &modFiles);
    if (fileCount == 0) return;

    for (int i = 0; i < fileCount; i++) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, modFiles[i]);

        Config config;
        if (!configInit(&config)) continue;
        if (configRead(&config, fullPath, true)) {
            int col, row, width, height;
            if (wmTileReadBlock(&config, &col, &row, &width, &height)) {
                wmTileGrowBounds(col, row, width, height, &left, &top, &right, &bottom);
            }
        }
        configFree(&config);
    }

    fileNameListFree(&modFiles, 0);

    int width = right - left;
    int height = bottom - top;

    TileInfo* tiles = (TileInfo*)internal_malloc(sizeof(*tiles) * width * height);
    if (tiles == nullptr) {
        showMesageBox("\nwmConfigInit::Error loading tiles!");
        exit(1);
    }

    // Cells left with fid -1 are voids: drawn black and impassable
    memset(tiles, 0, sizeof(*tiles) * width * height);
    for (int index = 0; index < width * height; index++) {
        wmTileSlotInit(&(tiles[index]));
    }

    wmOriginCol = -left;
    wmOriginRow = -top;

    for (int index = 0; index < wmBaseTileCount; index++) {
        int col = index % wmBaseHorizontalTiles + wmOriginCol;
        int row = index / wmBaseHorizontalTiles + wmOriginRow;
        if (row < height) {
            tiles[row * width + col] = wmTileInfoList[index];
        }
    }

    internal_free(wmTileInfoList);
    wmTileInfoList = tiles;
    wmNumHorizontalTiles = width;
    wmMaxTileNum = width * height;

    debugPrint("\nwmTileBuildCanvas: map is %dx%d tiles, origin at %d,%d", width, height, wmOriginCol, wmOriginRow);
}

// Areas are read in base map coordinates; shift them into the canvas.
static void wmAreaApplyOrigin()
{
    for (int areaIdx = 0; areaIdx < wmMaxAreaNum; areaIdx++) {
        wmAreaInfoList[areaIdx].x += wmOriginX();
        wmAreaInfoList[areaIdx].y += wmOriginY();
    }
}

// Log any tiles that can't be reached from the base map.
static void wmTileReportUnreachable()
{
    if (wmNumHorizontalTiles <= 0 || wmMaxTileNum > WM_MAX_MAP_SIDE * WM_MAX_MAP_SIDE) {
        return;
    }

    bool reached[WM_MAX_MAP_SIDE * WM_MAX_MAP_SIDE] = { false };
    int start = wmOriginRow * wmNumHorizontalTiles + wmOriginCol;
    if (start >= wmMaxTileNum) return;
    reached[start] = true;

    bool changed = true;
    while (changed) {
        changed = false;
        for (int index = 0; index < wmMaxTileNum; index++) {
            if (reached[index] || wmTileInfoList[index].fid == -1) continue;

            int col = index % wmNumHorizontalTiles;
            if ((col > 0 && reached[index - 1])
                || (col < wmNumHorizontalTiles - 1 && reached[index + 1])
                || (index >= wmNumHorizontalTiles && reached[index - wmNumHorizontalTiles])
                || (index + wmNumHorizontalTiles < wmMaxTileNum && reached[index + wmNumHorizontalTiles])) {
                reached[index] = true;
                changed = true;
            }
        }
    }

    for (int index = 0; index < wmMaxTileNum; index++) {
        if (!reached[index] && wmTileInfoList[index].fid != -1) {
            debugPrint("\nworldmap: tile at %d,%d is not connected to the base map",
                index % wmNumHorizontalTiles - wmOriginCol, index / wmNumHorizontalTiles - wmOriginRow);
        }
    }
}

static void wmTileLoadModFiles()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%cworldmap_*.txt", DIR_SEPARATOR);

    char** modFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &modFiles);
    if (fileCount == 0) return;

    for (int i = 0; i < fileCount; i++) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, modFiles[i]);

        Config config;
        if (!configInit(&config)) continue;
        if (!configRead(&config, fullPath, true)) {
            configFree(&config);
            continue;
        }

        // Rectangle files are handled below, not as overrides
        int sectionCount = wmTileIsBlockFile(&config) ? 0 : configGetSectionCount(&config);
        for (int s = 0; s < sectionCount; s++) {
            char sectionKey[256];
            if (!configGetSectionKey(&config, s, sectionKey, sizeof(sectionKey)))
                continue;

            // Only handle "Tile N" sections (exact match, case-sensitive vanilla uses "Tile N")
            if (strncmp(sectionKey, "Tile ", 5) != 0)
                continue;

            int tileIdx = atoi(sectionKey + 5);
            if (tileIdx < 0 || tileIdx >= wmBaseTileCount) {
                continue;
            }
            int mapIdx = (tileIdx / wmBaseHorizontalTiles + wmOriginRow) * wmNumHorizontalTiles
                + tileIdx % wmBaseHorizontalTiles + wmOriginCol;
            TileInfo* tile = &wmTileInfoList[mapIdx];

            // Override tile-level properties
            int artIdx;
            if (configGetInt(&config, sectionKey, "art_idx", &artIdx)) {
                tile->fid = buildFid(OBJ_TYPE_INTERFACE, artIdx, 0, 0, 0);
                // Force art reload next time it's needed
                if (tile->handle != INVALID_CACHE_ENTRY) {
                    artUnlock(tile->handle);
                    tile->handle = INVALID_CACHE_ENTRY;
                    tile->data = nullptr;
                }
            }

            char* walkMaskName;
            if (configGetString(&config, sectionKey, "walk_mask_name", &walkMaskName)) {
                strncpy(tile->walkMaskName, walkMaskName, TILE_WALK_MASK_NAME_SIZE);
                // Free old mask data if any
                if (tile->walkMaskData != nullptr) {
                    internal_free(tile->walkMaskData);
                    tile->walkMaskData = nullptr;
                }
            }

            int encDiff;
            if (configGetInt(&config, sectionKey, "encounter_difficulty", &encDiff)) {
                tile->encounterDifficultyModifier = encDiff;
            }

            // Override subtiles using "x_y" keys (where x = column 0..6, y = row 0..5)(same as vanilla)
            for (int row = 0; row < SUBTILE_GRID_HEIGHT; row++) { // y
                for (int col = 0; col < SUBTILE_GRID_WIDTH; col++) { // x
                    char key[16];
                    snprintf(key, sizeof(key), "%d_%d", col, row);
                    char* subStr;
                    if (configGetString(&config, sectionKey, key, &subStr)) {
                        // Parse the subtile string (same format as worldmap.txt)
                        if (wmParseSubTileInfo(tile, col, row, subStr) == -1) {
                            debugPrint("Failed to parse subtile override %s in %s", key, fullPath);
                        }
                    }
                }
            }
        }

        // Paste this file's rectangle, replacing whatever is in those cells
        int col, row, width, height;
        if (wmTileReadBlock(&config, &col, &row, &width, &height)) {
            int left = col + wmOriginCol;
            int top = row + wmOriginRow;
            int mapHeight = wmMaxTileNum / wmNumHorizontalTiles;

            if (left < 0 || top < 0 || left + width > wmNumHorizontalTiles || top + height > mapHeight) {
                debugPrint("\nwmTileLoadModFiles: rectangle in %s exceeds the %d tile limit, skipped", fullPath, WM_MAX_MAP_SIDE);
            } else {
                for (int local = 0; local < width * height; local++) {
                    char section[40];
                    snprintf(section, sizeof(section), "Tile %d", local);

                    TileInfo newTile;
                    memset(&newTile, 0, sizeof(newTile));
                    wmTileSlotInit(&newTile);

                    if (!wmTileReadFromConfig(&config, section, &newTile)) {
                        debugPrint("\nwmTileLoadModFiles: [%s] missing or incomplete in %s", section, fullPath);
                        continue;
                    }

                    TileInfo* target = &(wmTileInfoList[(top + local / width) * wmNumHorizontalTiles + left + local % width]);
                    if (target->fid != -1) {
                        debugPrint("\nwmTileLoadModFiles: %s overwrites tile at %d,%d", fullPath, col + local % width, row + local / width);
                    }
                    if (target->walkMaskData != nullptr) {
                        internal_free(target->walkMaskData);
                    }
                    *target = newTile;
                }
            }
        }

        configFree(&config);
    }

    fileNameListFree(&modFiles, 0);
}

// Write tile overrides from worldmap_*.txt files to the shared debug report.
static void wmWriteTileOverridesDebug(FILE* debugStream)
{
    fprintf(debugStream,
        "==============================================================================\n"
        "3. TILE OVERRIDES\n"
        "==============================================================================\n"
        "This section lists tile properties and subtile values supplied by worldmap_*.txt files.\n\n"
        "Each entry identifies the source mod file and the tile section it modifies.\n"
        "------------------------------------------------------------------------------\n\n");

    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern),
        "data%cworldmap_*.txt", DIR_SEPARATOR);

    char** modFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &modFiles);

    if (fileCount == 0) {
        fprintf(debugStream, "No worldmap_*.txt files found.\n\n");
        return;
    }

    int overrideCount = 0;

    for (int i = 0; i < fileCount; i++) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath),
            "data%c%s", DIR_SEPARATOR, modFiles[i]);

        Config config;

        if (!configInit(&config)) {
            continue;
        }

        if (!configRead(&config, fullPath, true)) {
            configFree(&config);
            continue;
        }

        if (wmTileIsBlockFile(&config)) {
            int col, row, width, height;
            if (!wmTileReadBlock(&config, &col, &row, &width, &height)) {
                fprintf(debugStream, "Source: %s\n  ERROR: bad position or size in [Tile Data]\n\n", modFiles[i]);
            } else {
                fprintf(debugStream, "Source: %s\n  Rectangle at %d,%d size %d,%d (map %dx%d, origin %d,%d)\n",
                    modFiles[i], col, row, width, height,
                    wmNumHorizontalTiles, wmMaxTileNum / wmNumHorizontalTiles, wmOriginCol, wmOriginRow);

                for (int local = 0; local < width * height; local++) {
                    char section[40];
                    snprintf(section, sizeof(section), "Tile %d", local);

                    TileInfo tile;
                    memset(&tile, 0, sizeof(tile));
                    wmTileSlotInit(&tile);

                    fprintf(debugStream, "  [%s] at %d,%d: %s\n", section,
                        col + local % width, row + local / width,
                        wmTileReadFromConfig(&config, section, &tile) ? "OK" : "FAILED (missing or bad key)");
                }
                fprintf(debugStream, "\n");
            }
            overrideCount++;
            configFree(&config);
            continue;
        }

        int sectionCount = configGetSectionCount(&config);

        for (int s = 0; s < sectionCount; s++) {
            char sectionKey[256];

            if (!configGetSectionKey(&config, s, sectionKey, sizeof(sectionKey))) {
                continue;
            }

            // Only process sections named "Tile N".
            if (strncmp(sectionKey, "Tile ", 5) != 0) {
                continue;
            }

            int tileIdx = atoi(sectionKey + 5);

            fprintf(debugStream, "Source: %s\n", modFiles[i]);
            fprintf(debugStream, "Tile: %d [%s]\n", tileIdx, sectionKey);

            if (tileIdx < 0 || tileIdx >= wmBaseTileCount) {
                fprintf(debugStream,
                    "  WARNING: Invalid tile index (valid range: 0-%d)\n",
                    wmBaseTileCount - 1);
            }

            // Tile art override
            int artIdx;

            if (configGetInt(&config, sectionKey, "art_idx", &artIdx)) {
                fprintf(debugStream, "  art_idx: %d\n", artIdx);
            }

            // Walk mask override
            char* walkMaskName;

            if (configGetString(&config, sectionKey, "walk_mask_name", &walkMaskName)) {
                fprintf(debugStream, "  walk_mask_name: %s\n", walkMaskName);
            }

            // Encounter difficulty override
            int encDiff;

            if (configGetInt(&config, sectionKey, "encounter_difficulty", &encDiff)) {
                fprintf(debugStream, "  encounter_difficulty: %d\n", encDiff);
            }

            // Subtile overrides
            bool hasSubtileOverrides = false;

            for (int row = 0; row < SUBTILE_GRID_HEIGHT; row++) {
                for (int col = 0; col < SUBTILE_GRID_WIDTH; col++) {
                    char key[16];
                    snprintf(key, sizeof(key), "%d_%d", col, row);

                    char* subStr;

                    if (configGetString(&config, sectionKey, key, &subStr)) {
                        if (!hasSubtileOverrides) {
                            fprintf(debugStream, "  Subtile overrides:\n");
                            hasSubtileOverrides = true;
                        }

                        fprintf(debugStream, "    %s: %s\n", key, subStr);
                    }
                }
            }

            fprintf(debugStream, "\n");
            overrideCount++;
        }

        configFree(&config);
    }

    fileNameListFree(&modFiles, 0);

    fprintf(debugStream, "Total tile sections found: %d\n\n", overrideCount);
}

// Lazy load a named encounter from any worldmap_*.txt file
static int wmLazyLoadNamedEncounter(const char* name)
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%cworldmap_*.txt", DIR_SEPARATOR);

    char** modFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &modFiles);
    if (fileCount == 0) return -1;

    int foundSlot = -1;

    for (int i = fileCount - 1; i >= 0 && foundSlot == -1; i--) {
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, modFiles[i]);

        Config config;
        if (!configInit(&config)) continue;
        if (!configRead(&config, fullPath, true)) {
            configFree(&config);
            continue;
        }

        char sectionName[256];
        snprintf(sectionName, sizeof(sectionName), "Encounter: %s", name);

        // Check if section exists by looking for type_00
        char* test;
        if (configGetString(&config, sectionName, "type_00", &test)) {
            // Found it - load into a deterministic mod slot
            uint32_t modNamespace = wmGetModNamespace(fullPath);

            // Reuse an existing logical name when possible. Otherwise use
            // the same deterministic slot scheme as eager loading.
            int targetSlot = wmFindNamedEncounterSlotByName(name);
            if (targetSlot == -1) {
                targetSlot = wmCalculateNamedEncounterSlot(name, modNamespace, 0);
            }

            // Collision check
            if (wmFixedEncBaseTypeList[targetSlot].name[0] != '\0'
                && compat_stricmp(wmFixedEncBaseTypeList[targetSlot].name, name) != 0) {
                char errorMsg[512];
                snprintf(errorMsg, sizeof(errorMsg),
                    "LAZY LOAD COLLISION: Encounter '%s' from %s collides with '%s' at slot %d",
                    name, fullPath, wmFixedEncBaseTypeList[targetSlot].name, targetSlot);
                showMesageBox(errorMsg);
                configFree(&config);
                continue;
            }

            // Parse into a temporary so a malformed higher-priority
            // definition does not destroy an already-loaded valid one.
            Encounter parsedEncounter;
            int result = wmParseEncounterFromConfig(&config, sectionName, &parsedEncounter);

            if (result == 0) {
                strncpy(parsedEncounter.name, name, sizeof(parsedEncounter.name) - 1);
                parsedEncounter.name[sizeof(parsedEncounter.name) - 1] = '\0';
                wmFixedEncBaseTypeList[targetSlot] = parsedEncounter;
                if (targetSlot > wmMaxNamedEncounterIndexUsed) {
                    wmMaxNamedEncounterIndexUsed = targetSlot;
                }
                foundSlot = targetSlot;
            } else {
                char errmsg[256];
                snprintf(errmsg, sizeof(errmsg), "Failed to parse named encounter %s from %s", name, fullPath);
                showMesageBox(errmsg);
            }
        }

        configFree(&config);
    }

    fileNameListFree(&modFiles, 0);
    return foundSlot;
}

// 0x4BDB64
static int wmParseEncounterTableIndex(EncounterTableEntry* encounterTableEntry, char* string)
{
    // NOTE: Uninline.
    if (wmEncounterTypeSlotInit(encounterTableEntry) == -1) {
        return -1;
    }

    while (string != nullptr && *string != '\0') {
        strParseIntWithKey(&string, "chance", &(encounterTableEntry->chance), ":");
        strParseIntWithKey(&string, "counter", &(encounterTableEntry->counter), ":");

        if (strstr(string, "special")) {
            encounterTableEntry->flags |= ENCOUNTER_ENTRY_SPECIAL;

            // CE: Original code unconditionally consumes 8 characters, which is
            // right when "special" is followed by conditions (separated with
            // comma). However when "special" is the last keyword (which I guess
            // is wrong, but present in worldmap.txt), consuming 8 characters
            // sets pointer past NULL terminator, which can lead to many bad
            // things (UB).
            string += 7;
            if (*string != '\0') {
                string++;
            }
        }

        if (string != nullptr) {
            char* pch = strstr(string, "map:");
            if (pch != nullptr) {
                string = pch + 4;
                strParseStrFromFunc(&string, &(encounterTableEntry->map), wmParseFindMapIdxMatch);
            }
        }

        if (wmParseEncounterSubEncStr(encounterTableEntry, &string) == -1) {
            break;
        }

        if (string != nullptr) {
            char* pch = strstr(string, "scenery:");
            if (pch != nullptr) {
                string = pch + 8;
                strParseStrFromList(&string, &(encounterTableEntry->scenery), wmSceneryStrs, ENCOUNTER_SCENERY_TYPE_COUNT);
            }
        }

        wmParseConditional(&string, "if", &(encounterTableEntry->condition));
    }

    return 0;
}

// 0x4BDCA8
static int wmParseEncounterSubEncStr(EncounterTableEntry* encounterTableEntry, char** stringPtr)
{
    char* string = *stringPtr;
    if (compat_strnicmp(string, "enc:", 4) != 0) {
        return -1;
    }

    // Consume "enc:".
    string += 4;

    char* comma = strstr(string, ",");
    if (comma != nullptr) {
        // Comma is present, position string pointer to the next chunk.
        *stringPtr = comma + 1;
        *comma = '\0';
    } else {
        // No comma, this chunk is the last one.
        *stringPtr = nullptr;
    }

    while (string != nullptr) {
        EncounterTableSubEntry* encounterTableSubEntry = &(encounterTableEntry->subEntries[encounterTableEntry->subEntiesLength]);

        // NOTE: Uninline.
        wmEncounterSubEncSlotInit(encounterTableSubEntry);

        if (*string == '(') {
            string++;
            encounterTableSubEntry->minimumCount = atoi(string);

            while (*string != '\0' && *string != '-') {
                string++;
            }

            if (*string == '-') {
                string++;
            }

            encounterTableSubEntry->maximumCount = atoi(string);

            while (*string != '\0' && *string != ')') {
                string++;
            }

            if (*string == ')') {
                string++;
            }
        }

        while (*string == ' ') {
            string++;
        }

        char* end = string;
        while (*end != '\0' && *end != ' ') {
            end++;
        }

        char ch = *end;
        *end = '\0';

        if (strParseStrFromFunc(&string, &(encounterTableSubEntry->encounterIndex), wmParseFindSubEncTypeMatch) == -1) {
            return -1;
        }

        *end = ch;

        if (ch == ' ') {
            string++;
        }

        end = string;
        while (*end != '\0' && *end != ' ') {
            end++;
        }

        ch = *end;
        *end = '\0';

        if (*string != '\0') {
            strParseStrFromList(&string, &(encounterTableSubEntry->situation), wmEncOpStrs, ENCOUNTER_SITUATION_COUNT);
        }

        *end = ch;

        encounterTableEntry->subEntiesLength++;

        while (*string == ' ') {
            string++;
        }

        if (*string == '\0') {
            string = nullptr;
        }
    }

    if (comma != nullptr) {
        *comma = ',';
    }

    return 0;
}

// 0x4BDE94
static int wmParseFindSubEncTypeMatch(char* str, int* valuePtr)
{
    *valuePtr = 0;

    // Special case: "player" means the player himself (used in some encounter definitions)
    if (compat_stricmp(str, "player") == 0) {
        *valuePtr = -1;
        return 0;
    }

    // Search all already-loaded named encounters (vanilla + mod)
    // We limit the search to the highest index that actually contains data.
    // wmMaxNamedEncounterIndexUsed is updated whenever we add an encounter.
    for (int index = 0; index <= wmMaxNamedEncounterIndexUsed; index++) {
        if (wmFixedEncBaseTypeList[index].name[0] != '\0' && compat_stricmp(str, wmFixedEncBaseTypeList[index].name) == 0) {
            *valuePtr = index;
            return 0;
        }
    }

    // Not found - it must be a vanilla encounter defined in the main worldmap.txt.
    // wmReadEncBaseType will load it from the main file and add it to the fixed array.
    int slot;
    if (wmReadEncBaseType(str, &slot) == 0) {
        *valuePtr = slot;
        // Update the max used index (wmReadEncBaseType already does this, but safe)
        if (slot > wmMaxNamedEncounterIndexUsed)
            wmMaxNamedEncounterIndexUsed = slot;
        return 0;
    }

    // Still not found - try lazy loading from mod files
    slot = wmLazyLoadNamedEncounter(str);
    if (slot != -1) {
        *valuePtr = slot;
        if (slot > wmMaxNamedEncounterIndexUsed)
            wmMaxNamedEncounterIndexUsed = slot;
        return 0;
    }

    debugPrint("WorldMap Error: Named encounter '%s' not found in any loaded file.", str);
    return -1;
}

// 0x4BDED8
static int wmFindEncBaseTypeMatch(char* str, int* valuePtr)
{
    for (int index = 0; index < wmMaxEncBaseTypes; index++) {
        if (compat_stricmp(wmEncBaseTypeList[index].name, str) == 0) {
            *valuePtr = index;
            return 0;
        }
    }

    *valuePtr = -1;
    return -1;
}

// 0x4BDF34
static int wmReadEncBaseType(char* name, int* valuePtr)
{
    // Named vanilla encounters must always come from the base worldmap.txt,
    // never from whichever mod config happens to be parsed at the moment.
    if (pBaseWorldmapConfig == nullptr) {
        return -1;
    }

    char section[40];
    snprintf(section, sizeof(section), "Encounter: %s", name);
    char* testString;
    if (!configGetString(pBaseWorldmapConfig, section, "type_00", &testString)) {
        return -1; // Section doesn't exist - do NOT allocate a slot
    }

    // Now give it a slot
    if (wmVanillaEncBaseTypeCount >= MOD_NAMED_ENCOUNTER_START) {
        showMesageBox("\nwmConfigInit::Error: Too many vanilla named encounters!");
        exit(1);
    }

    Encounter* encounter = &wmFixedEncBaseTypeList[wmVanillaEncBaseTypeCount];
    int slot = wmVanillaEncBaseTypeCount;
    wmVanillaEncBaseTypeCount++;
    if (slot > wmMaxNamedEncounterIndexUsed)
        wmMaxNamedEncounterIndexUsed = slot;

    wmEncBaseTypeSlotInit(encounter);
    strncpy(encounter->name, name, 40);

    // Parse the encounter
    char key[40];
    snprintf(key, sizeof(key), "type_00");
    char* string;
    if (!configGetString(pBaseWorldmapConfig, section, key, &string)) {
        return -1;
    }

    while (1) {
        if (wmParseEncBaseSubTypeStr(&(encounter->entries[encounter->entriesLength]), &string) == -1)
            return -1;
        encounter->entriesLength++;
        snprintf(key, sizeof(key), "type_%02d", encounter->entriesLength);
        if (!configGetString(pBaseWorldmapConfig, section, key, &string)) {
            int team;
            configGetInt(pBaseWorldmapConfig, section, "team_num", &team);
            for (int i = 0; i < encounter->entriesLength; i++) {
                EncounterEntry* entry = &(encounter->entries[i]);
                if (PID_TYPE(entry->pid) == OBJ_TYPE_CRITTER) {
                    entry->team = team;
                }
            }
            if (configGetString(pBaseWorldmapConfig, section, "position", &string)) {
                strParseStrFromList(&string, &(encounter->position), wmFormationStrs, ENCOUNTER_FORMATION_TYPE_COUNT);
                strParseIntWithKey(&string, "spacing", &(encounter->spacing), ":");
                strParseIntWithKey(&string, "distance", &(encounter->distance), ":");
            }
            *valuePtr = slot;
            return 0;
        }
    }
    return -1;
}

// 0x4BE140
static int wmParseEncBaseSubTypeStr(EncounterEntry* encounterEntry, char** stringPtr)
{
    char* string = *stringPtr;

    // NOTE: Uninline.
    if (wmEncBaseSubTypeSlotInit(encounterEntry) == -1) {
        return -1;
    }

    if (strParseIntWithKey(&string, "ratio", &(encounterEntry->ratio), ":") == 0) {
        encounterEntry->ratioMode = ENCOUNTER_RATIO_MODE_USE_RATIO;
    }

    if (strstr(string, "dead,") == string) {
        encounterEntry->flags |= ENCOUNTER_SUBINFO_DEAD;
        string += 5;
    }

    strParseIntWithKey(&string, "pid", &(encounterEntry->pid), ":");
    if (encounterEntry->pid == 0) {
        encounterEntry->pid = -1;
    }

    strParseIntWithKey(&string, "distance", &(encounterEntry->distance), ":");
    strParseIntWithKey(&string, "tilenum", &(encounterEntry->tile), ":");

    for (int index = 0; index < 10; index++) {
        if (strstr(string, "item:") == nullptr) {
            break;
        }

        wmParseEncounterItemType(&string, &(encounterEntry->items[encounterEntry->itemsLength]), &(encounterEntry->itemsLength), ":");
    }

    strParseIntWithKey(&string, "script", &(encounterEntry->scriptIdx), ":");
    wmParseConditional(&string, "if", &(encounterEntry->condition));

    return 0;
}

// NOTE: Inlined.
//
// 0x4BE2A0
static int wmEncBaseTypeSlotInit(Encounter* encounter)
{
    encounter->name[0] = '\0';
    encounter->position = ENCOUNTER_FORMATION_TYPE_SURROUNDING;
    encounter->spacing = 1;
    encounter->distance = -1;
    encounter->entriesLength = 0;

    return 0;
}

// NOTE: Inlined.
//
// 0x4BE2C4
static int wmEncBaseSubTypeSlotInit(EncounterEntry* encounterEntry)
{
    encounterEntry->field_28 = -1;
    encounterEntry->ratioMode = ENCOUNTER_RATIO_MODE_SINGLE;
    encounterEntry->ratio = 100;
    encounterEntry->pid = -1;
    encounterEntry->flags = 0;
    encounterEntry->distance = 0;
    encounterEntry->tile = -1;
    encounterEntry->itemsLength = 0;
    encounterEntry->scriptIdx = -1;
    encounterEntry->team = -1;

    return wmConditionalDataInit(&(encounterEntry->condition));
}

// NOTE: Inlined.
//
// 0x4BE32C
static int wmEncounterSubEncSlotInit(EncounterTableSubEntry* encounterTableSubEntry)
{
    encounterTableSubEntry->minimumCount = 1;
    encounterTableSubEntry->maximumCount = 1;
    encounterTableSubEntry->encounterIndex = -1;
    encounterTableSubEntry->situation = ENCOUNTER_SITUATION_NOTHING;

    return 0;
}

// NOTE: Inlined.
//
// 0x4BE34C
static int wmEncounterTypeSlotInit(EncounterTableEntry* encounterTableEntry)
{
    encounterTableEntry->flags = 0;
    encounterTableEntry->map = -1;
    encounterTableEntry->scenery = ENCOUNTER_SCENERY_TYPE_NORMAL;
    encounterTableEntry->chance = 0;
    encounterTableEntry->counter = -1;
    encounterTableEntry->subEntiesLength = 0;

    return wmConditionalDataInit(&(encounterTableEntry->condition));
}

// NOTE: Inlined.
//
// 0x4BE3B8
static int wmEncounterTableSlotInit(EncounterTable* encounterTable)
{
    encounterTable->lookupName[0] = '\0';
    encounterTable->mapsLength = 0;
    encounterTable->field_48 = 0;
    encounterTable->entriesLength = 0;

    return 0;
}

// NOTE: Inlined.
//
// 0x4BE3D4
static int wmTileSlotInit(TileInfo* tile)
{
    tile->fid = -1;
    tile->handle = INVALID_CACHE_ENTRY;
    tile->data = nullptr;
    tile->walkMaskName[0] = '\0';
    tile->walkMaskData = nullptr;
    tile->encounterDifficultyModifier = 0;

    return 0;
}

// NOTE: Inlined.
//
// 0x4BE400
static int wmTerrainTypeSlotInit(Terrain* terrain)
{
    terrain->lookupName[0] = '\0';
    terrain->difficulty = 0;
    terrain->mapsLength = 0;

    return 0;
}

// 0x4BE378
static int wmConditionalDataInit(EncounterCondition* condition)
{
    condition->entriesLength = 0;

    for (int index = 0; index < 3; index++) {
        EncounterConditionEntry* conditionEntry = &(condition->entries[index]);
        conditionEntry->type = ENCOUNTER_CONDITION_TYPE_NONE;
        conditionEntry->conditionalOperator = ENCOUNTER_CONDITIONAL_OPERATOR_NONE;
        conditionEntry->param = 0;
        conditionEntry->value = 0;
    }

    for (int index = 0; index < 2; index++) {
        condition->logicalOperators[index] = ENCOUNTER_LOGICAL_OPERATOR_NONE;
    }

    return 0;
}

// 0x4BE414
static int wmParseTerrainTypes(Config* config, char* string)
{
    if (*string == '\0') {
        return -1;
    }

    int terrainCount = 1;

    char* pch = string;
    while (*pch != '\0') {
        if (*pch == ',') {
            terrainCount++;
        }
        pch++;
    }

    wmMaxTerrainTypes = terrainCount;

    wmTerrainTypeList = (Terrain*)internal_malloc(sizeof(*wmTerrainTypeList) * terrainCount);
    if (wmTerrainTypeList == nullptr) {
        return -1;
    }

    for (int index = 0; index < wmMaxTerrainTypes; index++) {
        Terrain* terrain = &(wmTerrainTypeList[index]);

        // NOTE: Uninline.
        wmTerrainTypeSlotInit(terrain);
    }

    compat_strlwr(string);

    pch = string;
    for (int index = 0; index < wmMaxTerrainTypes; index++) {
        Terrain* terrain = &(wmTerrainTypeList[index]);

        pch += strspn(pch, " ");

        size_t endPos = strcspn(pch, ",");
        char end = pch[endPos];
        pch[endPos] = '\0';

        size_t delimeterPos = strcspn(pch, ":");
        char delimeter = pch[delimeterPos];
        pch[delimeterPos] = '\0';

        strncpy(terrain->lookupName, pch, 40);
        terrain->difficulty = atoi(pch + delimeterPos + 1);

        pch[delimeterPos] = delimeter;
        pch[endPos] = end;

        if (end == ',') {
            pch += endPos + 1;
        }
    }

    for (int index = 0; index < wmMaxTerrainTypes; index++) {
        wmParseTerrainRndMaps(config, &(wmTerrainTypeList[index]));
    }

    return 0;
}

// 0x4BE598
static int wmParseTerrainRndMaps(Config* config, Terrain* terrain)
{
    char section[40];
    snprintf(section, sizeof(section), "Random Maps: %s", terrain->lookupName);

    for (;;) {
        char key[40];
        snprintf(key, sizeof(key), "map_%02d", terrain->mapsLength);

        char* string;
        if (!configGetString(config, section, key, &string)) {
            break;
        }

        if (strParseStrFromFunc(&string, &(terrain->maps[terrain->mapsLength]), wmParseFindMapIdxMatch) == -1) {
            return -1;
        }

        terrain->mapsLength++;

        if (terrain->mapsLength >= 20) {
            return -1;
        }
    }

    return 0;
}

// 0x4BE61C
static int wmParseSubTileInfo(TileInfo* tile, int row, int column, char* string)
{
    SubtileInfo* subtile = &(tile->subtiles[column][row]);
    subtile->state = SUBTILE_STATE_UNKNOWN;

    if (strParseStrFromFunc(&string, &(subtile->terrain), wmParseFindTerrainTypeMatch) == -1) {
        return -1;
    }

    if (strParseStrFromList(&string, &(subtile->fill), wmFillStrs, SUBTILE_FILL_COUNT) == -1) {
        return -1;
    }

    for (int index = 0; index < DAY_PART_COUNT; index++) {
        if (strParseStrFromList(&string, &(subtile->encounterChance[index]), wmFreqStrs, ENCOUNTER_FREQUENCY_TYPE_COUNT) == -1) {
            return -1;
        }
    }

    if (strParseStrFromFunc(&string, &(subtile->encounterType), wmParseFindEncounterTypeMatch) == -1) {
        return -1;
    }

    return 0;
}

// 0x4BE6D4
static int wmParseFindEncounterTypeMatch(char* string, int* valuePtr)
{
    // Search all possible slots (vanilla + mod)
    for (int index = 0; index < TOTAL_ENCOUNTER_TABLE_MAX; index++) {
        if (wmFixedEncounterTableList[index].lookupName[0] != '\0' && compat_stricmp(string, wmFixedEncounterTableList[index].lookupName) == 0) {
            *valuePtr = index;
            return 0;
        }
    }

    debugPrint("WorldMap Error: Couldn't find match for Encounter Type: %s", string);
    *valuePtr = -1;
    return -1;
}

// 0x4BE73C
static int wmParseFindTerrainTypeMatch(char* string, int* valuePtr)
{
    for (int index = 0; index < wmMaxTerrainTypes; index++) {
        Terrain* terrain = &(wmTerrainTypeList[index]);
        if (compat_stricmp(string, terrain->lookupName) == 0) {
            *valuePtr = index;
            return 0;
        }
    }

    debugPrint("WorldMap Error: Couldn't find match for Terrain Type!");

    *valuePtr = -1;

    return -1;
}

// 0x4BE7A4
static int wmParseEncounterItemType(char** stringPtr, EncounterItem* encounterItem, int* itemCountPtr, const char* delimeters)
{
    char* string = *stringPtr;

    if (*string == '\0') {
        return -1;
    }

    compat_strlwr(string);

    if (*string == ',') {
        string++;
        *stringPtr += 1;
    }

    string += strspn(string, " ");

    size_t commaPos = strcspn(string, ",");

    char comma = string[commaPos];
    string[commaPos] = '\0';

    size_t delimPos = strcspn(string, delimeters);
    char delim = string[delimPos];
    string[delimPos] = '\0';

    bool found = false;
    if (strcmp(string, "item") == 0) {
        *stringPtr += commaPos + 1;
        found = true;
        wmParseItemType(string + delimPos + 1, encounterItem);
        *itemCountPtr += 1;
    }

    string[delimPos] = delim;
    string[commaPos] = comma;

    return found ? 0 : -1;
}

// 0x4BE888
static int wmParseItemType(char* string, EncounterItem* encounterItem)
{
    while (*string == ' ') {
        string++;
    }

    encounterItem->minimumQuantity = 1;
    encounterItem->maximumQuantity = 1;
    encounterItem->isEquipped = false;

    if (*string == '(') {
        string++;

        encounterItem->minimumQuantity = atoi(string);

        while (isdigit(*string)) {
            string++;
        }

        if (*string == '-') {
            string++;

            encounterItem->maximumQuantity = atoi(string);

            while (isdigit(*string)) {
                string++;
            }
        } else {
            encounterItem->maximumQuantity = encounterItem->minimumQuantity;
        }

        if (*string == ')') {
            string++;
        }
    }

    while (*string == ' ') {
        string++;
    }

    encounterItem->pid = atoi(string);

    while (isdigit(*string)) {
        string++;
    }

    while (*string == ' ') {
        string++;
    }

    if (strstr(string, "{wielded}") != nullptr
        || strstr(string, "(wielded)") != nullptr
        || strstr(string, "{worn}") != nullptr
        || strstr(string, "(worn)") != nullptr) {
        encounterItem->isEquipped = true;
    }

    return 0;
}

// 0x4BE988
static int wmParseConditional(char** stringPtr, const char* a2, EncounterCondition* condition)
{
    while (condition->entriesLength < 3) {
        EncounterConditionEntry* conditionEntry = &(condition->entries[condition->entriesLength]);
        if (wmParseSubConditional(stringPtr, a2, &(conditionEntry->type), &(conditionEntry->conditionalOperator), &(conditionEntry->param), &(conditionEntry->value)) == -1) {
            return -1;
        }

        condition->entriesLength++;

        char* andStatement = strstr(*stringPtr, "and");
        if (andStatement != nullptr) {
            *stringPtr = andStatement + 3;
            condition->logicalOperators[condition->entriesLength - 1] = ENCOUNTER_LOGICAL_OPERATOR_AND;
            continue;
        }

        char* orStatement = strstr(*stringPtr, "or");
        if (orStatement != nullptr) {
            *stringPtr = orStatement + 2;
            condition->logicalOperators[condition->entriesLength - 1] = ENCOUNTER_LOGICAL_OPERATOR_OR;
            continue;
        }

        break;
    }

    return 0;
}

// 0x4BEA24
static int wmParseSubConditional(char** stringPtr, const char* a2, int* typePtr, int* operatorPtr, int* paramPtr, int* valuePtr)
{
    char* string = *stringPtr;

    if (string == nullptr) {
        return -1;
    }

    if (*string == '\0') {
        return -1;
    }

    compat_strlwr(string);

    if (*string == ',') {
        string++;
        *stringPtr = string;
    }

    string += strspn(string, " ");

    size_t commaPos = strcspn(string, ",");

    char comma = string[commaPos];
    string[commaPos] = '\0';

    size_t parenPos = strcspn(string, "(");
    char paren = string[parenPos];
    string[parenPos] = '\0';

    bool found = false;
    if (strstr(string, a2) == string) {
        found = true;
    }

    string[parenPos] = paren;
    string[commaPos] = comma;

    if (!found) {
        return -1;
    }

    string += parenPos + 1;

    char* pch;
    if (strstr(string, "rand(") == string) {
        string += 5;
        *typePtr = ENCOUNTER_CONDITION_TYPE_RANDOM;
        *operatorPtr = ENCOUNTER_CONDITIONAL_OPERATOR_NONE;
        *paramPtr = atoi(string);

        pch = strstr(string, ")");
        if (pch != nullptr) {
            string = pch + 1;
        }

        pch = strstr(string, ")");
        if (pch != nullptr) {
            string = pch + 1;
        }

        pch = strstr(string, ",");
        if (pch != nullptr) {
            string = pch + 1;
        }

        *stringPtr = string;
        return 0;
    } else if (strstr(string, "global(") == string) {
        string += 7;
        *typePtr = ENCOUNTER_CONDITION_TYPE_GLOBAL;
        *paramPtr = atoi(string);

        pch = strstr(string, ")");
        if (pch != nullptr) {
            string = pch + 1;
        }

        while (*string == ' ') {
            string++;
        }

        if (wmParseConditionalEval(&string, operatorPtr) != -1) {
            *valuePtr = atoi(string);

            pch = strstr(string, ")");
            if (pch != nullptr) {
                string = pch + 1;
            }

            pch = strstr(string, ",");
            if (pch != nullptr) {
                string = pch + 1;
            }
            *stringPtr = string;
            return 0;
        }
    } else if (strstr(string, "player(level)") == string) {
        string += 13;
        *typePtr = ENCOUNTER_CONDITION_TYPE_PLAYER;

        while (*string == ' ') {
            string++;
        }

        if (wmParseConditionalEval(&string, operatorPtr) != -1) {
            *valuePtr = atoi(string);

            pch = strstr(string, ")");
            if (pch != nullptr) {
                string = pch + 1;
            }

            pch = strstr(string, ",");
            if (pch != nullptr) {
                string = pch + 1;
            }
            *stringPtr = string;
            return 0;
        }
    } else if (strstr(string, "days_played") == string) {
        string += 11;
        *typePtr = ENCOUNTER_CONDITION_TYPE_DAYS_PLAYED;

        while (*string == ' ') {
            string++;
        }

        if (wmParseConditionalEval(&string, operatorPtr) != -1) {
            *valuePtr = atoi(string);

            pch = strstr(string, ")");
            if (pch != nullptr) {
                string = pch + 1;
            }

            pch = strstr(string, ",");
            if (pch != nullptr) {
                string = pch + 1;
            }
            *stringPtr = string;
            return 0;
        }
    } else if (strstr(string, "time_of_day") == string) {
        string += 11;
        *typePtr = ENCOUNTER_CONDITION_TYPE_TIME_OF_DAY;

        while (*string == ' ') {
            string++;
        }

        if (wmParseConditionalEval(&string, operatorPtr) != -1) {
            *valuePtr = atoi(string);

            pch = strstr(string, ")");
            if (pch != nullptr) {
                string = pch + 1;
            }

            pch = strstr(string, ",");
            if (pch != nullptr) {
                string = pch + 1;
            }
            *stringPtr = string;
            return 0;
        }
    } else if (strstr(string, "enctr(num_critters)") == string) {
        string += 19;
        *typePtr = ENCOUNTER_CONDITION_TYPE_NUMBER_OF_CRITTERS;

        while (*string == ' ') {
            string++;
        }

        if (wmParseConditionalEval(&string, operatorPtr) != -1) {
            *valuePtr = atoi(string);

            pch = strstr(string, ")");
            if (pch != nullptr) {
                string = pch + 1;
            }

            pch = strstr(string, ",");
            if (pch != nullptr) {
                string = pch + 1;
            }
            *stringPtr = string;
            return 0;
        }
    } else {
        *stringPtr = string;
        return 0;
    }

    return -1;
}

// 0x4BEEBC
static int wmParseConditionalEval(char** stringPtr, int* conditionalOperatorPtr)
{
    char* string = *stringPtr;

    *conditionalOperatorPtr = ENCOUNTER_CONDITIONAL_OPERATOR_NONE;

    int index;
    for (index = 0; index < ENCOUNTER_CONDITIONAL_OPERATOR_COUNT; index++) {
        if (strstr(string, wmConditionalOpStrs[index]) == string) {
            break;
        }
    }

    if (index == ENCOUNTER_CONDITIONAL_OPERATOR_COUNT) {
        return -1;
    }

    *conditionalOperatorPtr = index;

    string += strlen(wmConditionalOpStrs[index]);
    while (*string == ' ') {
        string++;
    }

    *stringPtr = string;

    return 0;
}

// NOTE: Inlined.
//
// 0x4BEF1C
static int wmAreaSlotInit(CityInfo* area)
{
    area->name[0] = '\0';
    area->areaId = -1;
    area->x = 0;
    area->y = 0;
    area->size = CITY_SIZE_LARGE;
    area->state = CITY_STATE_UNKNOWN;
    area->lockState = LOCK_STATE_UNLOCKED;
    area->visitedState = 0;
    area->mapFid = -1;
    area->labelFid = -1;
    area->labelSrcY = 0;
    area->entrancesLength = 0;
    area->firstEntranceOffset = -1;

    return 0;
}

// Generate a unique namespace for each area mod file
static uint32_t wmAreaGetModNamespace(const char* filename)
{
    // Use the filename itself to create a unique namespace
    char baseName[COMPAT_MAX_PATH];
    const char* lastSlash = strrchr(filename, DIR_SEPARATOR);
    const char* nameStart = lastSlash ? lastSlash + 1 : filename;

    // Remove extension if present
    strncpy(baseName, nameStart, sizeof(baseName) - 1);
    baseName[sizeof(baseName) - 1] = '\0';

    char* dot = strrchr(baseName, '.');
    if (dot) *dot = '\0';

    return fission_hash_string_ci(baseName);
}

// Calculate consistent slot for an area within a mod namespace
static uint16_t wmAreaCalculateModSlot(const char* areaName, uint32_t modNamespace, int areaIndexInMod)
{
    // Combine mod namespace with area-specific information for consistent hashing
    char combinedKey[256];
    snprintf(combinedKey, sizeof(combinedKey), "%s|%u|%d", areaName, modNamespace, areaIndexInMod);

    uint32_t hash = fission_hash_string_ci(combinedKey);

    // Map to mod range with good distribution
    uint16_t slot = MOD_AREA_START + (hash % (MOD_AREA_MAX - MOD_AREA_START));

    return slot;
}

// Initialize a new area from config
static void wmAreaInitFromConfig(CityInfo* city, Config* config, const char* section, int areaId)
{
    char* str;
    int num;

    // Initialize the slot
    wmAreaSlotInit(city);
    city->areaId = areaId;

    // Required field: area_name
    if (!configGetString(config, section, "area_name", &str)) {
        debugPrint("\nwmAreaInitFromConfig: ERROR: Missing area_name in section %s", section);
        return;
    }
    strncpy(city->name, str, 40);

    // Required field: world_pos
    if (!configGetString(config, section, "world_pos", &str)) {
        debugPrint("\nwmAreaInitFromConfig: ERROR: Missing world_pos in section %s", section);
        return;
    }
    if (strParseInt(&str, &(city->x)) == -1) return;
    if (strParseInt(&str, &(city->y)) == -1) return;

    // Required field: start_state
    if (!configGetString(config, section, "start_state", &str)) {
        debugPrint("\nwmAreaInitFromConfig: ERROR: Missing start_state in section %s", section);
        return;
    }
    if (strParseStrFromList(&str, &(city->state), wmStateStrs, 2) == -1) return;

    // Required field: size
    if (!configGetString(config, section, "size", &str)) {
        debugPrint("\nwmAreaInitFromConfig: ERROR: Missing size in section %s", section);
        return;
    }
    if (strParseStrFromList(&str, &(city->size), wmAreaSizeStrs, 3) == -1) return;

    // Optional field: townmap_art_idx
    if (configGetInt(config, section, "townmap_art_idx", &num)) {
        if (num != -1) {
            num = artGetFidWithVariant(OBJ_TYPE_INTERFACE, num, gameIsWidescreen());
        }
        city->mapFid = num;
    }

    // Optional field: townmap_label_art_idx
    // Locations without townmap_label_art_idx use generated labels.
    city->labelFid = -1;
    if (configGetInt(config, section, "townmap_label_art_idx", &num)) {
        if (num != -1) {
            num = buildFid(OBJ_TYPE_INTERFACE, num, 0, 0, 0);
        }
        city->labelFid = num;
    }

    debugPrint("[WM] %s labelFid=%d", city->name, city->labelFid);

    configGetInt(config, section, "label_art_y", &city->labelSrcY);

    // Optional field: lock_state
    if (configGetString(config, section, "lock_state", &str)) {
        if (strParseStrFromList(&str, &(city->lockState), wmStateStrs, 2) == -1) return;
    }

    // Load entrances
    char key[40];
    while (city->entrancesLength < ENTRANCE_LIST_CAPACITY) {
        snprintf(key, sizeof(key), "entrance_%d", city->entrancesLength);
        if (!configGetString(config, section, key, &str)) {
            break;
        }

        EntranceInfo* entrance = &(city->entrances[city->entrancesLength]);
        wmEntranceSlotInit(entrance);

        if (strParseStrFromList(&str, &(entrance->state), wmStateStrs, 2) == -1) return;
        if (strParseInt(&str, &(entrance->x)) == -1) return;
        if (strParseInt(&str, &(entrance->y)) == -1) return;
        if (strParseStrFromFunc(&str, &(entrance->map), &wmParseFindMapIdxMatch) == -1) return;
        if (strParseInt(&str, &(entrance->elevation)) == -1) return;
        if (strParseInt(&str, &(entrance->tile)) == -1) return;
        if (strParseInt(&str, &(entrance->rotation)) == -1) return;

        city->entrancesLength++;
    }
}

// Update existing area with new values from config
static void wmAreaUpdateFromConfig(CityInfo* city, Config* config, const char* section)
{
    char* str;
    int num;

    debugPrint("\nwmAreaUpdateFromConfig: Updating area in section %s", section);

    // Update fields that are present in the mod file

    // Optional field: area_name
    if (configGetString(config, section, "area_name", &str)) {
        strncpy(city->name, str, 40);
        debugPrint("\nwmAreaUpdateFromConfig: Updated area_name to %s", str);
    }

    // Optional field: world_pos
    if (configGetString(config, section, "world_pos", &str)) {
        if (strParseInt(&str, &(city->x)) != -1 && strParseInt(&str, &(city->y)) != -1) {
            debugPrint("\nwmAreaUpdateFromConfig: Updated world_pos to %d,%d", city->x, city->y);
        }
    }

    // Optional field: start_state
    if (configGetString(config, section, "start_state", &str)) {
        if (strParseStrFromList(&str, &(city->state), wmStateStrs, 2) != -1) {
            debugPrint("\nwmAreaUpdateFromConfig: Updated start_state");
        }
    }

    // Optional field: size
    if (configGetString(config, section, "size", &str)) {
        if (strParseStrFromList(&str, &(city->size), wmAreaSizeStrs, 3) != -1) {
            debugPrint("\nwmAreaUpdateFromConfig: Updated size");
        }
    }

    // Optional field: townmap_art_idx
    if (configGetInt(config, section, "townmap_art_idx", &num)) {
        if (num != -1) {
            num = artGetFidWithVariant(OBJ_TYPE_INTERFACE, num, gameIsWidescreen());
        }
        city->mapFid = num;
        debugPrint("\nwmAreaUpdateFromConfig: Updated townmap_art_idx");
    }

    // Optional field: townmap_label_art_idx
    if (configGetInt(config, section, "townmap_label_art_idx", &num)) {
        if (num != -1) {
            num = buildFid(OBJ_TYPE_INTERFACE, num, 0, 0, 0);
        }
        city->labelFid = num;
        debugPrint("\nwmAreaUpdateFromConfig: Updated townmap_label_art_idx");
    }

    configGetInt(config, section, "label_art_y", &city->labelSrcY);

    // Optional field: lock_state
    if (configGetString(config, section, "lock_state", &str)) {
        if (strParseStrFromList(&str, &(city->lockState), wmStateStrs, 2) != -1) {
            debugPrint("\nwmAreaUpdateFromConfig: Updated lock_state");
        }
    }

    // Optional: Update entrances (replace entire list)
    char key[40];
    city->entrancesLength = 0;
    for (int i = 0; i < ENTRANCE_LIST_CAPACITY; i++) {
        snprintf(key, sizeof(key), "entrance_%d", i);
        if (!configGetString(config, section, key, &str)) {
            break;
        }

        EntranceInfo* entrance = &(city->entrances[city->entrancesLength]);
        wmEntranceSlotInit(entrance);

        if (strParseStrFromList(&str, &(entrance->state), wmStateStrs, 2) == -1) break;
        if (strParseInt(&str, &(entrance->x)) == -1) break;
        if (strParseInt(&str, &(entrance->y)) == -1) break;
        if (strParseStrFromFunc(&str, &(entrance->map), &wmParseFindMapIdxMatch) == -1) break;
        if (strParseInt(&str, &(entrance->elevation)) == -1) break;
        if (strParseInt(&str, &(entrance->tile)) == -1) break;
        if (strParseInt(&str, &(entrance->rotation)) == -1) break;

        city->entrancesLength++;
    }
    debugPrint("\nwmAreaUpdateFromConfig: Updated entrances, now %d entrances", city->entrancesLength);
}

// Load base areas sequentially (original behavior)
static int wmAreaLoadBaseFile(const char* filename)
{
    Config cfg;
    if (!configInit(&cfg)) {
        return -1;
    }

    if (!configRead(&cfg, filename, true)) {
        configFree(&cfg);
        debugPrint("\nwmAreaLoadBaseFile: Could not read %s", filename);
        return 0;
    }

    debugPrint("\nwmAreaLoadBaseFile: Loading base areas from %s", filename);

    // Base files load sequentially like original
    for (int areaIdx = 0; areaIdx < BASE_AREA_MAX; areaIdx++) {
        char section[40];
        snprintf(section, sizeof(section), "Area %02d", areaIdx);

        int num;
        if (!configGetInt(&cfg, section, "townmap_art_idx", &num)) {
            break; // No more areas
        }

        CityInfo* city = &wmAreaInfoList[areaIdx];
        wmAreaInitFromConfig(city, &cfg, section, areaIdx);

        debugPrint("\nwmAreaLoadBaseFile: Loaded base area %02d: %s", areaIdx, city->name);
    }

    configFree(&cfg);
    return 0;
}

// Load mod area files
static int wmAreaLoadModFile(const char* filename)
{
    Config config;
    if (!configInit(&config)) {
        return -1;
    }

    if (!configRead(&config, filename, true)) {
        configFree(&config);
        return 0;
    }

    // Extract mod name from filename (city_xxx.txt -> xxx)
    const char* base_filename = strrchr(filename, DIR_SEPARATOR);
    if (!base_filename)
        base_filename = filename;
    else
        base_filename++;

    char mod_name[64] = { 0 };
    const char* prefix = "city_";
    const char* suffix = ".txt";

    if (strncmp(base_filename, prefix, strlen(prefix)) == 0) {
        size_t filename_len = strlen(base_filename);
        size_t mod_name_len = filename_len - strlen(prefix) - strlen(suffix);

        if (mod_name_len > 0 && mod_name_len < sizeof(mod_name)) {
            strncpy(mod_name, base_filename + strlen(prefix), mod_name_len);
            mod_name[mod_name_len] = '\0';
        }
    }

    uint32_t modNamespace = wmAreaGetModNamespace(filename);

    int areasLoaded = 0;
    int areasOverridden = 0;
    int areaIndexInThisMod = 0;
    int currentOffset = 0; // global offset for entrances in this mod

    // Process all sections in the mod file
    for (int sectionIdx = 0; sectionIdx < 1000; sectionIdx++) {
        char section[40];
        bool found = false;
        char* areaNameStr = nullptr;

        // Try "Area 00" format (2-digit)
        snprintf(section, sizeof(section), "Area %02d", sectionIdx);
        if (configGetString(&config, section, "area_name", &areaNameStr)) {
            found = true;
        } else {
            // Try "Area 0" format (no leading zeros)
            snprintf(section, sizeof(section), "Area %d", sectionIdx);
            if (configGetString(&config, section, "area_name", &areaNameStr)) {
                found = true;
            }
        }

        if (!found) {
            continue;
        }

        // Check if this overrides a base area by area_name
        bool overrodeBase = false;
        for (int i = 0; i < BASE_AREA_MAX; i++) {
            if (wmAreaInfoList[i].name[0] != '\0' && strcmp(wmAreaInfoList[i].name, areaNameStr) == 0) {
                strncpy(gBaseAreaOverrides[i], filename, COMPAT_MAX_PATH - 1);
                gBaseAreaOverrides[i][COMPAT_MAX_PATH - 1] = '\0';

                wmAreaUpdateFromConfig(&wmAreaInfoList[i], &config, section);
                overrodeBase = true;
                areasOverridden++;
                // Overridden base area: set offset to -1 (unused)
                wmAreaInfoList[i].firstEntranceOffset = -1;
                break;
            }
        }

        if (overrodeBase) {
            areaIndexInThisMod++;
            continue;
        }

        // Calculate consistent slot for this mod area
        uint16_t targetSlot = wmAreaCalculateModSlot(areaNameStr, modNamespace, areaIndexInThisMod);

        // Check for slot collisions with different areas
        if (wmAreaInfoList[targetSlot].name[0] != '\0' && strcmp(wmAreaInfoList[targetSlot].name, areaNameStr) != 0) {
            char errorMsg[512];
            snprintf(errorMsg, sizeof(errorMsg),
                "AREA SLOT COLLISION DETECTED!\n\n"
                "Mod file: %s\n"
                "New area: %s\n"
                "Target slot: %d\n"
                "Existing area: %s\n\n"
                "To resolve: Rename your mod file to change its namespace.",
                filename, areaNameStr, targetSlot, wmAreaInfoList[targetSlot].name);
            showMesageBox(errorMsg);
            areaIndexInThisMod++;
            continue;
        }

        // Initialize the area
        CityInfo* city = &wmAreaInfoList[targetSlot];
        bool isNewSlot = (city->name[0] == '\0');

        if (isNewSlot) {
            wmAreaSlotInit(city);
            city->state = CITY_STATE_KNOWN;
            city->visitedState = 0;
            wmAreaInitFromConfig(city, &config, section, targetSlot);
        } else {
            wmAreaUpdateFromConfig(city, &config, section);
        }

        if (isNewSlot) {
            city->firstEntranceOffset = currentOffset;
            currentOffset += city->entrancesLength;
        }

        gModAreaIndex[targetSlot] = areaIndexInThisMod;

        // Compute the final message ID for this area (used by scripts)
        uint32_t areaBaseId = generate_mod_block_base_id(MOD_BLOCK_AREA, mod_name, "areas");
        if (areaBaseId != 0) {
            wmAreaInfoList[targetSlot].areaId = areaBaseId + areaIndexInThisMod;
        }

        // Store mod name
        strncpy(gAreaModNames[targetSlot], mod_name, sizeof(gAreaModNames[targetSlot]) - 1);
        gAreaModNames[targetSlot][sizeof(gAreaModNames[targetSlot]) - 1] = '\0';

        areasLoaded++;
        areaIndexInThisMod++;
    }

    configFree(&config);
    return 0;
}

// Load additional area files (city_*.txt) after base city.txt
static void wmAreaLoadModFiles()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%ccity_*.txt", DIR_SEPARATOR);

    char** foundModFiles = nullptr;
    int modFileCount = fileNameListInitInLoadOrder(searchPattern, &foundModFiles);

    if (modFileCount > 0) {
        for (int i = 0; i < modFileCount; i++) {
            char fullPath[COMPAT_MAX_PATH];
            snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, foundModFiles[i]);
            wmAreaLoadModFile(fullPath);
        }
        fileNameListFree(&foundModFiles, 0);
    }
}

// Generate debug area_list.txt file
static void wmGenerateAreaListDebug()
{
    char debugPath[COMPAT_MAX_PATH];
    snprintf(debugPath, sizeof(debugPath), "./data%clists%carea_list.txt", DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* debugStream = compat_fopen(debugPath, "wt");
    if (debugStream == nullptr) {
        debugPrint("\nwmGenerateAreaListDebug: Could not create area_list.txt");
        return;
    }

    // Build dynamic header with actual slot ranges
    char header[2048];
    snprintf(header, sizeof(header),
        "==============================================================================\n"
        "                         FISSION - WORLD AREA REPORT\n"
        "==============================================================================\n"
        "This report shows how world areas are loaded - essential for mod debugging and\n"
        "finding area IDs for mod development.\n\n"

        "Key Features:\n"
        "- Base areas: Protected in lower slots (0-%d)\n"
        "- Mod areas: Your content in slots %d-%d via deterministic hashing\n"
        "- Base areas can be overridden by mods (replacing the original area)\n"
        "- For mod areas, the Slot (array index) and Area ID (script value) are DIFFERENT.\n"
        "- ALWAYS use the Area ID in scripts (wmAreaIsKnown, wmGetAreaName, etc.)\n\n"

        "Slot Ranges:\n"
        "  Base: 0-%d\n"
        "  Mods: %d-%d\n\n"

        "Usage Notes:\n"
        "- Use Area IDs (not Slots) when referencing areas in scripts\n"
        "- Area positions are STABLE between game sessions\n"
        "- Mod area positions use mod filename + area name hash for consistency\n"
        "- The Area ID for mod areas is a message ID in range 0x8000-0xFFFF\n"
        "==============================================================================\n\n",
        BASE_AREA_MAX - 1, // last base slot
        MOD_AREA_START, // first mod slot
        MOD_AREA_MAX - 1, // last mod slot
        BASE_AREA_MAX - 1, // again for the ranges line
        MOD_AREA_START,
        MOD_AREA_MAX - 1);

    fputs(header, debugStream);

    // Write timestamp
    time_t now = time(0);
    struct tm* t = localtime(&now);
    fprintf(debugStream, "Report Generated: %04d-%02d-%02d %02d:%02d:%02d\n\n",
        t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
        t->tm_hour, t->tm_min, t->tm_sec);

    // Gather statistics
    int baseCount = 0, modCount = 0;
    int overriddenBaseCount = 0;
    int duplicateNameCount = 0;
    int maxUsedIndex = 0;

    // Track which area names are duplicates
    bool* isDuplicateName = (bool*)internal_malloc(wmMaxAreaNum * sizeof(bool));
    if (isDuplicateName) {
        memset(isDuplicateName, 0, wmMaxAreaNum * sizeof(bool));
    }

    // First pass: count and mark duplicates
    for (int i = 0; i < wmMaxAreaNum; i++) {
        if (wmAreaInfoList[i].name[0] != '\0') {
            if (i > maxUsedIndex) maxUsedIndex = i;

            if (i < BASE_AREA_MAX) {
                baseCount++;
                if (gBaseAreaOverrides[i][0] != '\0') {
                    overriddenBaseCount++;
                }
            } else {
                modCount++;
            }

            // Check for duplicate area names (only check forward)
            if (isDuplicateName) {
                for (int j = i + 1; j < wmMaxAreaNum; j++) {
                    if (wmAreaInfoList[j].name[0] != '\0' && strcmp(wmAreaInfoList[i].name, wmAreaInfoList[j].name) == 0) {
                        isDuplicateName[i] = true;
                        isDuplicateName[j] = true;
                        duplicateNameCount++;
                    }
                }
            }
        }
    }

    // Summary section in horizontal style
    fprintf(debugStream,
        "Total Areas: %d | Base: %d | Mods: %d\n"
        "Array Size: %d entries (0-%d) | Max Used Index: %d\n",
        baseCount + modCount,
        baseCount,
        modCount,
        wmMaxAreaNum, wmMaxAreaNum - 1,
        maxUsedIndex);

    // Slot ranges line (already in header, but keep for completeness)
    fputs("------------------------------------------------------------\n", debugStream);
    fputs("Slot Ranges:\n", debugStream);
    fprintf(debugStream,
        "  Base: 0-%d\n"
        "  Mods: %d-%d\n",
        BASE_AREA_MAX - 1,
        MOD_AREA_START, MOD_AREA_MAX - 1);
    fputs("------------------------------------------------------------\n", debugStream);

    // Base areas section
    if (baseCount > 0) {
        fputs("BASE AREAS:\n", debugStream);
        for (int i = 0; i < BASE_AREA_MAX; i++) {
            if (wmAreaInfoList[i].name[0] != '\0') {
                const char* overrideMarker = "";
                if (gBaseAreaOverrides[i][0] != '\0') {
                    // Extract just the filename from the override path
                    const char* lastSlash = strrchr(gBaseAreaOverrides[i], DIR_SEPARATOR);
                    const char* modName = lastSlash ? lastSlash + 1 : gBaseAreaOverrides[i];
                    overrideMarker = " [OVERRIDDEN]";
                }
                fprintf(debugStream, "  %5d: %s (%d,%d)%s\n",
                    i,
                    wmAreaInfoList[i].name,
                    wmAreaInfoList[i].x,
                    wmAreaInfoList[i].y,
                    overrideMarker);
            }
        }
        fputs("\n", debugStream);
    }

    // Mod areas section
    if (modCount > 0) {
        fputs("MOD AREAS:\n", debugStream);
        for (int i = MOD_AREA_START; i < wmMaxAreaNum; i++) {
            if (wmAreaInfoList[i].name[0] != '\0') {
                const char* duplicateMarker = "";
                if (isDuplicateName && isDuplicateName[i]) {
                    duplicateMarker = " #";
                }
                fprintf(debugStream, "  %5d: %s (%d,%d)%s\n",
                    i,
                    wmAreaInfoList[i].name,
                    wmAreaInfoList[i].x,
                    wmAreaInfoList[i].y,
                    duplicateMarker);
            }
        }
        fputs("\n", debugStream);
    } else {
        fputs("MOD AREAS:\n", debugStream);
        fputs("  (no mod areas found)\n\n", debugStream);
    }

    // Overridden base areas details (if any)
    if (overriddenBaseCount > 0) {
        fputs("OVERRIDDEN BASE AREAS:\n", debugStream);
        for (int i = 0; i < BASE_AREA_MAX; i++) {
            if (gBaseAreaOverrides[i][0] != '\0') {
                const char* lastSlash = strrchr(gBaseAreaOverrides[i], DIR_SEPARATOR);
                const char* modName = lastSlash ? lastSlash + 1 : gBaseAreaOverrides[i];
                fprintf(debugStream, "  ! %5d: %s -> overridden by %s\n",
                    i, wmAreaInfoList[i].name, modName);
            }
        }
        fputs("\n", debugStream);
    }

    // Duplicate area name details (if any)
    if (duplicateNameCount > 0 && isDuplicateName) {
        fputs("  --- DUPLICATE AREA NAMES ---\n", debugStream);
        // Group duplicates together for clarity
        bool* reported = (bool*)internal_malloc(wmMaxAreaNum * sizeof(bool));
        if (reported) {
            memset(reported, 0, wmMaxAreaNum * sizeof(bool));

            for (int i = MOD_AREA_START; i < wmMaxAreaNum; i++) {
                if (wmAreaInfoList[i].name[0] != '\0' && isDuplicateName[i] && !reported[i]) {
                    // Find all slots with this area name
                    fprintf(debugStream, "  # %s:\n", wmAreaInfoList[i].name);
                    for (int j = i; j < wmMaxAreaNum; j++) {
                        if (wmAreaInfoList[j].name[0] != '\0' && strcmp(wmAreaInfoList[i].name, wmAreaInfoList[j].name) == 0) {
                            fprintf(debugStream, "      Slot %d at (%d,%d)\n",
                                j, wmAreaInfoList[j].x, wmAreaInfoList[j].y);
                            reported[j] = true;
                        }
                    }
                }
            }
            internal_free(reported);
        }
        fputs("\n", debugStream);
    }

    // Area details section
    fputs("AREA DETAILS:\n", debugStream);
    fputs("-------------\n", debugStream);

    for (int i = 0; i < wmMaxAreaNum; i++) {
        if (wmAreaInfoList[i].name[0] != '\0') {
            CityInfo* city = &wmAreaInfoList[i];

            fprintf(debugStream, "Slot %d: %s\n", i, city->name);
            fprintf(debugStream, "  World Position: %d,%d\n", city->x, city->y);
            fprintf(debugStream, "  State: %s, Size: %s\n",
                (city->state == 0) ? "Off" : "On",
                (city->size == 0) ? "Small" : (city->size == 1) ? "Medium"
                                                                : "Large");
            fprintf(debugStream, "  Area ID: %d (use in scripts)\n", city->areaId);
            if (i < BASE_AREA_MAX && gBaseAreaOverrides[i][0] != '\0') {
                const char* lastSlash = strrchr(gBaseAreaOverrides[i], DIR_SEPARATOR);
                const char* modName = lastSlash ? lastSlash + 1 : gBaseAreaOverrides[i];
                fprintf(debugStream, "  (overridden by %s)\n", modName);
            }
            fprintf(debugStream, "  Entrances: %d\n", city->entrancesLength);

            for (int j = 0; j < city->entrancesLength; j++) {
                EntranceInfo* entrance = &city->entrances[j];
                fprintf(debugStream, "    Entrance %d: %s at %d,%d -> map %d\n",
                    j,
                    (entrance->state == 0) ? "Off" : "On",
                    entrance->x, entrance->y,
                    entrance->map);
            }
            fputs("\n", debugStream);
        }
    }

    // Important notes footer
    fputs("=== IMPORTANT NOTES ===\n", debugStream);

    if (duplicateNameCount > 0) {
        fputs("WARNING: Duplicate area names detected!\n", debugStream);
        fputs("This is generally safe but can cause confusion in scripts.\n", debugStream);
        fputs("Consider using unique area names for different locations.\n\n", debugStream);
    }

    if (overriddenBaseCount > 0) {
        fputs("! Base area overrides detected\n", debugStream);
        fputs("  Vanilla areas have been replaced by mod versions\n", debugStream);
        fputs("  This is intentional behavior for area replacements\n\n", debugStream);
    }

    fputs("- Area positions are STABLE - they won't change between game sessions\n", debugStream);
    fputs("- Mod area positions use mod filename + area name hash for consistency\n", debugStream);
    fputs("- Hash collisions trigger popup warnings and skip the conflicting area\n", debugStream);
    fputs("- Reference these exact numbers in your scripts and world travel events\n", debugStream);
    fputs("- Use 'city_*.txt' naming pattern for area mods\n", debugStream);

    // Clean up
    if (isDuplicateName) {
        internal_free(isDuplicateName);
    }

    fclose(debugStream);
    debugPrint("\nwmGenerateAreaListDebug: Generated area_list.txt with %d base, %d mod areas", baseCount, modCount);
}

static void wmWriteEncounterTablesDebug(FILE* debugStream)
{
    // Header
    fprintf(debugStream,
        "==============================================================================\n"
        "1. ENCOUNTER TABLES\n"
        "==============================================================================\n"
        "This section shows all encounter tables loaded from worldmap.txt and worldmap_*.txt\n\n"
        "Slot Ranges:\n"
        "  Vanilla: 0 .. %d\n"
        "  Mod:     %d .. %d\n\n"
        "Indices are stable across game sessions.\n"
        "------------------------------------------------------------------------------\n\n",
        wmVanillaEncounterTableCount - 1,
        MOD_ENCOUNTER_TABLE_START, TOTAL_ENCOUNTER_TABLE_MAX - 1);

    // Count used slots
    int vanillaUsed = 0;
    int modUsed = 0;

    for (int i = 0; i < TOTAL_ENCOUNTER_TABLE_MAX; i++) {
        if (wmFixedEncounterTableList[i].lookupName[0] != '\0') {
            if (i < wmVanillaEncounterTableCount) {
                vanillaUsed++;
            } else {
                modUsed++;
            }
        }
    }

    fprintf(debugStream, "Total Tables: %d (Vanilla: %d, Mod: %d)\n\n",
        vanillaUsed + modUsed, vanillaUsed, modUsed);

    // Table details
    for (int i = 0; i < TOTAL_ENCOUNTER_TABLE_MAX; i++) {
        EncounterTable* table = &wmFixedEncounterTableList[i];

        if (table->lookupName[0] == '\0') {
            continue;
        }

        const char* type = (i < wmVanillaEncounterTableCount)
            ? "Vanilla"
            : "Mod";

        fprintf(debugStream, "Slot %5d [%s]: %s\n",
            i, type, table->lookupName);

        fprintf(debugStream, "  Maps: ");

        if (table->mapsLength == 0) {
            fprintf(debugStream, "(none)");
        } else {
            for (int m = 0; m < table->mapsLength; m++) {
                fprintf(debugStream, "%s ",
                    wmMapInfoList[table->maps[m]].lookupName);
            }
        }

        fprintf(debugStream, "\n  Entries: %d\n", table->entriesLength);

        for (int e = 0; e < table->entriesLength; e++) {
            EncounterTableEntry* entry = &table->entries[e];

            fprintf(debugStream,
                "    Entry %02d: chance=%d, map=%d, scenery=%d, counter=%d, flags=0x%X\n",
                e,
                entry->chance,
                entry->map,
                entry->scenery,
                entry->counter,
                entry->flags);

            if (entry->subEntiesLength > 0) {
                fprintf(debugStream, "      Sub-encounters:\n");

                for (int s = 0; s < entry->subEntiesLength; s++) {
                    EncounterTableSubEntry* sub = &entry->subEntries[s];

                    fprintf(debugStream,
                        "        min=%d, max=%d, encIdx=%d, situation=%d\n",
                        sub->minimumCount,
                        sub->maximumCount,
                        sub->encounterIndex,
                        sub->situation);
                }
            }
        }

        fprintf(debugStream, "\n");
    }

    fprintf(debugStream, "\n");
}

static void wmWriteNamedEncountersDebug(FILE* debugStream)
{
    // Header
    fprintf(debugStream,
        "==============================================================================\n"
        "2. NAMED ENCOUNTERS\n"
        "==============================================================================\n"
        "This section shows all named encounters (Encounter: ...) loaded from worldmap.txt and worldmap_*.txt\n\n"
        "Slot Ranges:\n"
        "  Vanilla: 0 .. %d\n"
        "  Mod:     %d .. %d\n\n"
        "Indices are stable across game sessions.\n"
        "------------------------------------------------------------------------------\n\n",
        wmVanillaEncBaseTypeCount - 1,
        MOD_NAMED_ENCOUNTER_START, TOTAL_NAMED_ENCOUNTER_MAX - 1);

    // Count used slots
    int vanillaUsed = 0;
    int modUsed = 0;

    for (int i = 0; i < TOTAL_NAMED_ENCOUNTER_MAX; i++) {
        if (wmFixedEncBaseTypeList[i].name[0] != '\0') {
            if (i < wmVanillaEncBaseTypeCount) {
                vanillaUsed++;
            } else {
                modUsed++;
            }
        }
    }

    fprintf(debugStream,
        "Total Named Encounters: %d (Vanilla: %d, Mod: %d)\n\n",
        vanillaUsed + modUsed, vanillaUsed, modUsed);

    // Details
    for (int i = 0; i < TOTAL_NAMED_ENCOUNTER_MAX; i++) {
        Encounter* enc = &wmFixedEncBaseTypeList[i];

        if (enc->name[0] == '\0') {
            continue;
        }

        const char* type = (i < wmVanillaEncBaseTypeCount)
            ? "Vanilla"
            : "Mod";

        fprintf(debugStream, "Slot %5d [%s]: %s\n",
            i, type, enc->name);

        fprintf(debugStream,
            "  Formation: %d, Spacing: %d, Distance: %d\n",
            enc->position,
            enc->spacing,
            enc->distance);

        fprintf(debugStream, "  Entries: %d\n", enc->entriesLength);

        for (int e = 0; e < enc->entriesLength; e++) {
            EncounterEntry* entry = &enc->entries[e];

            fprintf(debugStream,
                "    Entry %02d: pid=%d, ratio=%d, flags=0x%X, distance=%d, tile=%d, team=%d, items=%d\n",
                e,
                entry->pid,
                entry->ratio,
                entry->flags,
                entry->distance,
                entry->tile,
                entry->team,
                entry->itemsLength);

            if (entry->itemsLength > 0) {
                fprintf(debugStream, "      Items:\n");

                for (int it = 0; it < entry->itemsLength; it++) {
                    EncounterItem* item = &entry->items[it];

                    fprintf(debugStream,
                        "        pid=%d, qty=%d-%d, equipped=%d\n",
                        item->pid,
                        item->minimumQuantity,
                        item->maximumQuantity,
                        item->isEquipped);
                }
            }
        }

        fprintf(debugStream, "\n");
    }

    fprintf(debugStream, "\n");
}

// Generate the combined worldmap mod data report.
static void wmGenerateWorldmapModsDebug()
{
    char debugPath[COMPAT_MAX_PATH];

    snprintf(debugPath, sizeof(debugPath),
        "./data%clists%cworldmap_list.txt",
        DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* debugStream = compat_fopen(debugPath, "wt");

    if (debugStream == nullptr) {
        debugPrint("\nwmGenerateWorldmapModsDebug: Could not create worldmap_list.txt");
        return;
    }

    // Main report header
    fprintf(debugStream,
        "==============================================================================\n"
        "                    FISSION - WORLDMAP MOD DATA REPORT\n"
        "==============================================================================\n"
        "Combined report of encounter tables, named encounters, and tile overrides.\n"
        "Source files: worldmap.txt and data/worldmap_*.txt\n"
        "==============================================================================\n\n");

    // Section 1: Encounter tables
    wmWriteEncounterTablesDebug(debugStream);

    // Section 2: Named encounters
    wmWriteNamedEncountersDebug(debugStream);

    // Section 3: Tile overrides
    wmWriteTileOverridesDebug(debugStream);

    // Close the report once all sections have been written.
    fclose(debugStream);

    debugPrint("\nwmGenerateWorldmapModsDebug: Generated worldmap_list.txt");
}

// 0x4BEF68
static int wmAreaInit()
{
    // Pre-allocate array for all possible areas
    wmMaxAreaNum = TOTAL_AREA_MAX;
    wmAreaInfoList = (CityInfo*)internal_malloc(sizeof(CityInfo) * wmMaxAreaNum);
    if (wmAreaInfoList == nullptr) {
        showMesageBox("\nwmAreaInit::Error allocating area array!");
        return -1;
    }

    // Initialize all slots as empty
    for (int i = 0; i < wmMaxAreaNum; i++) {
        wmAreaSlotInit(&wmAreaInfoList[i]);
    }

    for (int i = 0; i < MOD_AREA_MAX; i++) {
        gModAreaIndex[i] = -1;
    }

    // Initialize base area override tracking
    memset(gBaseAreaOverrides, 0, sizeof(gBaseAreaOverrides));

    // Initialize the mod names array
    memset(gAreaModNames, 0, sizeof(gAreaModNames));

    if (wmMapInit() == -1) {
        return -1;
    }

    debugPrint("\nwmAreaInit: Pre-allocated %d area slots", wmMaxAreaNum);

    // Load base city.txt into slots 0-199 sequentially
    if (wmAreaLoadBaseFile(GAME_DATA_PATH("city.txt")) == -1) {
        return -1;
    }
    debugPrint("\nwmAreaInit: Base areas loaded");

    // Load mod files with hash-based allocation
    wmAreaLoadModFiles();
    debugPrint("\nwmAreaInit: Mod areas loaded");

    // Generate debug area_list.txt file
    wmGenerateAreaListDebug();

    return 0;
}

// 0x4BF3E0
static int wmParseFindMapIdxMatch(char* string, int* valuePtr)
{
    for (int index = 0; index < wmMaxMapNum; index++) {
        MapInfo* map = &(wmMapInfoList[index]);
        if (compat_stricmp(string, map->lookupName) == 0) {
            *valuePtr = index;
            return 0;
        }
    }

    debugPrint("\nWorldMap Error: Couldn't find match for Map Index!");

    *valuePtr = -1;
    return -1;
}

// NOTE: Inlined.
//
// 0x4BF448
static int wmEntranceSlotInit(EntranceInfo* entrance)
{
    entrance->state = 0;
    entrance->x = 0;
    entrance->y = 0;
    entrance->map = -1;
    entrance->elevation = 0;
    entrance->tile = 0;
    entrance->rotation = 0;

    return 0;
}

// 0x4BF47C
static int wmMapSlotInit(MapInfo* map)
{
    map->lookupName[0] = '\0';
    map->field_28 = -1;
    map->field_2C = -1;
    map->mapFileName[0] = '\0';
    map->music[0] = '\0';
    map->flags = 0x3F;
    map->ambientSoundEffectsLength = 0;
    map->startPointsLength = 0;
    map->overrideScriptIndex = -1; // default: no override
    return 0;
}

// Initialize a new map from config
static void wmMapInitFromConfig(MapInfo* map, Config* config, const char* section)
{
    char* str;
    int num;

    // Required field: map_name
    if (!configGetString(config, section, "map_name", &str)) {
        debugPrint("\nwmMapInitFromConfig: ERROR: Missing map_name in section %s", section);
        return;
    }
    compat_strlwr(str);
    strncpy(map->mapFileName, str, 40);

    if (strlen(map->mapFileName) > 8) {
        char warning[256];
        snprintf(warning, sizeof(warning),
            "WARNING: map_name '%s' is %zu characters (max 8).\n"
            "Save games will not work with this map name.\n"
            "Please shorten the map_name in your config.",
            map->mapFileName, strlen(map->mapFileName));
        showMesageBox(warning);
    }

    // Optional field: music
    if (configGetString(config, section, "music", &str)) {
        strncpy(map->music, str, 40);
    }

    // Optional field: ambient_sfx
    if (configGetString(config, section, "ambient_sfx", &str)) {
        while (str) {
            MapAmbientSoundEffectInfo* sfx = &(map->ambientSoundEffects[map->ambientSoundEffectsLength]);
            if (strParseKeyValue(&str, sfx->name, &(sfx->chance), ":") == -1) {
                return;
            }

            map->ambientSoundEffectsLength++;

            if (*str == '\0') {
                str = nullptr;
            }

            if (map->ambientSoundEffectsLength >= MAP_AMBIENT_SOUND_EFFECTS_CAPACITY) {
                if (str != nullptr) {
                    debugPrint("\nwmMapInitFromConfig: Too many ambient SFX in section %s", section);
                    str = nullptr;
                }
            }
        }
    }

    // Optional field: saved
    if (configGetString(config, section, "saved", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_SAVED, num);
    }

    // Optional field: dead_bodies_age
    if (configGetString(config, section, "dead_bodies_age", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_DEAD_BODIES_AGE, num);
    }

    // Optional field: can_rest_here
    if (configGetString(config, section, "can_rest_here", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_0, num);

        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_1, num);

        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_2, num);
    }

    // Optional field: pipboy_active
    if (configGetString(config, section, "pipboy_active", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        wmSetFlags(&(map->flags), MAP_PIPBOY_ACTIVE, num);
    }

    // SFALL: Pip-boy automaps patch
    if (configGetString(config, section, "automap", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) == -1) {
            return;
        }
        // Note: We need to calculate the map index from the pointer
        int mapIndex = map - wmMapInfoList;
        automapSetDisplayMap(mapIndex, num);
    }

    // Optional field: random_start_point_0
    if (configGetString(config, section, "random_start_point_0", &str)) {
        int rspIndex = 0;
        while (str != nullptr) {
            while (*str != '\0') {
                if (map->startPointsLength >= MAP_STARTING_POINTS_CAPACITY) {
                    break;
                }

                MapStartPointInfo* rsp = &(map->startPoints[map->startPointsLength]);
                wmRStartSlotInit(rsp);

                strParseIntWithKey(&str, "elev", &(rsp->elevation), ":");
                strParseIntWithKey(&str, "tile_num", &(rsp->tile), ":");

                map->startPointsLength++;
            }

            char key[40];
            snprintf(key, sizeof(key), "random_start_point_%1d", ++rspIndex);
            if (!configGetString(config, section, key, &str)) {
                str = nullptr;
            }
        }
    }

    // Optional field: Override for map script
    if (configGetInt(config, section, "map_script", &num)) {
        map->overrideScriptIndex = num;
    }
}

// Update existing map with new values from config
static void wmMapUpdateFromConfig(MapInfo* map, Config* config, const char* section)
{
    char* str;
    int num;

    debugPrint("\nwmMapUpdateFromConfig: Updating map in section %s", section);

    // Optional field: map_name
    if (configGetString(config, section, "map_name", &str)) {
        compat_strlwr(str);
        strncpy(map->mapFileName, str, 40);
        debugPrint("\nwmMapUpdateFromConfig: Updated map_name to %s", str);
    }

    // Optional field: music
    if (configGetString(config, section, "music", &str)) {
        strncpy(map->music, str, 40);
        debugPrint("\nwmMapUpdateFromConfig: Updated music to %s", str);
    }

    // Optional field: ambient_sfx - replace entire list
    if (configGetString(config, section, "ambient_sfx", &str)) {
        map->ambientSoundEffectsLength = 0;
        while (str) {
            MapAmbientSoundEffectInfo* sfx = &(map->ambientSoundEffects[map->ambientSoundEffectsLength]);
            if (strParseKeyValue(&str, sfx->name, &(sfx->chance), ":") == -1) {
                break;
            }

            map->ambientSoundEffectsLength++;

            if (*str == '\0') {
                str = nullptr;
            }

            if (map->ambientSoundEffectsLength >= MAP_AMBIENT_SOUND_EFFECTS_CAPACITY) {
                if (str != nullptr) {
                    debugPrint("\nwmMapUpdateFromConfig: Too many ambient SFX");
                    str = nullptr;
                }
            }
        }
        debugPrint("\nwmMapUpdateFromConfig: Updated ambient_sfx, now %d effects", map->ambientSoundEffectsLength);
    }

    // Optional field: saved
    if (configGetString(config, section, "saved", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_SAVED, num);
            debugPrint("\nwmMapUpdateFromConfig: Updated saved to %s", num ? "Yes" : "No");
        }
    }

    // Optional field: dead_bodies_age
    if (configGetString(config, section, "dead_bodies_age", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_DEAD_BODIES_AGE, num);
            debugPrint("\nwmMapUpdateFromConfig: Updated dead_bodies_age to %s", num ? "Yes" : "No");
        }
    }

    // Optional field: can_rest_here
    if (configGetString(config, section, "can_rest_here", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_0, num);
        }
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_1, num);
        }
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_CAN_REST_ELEVATION_2, num);
        }
        debugPrint("\nwmMapUpdateFromConfig: Updated can_rest_here flags");
    }

    // Optional field: pipboy_active
    if (configGetString(config, section, "pipboy_active", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            wmSetFlags(&(map->flags), MAP_PIPBOY_ACTIVE, num);
            debugPrint("\nwmMapUpdateFromConfig: Updated pipboy_active to %s", num ? "Yes" : "No");
        }
    }

    // SFALL: Pip-boy automaps patch
    if (configGetString(config, section, "automap", &str)) {
        if (strParseStrFromList(&str, &num, wmYesNoStrs, 2) != -1) {
            int mapIndex = map - wmMapInfoList;
            automapSetDisplayMap(mapIndex, num);
            debugPrint("\nwmMapUpdateFromConfig: Updated automap to %s for map %d", num ? "Yes" : "No", mapIndex);
        }
    }

    // Optional field: random_start_point_0 - replace entire list
    if (configGetString(config, section, "random_start_point_0", &str)) {
        map->startPointsLength = 0;
        int rspIndex = 0;
        while (str != nullptr) {
            while (*str != '\0') {
                if (map->startPointsLength >= MAP_STARTING_POINTS_CAPACITY) {
                    break;
                }

                MapStartPointInfo* rsp = &(map->startPoints[map->startPointsLength]);
                wmRStartSlotInit(rsp);

                strParseIntWithKey(&str, "elev", &(rsp->elevation), ":");
                strParseIntWithKey(&str, "tile_num", &(rsp->tile), ":");

                map->startPointsLength++;
            }

            char key[40];
            snprintf(key, sizeof(key), "random_start_point_%1d", ++rspIndex);
            if (!configGetString(config, section, key, &str)) {
                str = nullptr;
            }
        }
        debugPrint("\nwmMapUpdateFromConfig: Updated random_start_point, now %d points", map->startPointsLength);
    }

    // Optional field: Override for map script
    if (configGetInt(config, section, "map_script", &num)) {
        map->overrideScriptIndex = num;
    }
}

// Find a map by lookup_name, return index or -1 if not found
int wmMapFindIndexByLookupName(const char* lookupName)
{
    for (int i = 0; i < wmMaxMapNum; i++) {
        if (wmMapInfoList[i].lookupName[0] != '\0' && compat_stricmp(wmMapInfoList[i].lookupName, lookupName) == 0) {
            return i;
        }
    }
    return -1;
}

// Load base maps sequentially (original behavior)
static int wmMapLoadBaseFile(const char* filename)
{
    Config config;
    if (!configInit(&config)) {
        return -1;
    }

    if (!configRead(&config, filename, true)) {
        configFree(&config);
        debugPrint("\nwmMapLoadBaseFile: Could not read %s", filename);
        return 0;
    }

    debugPrint("\nwmMapLoadBaseFile: Loading base maps from %s", filename);

    // Base files load sequentially like original
    for (int mapIdx = 0; mapIdx < BASE_MAP_MAX; mapIdx++) {
        char section[40];
        snprintf(section, sizeof(section), "Map %03d", mapIdx);

        char* str;
        if (!configGetString(&config, section, "lookup_name", &str)) {
            break; // No more maps
        }

        MapInfo* map = &wmMapInfoList[mapIdx];
        wmMapSlotInit(map);
        strncpy(map->lookupName, str, 40);
        wmMapInitFromConfig(map, &config, section);

        debugPrint("\nwmMapLoadBaseFile: Loaded base map %03d: %s", mapIdx, str);
    }

    configFree(&config);
    return 0;
}

// Load a single map file (base or mod)
static int wmMapLoadSingleFile(const char* filename)
{
    Config config;
    if (!configInit(&config)) {
        return -1;
    }

    if (!configRead(&config, filename, true)) {
        configFree(&config);
        return 0; // File doesn't exist - not an error for mod files
    }

    // Process all map sections in this file
    for (int mapIdx = 0;; mapIdx++) {
        char section[40];
        snprintf(section, sizeof(section), "Map %03d", mapIdx);

        char* str;
        if (!configGetString(&config, section, "lookup_name", &str)) {
            break; // No more maps in this file
        }

        // Check if this map already exists
        int existingIndex = wmMapFindIndexByLookupName(str);
        if (existingIndex >= 0) {
            // Update existing map
            wmMapUpdateFromConfig(&wmMapInfoList[existingIndex], &config, section);
        } else {
            // Add new map - using the existing code pattern from wmMapInit
            wmMaxMapNum++;
            MapInfo* maps = (MapInfo*)internal_realloc(wmMapInfoList, sizeof(*wmMapInfoList) * wmMaxMapNum);
            if (maps == nullptr) {
                showMesageBox("\nwmMapLoadSingleFile::Error loading maps!");
                exit(1);
            }
            wmMapInfoList = maps;

            MapInfo* map = &(wmMapInfoList[wmMaxMapNum - 1]);
            wmMapSlotInit(map);

            // Copy the lookup_name
            strncpy(map->lookupName, str, 40);

            // Initialize the rest of the map from config
            wmMapInitFromConfig(map, &config, section);
        }
    }

    configFree(&config);
    return 0;
}

// Load additional map files (maps_*.txt) after base maps.txt
// Load with hash-based allocation
static void wmMapLoadModFiles()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "data%cmaps_*.txt", DIR_SEPARATOR);

    char** foundModFiles = nullptr;
    int modFileCount = fileNameListInitInLoadOrder(searchPattern, &foundModFiles);

    if (modFileCount > 0) {
        for (int i = 0; i < modFileCount; i++) {
            char fullPath[COMPAT_MAX_PATH];
            snprintf(fullPath, sizeof(fullPath), "data%c%s", DIR_SEPARATOR, foundModFiles[i]);
            wmMapLoadModFile(fullPath);
        }
        fileNameListFree(&foundModFiles, 0);
    }
}

// Mod file loading with consistent allocation
static int wmMapLoadModFile(const char* filename)
{
    Config config;
    if (!configInit(&config)) {
        return -1;
    }

    if (!configRead(&config, filename, true)) {
        configFree(&config);
        return 0;
    }

    uint32_t modNamespace = wmGetModNamespace(filename);

    int mapsLoaded = 0;
    int mapsOverridden = 0;
    int mapIndexInThisMod = 0;

    // Process all sections in the mod file
    for (int sectionIdx = 0; sectionIdx < 1000; sectionIdx++) {
        char section[40];
        bool found = false;
        char* lookupNameStr = nullptr;

        // Try "Map 151" format (no leading zeros)
        snprintf(section, sizeof(section), "Map %d", sectionIdx);
        if (configGetString(&config, section, "lookup_name", &lookupNameStr)) {
            found = true;
        } else {
            // Try "Map 001" format (3-digit with leading zeros)
            snprintf(section, sizeof(section), "Map %03d", sectionIdx);
            if (configGetString(&config, section, "lookup_name", &lookupNameStr)) {
                found = true;
            }
        }

        if (!found) {
            continue;
        }

        // Check if this overrides a base map
        bool overrodeBase = false;
        for (int i = 0; i < BASE_MAP_MAX; i++) {
            if (compat_stricmp(wmMapInfoList[i].lookupName, lookupNameStr) == 0) {
                strncpy(gBaseMapOverrides[i], filename, COMPAT_MAX_PATH - 1);
                gBaseMapOverrides[i][COMPAT_MAX_PATH - 1] = '\0';

                wmMapUpdateFromConfig(&wmMapInfoList[i], &config, section);
                overrodeBase = true;
                mapsOverridden++;
                break;
            }
        }

        if (overrodeBase) {
            mapIndexInThisMod++;
            continue;
        }

        // Reuse an existing mod slot for the same logical map name. This
        // makes later mod definitions replace earlier ones instead of leaving
        // duplicate names for the lookup function to resolve by slot number.
        int existingSlot = -1;
        for (int i = MOD_MAP_START; i < MOD_MAP_MAX; i++) {
            if (wmMapInfoList[i].lookupName[0] != '\0'
                && compat_stricmp(wmMapInfoList[i].lookupName, lookupNameStr) == 0) {
                existingSlot = i;
                break;
            }
        }

        uint16_t targetSlot = existingSlot >= 0
            ? (uint16_t)existingSlot
            : wmCalculateModMapSlot(lookupNameStr, modNamespace, mapIndexInThisMod);

        gModMapNameOffset[targetSlot] = mapIndexInThisMod * 3;

        // Check for slot collisions with different maps
        if (wmMapInfoList[targetSlot].lookupName[0] != '\0'
            && compat_stricmp(wmMapInfoList[targetSlot].lookupName, lookupNameStr) != 0) {

            char errorMsg[512];
            snprintf(errorMsg, sizeof(errorMsg),
                "MAP SLOT COLLISION DETECTED!\n\n"
                "Mod file: %s\n"
                "New map: %s\n"
                "Target slot: %d\n"
                "Existing map: %s\n\n"
                "To resolve: Rename your mod file to change its namespace.",
                filename, lookupNameStr, targetSlot, wmMapInfoList[targetSlot].lookupName);
            showMesageBox(errorMsg);

            mapIndexInThisMod++;
            continue;
        }

        // Initialize a new map, or update an existing logical map in place.
        MapInfo* map = &wmMapInfoList[targetSlot];
        if (map->lookupName[0] == '\0') {
            wmMapSlotInit(map);
            strncpy(map->lookupName, lookupNameStr, sizeof(map->lookupName) - 1);
            map->lookupName[sizeof(map->lookupName) - 1] = '\0';
            wmMapInitFromConfig(map, &config, section);
        } else {
            wmMapUpdateFromConfig(map, &config, section);
        }

        mapsLoaded++;
        mapIndexInThisMod++;
    }

    configFree(&config);
    return 0;
}

// Generate debug maps_list.txt file
static void wmGenerateMapListDebug()
{
    char debugPath[COMPAT_MAX_PATH];
    snprintf(debugPath, sizeof(debugPath), "./data%clists%cmaps_list.txt", DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* debugStream = compat_fopen(debugPath, "wt");
    if (debugStream == nullptr) {
        debugPrint("\nwmGenerateMapListDebug: Could not create maps_list.txt");
        return;
    }

    // Write header
    const char* header = "==============================================================================\n"
                         "                      FISSION - WORLD MAP REPORT\n"
                         "==============================================================================\n"
                         "This report shows how world maps are loaded - essential for mod debugging and\n"
                         "finding map IDs for mod development.\n\n"

                         "Key Features:\n"
                         "- Base maps: Protected in lower slots (0-199)\n"
                         "- Mod maps: Your content in remaining slots (200-4095) via deterministic hashing\n"
                         "- Base maps can be overridden by mods (replacing the original map)\n"
                         "- Hash collisions trigger popup warnings and the map is skipped\n\n"

                         "Usage Notes:\n"
                         "- Use these map indices when referencing maps in:\n"
                         "  * Scripts (call load_map, etc.)\n"
                         "  * Encounter tables\n"
                         "  * World travel events\n"
                         "- Map positions are STABLE between game sessions\n"
                         "- Mod map positions use mod filename + lookup name hash for consistency\n"
                         "==============================================================================\n\n";

    fputs(header, debugStream);

    // Write timestamp
    time_t now = time(0);
    struct tm* t = localtime(&now);
    fprintf(debugStream, "Report Generated: %04d-%02d-%02d %02d:%02d:%02d\n\n",
        t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
        t->tm_hour, t->tm_min, t->tm_sec);

    // Gather statistics
    int baseCount = 0, modCount = 0;
    int overriddenBaseCount = 0;
    int duplicateNameCount = 0;
    int maxUsedIndex = 0;

    // Track which lookup names are duplicates
    bool* isDuplicateLookup = (bool*)internal_malloc(wmMaxMapNum * sizeof(bool));
    if (isDuplicateLookup) {
        memset(isDuplicateLookup, 0, wmMaxMapNum * sizeof(bool));
    }

    // First pass: count and mark duplicates
    for (int i = 0; i < wmMaxMapNum; i++) {
        if (wmMapInfoList[i].lookupName[0] != '\0') {
            if (i > maxUsedIndex) maxUsedIndex = i;

            if (i < BASE_MAP_MAX) {
                baseCount++;
                if (gBaseMapOverrides[i][0] != '\0') {
                    overriddenBaseCount++;
                }
            } else {
                modCount++;
            }

            // Check for duplicate lookup names (only check forward)
            if (isDuplicateLookup) {
                for (int j = i + 1; j < wmMaxMapNum; j++) {
                    if (wmMapInfoList[j].lookupName[0] != '\0' && strcmp(wmMapInfoList[i].lookupName, wmMapInfoList[j].lookupName) == 0) {
                        isDuplicateLookup[i] = true;
                        isDuplicateLookup[j] = true;
                        duplicateNameCount++;
                    }
                }
            }
        }
    }

    // Summary section
    fprintf(debugStream,
        "Total Maps: %d | Base: %d | Mods: %d\n"
        "Array Size: %d entries (0-%d) | Max Used Index: %d\n",
        baseCount + modCount,
        baseCount,
        modCount,
        wmMaxMapNum, wmMaxMapNum - 1,
        maxUsedIndex);

    // Slot ranges
    fputs("------------------------------------------------------------\n", debugStream);
    fputs("Slot Ranges:\n", debugStream);
    fprintf(debugStream,
        "  Base: 0-%d\n"
        "  Mods: %d-%d\n",
        BASE_MAP_MAX - 1,
        MOD_MAP_START, MOD_MAP_MAX - 1);
    fputs("------------------------------------------------------------\n", debugStream);

    // Base maps section
    if (baseCount > 0) {
        fputs("BASE MAPS:\n", debugStream);
        for (int i = 0; i < BASE_MAP_MAX; i++) {
            if (wmMapInfoList[i].lookupName[0] != '\0') {
                const char* overrideMarker = "";
                if (gBaseMapOverrides[i][0] != '\0') {
                    const char* lastSlash = strrchr(gBaseMapOverrides[i], DIR_SEPARATOR);
                    const char* modName = lastSlash ? lastSlash + 1 : gBaseMapOverrides[i];
                    overrideMarker = " [OVERRIDDEN]";
                }
                // Add overrideScriptIndex to output
                fprintf(debugStream, "  %5d: %s (%s)", i, wmMapInfoList[i].lookupName, wmMapInfoList[i].mapFileName);
                if (wmMapInfoList[i].overrideScriptIndex != -1) {
                    fprintf(debugStream, " [override script: %d]", wmMapInfoList[i].overrideScriptIndex);
                }
                fprintf(debugStream, "%s\n", overrideMarker);
            }
        }
        fputs("\n", debugStream);
    }

    // Mod maps section
    if (modCount > 0) {
        fputs("MOD MAPS:\n", debugStream);
        for (int i = MOD_MAP_START; i < wmMaxMapNum; i++) {
            if (wmMapInfoList[i].lookupName[0] != '\0') {
                const char* duplicateMarker = "";
                if (isDuplicateLookup && isDuplicateLookup[i]) {
                    duplicateMarker = " #";
                }
                // Add overrideScriptIndex to output
                fprintf(debugStream, "  %5d: %s (%s)", i, wmMapInfoList[i].lookupName, wmMapInfoList[i].mapFileName);
                if (wmMapInfoList[i].overrideScriptIndex != -1) {
                    fprintf(debugStream, " [override script: %d]", wmMapInfoList[i].overrideScriptIndex);
                }
                fprintf(debugStream, "%s\n", duplicateMarker);
            }
        }
        fputs("\n", debugStream);
    } else {
        fputs("MOD MAPS:\n", debugStream);
        fputs("  (no mod maps found)\n\n", debugStream);
    }

    // Overridden base maps details
    if (overriddenBaseCount > 0) {
        fputs("OVERRIDDEN BASE MAPS:\n", debugStream);
        for (int i = 0; i < BASE_MAP_MAX; i++) {
            if (gBaseMapOverrides[i][0] != '\0') {
                const char* lastSlash = strrchr(gBaseMapOverrides[i], DIR_SEPARATOR);
                const char* modName = lastSlash ? lastSlash + 1 : gBaseMapOverrides[i];
                fprintf(debugStream, "  ! %5d: %s -> overridden by %s\n",
                    i, wmMapInfoList[i].lookupName, modName);
            }
        }
        fputs("\n", debugStream);
    }

    // Duplicate lookup name details
    if (duplicateNameCount > 0 && isDuplicateLookup) {
        fputs("  --- DUPLICATE LOOKUP NAMES ---\n", debugStream);
        bool* reported = (bool*)internal_malloc(wmMaxMapNum * sizeof(bool));
        if (reported) {
            memset(reported, 0, wmMaxMapNum * sizeof(bool));

            for (int i = MOD_MAP_START; i < wmMaxMapNum; i++) {
                if (wmMapInfoList[i].lookupName[0] != '\0' && isDuplicateLookup[i] && !reported[i]) {
                    fprintf(debugStream, "  # %s:\n", wmMapInfoList[i].lookupName);
                    for (int j = i; j < wmMaxMapNum; j++) {
                        if (wmMapInfoList[j].lookupName[0] != '\0' && strcmp(wmMapInfoList[i].lookupName, wmMapInfoList[j].lookupName) == 0) {
                            fprintf(debugStream, "      Slot %d: %s\n", j, wmMapInfoList[j].mapFileName);
                            reported[j] = true;
                        }
                    }
                }
            }
            internal_free(reported);
        }
        fputs("\n", debugStream);
    }

    // Important notes footer
    fputs("=== IMPORTANT NOTES ===\n", debugStream);

    if (duplicateNameCount > 0) {
        fputs("WARNING: Duplicate map lookup names detected!\n", debugStream);
        fputs("This is generally safe but can cause confusion in scripts.\n", debugStream);
        fputs("Consider using unique lookup names for different maps.\n\n", debugStream);
    }

    if (overriddenBaseCount > 0) {
        fputs("! Base map overrides detected\n", debugStream);
        fputs("  Vanilla maps have been replaced by mod versions\n", debugStream);
        fputs("  This is intentional behavior for map replacements\n\n", debugStream);
    }

    fputs("- Map positions are STABLE - they won't change between game sessions\n", debugStream);
    fputs("- Mod map positions use mod filename + lookup name hash for consistency\n", debugStream);
    fputs("- Hash collisions show popup warnings and skip the conflicting map\n", debugStream);
    fputs("- Reference these exact numbers in your scripts and encounter tables\n", debugStream);

    if (isDuplicateLookup) {
        internal_free(isDuplicateLookup);
    }

    fclose(debugStream);
    debugPrint("\nwmGenerateMapListDebug: Generated maps_list.txt with %d base, %d mod maps", baseCount, modCount);
}

// 0x4BF4BC
static int wmMapInit()
{
    // Pre-allocate array for all possible maps
    wmMaxMapNum = TOTAL_MAP_MAX;
    wmMapInfoList = (MapInfo*)internal_malloc(sizeof(*wmMapInfoList) * wmMaxMapNum);
    if (wmMapInfoList == nullptr) {
        showMesageBox("\nwmMapInit::Error allocating map array!");
        return -1;
    }

    // Initialize all slots as empty
    for (int i = 0; i < wmMaxMapNum; i++) {
        wmMapSlotInit(&wmMapInfoList[i]);
    }

    for (int i = 0; i < MOD_MAP_MAX; i++) {
        gModMapNameOffset[i] = -1;
    }

    // Initialize base map override tracking
    memset(gBaseMapOverrides, 0, sizeof(gBaseMapOverrides));

    debugPrint("\nwmMapInit: Pre-allocated %d map slots", wmMaxMapNum);

    // Load base maps.txt into slots 0-199 sequentially
    if (wmMapLoadBaseFile(GAME_DATA_PATH("maps.txt")) == -1) {
        return -1;
    }

    debugPrint("\nwmMapInit: Base maps loaded");

    // Load mod files with hash-based allocation
    wmMapLoadModFiles();

    debugPrint("\nwmMapInit: Mod maps loaded");

    // Check if we should write default offsets
    int writeOffsets = 0;
    if (configGetInt(&gGameConfig, "debug", "write_offsets", &writeOffsets) && writeOffsets) {
        worldmapWriteDefaultOffsetsToConfig(false, &gWorldmapOffsets640);
        worldmapWriteDefaultOffsetsToConfig(true, &gWorldmapOffsets800);
        configSetInt(&gGameConfig, "debug", "write_offsets", 0);
        gameConfigSave();
    }

    // Determine screen mode and load offsets
    worldmapLoadOffsetsFromConfig(&gOffsets, gameIsWidescreen());

    // Generate debug maps_list.txt file
    wmGenerateMapListDebug();

    return 0;
}

// NOTE: Inlined.
//
// 0x4BF954
static int wmRStartSlotInit(MapStartPointInfo* rsp)
{
    rsp->elevation = 0;
    rsp->tile = -1;
    rsp->rotation = -1;

    return 0;
}

// 0x4BF96C
int wmMapMaxCount()
{
    return wmMaxMapNum;
}

// 0x4BF974
int wmMapIdxToName(int mapIdx, char* dest, size_t size)
{
    if (mapIdx == -1 || mapIdx > wmMaxMapNum) {
        dest[0] = '\0';
        return -1;
    }

    snprintf(dest, size, "%s.MAP", wmMapInfoList[mapIdx].mapFileName);
    return 0;
}

// 0x4BF9BC
int wmMapMatchNameToIdx(char* name)
{
    compat_strlwr(name);

    char* pch = name;
    while (*pch != '\0' && *pch != '.') {
        pch++;
    }

    bool truncated = false;
    if (*pch != '\0') {
        *pch = '\0';
        truncated = true;
    }

    int map = -1;

    for (int index = 0; index < wmMaxMapNum; index++) {
        if (strcmp(wmMapInfoList[index].mapFileName, name) == 0) {
            map = index;
            break;
        }
    }

    if (truncated) {
        *pch = '.';
    }

    return map;
}

// 0x4BFA44
bool wmMapIdxIsSaveable(int mapIdx)
{
    return (wmMapInfoList[mapIdx].flags & MAP_SAVED) != 0;
}

// 0x4BFA64
bool wmMapIsSaveable()
{
    return (wmMapInfoList[gMapHeader.index].flags & MAP_SAVED) != 0;
}

// 0x4BFA90
bool wmMapDeadBodiesAge()
{
    return (wmMapInfoList[gMapHeader.index].flags & MAP_DEAD_BODIES_AGE) != 0;
}

// 0x4BFABC
bool wmMapCanRestHere(int elevation)
{
    int flags[3];

    // NOTE: I'm not sure why they're copied.
    memcpy(flags, _can_rest_here, sizeof(flags));

    MapInfo* map = &(wmMapInfoList[gMapHeader.index]);

    return (map->flags & flags[elevation]) != 0;
}

// 0x4BFAFC
bool wmMapPipboyActive()
{
    return IS_FALLOUT_1() || gameMovieIsSeen(gMovieVsuit);
}

// 0x4BFB08
int wmMapMarkVisited(int mapIdx)
{
    if (mapIdx < 0 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    MapInfo* map = &(wmMapInfoList[mapIdx]);
    if ((map->flags & MAP_SAVED) == 0) {
        return 0;
    }

    int areaIdx;
    if (wmMatchAreaContainingMapIdx(mapIdx, &areaIdx) == -1) {
        return -1;
    }

    // NOTE: Uninline.
    wmAreaMarkVisited(areaIdx);

    return 0;
}

// 0x4BFB64
static int wmMatchEntranceFromMap(int areaIdx, int mapIdx, int* entranceIdxPtr)
{
    CityInfo* city = &(wmAreaInfoList[areaIdx]);

    for (int entranceIdx = 0; entranceIdx < city->entrancesLength; entranceIdx++) {
        EntranceInfo* entrance = &(city->entrances[entranceIdx]);

        if (mapIdx == entrance->map) {
            *entranceIdxPtr = entranceIdx;
            return 0;
        }
    }

    *entranceIdxPtr = -1;
    return -1;
}

// 0x4BFBE8
static int wmMatchEntranceElevFromMap(int areaIdx, int mapIdx, int elevation, int* entranceIdxPtr)
{
    CityInfo* city = &(wmAreaInfoList[areaIdx]);

    for (int entranceIdx = 0; entranceIdx < city->entrancesLength; entranceIdx++) {
        EntranceInfo* entrance = &(city->entrances[entranceIdx]);
        if (entrance->map == mapIdx) {
            if (elevation == -1 || entrance->elevation == -1 || elevation == entrance->elevation) {
                *entranceIdxPtr = entranceIdx;
                return 0;
            }
        }
    }

    *entranceIdxPtr = -1;
    return -1;
}

// 0x4BFC7C
static int wmMatchAreaFromMap(int mapIdx, int* areaIdxPtr)
{
    for (int areaIdx = 0; areaIdx < wmMaxAreaNum; areaIdx++) {
        CityInfo* city = &(wmAreaInfoList[areaIdx]);

        for (int entranceIdx = 0; entranceIdx < city->entrancesLength; entranceIdx++) {
            EntranceInfo* entrance = &(city->entrances[entranceIdx]);
            if (mapIdx == entrance->map) {
                *areaIdxPtr = areaIdx;
                return 0;
            }
        }
    }

    *areaIdxPtr = -1;
    return -1;
}

// Mark map entrance.
//
// 0x4BFD50
int wmMapMarkMapEntranceState(int mapIdx, int elevation, int state)
{
    if (mapIdx < 0 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    MapInfo* map = &(wmMapInfoList[mapIdx]);
    if ((map->flags & MAP_SAVED) == 0) {
        return -1;
    }

    int areaIdx;
    if (wmMatchAreaContainingMapIdx(mapIdx, &areaIdx) == -1) {
        return -1;
    }

    int entranceIdx;
    if (wmMatchEntranceElevFromMap(areaIdx, mapIdx, elevation, &entranceIdx) == -1) {
        return -1;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    EntranceInfo* entrance = &(city->entrances[entranceIdx]);
    entrance->state = state;

    return 0;
}

// F1 ENDGAME
// Returns the map index to load instead of [mapIdx] when the current area
// has been destroyed by its endgame event, or [mapIdx] unchanged if no
// substitution applies.
//
// Mirrors LoadTownMap from Fallout 1 CE:
//   - GVAR_MASTER_BLOWN fires CHILDEAD for the Cathedral
//   - GVAR_VATS_BLOWN fires MBDEAD for the Military Base
//
// F1 CE has no Brotherhood equivalent; BRODEAD.MAP is present in F1's
// maps.txt but nothing in vanilla routes to it. I think..
//
// When a substitution occurs and the location pointers are non-null, they
// are rewritten to the dead map's first start point, because the original
// entrance coordinates belong to the pre-destruction layout and may not
// exist in the dead map.
//
// Area indices are F1's TOWN_* order, which the F1 conversion preserves
// in city.txt - see f1CityXgvar above for the authoritative list.
static int wmF1ApplyDestroyedMapOverride(int areaIdx, int mapIdx,
    int* elevationPtr, int* tilePtr, int* rotationPtr)
{
    if (!IS_FALLOUT_1() || mapIdx < 0) {
        return mapIdx;
    }

    const int F1_AREA_MILITARY_BASE = 8;
    const int F1_AREA_CATHEDRAL = 11;

    const char* deadName = nullptr;
    if (areaIdx == F1_AREA_CATHEDRAL
        && gameGetGlobalVar(F1_GVAR_MASTER_BLOWN) != 0) {
        deadName = "childead";
    } else if (areaIdx == F1_AREA_MILITARY_BASE
        && gameGetGlobalVar(F1_GVAR_VATS_BLOWN) != 0) {
        deadName = "mbdead";
    }

    if (deadName == nullptr) {
        return mapIdx;
    }

    char nameBuf[16];
    snprintf(nameBuf, sizeof(nameBuf), "%s.MAP", deadName);
    int deadIdx = wmMapMatchNameToIdx(nameBuf);
    if (deadIdx == -1 || deadIdx == mapIdx) {
        // Dead map missing or already current; leave the load alone.
        // This can happen on a modded maps.txt that drops the dead map.
        return mapIdx;
    }

    debugPrint("\n>>> wmF1ApplyDestroyedMapOverride: area %d map %d -> %s (map %d)",
        areaIdx, mapIdx, nameBuf, deadIdx);

    if (elevationPtr != nullptr && tilePtr != nullptr && rotationPtr != nullptr) {
        MapInfo* deadMap = &wmMapInfoList[deadIdx];
        if (deadMap->startPointsLength > 0) {
            MapStartPointInfo* sp = &deadMap->startPoints[0];
            *elevationPtr = sp->elevation;
            *tilePtr = sp->tile;
            *rotationPtr = sp->rotation;
        } else {
            *elevationPtr = -1;
            *tilePtr = -1;
            *rotationPtr = -1;
        }
    }

    return deadIdx;
}

// F1's town-discovery model. Each of F1's towns is revealed when
// its GVAR is set to 1 by a script. F2's discovery model is proximity-based
// and reads a different set of globals, so we sync from F1's globals here.
//
// Vault 13 (index 0) is always known - F1's init_world_map() hardcodes
// this, and no script ever needs to reveal it.
//
// Called on every worldmap entry so scripts that fire between visits take
// effect immediately.
static void wmUpdateF1TownDiscovery()
{
    if (!IS_FALLOUT_1()) return;

    for (int city = 0; city < 12 && city < wmMaxAreaNum; city++) {
        CityInfo* info = &wmAreaInfoList[city];

        bool shouldBeKnown = false;

        if (city == 0) {
            shouldBeKnown = true; // Vault 13 always known
        } else if (gameGetGlobalVar(f1CityXgvar[city]) == 1) {
            shouldBeKnown = true;
        }

        if (shouldBeKnown && info->visitedState == 0) {
            // Sets visitedState = 1, marks the tile KNOWN, and clears the
            // surrounding fog radius - matching F1's "town revealed" state.
            wmAreaMarkVisitedState(city, 1);
        }
    }
}

// 0x4BFE0C
void wmWorldMap()
{
    wmWorldMapFunc(0);
}

// 0x4BFE10
static int wmWorldMapFunc(int a1)
{
    ScopedGameMode gm(GameMode::kWorldmap);

    // Clear stale encounter state. Without this, returning to the
    // worldmap after an encounterand clicking the marker on empty
    // terrain when using Fallout 1 would reload the previous encounter's critters
    // (F2's marker click path hardcodes map 0, whose script re-runs
    // wmSetupRandomEncounter against leftover state from the last encounter).
    wmGenData.encounterMapId = -1;
    wmGenData.encounterTableId = -1;
    wmGenData.encounterEntryId = -1;
    wmGenData.encounterIconIsVisible = false;

    wmFadeOut();

    restoreUserAspectPreference();
    if (gameIsWidescreen()) {
        resizeContent(800, 500);
    } else {
        resizeContent(640, 480);
    }

    // Sync town visibility from F1 script globals on every entry when in Fallout 1.
    wmUpdateF1TownDiscovery();

    if (wmInterfaceInit() == -1) {
        wmInterfaceExit();
        wmFadeReset();
        return -1;
    }

    wmFadeIn();
    touch_set_touchscreen_mode(false);

    wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentAreaId));

    // FISSION: F1's encounter rate depends on current Outdoorsman, recomputed
    // each worldmap entry (F1 does this in world_map() via CalcTimeAdder).
    if (IS_FALLOUT_1()) {
        wmCalcF1RollThreshold();
    }

    unsigned int partyHealTime = 0;
    int map = -1;
    int rc = 0;

    while (true) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();

        // SFALL: WorldmapLoopHook.
        sfall_gl_scr_process_worldmap();

        unsigned int now = getTicks();

        int mouseX;
        int mouseY;
        mouseGetPositionInWindow(wmBkWin, &mouseX, &mouseY);

        int worldX = wmWorldOffsetX + mouseX - gOffsets.viewX;
        int worldY = wmWorldOffsetY + mouseY - gOffsets.viewY;

        static bool wmPrevHover = false;
        bool wmHover = false;

        if (IS_FALLOUT_1() && !wmGenData.isWalking) {
            int markerWinX = gOffsets.viewX - wmWorldOffsetX + wmGenData.worldPosX;
            int markerWinY = gOffsets.viewY - wmWorldOffsetY + wmGenData.worldPosY;
            wmHover = (abs(mouseX - markerWinX) < 12 && abs(mouseY - markerWinY) < 12);
        }

        if (wmHover != wmPrevHover) {
            wmInterfaceRefresh();
            wmPrevHover = wmHover;
        }

        if (keyCode == KEY_CTRL_Q || keyCode == KEY_CTRL_X || keyCode == KEY_F10) {
            showQuitConfirmationDialog();
        }

        // NOTE: Uninline.
        wmCheckGameEvents();

        if (_game_user_wants_to_quit != 0) {
            break;
        }

        int mouseEvent = mouseGetEvent();

        if (wmGenData.isWalking) {
            wmPartyWalkingStep();

            if (wmGenData.isInCar) {
                wmPartyWalkingStep();
                wmPartyWalkingStep();
                wmPartyWalkingStep();

                if (gameGetGlobalVar(GVAR_CAR_BLOWER)) {
                    wmPartyWalkingStep();
                }

                if (gameGetGlobalVar(GVAR_NEW_RENO_CAR_UPGRADE)) {
                    wmPartyWalkingStep();
                }

                if (gameGetGlobalVar(GVAR_NEW_RENO_SUPER_CAR)) {
                    wmPartyWalkingStep();
                    wmPartyWalkingStep();
                    wmPartyWalkingStep();
                }

                wmGenData.carImageCurrentFrameIndex++;
                if (wmGenData.carImageCurrentFrameIndex >= artGetFrameCount(wmGenData.carImageFrm)) {
                    wmGenData.carImageCurrentFrameIndex = 0;
                }

                wmCarUseGas(100);

                if (wmGenData.carFuel <= 0) {
                    wmGenData.walkDestinationX = 0;
                    wmGenData.walkDestinationY = 0;
                    wmGenData.isWalking = false;

                    wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentAreaId));

                    wmGenData.isInCar = false;

                    if (wmGenData.currentAreaId == -1) {
                        wmGenData.currentCarAreaId = CITY_CAR_OUT_OF_GAS;

                        CityInfo* city = &(wmAreaInfoList[CITY_CAR_OUT_OF_GAS]);

                        CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
                        int worldmapX = wmGenData.worldPosX + wmGenData.hotspotNormalFrmImage.getWidth() / 2 + citySizeDescription->frmImage.getWidth() / 2;
                        int worldmapY = wmGenData.worldPosY + wmGenData.hotspotNormalFrmImage.getHeight() / 2 + citySizeDescription->frmImage.getHeight() / 2;
                        wmAreaSetWorldPos(CITY_CAR_OUT_OF_GAS, worldmapX - wmOriginX(), worldmapY - wmOriginY());

                        city->state = CITY_STATE_KNOWN;
                        city->visitedState = 1;

                        wmGenData.currentAreaId = CITY_CAR_OUT_OF_GAS;
                    } else {
                        wmGenData.currentCarAreaId = wmGenData.currentAreaId;
                    }

                    debugPrint("\nRan outta gas!");
                }
            }

            wmInterfaceRefresh();

            if (getTicksBetween(now, partyHealTime) > 1000) {
                if (_partyMemberRestingHeal(3)) {
                    interfaceRenderHitPoints(false);
                    partyHealTime = now;
                }
            }

            wmMarkSubTileRadiusVisited(wmGenData.worldPosX, wmGenData.worldPosY);

            if (wmGenData.walkDistance <= 0) {
                wmGenData.isWalking = false;
                wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentAreaId));
            }

            wmInterfaceRefresh();

            int timeIncrement = 18000;
            if (IS_FALLOUT_1() && wmF1RollThreshold > 0) {
                timeIncrement = 864000 / wmF1RollThreshold;
            }
            if (wmGameTimeIncrement(timeIncrement)) {
                if (_game_user_wants_to_quit != 0) {
                    break;
                }
            }

            if (wmGenData.isWalking) {
                if (wmRndEncounterOccurred()) {
                    if (wmGenData.encounterMapId != -1) {
                        if (wmGenData.isInCar) {
                            wmMatchAreaContainingMapIdx(wmGenData.encounterMapId, &(wmGenData.currentCarAreaId));
                        }

                        // F1 fidelity - set the terrain-type global before the
                        // map loads, so the destination map's F1 script can spawn
                        // critters appropriate to the tile we walked on. F2's engine
                        // has no equivalent (its encounter tables drive spawning), so
                        // this is only meaningful when running F1 data.
                        if (IS_FALLOUT_1() && wmGenData.currentSubtile != nullptr) {
                            gameSetGlobalVar(F1_GVAR_WORLD_TERRAIN, wmGenData.currentSubtile->encounterType);
                        }

                        wmFadeOut();

                        resizeContent(screenGetWidth(), screenGetHeight(), true);

                        mapLoadById(wmGenData.encounterMapId);
                    }
                    break;
                }
            }
        }

        if ((mouseEvent & MOUSE_EVENT_LEFT_BUTTON_DOWN) != 0 && (mouseEvent & MOUSE_EVENT_LEFT_BUTTON_REPEAT) == 0) {
            if (mouseHitTestInWindow(wmBkWin,
                    gOffsets.viewX,
                    gOffsets.viewY,
                    gOffsets.viewX + gOffsets.viewWidth,
                    gOffsets.viewY + gOffsets.viewHeight)) {
                if (!wmGenData.isWalking && !wmGenData.mousePressed && abs(wmGenData.worldPosX - worldX) < 5 && abs(wmGenData.worldPosY - worldY) < 5) {
                    wmGenData.mousePressed = true;
                    wmInterfaceRefresh();
                    renderPresent();
                }
            } else {
                continue;
            }
        }

        if ((mouseEvent & MOUSE_EVENT_LEFT_BUTTON_UP) != 0) {
            if (wmGenData.mousePressed) {
                wmGenData.mousePressed = false;
                wmInterfaceRefresh();

                if (abs(wmGenData.worldPosX - worldX) < 5 && abs(wmGenData.worldPosY - worldY) < 5) {
                    if (wmGenData.currentAreaId != -1) {
                        CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);
                        if (city->visitedState == 2 && city->mapFid != -1) {
                            if (wmTownMapFunc(&map) == -1) {
                                rc = -1;
                                break;
                            }
                        } else {
                            int elevation, tile, rotation;
                            if (wmAreaFindFirstValidMap(&map, &elevation, &tile, &rotation) == -1) {
                                rc = -1;
                                break;
                            }

                            // F1 ENDGAME
                            // Cathedral -> CHILDEAD / Military Base -> MBDEAD once the corresponding
                            // endgame event has fired. The dead map's first start point replaces
                            // the original entrance location.
                            map = wmF1ApplyDestroyedMapOverride(wmGenData.currentAreaId, map,
                                &elevation, &tile, &rotation);

                            // Set the exact entrance location (elevation, tile, rotation) before loading the map
                            mapSetEnteringLocation(elevation, tile, rotation);

                            city->visitedState = 2;
                        }
                    } else {
                        // F1 fidelity: pick a map from the current terrain's pool, not the
                        // hardcoded F2 map 0.
                        if (IS_FALLOUT_1()) {
                            wmPartyFindCurSubTile();
                            if (wmGenData.currentSubtile != nullptr) {
                                Terrain* terrain = &(wmTerrainTypeList[wmGenData.currentSubtile->terrain]);
                                if (terrain->mapsLength > 0) {
                                    map = terrain->maps[randomBetween(0, terrain->mapsLength - 1)];
                                } else {
                                    map = 0;
                                }
                            } else {
                                map = 0;
                            }

                            // Marker click on empty terrain: no encounter was fired, so the
                            // destination map's script must not spawn anything. F1's terrain
                            // maps spawn in their map_enter proc based on GVAR_WORLD_TERRAIN,
                            // which we don't set here. Flag the loader to skip that proc.
                            gSuppressMapEnterScript = true;
                        } else {
                            map = 0;
                        }
                    }

                    if (map != -1) {
                        if (wmGenData.isInCar) {
                            wmGenData.isInCar = false;
                            if (wmGenData.currentAreaId == -1) {
                                wmMatchAreaContainingMapIdx(map, &(wmGenData.currentCarAreaId));
                            } else {
                                wmGenData.currentCarAreaId = wmGenData.currentAreaId;
                            }
                        }

                        wmFadeOut();

                        resizeContent(screenGetWidth(), screenGetHeight(), true);

                        mapLoadById(map);
                        break;
                    }
                }
            } else {
                if (mouseHitTestInWindow(wmBkWin, gOffsets.viewX, gOffsets.viewY, gOffsets.viewWidth + gOffsets.viewX, gOffsets.viewHeight + gOffsets.viewY)) {
                    wmPartyInitWalking(worldX, worldY);
                }

                wmGenData.mousePressed = false;
            }
        }

        // NOTE: Uninline.
        wmInterfaceScrollTabsUpdate();

        // F1 chrome: town buttons generate input codes 500..511. If the target
        // city is known: if we're already standing on it, enter it (same path as
        // the T key); otherwise walk to it.
        if (wmElements()->useF1Chrome && keyCode >= 500 && keyCode < 512) {
            int areaIdx = keyCode - 500;
            if (areaIdx < wmMaxAreaNum) {
                CityInfo* city = &(wmAreaInfoList[areaIdx]);
                if (wmAreaIsKnown(city->areaId)) {
                    if (wmGenData.currentAreaId == areaIdx && !wmGenData.isWalking) {
                        if (city->visitedState == 2 && city->mapFid != -1) {
                            if (wmTownMapFunc(&map) == -1) {
                                rc = -1;
                            }
                            if (map != -1) {
                                if (wmGenData.isInCar) {
                                    wmGenData.isInCar = false;
                                    wmMatchAreaContainingMapIdx(map, &(wmGenData.currentCarAreaId));
                                }
                                wmFadeOut();
                                resizeContent(screenGetWidth(), screenGetHeight(), true);
                                mapLoadById(map);
                            }
                        }
                    } else if (wmGenData.currentAreaId != areaIdx) {
                        CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
                        int destX = city->x + citySizeDescription->frmImage.getWidth() / 2 - gOffsets.viewX;
                        int destY = city->y + citySizeDescription->frmImage.getHeight() / 2 - gOffsets.viewY;
                        wmPartyInitWalking(destX, destY);
                        wmGenData.mousePressed = false;
                    }
                }
            }
        }

        if (keyCode == KEY_UPPERCASE_T || keyCode == KEY_LOWERCASE_T) {
            if (!wmGenData.isWalking && wmGenData.currentAreaId != -1) {
                CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);
                if (city->visitedState == 2 && city->mapFid != -1) {
                    if (wmTownMapFunc(&map) == -1) {
                        rc = -1;
                    }

                    if (map != -1) {
                        if (wmGenData.isInCar) {
                            // SFALL: Fix for the car being lost when entering a
                            // location via the Town/World button and then
                            // leaving on foot.
                            //
                            // CE: Fix is very different, but looks right -
                            // matches the code above (processing mouse events).
                            wmGenData.isInCar = false;

                            wmMatchAreaContainingMapIdx(map, &(wmGenData.currentCarAreaId));
                        }

                        wmFadeOut();

                        resizeContent(screenGetWidth(), screenGetHeight(), true);

                        mapLoadById(map);
                    }
                }
            }
        } else if (keyCode == KEY_HOME) {
            wmInterfaceCenterOnParty();
        } else if (keyCode == KEY_ARROW_UP) {
            // NOTE: Uninline.
            wmInterfaceScroll(0, -1, nullptr);
        } else if (keyCode == KEY_ARROW_LEFT) {
            // NOTE: Uninline.
            wmInterfaceScroll(-1, 0, nullptr);
        } else if (keyCode == KEY_ARROW_DOWN) {
            // NOTE: Uninline.
            wmInterfaceScroll(0, 1, nullptr);
        } else if (keyCode == KEY_ARROW_RIGHT) {
            // NOTE: Uninline.
            wmInterfaceScroll(1, 0, nullptr);
        } else if (keyCode == KEY_CTRL_ARROW_UP) {
            wmInterfaceScrollTabsStart(-27);
        } else if (keyCode == KEY_CTRL_ARROW_DOWN) {
            wmInterfaceScrollTabsStart(27);
        } else if (keyCode >= KEY_CTRL_F1 && keyCode <= KEY_CTRL_F7) {
            int quickDestinationIndex = wmGenData.tabsOffsetY / 27 + (keyCode - KEY_CTRL_F1);
            if (quickDestinationIndex < wmLabelCount) {
                int areaIdx = wmLabelList[quickDestinationIndex];
                CityInfo* city = &(wmAreaInfoList[areaIdx]);
                if (wmAreaIsKnown(city->areaId)) {
                    if (wmGenData.currentAreaId != areaIdx) {
                        // SFALL: Fix the position of the destination marker for
                        // small/medium location circles.
                        // CE: Fix is slightly different. `wmPartyInitWalking`
                        // assumes x/y are compensated for worldmap viewport
                        // offset (as can be seen earlier in this function).
                        CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
                        int destX = city->x + citySizeDescription->frmImage.getWidth() / 2 - gOffsets.viewX;
                        int destY = city->y + citySizeDescription->frmImage.getHeight() / 2 - gOffsets.viewY;
                        wmPartyInitWalking(destX, destY);
                        wmGenData.mousePressed = 0;
                    }
                }
            }
        }

        if ((mouseEvent & MOUSE_EVENT_WHEEL) != 0) {
            int wheelX;
            int wheelY;
            mouseGetWheel(&wheelX, &wheelY);

            if (mouseHitTestInWindow(wmBkWin, gOffsets.viewX, gOffsets.viewY, gOffsets.viewWidth + gOffsets.viewX, gOffsets.viewHeight + gOffsets.viewY)) {
                wmInterfaceScrollPixel(20, 20, wheelX, -wheelY, nullptr, true);
            } else if (mouseHitTestInWindow(wmBkWin,
                           gOffsets.scrollAreaX,
                           gOffsets.scrollAreaY,
                           gOffsets.scrollAreaX + 119, // Width remains constant
                           gOffsets.scrollAreaY + 178)) // Height remains constant)
            {
                if (wheelY != 0) {
                    wmInterfaceScrollTabsStart(wheelY > 0 ? -27 : 27);
                }
            }
        }

        if (map != -1 || rc == -1) {
            break;
        }

        if (IS_FALLOUT_1() && wmHover) {
            char hoverText[80] = { 0 };

            if (wmGenData.currentAreaId != -1) {
                // On a town (known or not).
                if (wmAreaIsKnown(wmAreaInfoList[wmGenData.currentAreaId].areaId)) {
                    wmGetAreaName(&wmAreaInfoList[wmGenData.currentAreaId], hoverText);
                } else {
                    MessageListItem msgItem;
                    const char* msg = getmsg(&wmMsgFile, &msgItem, 1004);
                    if (msg != nullptr) {
                        strncpy(hoverText, msg, sizeof(hoverText) - 1);
                        hoverText[sizeof(hoverText) - 1] = '\0';
                    }
                }
            } else {
                // On terrain.
                int terrain = wmGenData.currentSubtile ? wmGenData.currentSubtile->terrain : 0;
                MessageListItem msgItem;
                const char* msg = getmsg(&wmMsgFile, &msgItem, 1000 + terrain);
                if (msg != nullptr) {
                    strncpy(hoverText, msg, sizeof(hoverText) - 1);
                    hoverText[sizeof(hoverText) - 1] = '\0';
                }
            }

            if (hoverText[0] != '\0') {
                int markerWinX = gOffsets.viewX - wmWorldOffsetX + wmGenData.worldPosX;
                int markerWinY = gOffsets.viewY - wmWorldOffsetY + wmGenData.worldPosY;

                int textW = fontGetStringWidth(hoverText);
                int textX = markerWinX - textW / 2;
                int textY = markerWinY - 20;

                if (textX >= gOffsets.viewX && textX + textW <= gOffsets.viewX + gOffsets.viewWidth
                    && textY >= gOffsets.viewY && textY + 12 <= gOffsets.viewY + gOffsets.viewHeight) {
                    fontDrawText(wmBkWinBuf + gOffsets.windowWidth * textY + textX,
                        hoverText, textW, gOffsets.windowWidth,
                        _colorTable[COL_LIME_GREEN] | FONT_SHADOW);
                    windowRefresh(wmBkWin);
                }
            }
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    if (wmInterfaceExit() == -1) {
        wmFadeReset();
        return -1;
    }

    wmFadeIn();

    return rc;
}

// 0x4C056C
int wmCheckGameAreaEvents()
{
    if (wmGenData.currentAreaId == CITY_FAKE_VAULT_13_A) {
        // NOTE: Uninline.
        wmAreaSetVisibleState(CITY_FAKE_VAULT_13_A, CITY_STATE_UNKNOWN, true);

        // NOTE: Uninline.
        wmAreaSetVisibleState(CITY_FAKE_VAULT_13_B, CITY_STATE_KNOWN, true);

        wmAreaMarkVisitedState(CITY_FAKE_VAULT_13_B, 2);
    }

    return 0;
}

// 0x4C05C4
static int wmInterfaceCenterOnParty()
{
    wmWorldOffsetX = std::clamp(wmGenData.worldPosX - gOffsets.mapcenterX, 0, wmGenData.viewportMaxX);
    wmWorldOffsetY = std::clamp(wmGenData.worldPosY - gOffsets.mapcenterY, 0, wmGenData.viewportMaxY);

    wmInterfaceRefresh();

    return 0;
}

// NOTE: Inlined.
//
// 0x4C0624
static void wmCheckGameEvents()
{
    _scriptsCheckGameEvents(nullptr, wmBkWin);
}

// F1's CalcTimeAdder(): recompute the sub-step interval based on the
// player's current Outdoorsman skill. Called on worldmap entry so a skill
// change (level-up, drug, book) is picked up on the next visit.
static void wmCalcF1RollThreshold()
{
    int outdoorsman = partyGetBestSkillValue(SKILL_OUTDOORSMAN);
    if (outdoorsman > 100) outdoorsman = 100;
    if (outdoorsman < 0) outdoorsman = 0;
    wmF1RollThreshold = (outdoorsman * 60) / 100 + 60;
    wmF1MilesSinceRoll = 0;
    debugPrint("\n>>> wmCalcF1RollThreshold: outdoorsman=%d, threshold=%d",
        outdoorsman, wmF1RollThreshold);
}

// 0x4C0634
static int wmRndEncounterOccurred()
{
    if (IS_FALLOUT_1()) {
        // F1 encoutners: only roll when we've accumulated enough sub-steps.
        // wmF1MilesSinceRoll is incremented in wmPartyWalkingStep.
        if (wmF1MilesSinceRoll < wmF1RollThreshold) {
            return 0;
        }
        wmF1MilesSinceRoll = 0;

        // Still check "am I in a city" - F1 skips the roll when InCity() matches.
        int areaIdx;
        wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &areaIdx);
        if (areaIdx != -1) {
            return 0;
        }
    } else {
        // F2 encounters: unchanged.
        unsigned int now = getTicks();
        if (getTicksBetween(now, wmLastRndTime) < 1500) {
            return 0;
        }

        wmLastRndTime = now;

        if (abs(wmGenData.oldWorldPosX - wmGenData.worldPosX) < 3) {
            return 0;
        }

        if (abs(wmGenData.oldWorldPosY - wmGenData.worldPosY) < 3) {
            return 0;
        }

        int areaIdx;
        wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &areaIdx);
        if (areaIdx != -1) {
            return 0;
        }
    }

    if (!IS_FALLOUT_1() && !wmGenData.didMeetFrankHorrigan) {
        unsigned int gameTime = gameTimeGetTime();
        if (gameTime / GAME_TIME_TICKS_PER_DAY > 35) {
            // SFALL: Add a flashing icon to the Horrigan encounter.
            wmBlinkRndEncounterIcon(true);

            wmGenData.encounterMapId = -1;
            wmGenData.didMeetFrankHorrigan = true;
            if (wmGenData.isInCar) {
                wmMatchAreaContainingMapIdx(MAP_IN_GAME_MOVIE1, &(wmGenData.currentCarAreaId));
            }

            wmFadeOut();

            resizeContent(screenGetWidth(), screenGetHeight(), true);

            mapLoadById(MAP_IN_GAME_MOVIE1);
            return 1;
        }
    }

    // SFALL: Handle forced encounter.
    // CE: In Sfall a check for forced encounter is inserted instead of check
    // for Horrigan encounter (above). This implemenation gives Horrigan
    // encounter a priority.
    if (wmForceEncounterMapId != -1) {
        if ((wmForceEncounterFlags & ENCOUNTER_FLAG_NO_CAR) != 0) {
            if (wmGenData.isInCar) {
                wmMatchAreaContainingMapIdx(wmForceEncounterMapId, &(wmGenData.currentCarAreaId));
            }
        }

        resizeContent(screenGetWidth(), screenGetHeight(), true);

        // For unknown reason fadeout and blinking icon are mutually exclusive.
        if ((wmForceEncounterFlags & ENCOUNTER_FLAG_FADEOUT) != 0) {
            wmFadeOut();
        } else if ((wmForceEncounterFlags & ENCOUNTER_FLAG_NO_ICON) == 0) {
            bool special = (wmForceEncounterFlags & ENCOUNTER_FLAG_ICON_SP) != 0;
            wmBlinkRndEncounterIcon(special);
        }

        mapLoadById(wmForceEncounterMapId);

        wmForceEncounterMapId = -1;
        wmForceEncounterFlags = 0;

        return 1;
    }

    // NOTE: Uninline.
    wmPartyFindCurSubTile();

    int dayPart;
    int gameTimeHour = gameTimeGetHour();
    if (gameTimeHour >= 1800 || gameTimeHour < 600) {
        dayPart = DAY_PART_NIGHT;
    } else if (gameTimeHour >= 1200) {
        dayPart = DAY_PART_AFTERNOON;
    } else {
        dayPart = DAY_PART_MORNING;
    }

    int frequency = wmFreqValues[wmGenData.currentSubtile->encounterChance[dayPart]];
    if (frequency > 0 && frequency < 100) {
        int modifier = frequency / 15;
        switch (settings.preferences.game_difficulty) {
        case GAME_DIFFICULTY_EASY:
            frequency -= modifier;
            break;
        case GAME_DIFFICULTY_HARD:
            frequency += modifier;
            break;
        }
    }

    int chance = randomBetween(0, 100);
    if (chance >= frequency) {
        return 0;
    }

    wmRndEncounterPick();

    EncounterTable* encounterTable = &(wmEncounterTableList[wmGenData.encounterTableId]);
    EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[wmGenData.encounterEntryId]);

    if (!IS_FALLOUT_1() && (encounterTableEntry->flags & ENCOUNTER_ENTRY_SPECIAL) != 0) {
        // F2's design: a special encounter reveals the location it contains at
        // the party's current worldmap position (Bridgekeeper, Cafe of Broken
        // Dreams, etc.). But if the encounter map isn't an entrance of any
        // area - which is the case for all F1 specials and for any mod map
        // not tied to an area - don't move anything.
        int specialAreaIdx;
        if (wmMatchAreaContainingMapIdx(wmGenData.encounterMapId, &specialAreaIdx) == 0) {
            CityInfo* city = &(wmAreaInfoList[specialAreaIdx]);
            CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
            int worldmapX = wmGenData.worldPosX + wmGenData.hotspotNormalFrmImage.getWidth() / 2 + citySizeDescription->frmImage.getWidth() / 2;
            int worldmapY = wmGenData.worldPosY + wmGenData.hotspotNormalFrmImage.getHeight() / 2 + citySizeDescription->frmImage.getHeight() / 2;
            wmAreaSetWorldPos(specialAreaIdx, worldmapX - wmOriginX(), worldmapY - wmOriginY());

            if (city->lockState != LOCK_STATE_LOCKED) {
                city->state = CITY_STATE_KNOWN;
            }
        }
    }

    // Blinking.
    wmBlinkRndEncounterIcon((encounterTableEntry->flags & ENCOUNTER_ENTRY_SPECIAL) != 0);

    if (wmGenData.isInCar) {
        int modifiers[DAY_PART_COUNT];

        // NOTE: I'm not sure why they're copied.
        memcpy(modifiers, gDayPartEncounterFrequencyModifiers, sizeof(gDayPartEncounterFrequencyModifiers));

        frequency -= modifiers[dayPart];
    }

    bool randomEncounterIsDetected = false;
    if (frequency > chance) {
        int outdoorsman = partyGetBestSkillValue(SKILL_OUTDOORSMAN);
        Object* scanner = objectGetCarriedObjectByPid(gDude, PROTO_ID_MOTION_SENSOR);
        if (scanner != nullptr) {
            if (gDude == scanner->owner) {
                outdoorsman += 20;
            }
        }

        if (outdoorsman > 95) {
            outdoorsman = 95;
        }

        TileInfo* tile;
        // NOTE: Uninline.
        wmFindCurTileFromPos(wmGenData.worldPosX, wmGenData.worldPosY, &tile);
        debugPrint("\nEncounter Difficulty Mod: %d", tile->encounterDifficultyModifier);

        outdoorsman += tile->encounterDifficultyModifier;

        if (randomBetween(1, 100) < outdoorsman) {
            randomEncounterIsDetected = true;

            int xp = 100 - outdoorsman;
            if (xp > 0) {
                // SFALL: Display actual xp received.
                debugPrint("WorldMap: Giving Player [%d] Experience For Catching Rnd Encounter!", xp);

                int xpGained;
                pcAddExperience(xp, &xpGained);

                MessageListItem messageListItem;
                char* text = getmsg(&gMiscMessageList, &messageListItem, 8500);
                if (strlen(text) < 110) {
                    char formattedText[120];
                    snprintf(formattedText, sizeof(formattedText), text, xpGained);
                    displayMonitorAddMessage(formattedText);
                } else {
                    debugPrint("WorldMap: Error: Rnd Encounter string too long!");
                }
            }
        }
    } else {
        randomEncounterIsDetected = true;
    }

    wmGenData.oldWorldPosX = wmGenData.worldPosX;
    wmGenData.oldWorldPosY = wmGenData.worldPosY;

    if (randomEncounterIsDetected) {
        if (!IS_FALLOUT_1()) {
            MessageListItem messageListItem;
            const char* title = gWorldmapEncDefaultMsg[0];
            const char* body = gWorldmapEncDefaultMsg[1];

            title = getmsg(&wmMsgFile, &messageListItem, 2999);
            EncounterTable* table = &wmEncounterTableList[wmGenData.encounterTableId];
            int msgId;
            if (table->msgBaseId == 3000) {
                msgId = 3000 + 50 * wmGenData.encounterTableId + wmGenData.encounterEntryId;
            } else {
                msgId = table->msgBaseId + ENCOUNTER_TABLE_MSG_OFFSET + table->localModIndex * 50 + wmGenData.encounterEntryId;
            }
            body = getmsg(&wmMsgFile, &messageListItem, msgId);
            if (showDialogBox(title, &body, 1, 169, 116, _colorTable[COL_ORANGE], nullptr, _colorTable[COL_ORANGE], DIALOG_BOX_LARGE | DIALOG_BOX_YES_NO) == 0) {
                wmGenData.encounterIconIsVisible = false;
                wmGenData.encounterMapId = -1;
                wmGenData.encounterTableId = -1;
                wmGenData.encounterEntryId = -1;
                return 0;
            }
        }
        // F1 mode and "yes" case both fall through to here, which is the
        // original F1 behaviour: encounter fires immediately.
    }

    return 1;
}

// NOTE: Inlined.
//
// 0x4C0BE4
static int wmPartyFindCurSubTile()
{
    return wmFindCurSubTileFromPos(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentSubtile));
}

// 0x4C0C00
static int wmFindCurSubTileFromPos(int x, int y, SubtileInfo** subtilePtr)
{
    int tileIndex = y / WM_TILE_HEIGHT * wmNumHorizontalTiles + x / WM_TILE_WIDTH % wmNumHorizontalTiles;
    TileInfo* tile = &(wmTileInfoList[tileIndex]);

    int column = y % WM_TILE_HEIGHT / WM_SUBTILE_SIZE;
    int row = x % WM_TILE_WIDTH / WM_SUBTILE_SIZE;
    *subtilePtr = &(tile->subtiles[column][row]);

    return 0;
}

// NOTE: Inlined.
//
// 0x4C0CA8
static int wmFindCurTileFromPos(int x, int y, TileInfo** tilePtr)
{
    int tileIndex = y / WM_TILE_HEIGHT * wmNumHorizontalTiles + x / WM_TILE_WIDTH % wmNumHorizontalTiles;
    *tilePtr = &(wmTileInfoList[tileIndex]);

    return 0;
}

// 0x4C0CF4
static int wmRndEncounterPick()
{
    if (wmGenData.currentSubtile == nullptr) {
        // NOTE: Uninline.
        wmPartyFindCurSubTile();
    }

    wmGenData.encounterTableId = wmGenData.currentSubtile->encounterType;

    EncounterTable* encounterTable = &(wmEncounterTableList[wmGenData.encounterTableId]);

    // F1 fidelity: run F1's special-encounter roll up front.
    //
    // F1's world_map() does:
    //   roll = 3d6 - 5 + Luck + 2*Explorer
    //   fires when roll >= 18
    // If it fires, force-pick a not-yet-found special and skip the normal
    // weighted pick. Counter:1 on each special entry provides the per-
    // savegame "already found" state that F1 tracks in a 6-bit bitmask.
    if (IS_FALLOUT_1()) {
        int luck = critterGetStat(gDude, STAT_LUCK);
        int explorer = perkGetRank(gDude, PERK_EXPLORER);
        int specialRoll = randomBetween(1, 6) + randomBetween(1, 6) + randomBetween(1, 6);
        specialRoll = specialRoll - 5 + luck + 2 * explorer;

        int specialCandidates[40];
        int specialCount = 0;
        for (int index = 0; index < encounterTable->entriesLength; index++) {
            EncounterTableEntry* entry = &(encounterTable->entries[index]);
            if ((entry->flags & ENCOUNTER_ENTRY_SPECIAL) && entry->counter != 0) {
                specialCandidates[specialCount++] = index;
            }
        }

        debugPrint("\n>>> F1 special roll: 3d6 - 5 + %d (Luck) + 2*%d (Explorer) = %d, need >= 18; %d specials left",
            luck, explorer, specialRoll, specialCount);

        if (specialRoll >= 18 && specialCount > 0) {
            int pick = specialCandidates[randomBetween(0, specialCount - 1)];
            EncounterTableEntry* entry = &encounterTable->entries[pick];

            if (entry->counter > 0) {
                entry->counter--;
            }

            wmGenData.encounterEntryId = pick;
            wmGenData.encounterMapId = entry->map;

            debugPrint("\n>>> F1 special picked entryId=%d mapId=%d", pick, wmGenData.encounterMapId);
            return 0;
        }
    }

    int candidates[41];
    int candidatesLength = 0;
    int totalChance = 0;
    for (int index = 0; index < encounterTable->entriesLength; index++) {
        EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[index]);

        bool selected = true;

        // F1 mode: specials are handled by the pre-pass above. Exclude them
        // from the weighted pick so they never fire without the F1 roll.
        if (IS_FALLOUT_1() && (encounterTableEntry->flags & ENCOUNTER_ENTRY_SPECIAL)) {
            selected = false;
        }

        if (wmEvalConditional(&(encounterTableEntry->condition), nullptr) == 0) {
            selected = false;
        }

        if (encounterTableEntry->counter == 0) {
            selected = false;
        }

        if (selected) {
            candidates[candidatesLength++] = index;
            totalChance += encounterTableEntry->chance;
        }
    }

    int chance;
    if (IS_FALLOUT_1()) {
        // F1 has no per-entry luck bonus. The influence of Luck/Explorer is
        // already handled in the special roll above, and F1's terrain-based
        // encounter frequency is handled elsewhere in F1 CE's world_map().
        chance = randomBetween(0, totalChance);
    } else {
        int effectiveLuck = critterGetStat(gDude, STAT_LUCK) - 5;
        chance = randomBetween(0, totalChance) + effectiveLuck;

        if (perkHasRank(gDude, PERK_EXPLORER)) {
            chance += 2;
        }

        if (perkHasRank(gDude, PERK_RANGER)) {
            chance += 1;
        }

        if (perkHasRank(gDude, PERK_SCOUT)) {
            chance += 1;
        }
    }

    switch (settings.preferences.game_difficulty) {
    case GAME_DIFFICULTY_EASY:
        chance += 5;
        if (chance > totalChance) {
            chance = totalChance;
        }
        break;
    case GAME_DIFFICULTY_HARD:
        chance -= 5;
        if (chance < 0) {
            chance = 0;
        }
        break;
    }

    int index;
    for (index = 0; index < candidatesLength; index++) {
        EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[candidates[index]]);
        if (chance < encounterTableEntry->chance) {
            break;
        }

        chance -= encounterTableEntry->chance;
    }

    if (index == candidatesLength) {
        index = candidatesLength - 1;
    }

    wmGenData.encounterEntryId = candidates[index];

    EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[wmGenData.encounterEntryId]);
    if (encounterTableEntry->counter > 0) {
        encounterTableEntry->counter--;
    }

    if (encounterTableEntry->map == -1) {
        if (encounterTable->mapsLength <= 0) {
            Terrain* terrain = &(wmTerrainTypeList[wmGenData.currentSubtile->terrain]);
            int randommapIdx = randomBetween(0, terrain->mapsLength - 1);
            wmGenData.encounterMapId = terrain->maps[randommapIdx];
        } else {
            int randommapIdx = randomBetween(0, encounterTable->mapsLength - 1);
            wmGenData.encounterMapId = encounterTable->maps[randommapIdx];
        }
    } else {
        wmGenData.encounterMapId = encounterTableEntry->map;
    }

    return 0;
}

// 0x4C0FA4
int wmSetupRandomEncounter()
{
    MessageListItem messageListItem;

    if (wmGenData.encounterMapId == -1) {
        return 0;
    }

    EncounterTable* encounterTable = &(wmEncounterTableList[wmGenData.encounterTableId]);
    EncounterTableEntry* encounterTableEntry = &(encounterTable->entries[wmGenData.encounterEntryId]);

    // Determine message ID for the encounter description
    int msgId;
    if (encounterTable->msgBaseId == 3000) {
        // Vanilla table: use original formula
        msgId = 3000 + 50 * encounterTable->localModIndex + wmGenData.encounterEntryId;
    } else {
        // Mod table: baseId + offset + localTableIndex*50 + entryIndex
        msgId = encounterTable->msgBaseId + ENCOUNTER_TABLE_MSG_OFFSET + encounterTable->localModIndex * 50 + wmGenData.encounterEntryId;
    }

    // The 2998 + msgId message pair is F2 encounter flavour text.
    // F1 worldmap.msg doesn't have those entries, so getmsg returns error
    // placeholders and both get concatenated into the info window. F1's map
    // scripts already produce their own encounter text via display_msg.
    if (!IS_FALLOUT_1()) {
        char formattedText[512];
        snprintf(formattedText, sizeof(formattedText),
            "%s %s",
            getmsg(&wmMsgFile, &messageListItem, 2998),
            getmsg(&wmMsgFile, &messageListItem, msgId));
        displayMonitorAddMessage(formattedText);
    }

    int gameDifficulty = settings.preferences.game_difficulty;
    switch (encounterTableEntry->scenery) {
    case ENCOUNTER_SCENERY_TYPE_NONE:
    case ENCOUNTER_SCENERY_TYPE_LIGHT:
    case ENCOUNTER_SCENERY_TYPE_NORMAL:
    case ENCOUNTER_SCENERY_TYPE_HEAVY:
        debugPrint("\nwmSetupRandomEncounter: Scenery Type: %s", wmSceneryStrs[encounterTableEntry->scenery]);
        break;
    default:
        debugPrint("\nERROR: wmSetupRandomEncounter: invalid Scenery Type!");
        return -1;
    }

    Object* prevCritter = nullptr;
    for (int index = 0; index < encounterTableEntry->subEntiesLength; index++) {
        EncounterTableSubEntry* encounterTableSubEntry = &(encounterTableEntry->subEntries[index]);

        int critterCount = randomBetween(encounterTableSubEntry->minimumCount, encounterTableSubEntry->maximumCount);

        switch (gameDifficulty) {
        case GAME_DIFFICULTY_EASY:
            critterCount -= 2;
            if (critterCount < encounterTableSubEntry->minimumCount) {
                critterCount = encounterTableSubEntry->minimumCount;
            }
            break;
        case GAME_DIFFICULTY_HARD:
            critterCount += 2;
            break;
        }

        int partyMemberCount = _getPartyMemberCount();
        if (partyMemberCount > 2) {
            critterCount += 2;
        }

        if (critterCount != 0) {
            Object* critter;
            if (wmSetupCritterObjs(encounterTableSubEntry->encounterIndex, &critter, critterCount) == -1) {
                scriptsRequestWorldMap();
                return -1;
            }

            if (index > 0) {
                if (prevCritter != nullptr) {
                    if (prevCritter != critter) {
                        if (encounterTableEntry->subEntiesLength != 1) {
                            // prevents crash on worldmap when one of two groups of critters fails to spawn
                            if (encounterTableEntry->subEntiesLength == 2 && !isInCombat() && critter != nullptr) {
                                prevCritter->data.critter.combat.whoHitMe = critter;
                                critter->data.critter.combat.whoHitMe = prevCritter;

                                CombatStartData combat;
                                combat.attacker = prevCritter;
                                combat.defender = critter;
                                combat.actionPointsBonus = 0;
                                combat.accuracyBonus = 0;
                                combat.damageBonus = 0;
                                combat.minDamage = 0;
                                combat.maxDamage = 500;
                                combat.overrideAttackResults = 0;

                                _caiSetupTeamCombat(critter, prevCritter);
                                _scripts_request_combat_locked(&combat);
                            }
                        } else {
                            if (!isInCombat()) {
                                prevCritter->data.critter.combat.whoHitMe = gDude;

                                CombatStartData combat;
                                combat.attacker = prevCritter;
                                combat.defender = gDude;
                                combat.actionPointsBonus = 0;
                                combat.accuracyBonus = 0;
                                combat.damageBonus = 0;
                                combat.minDamage = 0;
                                combat.maxDamage = 500;
                                combat.overrideAttackResults = 0;

                                _caiSetupTeamCombat(gDude, prevCritter);
                                _scripts_request_combat_locked(&combat);
                            }
                        }
                    }
                }
            }

            prevCritter = critter;
        }
    }

    return 0;
}

// wmSetupCritterObjs
// 0x4C11FC
static int wmSetupCritterObjs(int encounterIndex, Object** critterPtr, int critterCount)
{
    if (encounterIndex == -1) {
        return 0;
    }

    *critterPtr = nullptr;

    Encounter* encounter = &(wmEncBaseTypeList[encounterIndex]);

    debugPrint("\nwmSetupCritterObjs: typeIdx: %d, Formation: %s", encounterIndex, wmFormationStrs[encounter->position]);

    if (wmSetupRndNextTileNumInit(encounter) == -1) {
        return -1;
    }

    for (int index = 0; index < encounter->entriesLength; index++) {
        EncounterEntry* encounterEntry = &(encounter->entries[index]);

        if (encounterEntry->pid == -1) {
            continue;
        }

        if (!wmEvalConditional(&(encounterEntry->condition), &critterCount)) {
            continue;
        }

        int encounterEntryCritterCount;
        switch (encounterEntry->ratioMode) {
        case ENCOUNTER_RATIO_MODE_USE_RATIO:
            encounterEntryCritterCount = encounterEntry->ratio * critterCount / 100;
            break;
        case ENCOUNTER_RATIO_MODE_SINGLE:
            encounterEntryCritterCount = 1;
            break;
        default:
            assert(false && "Should be unreachable");
        }

        if (encounterEntryCritterCount < 1) {
            encounterEntryCritterCount = 1;
        }

        for (int critterIndex = 0; critterIndex < encounterEntryCritterCount; critterIndex++) {
            int tile;
            if (wmSetupRndNextTileNum(encounter, encounterEntry, &tile) == -1) {
                debugPrint("\nERROR: wmSetupCritterObjs: wmSetupRndNextTileNum:");
                continue;
            }

            if (encounterEntry->pid == -1) {
                continue;
            }

            Object* object;
            if (objectCreateWithPid(&object, encounterEntry->pid) == -1) {
                return -1;
            }

            if (*critterPtr == nullptr) {
                if (PID_TYPE(encounterEntry->pid) == OBJ_TYPE_CRITTER) {
                    *critterPtr = object;
                }
            }

            if (encounterEntry->team != -1) {
                if (PID_TYPE(object->pid) == OBJ_TYPE_CRITTER) {
                    object->data.critter.combat.team = encounterEntry->team;
                }
            }

            if (encounterEntry->scriptIdx != -1) {
                if (object->sid != -1) {
                    scriptRemove(object->sid);
                    object->sid = -1;
                }

                objectSetScript(object, SCRIPT_TYPE_CRITTER, encounterEntry->scriptIdx - 1);
            }

            if (encounter->position != ENCOUNTER_FORMATION_TYPE_SURROUNDING) {
                objectSetLocation(object, tile, gElevation, nullptr);
            } else {
                objectAttemptPlacement(object, tile, 0, 0);
            }

            int direction = tileGetRotationTo(tile, gDude->tile);
            objectSetRotation(object, direction, nullptr);

            for (int itemIndex = 0; itemIndex < encounterEntry->itemsLength; itemIndex++) {
                EncounterItem* encounterItem = &(encounterEntry->items[itemIndex]);

                int quantity;
                if (encounterItem->maximumQuantity == encounterItem->minimumQuantity) {
                    quantity = encounterItem->maximumQuantity;
                } else {
                    quantity = randomBetween(encounterItem->minimumQuantity, encounterItem->maximumQuantity);
                }

                if (quantity == 0) {
                    continue;
                }

                Object* item;
                if (objectCreateWithPid(&item, encounterItem->pid) == -1) {
                    return -1;
                }

                if (encounterItem->pid == PROTO_ID_MONEY) {
                    if (perkHasRank(gDude, PERK_FORTUNE_FINDER)) {
                        quantity *= 2;
                    }
                }

                if (itemAdd(object, item, quantity) == -1) {
                    return -1;
                }

                _obj_disconnect(item, nullptr);

                if (encounterItem->isEquipped) {
                    if (inventoryEquip(object, item, HAND_RIGHT) == -1) {
                        debugPrint("\nERROR: wmSetupCritterObjs: Inven Wield Failed: %d on %s: Critter Fid: %d", item->pid, critterGetName(object), object->fid);
                    }
                }
            }
        }
    }

    return 0;
}

// 0x4C155C
static int wmSetupRndNextTileNumInit(Encounter* encounter)
{
    for (int index = 0; index < 2; index++) {
        wmRndCenterRotations[index] = 0;
        wmRndTileDirs[index] = 0;
        wmRndCenterTiles[index] = -1;

        if (index & 1) {
            wmRndRotOffsets[index] = 5;
        } else {
            wmRndRotOffsets[index] = 1;
        }
    }

    wmRndCallCount = 0;

    switch (encounter->position) {
    case ENCOUNTER_FORMATION_TYPE_SURROUNDING:
        wmRndCenterTiles[0] = gDude->tile;
        wmRndTileDirs[0] = randomBetween(0, ROTATION_COUNT - 1);

        wmRndOriginalCenterTile = wmRndCenterTiles[0];

        return 0;
    case ENCOUNTER_FORMATION_TYPE_STRAIGHT_LINE:
    case ENCOUNTER_FORMATION_TYPE_DOUBLE_LINE:
    case ENCOUNTER_FORMATION_TYPE_WEDGE:
    case ENCOUNTER_FORMATION_TYPE_CONE:
    case ENCOUNTER_FORMATION_TYPE_HUDDLE: {
        MapInfo* map = &(wmMapInfoList[gMapHeader.index]);
        if (map->startPointsLength != 0) {
            int rspIndex = randomBetween(0, map->startPointsLength - 1);
            MapStartPointInfo* rsp = &(map->startPoints[rspIndex]);

            wmRndCenterTiles[0] = rsp->tile;
            wmRndCenterTiles[1] = wmRndCenterTiles[0];

            wmRndCenterRotations[0] = rsp->rotation;
            wmRndCenterRotations[1] = wmRndCenterRotations[0];
        } else {
            wmRndCenterRotations[0] = 0;
            wmRndCenterRotations[1] = 0;

            wmRndCenterTiles[0] = gDude->tile;
            wmRndCenterTiles[1] = gDude->tile;
        }

        wmRndTileDirs[0] = tileGetRotationTo(wmRndCenterTiles[0], gDude->tile);
        wmRndTileDirs[1] = tileGetRotationTo(wmRndCenterTiles[1], gDude->tile);

        wmRndOriginalCenterTile = wmRndCenterTiles[0];

        return 0;
    }
    default:
        debugPrint("\nERROR: wmSetupCritterObjs: invalid Formation Type!");

        return -1;
    }
}

// Determines tile to place the next object in the EncounterEntry at.
//
// wmSetupRndNextTileNum
// 0x4C16F0
static int wmSetupRndNextTileNum(Encounter* encounter, EncounterEntry* encounterEntry, int* tilePtr)
{
    int tile;

    int attempt = 0;
    while (true) {
        switch (encounter->position) {
        case ENCOUNTER_FORMATION_TYPE_SURROUNDING: {
            int distance;
            if (encounterEntry->distance != 0) {
                distance = encounterEntry->distance;
            } else {
                distance = randomBetween(-2, 2);

                distance += critterGetStat(gDude, STAT_PERCEPTION);

                if (perkHasRank(gDude, PERK_CAUTIOUS_NATURE)) {
                    distance += 3;
                }
            }

            if (distance < 0) {
                distance = 0;
            }

            int origin = encounterEntry->tile;
            if (origin == -1) {
                origin = tileGetTileInDirection(gDude->tile, wmRndTileDirs[0], distance);
            }

            if (++wmRndTileDirs[0] >= ROTATION_COUNT) {
                wmRndTileDirs[0] = 0;
            }

            int randomizedDistance = randomBetween(0, distance / 2);
            int randomizedRotation = randomBetween(0, ROTATION_COUNT - 1);
            tile = tileGetTileInDirection(origin, (randomizedRotation + wmRndTileDirs[0]) % ROTATION_COUNT, randomizedDistance);
            break;
        }
        case ENCOUNTER_FORMATION_TYPE_STRAIGHT_LINE:
            tile = wmRndCenterTiles[wmRndIndex];
            if (wmRndCallCount != 0) {
                int rotation = (wmRndRotOffsets[wmRndIndex] + wmRndTileDirs[wmRndIndex]) % ROTATION_COUNT;
                int origin = tileGetTileInDirection(wmRndCenterTiles[wmRndIndex], rotation, encounter->spacing);
                tile = tileGetTileInDirection(origin, (rotation + wmRndRotOffsets[wmRndIndex]) % ROTATION_COUNT, encounter->spacing);
                wmRndCenterTiles[wmRndIndex] = tile;
                wmRndIndex = 1 - wmRndIndex;
            }
            break;
        case ENCOUNTER_FORMATION_TYPE_DOUBLE_LINE:
            tile = wmRndCenterTiles[wmRndIndex];
            if (wmRndCallCount != 0) {
                int rotation = (wmRndRotOffsets[wmRndIndex] + wmRndTileDirs[wmRndIndex]) % ROTATION_COUNT;
                int origin = tileGetTileInDirection(wmRndCenterTiles[wmRndIndex], rotation, encounter->spacing);
                tile = tileGetTileInDirection(origin, (rotation + wmRndRotOffsets[wmRndIndex]) % ROTATION_COUNT, encounter->spacing);
                wmRndCenterTiles[wmRndIndex] = tile;
                wmRndIndex = 1 - wmRndIndex;
            }
            break;
        case ENCOUNTER_FORMATION_TYPE_WEDGE:
            tile = wmRndCenterTiles[wmRndIndex];
            if (wmRndCallCount != 0) {
                tile = tileGetTileInDirection(wmRndCenterTiles[wmRndIndex], (wmRndRotOffsets[wmRndIndex] + wmRndTileDirs[wmRndIndex]) % ROTATION_COUNT, encounter->spacing);
                wmRndCenterTiles[wmRndIndex] = tile;
                wmRndIndex = 1 - wmRndIndex;
            }
            break;
        case ENCOUNTER_FORMATION_TYPE_CONE:
            tile = wmRndCenterTiles[wmRndIndex];
            if (wmRndCallCount != 0) {
                tile = tileGetTileInDirection(wmRndCenterTiles[wmRndIndex], (wmRndTileDirs[wmRndIndex] + 3 + wmRndRotOffsets[wmRndIndex]) % ROTATION_COUNT, encounter->spacing);
                wmRndCenterTiles[wmRndIndex] = tile;
                wmRndIndex = 1 - wmRndIndex;
            }
            break;
        case ENCOUNTER_FORMATION_TYPE_HUDDLE:
            tile = wmRndCenterTiles[0];
            if (wmRndCallCount != 0) {
                wmRndTileDirs[0] = (wmRndTileDirs[0] + 1) % ROTATION_COUNT;
                tile = tileGetTileInDirection(wmRndCenterTiles[0], wmRndTileDirs[0], encounter->spacing);
                wmRndCenterTiles[0] = tile;
            }
            break;
        default:
            assert(false && "Should be unreachable");
        }

        ++attempt;
        ++wmRndCallCount;

        if (wmEvalTileNumForPlacement(tile)) {
            break;
        }

        debugPrint("\nWARNING: EVAL-TILE-NUM FAILED!");

        if (tileDistanceBetween(wmRndOriginalCenterTile, wmRndCenterTiles[wmRndIndex]) > 25) {
            return -1;
        }

        if (attempt > 25) {
            return -1;
        }
    }

    debugPrint("\nwmSetupRndNextTileNum:TileNum: %d", tile);

    *tilePtr = tile;

    return 0;
}

// 0x4C1A64
bool wmEvalTileNumForPlacement(int tile)
{
    if (_obj_blocking_at(gDude, tile, gElevation) != nullptr) {
        return false;
    }

    if (pathfinderFindPath(gDude, gDude->tile, tile, nullptr, 0, _obj_shoot_blocking_at) == 0) {
        return false;
    }

    return true;
}

// 0x4C1AC8
static bool wmEvalConditional(EncounterCondition* condition, int* critterCountPtr)
{
    int value;

    bool matches = true;
    for (int index = 0; index < condition->entriesLength; index++) {
        EncounterConditionEntry* conditionEntry = &(condition->entries[index]);

        matches = true;
        switch (conditionEntry->type) {
        case ENCOUNTER_CONDITION_TYPE_GLOBAL:
            value = gameGetGlobalVar(conditionEntry->param);
            if (!wmEvalSubConditional(value, conditionEntry->conditionalOperator, conditionEntry->value)) {
                matches = false;
            }
            break;
        case ENCOUNTER_CONDITION_TYPE_NUMBER_OF_CRITTERS:
            if (!wmEvalSubConditional(*critterCountPtr, conditionEntry->conditionalOperator, conditionEntry->value)) {
                matches = false;
            }
            break;
        case ENCOUNTER_CONDITION_TYPE_RANDOM:
            value = randomBetween(0, 100);
            if (value > conditionEntry->param) {
                matches = false;
            }
            break;
        case ENCOUNTER_CONDITION_TYPE_PLAYER:
            value = pcGetStat(PC_STAT_LEVEL);
            if (!wmEvalSubConditional(value, conditionEntry->conditionalOperator, conditionEntry->value)) {
                matches = false;
            }
            break;
        case ENCOUNTER_CONDITION_TYPE_DAYS_PLAYED:
            value = gameTimeGetTime();
            if (!wmEvalSubConditional(value / GAME_TIME_TICKS_PER_DAY, conditionEntry->conditionalOperator, conditionEntry->value)) {
                matches = false;
            }
            break;
        case ENCOUNTER_CONDITION_TYPE_TIME_OF_DAY:
            value = gameTimeGetHour();
            if (!wmEvalSubConditional(value / 100, conditionEntry->conditionalOperator, conditionEntry->value)) {
                matches = false;
            }
            break;
        }

        if (!matches) {
            // FIXME: Can overflow with all 3 conditions specified.
            if (condition->logicalOperators[index] == ENCOUNTER_LOGICAL_OPERATOR_AND) {
                break;
            }
        }
    }

    return matches;
}

// 0x4C1C0C
static bool wmEvalSubConditional(int operand1, int condionalOperator, int operand2)
{
    switch (condionalOperator) {
    case ENCOUNTER_CONDITIONAL_OPERATOR_EQUAL:
        return operand1 == operand2;
    case ENCOUNTER_CONDITIONAL_OPERATOR_NOT_EQUAL:
        return operand1 != operand2;
    case ENCOUNTER_CONDITIONAL_OPERATOR_LESS_THAN:
        return operand1 < operand2;
    case ENCOUNTER_CONDITIONAL_OPERATOR_GREATER_THAN:
        return operand1 > operand2;
    }

    return false;
}

// 0x4C1C50
static bool wmGameTimeIncrement(int ticksToAdd)
{
    if (ticksToAdd == 0) {
        return false;
    }

    // SFALL: Fix Pathfinder perk.
    int pathfinderRank = perkGetRank(gDude, PERK_PATHFINDER);
    double newTicks = static_cast<double>(ticksToAdd) * (1.0 - static_cast<double>(pathfinderRank) * 0.25) * gScriptWorldMapMulti + gGameTimeIncRemainder;
    gGameTimeIncRemainder = modf(newTicks, &newTicks);
    ticksToAdd = static_cast<int>(newTicks);

    while (ticksToAdd != 0) {
        unsigned int gameTime = gameTimeGetTime();
        unsigned int nextEventTime = queueGetNextEventTime();
        int ticksToNextEvent = nextEventTime >= gameTime ? ticksToAdd : nextEventTime - gameTime;
        ticksToAdd -= ticksToNextEvent;

        gameTimeAddTicks(ticksToNextEvent);

        // NOTE: Uninline.
        wmInterfaceDialSyncTime(true);

        wmInterfaceRefreshDate(true);

        if (queueProcessEvents()) {
            break;
        }
    }

    return true;
}

// Reads .msk file if needed.
//
// 0x4C1CE8
static int wmGrabTileWalkMask(int tileIdx)
{
    TileInfo* tileInfo = &(wmTileInfoList[tileIdx]);
    if (tileInfo->walkMaskData != nullptr) {
        return 0;
    }

    if (*tileInfo->walkMaskName == '\0') {
        return 0;
    }

    tileInfo->walkMaskData = (unsigned char*)internal_malloc(13200);
    if (tileInfo->walkMaskData == nullptr) {
        return -1;
    }

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), GAME_DATA_PATH("%s.msk"), tileInfo->walkMaskName);

    File* stream = fileOpen(path, "rb");
    if (stream == nullptr) {
        return -1;
    }

    int rc = 0;

    if (fileReadUInt8List(stream, tileInfo->walkMaskData, 13200) == -1) {
        rc = -1;
    }

    fileClose(stream);

    return rc;
}

// 0x4C1D9C
static bool wmWorldPosInvalid(int x, int y)
{
    int tileIdx = y / WM_TILE_HEIGHT * wmNumHorizontalTiles + x / WM_TILE_WIDTH % wmNumHorizontalTiles;
    if (wmTileInfoList[tileIdx].fid == -1) {
        return true;
    }

    if (wmGrabTileWalkMask(tileIdx) == -1) {
        return false;
    }

    TileInfo* tileDescription = &(wmTileInfoList[tileIdx]);
    unsigned char* mask = tileDescription->walkMaskData;
    if (mask == nullptr) {
        return false;
    }

    // Mask length is 13200, which is 300 * 44
    // 44 * 8 is 352, which is probably left 2 bytes intact
    // TODO: Check math.
    int pos = (y % WM_TILE_HEIGHT) * 44 + (x % WM_TILE_WIDTH) / 8;
    int bit = 1 << (((x % WM_TILE_WIDTH) / 8) & 3);
    return (mask[pos] & bit) != 0;
}

// 0x4C1E54
static void wmPartyInitWalking(int x, int y)
{
    // Reset F1's terrain move counter when a new walk begins.
    // F1 starts move_counter at 0 in world_map(), which triggers the
    // first-iteration step for all terrains.
    wmF1MoveCounter = 0;

    wmGenData.walkDestinationX = x;
    wmGenData.walkDestinationY = y;
    wmGenData.currentAreaId = -1;
    wmGenData.isWalking = true;

    int dx = abs(x - wmGenData.worldPosX);
    int dy = abs(y - wmGenData.worldPosY);

    if (dx < dy) {
        wmGenData.walkDistance = dy;
        wmGenData.walkLineDeltaMainAxisStep = 2 * dx;
        wmGenData.walkWorldPosMainAxisStepX = 0;
        wmGenData.walkLineDelta = 2 * dx - dy;
        wmGenData.walkLineDeltaCrossAxisStep = 2 * (dx - dy);
        wmGenData.walkWorldPosCrossAxisStepX = 1;
        wmGenData.walkWorldPosMainAxisStepY = 1;
        wmGenData.walkWorldPosCrossAxisStepY = 1;
    } else {
        wmGenData.walkDistance = dx;
        wmGenData.walkLineDeltaMainAxisStep = 2 * dy;
        wmGenData.walkWorldPosMainAxisStepY = 0;
        wmGenData.walkLineDelta = 2 * dy - dx;
        wmGenData.walkLineDeltaCrossAxisStep = 2 * (dy - dx);
        wmGenData.walkWorldPosMainAxisStepX = 1;
        wmGenData.walkWorldPosCrossAxisStepX = 1;
        wmGenData.walkWorldPosCrossAxisStepY = 1;
    }

    if (wmGenData.walkDestinationX < wmGenData.worldPosX) {
        wmGenData.walkWorldPosCrossAxisStepX = -wmGenData.walkWorldPosCrossAxisStepX;
        wmGenData.walkWorldPosMainAxisStepX = -wmGenData.walkWorldPosMainAxisStepX;
    }

    if (wmGenData.walkDestinationY < wmGenData.worldPosY) {
        wmGenData.walkWorldPosCrossAxisStepY = -wmGenData.walkWorldPosCrossAxisStepY;
        wmGenData.walkWorldPosMainAxisStepY = -wmGenData.walkWorldPosMainAxisStepY;
    }

    if (!wmCursorIsVisible()) {
        wmInterfaceCenterOnParty();
    }
}

// Called once per actual world-position step while walking.
// Decides (based on terrain difficulty) whether to append a trail dot.
static void wmTrailStep()
{
    if (!settings.mod_settings.worldmap_trail_markers || settings.enhancements.strict_vanilla) {
        return;
    }

    // Ensure currentSubtile is up to date. wmPartyWalkingStep already calls
    // this, but be defensive in case wmDoMoveStep is reached another way.
    wmPartyFindCurSubTile();

    int difficulty = 1;
    if (wmGenData.currentSubtile) {
        Terrain* t = &wmTerrainTypeList[wmGenData.currentSubtile->terrain];
        difficulty = t->difficulty;
        if (difficulty < 1) {
            difficulty = 1;
        }
    }

    gTrailPatternCounter++;

    bool shouldDrop;
    if (difficulty >= 4) {
        shouldDrop = (gTrailPatternCounter % 4) != 0; // 3 of every 4
    } else if (difficulty == 3) {
        shouldDrop = (gTrailPatternCounter % 3) != 0; // 2 of every 3
    } else if (difficulty == 2) {
        shouldDrop = (gTrailPatternCounter % 2) == 0; // every other
    } else {
        shouldDrop = (gTrailPatternCounter % 3) == 0; // 1 of every 3
    }

    if (!shouldDrop) {
        return;
    }

    int cx = wmGenData.worldPosX;
    int cy = wmGenData.worldPosY;

    if (gTrailDotCount < MAX_TRAIL_LENGTH) {
        gTrailDots[gTrailDotCount++] = { cx, cy };
    } else {
        memmove(gTrailDots, gTrailDots + 1, sizeof(TrailDot) * (MAX_TRAIL_LENGTH - 1));
        gTrailDots[MAX_TRAIL_LENGTH - 1] = { cx, cy };
    }
}

// Performs one sub-step of movement: advances the party along the line,
// handles collisions, decrements remaining distance. Returns 0 to
// continue, 1 to stop (edge hit or arrived).
static int wmDoMoveStep()
{
    if (wmGenData.walkLineDelta >= 0) {
        if (wmWorldPosInvalid(wmGenData.walkWorldPosCrossAxisStepX + wmGenData.worldPosX,
                wmGenData.walkWorldPosCrossAxisStepY + wmGenData.worldPosY)) {
            wmGenData.walkDestinationX = 0;
            wmGenData.walkDestinationY = 0;
            wmGenData.isWalking = false;
            wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentAreaId));
            wmGenData.walkDistance = 0;
            return 1;
        }

        wmGenData.walkLineDelta += wmGenData.walkLineDeltaCrossAxisStep;
        wmGenData.worldPosX += wmGenData.walkWorldPosCrossAxisStepX;
        wmGenData.worldPosY += wmGenData.walkWorldPosCrossAxisStepY;

        wmInterfaceScrollPixel(1, 1,
            wmGenData.walkWorldPosCrossAxisStepX,
            wmGenData.walkWorldPosCrossAxisStepY,
            nullptr, false);

        // Trail dot: one decision per actual world-position step.
        wmTrailStep();
    } else {
        if (wmWorldPosInvalid(wmGenData.walkWorldPosMainAxisStepX + wmGenData.worldPosX,
                wmGenData.walkWorldPosMainAxisStepY + wmGenData.worldPosY)) {
            wmGenData.walkDestinationX = 0;
            wmGenData.walkDestinationY = 0;
            wmGenData.isWalking = false;
            wmMatchWorldPosToArea(wmGenData.worldPosX, wmGenData.worldPosY, &(wmGenData.currentAreaId));
            wmGenData.walkDistance = 0;
            return 1;
        }

        wmGenData.walkLineDelta += wmGenData.walkLineDeltaMainAxisStep;
        wmGenData.worldPosY += wmGenData.walkWorldPosMainAxisStepY;
        wmGenData.worldPosX += wmGenData.walkWorldPosMainAxisStepX;

        wmInterfaceScrollPixel(1, 1,
            wmGenData.walkWorldPosMainAxisStepX,
            wmGenData.walkWorldPosMainAxisStepY,
            nullptr, false);

        // Trail dot: one decision per actual world-position step.
        wmTrailStep();
    }

    wmGenData.walkDistance -= 1;
    if (wmGenData.walkDistance == 0) {
        wmGenData.walkDestinationY = 0;
        wmGenData.isWalking = false;
        wmGenData.walkDestinationX = 0;
        return 1;
    }

    return 0;
}

// 0x4C1F90
static void wmPartyWalkingStep()
{
    if (wmGenData.walkDistance <= 0) {
        return;
    }

    if (IS_FALLOUT_1()) {
        // F1 encounters - count sub-steps of movement, roll every
        // wmF1RollThreshold steps. F1 increments wmap_mile once per outer
        // loop iteration in world_map(), which corresponds to one call of
        // this function.
        wmF1MilesSinceRoll++;

        // F1's terrain-dependent movement model, from world_map():
        //   Mountain:     step every 2 iterations
        //   City:         step every iteration + bonus every 5
        //   Desert/Coast: step every iteration
        wmPartyFindCurSubTile();
        int terrainType = wmGenData.currentSubtile ? wmGenData.currentSubtile->terrain : 0;

        int stepsThisIteration = 1;
        if (terrainType == 1) {
            // Mountain
            if (--wmF1MoveCounter <= 0) {
                wmF1MoveCounter = 2;
            } else {
                stepsThisIteration = 0;
            }
        } else if (terrainType == 2) {
            // City
            if (--wmF1MoveCounter <= 0) {
                wmF1MoveCounter = 4;
                stepsThisIteration = 2;
            }
        }

        for (int i = 0; i < stepsThisIteration; i++) {
            if (wmDoMoveStep() != 0) {
                return;
            }
        }
        return;
    }

    // F2 path unchanged
    _terrainCounter++;
    if (_terrainCounter > 4) {
        _terrainCounter = 1;
    }

    wmPartyFindCurSubTile();

    Terrain* terrain = &(wmTerrainTypeList[wmGenData.currentSubtile->terrain]);
    int terrainDifficulty = terrain->difficulty;
    if (terrainDifficulty < 1) {
        terrainDifficulty = 1;
    }

    if (_terrainCounter / terrainDifficulty >= 1) {
        wmDoMoveStep();
    }
}

// Calculate how many copies of the original background are needed.
static int wmTabsGetBackgroundSectionCount()
{
    int sections = (wmLabelCount + WM_TABS_DESTINATIONS_PER_SECTION - 1)
        / WM_TABS_DESTINATIONS_PER_SECTION;

    // Always retain at least the original background.
    if (sections < 1) {
        sections = 1;
    }

    return sections;
}

// Calculate the total virtual height of the repeated background.
static int wmTabsGetBackgroundHeight()
{
    return wmGenData.tabsBackgroundFrmImage.getHeight()
        * wmTabsGetBackgroundSectionCount();
}

// Calculate the maximum scroll position using the extended height.
static int wmTabsGetMaxScrollOffset()
{
    int maxOffset = wmTabsGetBackgroundHeight() - 230;

    if (maxOffset < 0) {
        maxOffset = 0;
    }

    return maxOffset;
}

// Draw the 119x178 visible background window.
static int wmBlitTabsBackground()
{
    unsigned char* src = wmGenData.tabsBackgroundFrmImage.getData();

    int imageWidth = wmGenData.tabsBackgroundFrmImage.getWidth();
    int imageHeight = wmGenData.tabsBackgroundFrmImage.getHeight();

    if (src == nullptr || imageWidth < 128 || imageHeight <= 0) {
        return -1;
    }

    // Preserve the original 27-pixel top offset, then apply scrolling.
    int startY = (27 + wmGenData.tabsOffsetY) % imageHeight;

    int firstHeight = imageHeight - startY;

    if (firstHeight > 178) {
        firstHeight = 178;
    }

    unsigned char* dst = wmBkWinBuf
        + gOffsets.windowWidth * gOffsets.scrollAreaY
        + gOffsets.scrollAreaX;

    // Draw the first section, starting at the current vertical position.
    blitBufferToBufferTrans(
        src + imageWidth * startY + 9,
        119,
        firstHeight,
        imageWidth,
        dst,
        gOffsets.windowWidth);

    // If necessary, continue drawing from the top of the original image.
    if (firstHeight < 178) {
        int remainingHeight = 178 - firstHeight;

        blitBufferToBufferTrans(
            src + 9,
            119,
            remainingHeight,
            imageWidth,
            dst + gOffsets.windowWidth * firstHeight,
            gOffsets.windowWidth);
    }

    return 0;
}

static void wmInterfaceScrollTabsStart(int delta)
{
    if (!wmElements()->hasTownTabs || !wmElements()->hasScrollButtons) return;

    int maxScrollOffset = wmTabsGetMaxScrollOffset();

    // SFALL: Fix world map cities list scrolling bug that might leave buttons
    // in the disabled state.
    if (delta >= 0) {
        if (wmGenData.tabsOffsetY < maxScrollOffset) {
            wmGenData.oldTabsOffsetY = std::min(
                wmGenData.tabsOffsetY + delta,
                maxScrollOffset);

            wmGenData.tabsScrollingDelta = delta;
        }
    } else {
        if (wmGenData.tabsOffsetY > 0) {
            wmGenData.oldTabsOffsetY = std::max(
                wmGenData.tabsOffsetY + delta,
                0);

            wmGenData.tabsScrollingDelta = delta;
        }
    }

    if (wmGenData.tabsScrollingDelta == 0) {
        return;
    }

    for (int index = 0; index < 7; index++) {
        buttonDisable(wmTownMapSubButtonIds[index]);
    }

    wmInterfaceScrollTabsUpdate();
}

// 0x4C2270
static void wmInterfaceScrollTabsStop()
{
    if (!wmElements()->hasTownTabs || !wmElements()->hasScrollButtons) return;

    wmGenData.tabsScrollingDelta = 0;

    for (int index = 0; index < 7; index++) {
        buttonEnable(wmTownMapSubButtonIds[index]);
    }
}

// NOTE: Inlined.
//
// 0x4C2290
static void wmInterfaceScrollTabsUpdate()
{
    if (!wmElements()->hasTownTabs || !wmElements()->hasScrollButtons) return;

    if (wmGenData.tabsScrollingDelta != 0) {
        wmGenData.tabsOffsetY += wmGenData.tabsScrollingDelta;
        wmRefreshInterfaceOverlay(true);

        if (wmGenData.tabsScrollingDelta >= 0) {
            if (wmGenData.oldTabsOffsetY <= wmGenData.tabsOffsetY) {
                // NOTE: Uninline.
                wmInterfaceScrollTabsStop();
            }
        } else {
            if (wmGenData.oldTabsOffsetY >= wmGenData.tabsOffsetY) {
                // NOTE: Uninline.
                wmInterfaceScrollTabsStop();
            }
        }
    }
}

// 0x4C2324
static int wmInterfaceInit()
{
    int fid;

    wmLastRndTime = getTicks();

    // SFALL: Fix default worldmap font.
    // CE: This setting affects only city names. In Sfall it's configurable via
    // WorldMapFontPatch and is turned off by default.
    wmGenData.oldFont = fontGetCurrent();
    fontSetCurrent(108);

    _map_save_in_game(true);

    // Use loaded offsets instead of hardcoded values
    const int worldmapWindowWidth = gOffsets.windowWidth;
    const int worldmapWindowHeight = gOffsets.windowHeight;

    const char* backgroundSoundFileName;
    if (IS_FALLOUT_1()) {
        backgroundSoundFileName = wmGenData.isInCar ? "20car" : "03wrldmp"; // keep the car music just in case
    } else {
        backgroundSoundFileName = wmGenData.isInCar ? "20car" : "23world";
    }
    _gsound_background_play_level_music(backgroundSoundFileName, GSOUND_LIMIT_AFTER);

    // CE: Hide entire interface, not just indicator bar, and disable tile
    // engine.
    interfaceBarHide();
    tileDisable();
    isoDisable();
    colorCycleDisable();
    gameMouseSetCursor(MOUSE_CURSOR_ARROW);

    // CE: Clear map window.
    windowFill(gIsoWindow,
        0,
        0,
        windowGetWidth(gIsoWindow),
        windowGetHeight(gIsoWindow),
        _colorTable[COL_BLACK]);
    windowRefresh(gIsoWindow);

    // CE: Stop all animations.
    animationStop();

    int worldmapWindowX = (screenGetWidth() - worldmapWindowWidth) / 2;
    int worldmapWindowY = (screenGetHeight() - worldmapWindowHeight) / 2;
    wmBkWin = windowCreate(worldmapWindowX, worldmapWindowY, worldmapWindowWidth, worldmapWindowHeight, _colorTable[COL_BLACK], WINDOW_MOVE_ON_TOP);
    if (wmBkWin == -1) {
        return -1;
    }

    fid = artGetFidWithVariant(OBJ_TYPE_INTERFACE, wmElements()->backgroundFid, gameIsWidescreen());

    if (!_backgroundFrmImage.lock(fid)) {
        return -1;
    }

    wmBkWinBuf = windowGetBuffer(wmBkWin);
    if (wmBkWinBuf == nullptr) {
        return -1;
    }

    // CE: Allocate offscreen buffer for safe city overlay rendering
    wmOverlayOffscreenBuf = (unsigned char*)internal_malloc(WM_OVERLAY_BUFFER_SIZE * WM_OVERLAY_BUFFER_SIZE);
    if (wmOverlayOffscreenBuf == nullptr) {
        return -1;
    }

    blitBufferToBuffer(_backgroundFrmImage.getData(),
        _backgroundFrmImage.getWidth(),
        _backgroundFrmImage.getHeight(),
        _backgroundFrmImage.getWidth(),
        wmBkWinBuf,
        gOffsets.windowWidth);

    if (wmElements()->hasCitySizeCircles) {
        for (int citySize = 0; citySize < CITY_SIZE_COUNT; citySize++) {
            CitySizeDescription* citySizeDescription = &(wmSphereData[citySize]);
            if (!citySizeDescription->frmImage.lock(citySizeDescription->fid)) {
                return -1;
            }
        }
    }

    // hotspot1.frm - town map selector shape #1
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->hotspotNormalFid, 0, 0, 0);
    if (!wmGenData.hotspotNormalFrmImage.lock(fid)) {
        return -1;
    }

    // hotspot2.frm - town map selector shape #2
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->hotspotPressedFid, 0, 0, 0);
    if (!wmGenData.hotspotPressedFrmImage.lock(fid)) {
        return -1;
    }

    // wmaptarg.frm - world map move target maker #1
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->destinationMarkerFid, 0, 0, 0);
    if (!wmGenData.destinationMarkerFrmImage.lock(fid)) {
        return -1;
    }

    // wmaploc.frm - world map location marker
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->locationMarkerFid, 0, 0, 0);
    if (!wmGenData.locationMarkerFrmImage.lock(fid)) {
        return -1;
    }

    for (int index = 0; index < WORLD_MAP_ENCOUNTER_FRM_COUNT; index++) {
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->encounterCursorFid[index], 0, 0, 0);
        if (!wmGenData.encounterCursorFrmImages[index].lock(fid)) {
            return -1;
        }
    }

    for (int index = 0; index < wmMaxTileNum; index++) {
        wmTileInfoList[index].handle = INVALID_CACHE_ENTRY;
    }

    if (wmElements()->hasTownTabs) {
        // wmtabs.frm - worldmap town tabs underlay
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->tabsBackgroundFid, 0, 0, 0);
        if (!wmGenData.tabsBackgroundFrmImage.lock(fid)) {
            return -1;
        }

        // wmtbedge.frm - worldmap town tabs edging overlay
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->tabsBorderFid, 0, 0, 0);
        if (!wmGenData.tabsBorderFrmImage.lock(fid)) {
            return -1;
        }
    }

    if (wmElements()->hasDayNightDial) {
        // wmdial.frm - worldmap night/day dial
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->dialFid, 0, 0, 0);
        wmGenData.dialFrm = artLock(fid, &(wmGenData.dialFrmHandle));
        if (wmGenData.dialFrm == nullptr) {
            return -1;
        }

        wmGenData.dialFrmWidth = artGetWidth(wmGenData.dialFrm, 0, 0);
        wmGenData.dialFrmHeight = artGetHeight(wmGenData.dialFrm, 0, 0);
    }

    if (wmElements()->hasCar) {
        // wmscreen - worldmap overlay screen
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->carOverlayFid, 0, 0, 0);
        if (!wmGenData.carOverlayFrmImage.lock(fid)) {
            return -1;
        }
    }

    if (wmElements()->hasGlobeOverlay) {
        // wmglobe.frm - worldmap globe stamp overlay
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->globeOverlayFid, 0, 0, 0);
        if (!wmGenData.globeOverlayFrmImage.lock(fid)) {
            return -1;
        }
    }

    // lilredup.frm - little red button up
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->redButtonNormalFid, 0, 0, 0);
    wmGenData.redButtonNormalFrmImage.lock(fid);

    // lilreddn.frm - little red button down
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->redButtonPressedFid, 0, 0, 0);
    wmGenData.redButtonPressedFrmImage.lock(fid);

    // months.frm - month strings for pip boy
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->monthsFid, 0, 0, 0);
    if (!wmGenData.monthsFrmImage.lock(fid)) {
        return -1;
    }

    // numbers.frm - numbers for the hit points and fatigue counters
    fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->numbersFid, 0, 0, 0);
    if (!wmGenData.numbersFrmImage.lock(fid)) {
        return -1;
    }

    if (wmElements()->hasTownWorldSwitchButton) {
        // create town/world switch button
        int switchBtn = buttonCreate(wmBkWin,
            gOffsets.townWorldSwitchX,
            gOffsets.townWorldSwitchY,
            wmGenData.redButtonNormalFrmImage.getWidth(),
            wmGenData.redButtonNormalFrmImage.getHeight(),
            -1,
            -1,
            -1,
            KEY_UPPERCASE_T,
            wmGenData.redButtonNormalFrmImage.getData(),
            wmGenData.redButtonPressedFrmImage.getData(),
            nullptr,
            BUTTON_FLAG_TRANSPARENT);

        // SFALL: Add missing button sounds.
        if (switchBtn != -1) {
            buttonSetCallbacks(switchBtn, _gsound_red_butt_press, _gsound_red_butt_release);
        }
    }

    if (wmElements()->useF1Chrome) {
        for (int index = 0; index < 12; index++) {
            wmF1TownButtonIds[index] = buttonCreate(wmBkWin,
                WM_F1_BUTTON_X,
                wmF1BttnYtab[index],
                WM_F1_BUTTON_SIZE,
                WM_F1_BUTTON_SIZE,
                -1, -1, -1,
                500 + index,
                wmGenData.redButtonNormalFrmImage.getData(),
                wmGenData.redButtonPressedFrmImage.getData(),
                nullptr,
                BUTTON_FLAG_TRANSPARENT);

            if (wmF1TownButtonIds[index] != -1) {
                buttonSetCallbacks(wmF1TownButtonIds[index], _gsound_red_butt_press, _gsound_red_butt_release);
            }
        }
    }

    if (wmElements()->hasQuickDestinations) {
        for (int index = 0; index < 7; index++) {
            wmTownMapSubButtonIds[index] = buttonCreate(wmBkWin,
                gOffsets.destListX,
                gOffsets.destListFirstY + gOffsets.destListSpacing * index,
                wmGenData.redButtonNormalFrmImage.getWidth(),
                wmGenData.redButtonNormalFrmImage.getHeight(),
                -1,
                -1,
                -1,
                KEY_CTRL_F1 + index,
                wmGenData.redButtonNormalFrmImage.getData(),
                wmGenData.redButtonPressedFrmImage.getData(),
                nullptr,
                BUTTON_FLAG_TRANSPARENT);

            // SFALL: Add missing button sounds.
            if (wmTownMapSubButtonIds[index] != -1) {
                buttonSetCallbacks(wmTownMapSubButtonIds[index], _gsound_red_butt_press, _gsound_red_butt_release);
            }
        }
    } else {
        for (int index = 0; index < 7; index++) {
            wmTownMapSubButtonIds[index] = -1;
        }
    }

    if (wmElements()->hasScrollButtons) {
        for (int index = 0; index < WORLDMAP_ARROW_FRM_COUNT; index++) {
            fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->scrollUpFid[index], 0, 0, 0);
            if (!wmGenData.scrollUpButtonFrmImages[index].lock(fid)) {
                return -1;
            }
        }

        for (int index = 0; index < WORLDMAP_ARROW_FRM_COUNT; index++) {
            fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->scrollDownFid[index], 0, 0, 0);
            if (!wmGenData.scrollDownButtonFrmImages[index].lock(fid)) {
                return -1;
            }
        }

        // Scroll up button.
        int scrollUpBtn = buttonCreate(wmBkWin,
            gOffsets.scrollUpX,
            gOffsets.scrollUpY,
            wmGenData.scrollUpButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getWidth(),
            wmGenData.scrollUpButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getHeight(),
            -1,
            -1,
            -1,
            KEY_CTRL_ARROW_UP,
            wmGenData.scrollUpButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getData(),
            wmGenData.scrollUpButtonFrmImages[WORLDMAP_ARROW_FRM_PRESSED].getData(),
            nullptr,
            BUTTON_FLAG_TRANSPARENT);

        // SFALL: Add missing button sounds.
        if (scrollUpBtn != -1) {
            buttonSetCallbacks(scrollUpBtn, _gsound_red_butt_press, _gsound_red_butt_release);
        }

        // Scroll down button.
        int scrollDownBtn = buttonCreate(wmBkWin,
            gOffsets.scrollDownX,
            gOffsets.scrollDownY,
            wmGenData.scrollDownButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getWidth(),
            wmGenData.scrollDownButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getHeight(),
            -1,
            -1,
            -1,
            KEY_CTRL_ARROW_DOWN,
            wmGenData.scrollDownButtonFrmImages[WORLDMAP_ARROW_FRM_NORMAL].getData(),
            wmGenData.scrollDownButtonFrmImages[WORLDMAP_ARROW_FRM_PRESSED].getData(),
            nullptr,
            BUTTON_FLAG_TRANSPARENT);

        // SFALL: Add missing button sounds.
        if (scrollDownBtn != -1) {
            buttonSetCallbacks(scrollDownBtn, _gsound_red_butt_press, _gsound_red_butt_release);
        }
    }

    if (wmElements()->hasCar && wmGenData.isInCar) {
        // wmcarmve.frm - worldmap car movie
        fid = buildFid(OBJ_TYPE_INTERFACE, wmElements()->carMovieFid, 0, 0, 0);
        wmGenData.carImageFrm = artLock(fid, &(wmGenData.carImageFrmHandle));
        if (wmGenData.carImageFrm == nullptr) {
            return -1;
        }

        wmGenData.carImageFrmWidth = artGetWidth(wmGenData.carImageFrm, 0, 0);
        wmGenData.carImageFrmHeight = artGetHeight(wmGenData.carImageFrm, 0, 0);
    }

    tickersAdd(wmMouseBkProc);

    if (wmMakeTabsLabelList(&wmLabelList, &wmLabelCount) == -1) {
        return -1;
    }

    wmInterfaceWasInitialized = 1;

    if (wmInterfaceRefresh() == -1) {
        return -1;
    }

    windowRefresh(wmBkWin);
    scriptsDisable();
    _scr_remove_all();

    return 0;
}

// 0x4C2E44
static int wmInterfaceExit()
{
    int i;
    TileInfo* tile;

    tickersRemove(wmMouseBkProc);

    if (wmElements()->useF1Chrome) {
        for (int index = 0; index < 12; index++) {
            if (wmF1TownButtonIds[index] != -1) {
                buttonDestroy(wmF1TownButtonIds[index]);
                wmF1TownButtonIds[index] = -1;
            }
        }
    }

    _backgroundFrmImage.unlock();

    if (wmBkWin != -1) {
        windowDestroy(wmBkWin);
        wmBkWin = -1;
    }

    wmGenData.hotspotNormalFrmImage.unlock();
    wmGenData.hotspotPressedFrmImage.unlock();

    wmGenData.destinationMarkerFrmImage.unlock();
    wmGenData.locationMarkerFrmImage.unlock();

    for (i = 0; i < 4; i++) {
        wmGenData.encounterCursorFrmImages[i].unlock();
    }

    for (i = 0; i < CITY_SIZE_COUNT; i++) {
        CitySizeDescription* citySizeDescription = &(wmSphereData[i]);
        citySizeDescription->frmImage.unlock();
    }

    for (i = 0; i < wmMaxTileNum; i++) {
        tile = &(wmTileInfoList[i]);
        if (tile->handle != INVALID_CACHE_ENTRY) {
            artUnlock(tile->handle);
            tile->handle = INVALID_CACHE_ENTRY;
            tile->data = nullptr;

            if (tile->walkMaskData != nullptr) {
                internal_free(tile->walkMaskData);
                tile->walkMaskData = nullptr;
            }
        }
    }

    wmGenData.tabsBackgroundFrmImage.unlock();
    wmGenData.tabsBorderFrmImage.unlock();

    if (wmGenData.dialFrm != nullptr) {
        artUnlock(wmGenData.dialFrmHandle);
        wmGenData.dialFrmHandle = INVALID_CACHE_ENTRY;
        wmGenData.dialFrm = nullptr;
    }

    wmGenData.carOverlayFrmImage.unlock();
    wmGenData.globeOverlayFrmImage.unlock();

    wmGenData.redButtonNormalFrmImage.unlock();
    wmGenData.redButtonPressedFrmImage.unlock();

    for (i = 0; i < 2; i++) {
        wmGenData.scrollUpButtonFrmImages[i].unlock();
        wmGenData.scrollDownButtonFrmImages[i].unlock();
    }

    wmGenData.monthsFrmImage.unlock();
    wmGenData.numbersFrmImage.unlock();

    if (wmGenData.carImageFrm != nullptr) {
        artUnlock(wmGenData.carImageFrmHandle);
        wmGenData.carImageFrmHandle = INVALID_CACHE_ENTRY;
        wmGenData.carImageFrm = nullptr;

        wmGenData.carImageFrmWidth = 0;
        wmGenData.carImageFrmHeight = 0;
    }

    wmGenData.encounterIconIsVisible = false;
    wmGenData.encounterMapId = -1;
    wmGenData.encounterTableId = -1;
    wmGenData.encounterEntryId = -1;

    // CE: Enable tile engine and interface.
    interfaceBarShow();
    tileEnable();
    isoEnable();
    colorCycleEnable();

    fontSetCurrent(wmGenData.oldFont);

    // NOTE: Uninline.
    wmFreeTabsLabelList(&wmLabelList, &wmLabelCount);

    // CE: Free offscreen buffer for safe city overlay rendering
    if (wmOverlayOffscreenBuf != nullptr) {
        internal_free(wmOverlayOffscreenBuf);
        wmOverlayOffscreenBuf = nullptr;
    }

    wmInterfaceWasInitialized = 0;

    scriptsEnable();

    return 0;
}

// NOTE: Inlined.
//
// 0x4C31E8
static int wmInterfaceScroll(int dx, int dy, bool* successPtr)
{
    return wmInterfaceScrollPixel(20, 20, dx, dy, successPtr, 1);
}

// FIXME: There is small bug in this function. There is [success] flag returned
// by reference so that calling code can update scrolling mouse cursor to invalid
// range. It works OK on straight directions. But in diagonals when scrolling in
// one direction is possible (and in fact occured), it will still be reported as
// error.
//
// 0x4C3200
static int wmInterfaceScrollPixel(int stepX, int stepY, int dx, int dy, bool* success, bool shouldRefresh)
{
    if (success != nullptr) {
        *success = true;
    }

    if (dy < 0) {
        if (wmWorldOffsetY > 0) {
            wmWorldOffsetY -= stepY;
            if (wmWorldOffsetY < 0) {
                wmWorldOffsetY = 0;
            }
        } else {
            if (success != nullptr) {
                *success = false;
            }
        }
    } else if (dy > 0) {
        if (wmWorldOffsetY < wmGenData.viewportMaxY) {
            wmWorldOffsetY += stepY;
            if (wmWorldOffsetY > wmGenData.viewportMaxY) {
                wmWorldOffsetY = wmGenData.viewportMaxY;
            }
        } else {
            if (success != nullptr) {
                *success = false;
            }
        }
    }

    if (dx < 0) {
        if (wmWorldOffsetX > 0) {
            wmWorldOffsetX -= stepX;
            if (wmWorldOffsetX < 0) {
                wmWorldOffsetX = 0;
            }
        } else {
            if (success != nullptr) {
                *success = false;
            }
        }
    } else if (dx > 0) {
        if (wmWorldOffsetX < wmGenData.viewportMaxX) {
            wmWorldOffsetX += stepX;
            if (wmWorldOffsetX > wmGenData.viewportMaxX) {
                wmWorldOffsetX = wmGenData.viewportMaxX;
            }
        } else {
            if (success != nullptr) {
                *success = false;
            }
        }
    }

    if (shouldRefresh) {
        if (wmInterfaceRefresh() == -1) {
            return -1;
        }
    }

    return 0;
}

// 0x4C32EC
static void wmMouseBkProc()
{
    static unsigned int lastTime = 0;
    static bool couldScroll = true;

    int x, y;
    mouseGetPositionInWindow(wmBkWin, &x, &y);
    int winWidth = windowGetWidth(wmBkWin);
    int winHeight = windowGetHeight(wmBkWin);

    int dx = 0;
    if (x == winWidth - 1) {
        dx = 1;
    } else if (x == 0) {
        dx = -1;
    }

    int dy = 0;
    if (y == winHeight - 1) {
        dy = 1;
    } else if (y == 0) {
        dy = -1;
    }

    int oldMouseCursor = gameMouseGetCursor();
    int newMouseCursor = oldMouseCursor;

    if (dx != 0 || dy != 0) {
        if (dx > 0) {
            if (dy > 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_SE;
            else if (dy < 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_NE;
            else
                newMouseCursor = MOUSE_CURSOR_SCROLL_E;
        } else if (dx < 0) {
            if (dy > 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_SW;
            else if (dy < 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_NW;
            else
                newMouseCursor = MOUSE_CURSOR_SCROLL_W;
        } else {
            if (dy < 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_N;
            else if (dy > 0)
                newMouseCursor = MOUSE_CURSOR_SCROLL_S;
        }

        unsigned int tick = _get_bk_time();
        if (getTicksBetween(tick, lastTime) > 50) {
            lastTime = _get_bk_time();
            wmInterfaceScroll(dx, dy, &couldScroll);
        }
        if (!couldScroll) {
            newMouseCursor += 8;
        }
    } else {
        if (oldMouseCursor != MOUSE_CURSOR_ARROW) {
            newMouseCursor = MOUSE_CURSOR_ARROW;
        }
    }

    if (oldMouseCursor != newMouseCursor) {
        gameMouseSetCursor(newMouseCursor);
    }
}

// NOTE: Inlined.
//
// 0x4C340C
static int wmMarkSubTileOffsetVisited(int tile, int subtileX, int subtileY, int offsetX, int offsetY)
{
    return wmMarkSubTileOffsetVisitedFunc(tile, subtileX, subtileY, offsetX, offsetY, SUBTILE_STATE_VISITED);
}

// NOTE: Inlined.
//
// 0x4C3420
static int wmMarkSubTileOffsetKnown(int tile, int subtileX, int subtileY, int offsetX, int offsetY)
{
    return wmMarkSubTileOffsetVisitedFunc(tile, subtileX, subtileY, offsetX, offsetY, SUBTILE_STATE_KNOWN);
}

// 0x4C3434
static int wmMarkSubTileOffsetVisitedFunc(int tile, int subtileX, int subtileY, int offsetX, int offsetY, int subtileState)
{
    int actualTile;
    int actualSubtileX;
    int actualSubtileY;
    TileInfo* tileInfo;
    SubtileInfo* subtileInfo;

    actualSubtileX = subtileX + offsetX;
    actualTile = tile;
    actualSubtileY = subtileY + offsetY;

    if (actualSubtileX >= 0) {
        if (actualSubtileX >= SUBTILE_GRID_WIDTH) {
            if (tile % wmNumHorizontalTiles == wmNumHorizontalTiles - 1) {
                return -1;
            }

            actualTile = tile + 1;
            actualSubtileX %= SUBTILE_GRID_WIDTH;
        }
    } else {
        if (!(tile % wmNumHorizontalTiles)) {
            return -1;
        }

        actualSubtileX += SUBTILE_GRID_WIDTH;
        actualTile = tile - 1;
    }

    if (actualSubtileY >= 0) {
        if (actualSubtileY >= SUBTILE_GRID_HEIGHT) {
            if (actualTile > wmMaxTileNum - wmNumHorizontalTiles - 1) {
                return -1;
            }

            actualTile += wmNumHorizontalTiles;
            actualSubtileY %= SUBTILE_GRID_HEIGHT;
        }
    } else {
        if (actualTile < wmNumHorizontalTiles) {
            return -1;
        }

        actualSubtileY += SUBTILE_GRID_HEIGHT;
        actualTile -= wmNumHorizontalTiles;
    }

    tileInfo = &(wmTileInfoList[actualTile]);
    subtileInfo = &(tileInfo->subtiles[actualSubtileY][actualSubtileX]);
    if (subtileState != SUBTILE_STATE_KNOWN || subtileInfo->state == SUBTILE_STATE_UNKNOWN) {
        subtileInfo->state = subtileState;
    }

    return 0;
}

// 0x4C3550
static void wmMarkSubTileRadiusVisited(int x, int y)
{
    int radius = 1;

    if (perkHasRank(gDude, PERK_SCOUT)) {
        radius = 2;
    }

    wmSubTileMarkRadiusVisited(x, y, radius);
}

// 0x4C35A8
int wmSubTileMarkRadiusVisited(int x, int y, int radius)
{
    int tile;
    int subtileX;
    int subtileY;
    int offsetX;
    int offsetY;
    SubtileInfo* subtile;

    tile = x / WM_TILE_WIDTH % wmNumHorizontalTiles + y / WM_TILE_HEIGHT * wmNumHorizontalTiles;
    subtileX = x % WM_TILE_WIDTH / WM_SUBTILE_SIZE;
    subtileY = y % WM_TILE_HEIGHT / WM_SUBTILE_SIZE;

    for (offsetY = -radius; offsetY <= radius; offsetY++) {
        for (offsetX = -radius; offsetX <= radius; offsetX++) {
            // NOTE: Uninline.
            wmMarkSubTileOffsetKnown(tile, subtileX, subtileY, offsetX, offsetY);
        }
    }

    subtile = &(wmTileInfoList[tile].subtiles[subtileY][subtileX]);
    subtile->state = SUBTILE_STATE_VISITED;

    switch (subtile->fill) {
    case SUBTILE_FILL_S:
        while (subtileY-- > 0) {
            // NOTE: Uninline.
            wmMarkSubTileOffsetVisited(tile, subtileX, subtileY, 0, 0);
        }
        break;
    case SUBTILE_FILL_W:
        while (subtileX-- >= 0) {
            // NOTE: Uninline.
            wmMarkSubTileOffsetVisited(tile, subtileX, subtileY, 0, 0);
        }

        if (tile % wmNumHorizontalTiles > 0) {
            for (subtileX = 0; subtileX < SUBTILE_GRID_WIDTH; subtileX++) {
                // NOTE: Uninline.
                wmMarkSubTileOffsetVisited(tile - 1, subtileX, subtileY, 0, 0);
            }
        }
        break;
    }

    return 0;
}

// 0x4C3740
int wmSubTileGetVisitedState(int x, int y, int* statePtr)
{
    TileInfo* tile;
    SubtileInfo* subtile;

    tile = &(wmTileInfoList[y / WM_TILE_HEIGHT * wmNumHorizontalTiles + x / WM_TILE_WIDTH % wmNumHorizontalTiles]);
    subtile = &(tile->subtiles[y % WM_TILE_HEIGHT / WM_SUBTILE_SIZE][x % WM_TILE_WIDTH / WM_SUBTILE_SIZE]);
    *statePtr = subtile->state;

    return 0;
}

// Load tile art if needed.
//
// 0x4C37EC
static int wmTileGrabArt(int tileIdx)
{
    TileInfo* tile = &(wmTileInfoList[tileIdx]);
    if (tile->data != nullptr) {
        return 0;
    }

    tile->data = artLockFrameData(tile->fid, 0, 0, &(tile->handle));
    if (tile->data != nullptr) {
        return 0;
    }

    wmInterfaceExit();

    return -1;
}

// 0x4C3830
static int wmInterfaceRefresh()
{
    if (wmInterfaceWasInitialized != 1) {
        return 0;
    }

    int v17 = wmWorldOffsetX % WM_TILE_WIDTH;
    int v18 = wmWorldOffsetY % WM_TILE_HEIGHT;
    int v20 = WM_TILE_HEIGHT - v18;
    int v21 = WM_TILE_WIDTH * v18;
    int v19 = WM_TILE_WIDTH - v17;

    // Render tiles.
    int y = 0;
    int x = 0;
    int v0 = wmWorldOffsetY / WM_TILE_HEIGHT * wmNumHorizontalTiles + wmWorldOffsetX / WM_TILE_WIDTH % wmNumHorizontalTiles;
    while (y < gOffsets.viewHeight) {
        x = 0;
        int v23 = 0;
        int height;
        while (x < gOffsets.viewWidth) {
            bool isVoid = wmTileInfoList[v0].fid == -1;
            if (!isVoid && wmTileGrabArt(v0) == -1) {
                return -1;
            }

            int width = WM_TILE_WIDTH;

            int srcX = 0;
            if (x == 0) {
                srcX = v17;
                width = v19;
            }

            if (width + x > gOffsets.viewWidth) {
                width = gOffsets.viewWidth - x;
            }

            height = WM_TILE_HEIGHT;
            if (y == 0) {
                height = v20;
                srcX += v21;
            }

            if (height + y > gOffsets.viewHeight) {
                height = gOffsets.viewHeight - y;
            }

            TileInfo* tileInfo = &(wmTileInfoList[v0]);
            unsigned char* dest = wmBkWinBuf + gOffsets.windowWidth * (y + gOffsets.viewY) + gOffsets.viewX + x;
            if (isVoid) {
                bufferFill(dest, width, height, gOffsets.windowWidth, _colorTable[COL_BLACK]);
            } else {
                blitBufferToBuffer(tileInfo->data + srcX,
                    width,
                    height,
                    WM_TILE_WIDTH,
                    dest,
                    gOffsets.windowWidth);
            }
            v0++;

            x += width;
            v23++;
        }

        v0 += wmNumHorizontalTiles - v23;
        y += height;
    }

    // Render cities.
    for (int index = 0; index < wmMaxAreaNum; index++) {
        CityInfo* cityInfo = &(wmAreaInfoList[index]);
        if (cityInfo->state != CITY_STATE_UNKNOWN) {
            CitySizeDescription* citySizeDescription = &(wmSphereData[cityInfo->size]);
            int cityX = cityInfo->x - wmWorldOffsetX;
            int cityY = cityInfo->y - wmWorldOffsetY;
            // CE: Use safe overlay drawing with proper bounds checking instead of hardcoded limits
            wmInterfaceDrawCircleOverlaySafe(cityInfo, citySizeDescription, wmBkWinBuf, cityX, cityY);
        }
    }

    // Hide unknown subtiles, dim unvisited.
    int v25 = wmWorldOffsetX / WM_TILE_WIDTH % wmNumHorizontalTiles + wmWorldOffsetY / WM_TILE_HEIGHT * wmNumHorizontalTiles;
    int v30 = 0;
    while (v30 < gOffsets.viewHeight) {
        int v24 = 0;
        int v33 = 0;
        int v29;
        while (v33 < gOffsets.viewWidth) {
            int v31 = WM_TILE_WIDTH;
            if (v33 == 0) {
                v31 = WM_TILE_WIDTH - v17;
            }

            if (v33 + v31 > gOffsets.viewWidth) {
                v31 = gOffsets.viewWidth - v33;
            }

            v29 = WM_TILE_HEIGHT;
            if (v30 == 0) {
                v29 -= v18;
            }

            if (v30 + v29 > gOffsets.viewHeight) {
                v29 = gOffsets.viewHeight - v30;
            }

            int v32;
            if (v30 != 0) {
                v32 = gOffsets.viewY;
            } else {
                v32 = gOffsets.viewY - v18;
            }

            int v13 = 0;
            int v34 = v30 + v32;

            for (int row = 0; row < SUBTILE_GRID_HEIGHT; row++) {
                int v35;
                if (v33 != 0) {
                    v35 = gOffsets.viewX;
                } else {
                    v35 = gOffsets.viewX - v17;
                }

                int v15 = v33 + v35;
                for (int column = 0; column < SUBTILE_GRID_WIDTH; column++) {
                    TileInfo* tileInfo = &(wmTileInfoList[v25]);
                    wmInterfaceDrawSubTileList(tileInfo, column, row, v15, v34, 1);

                    v15 += WM_SUBTILE_SIZE;
                    v35 += WM_SUBTILE_SIZE;
                }

                v32 += WM_SUBTILE_SIZE;
                v34 += WM_SUBTILE_SIZE;
            }

            v25++;
            v24++;
            v33 += v31;
        }

        v25 += wmNumHorizontalTiles - v24;
        v30 += v29;
    }

    wmDrawCursorStopped();

    wmRefreshInterfaceOverlay(true);

    return 0;
}

// 0x4C3C9C
static void wmInterfaceRefreshDate(bool shouldRefreshWindow)
{
    int month;
    int day;
    int year;
    gameTimeGetDate(&month, &day, &year);

    month--;

    unsigned char* dest = wmBkWinBuf;

    int numbersFrmWidth = wmGenData.numbersFrmImage.getWidth();
    int numbersFrmHeight = wmGenData.numbersFrmImage.getHeight();
    unsigned char* numbersFrmData = wmGenData.numbersFrmImage.getData();

    dest += gOffsets.windowWidth * gOffsets.dateDisplayY + gOffsets.dateDisplayX;
    blitBufferToBuffer(numbersFrmData + 9 * (day / 10), 9, numbersFrmHeight, numbersFrmWidth, dest, gOffsets.windowWidth);
    blitBufferToBuffer(numbersFrmData + 9 * (day % 10), 9, numbersFrmHeight, numbersFrmWidth, dest + 9, gOffsets.windowWidth);

    int monthsFrmWidth = wmGenData.monthsFrmImage.getWidth();
    unsigned char* monthsFrmData = wmGenData.monthsFrmImage.getData();
    blitBufferToBuffer(monthsFrmData + monthsFrmWidth * 15 * month, 29, 14, 29, dest + gOffsets.windowWidth + 26, gOffsets.windowWidth);

    dest += 98;
    for (int index = 0; index < 4; index++) {
        dest -= 9;
        blitBufferToBuffer(numbersFrmData + 9 * (year % 10), 9, numbersFrmHeight, numbersFrmWidth, dest, gOffsets.windowWidth);
        year /= 10;
    }

    int gameTimeHour = gameTimeGetHour();
    dest += 72;
    for (int index = 0; index < 4; index++) {
        blitBufferToBuffer(numbersFrmData + 9 * (gameTimeHour % 10), 9, numbersFrmHeight, numbersFrmWidth, dest, gOffsets.windowWidth);
        dest -= 9;
        gameTimeHour /= 10;
    }

    if (shouldRefreshWindow) {
        Rect rect;
        rect.left = gOffsets.dateDisplayX;
        rect.top = gOffsets.dateDisplayY;
        rect.bottom = numbersFrmHeight + gOffsets.dateDisplayY;
        rect.right = gOffsets.dateDisplayX + gOffsets.dateDisplayWidth;
        windowRefreshRect(wmBkWin, &rect);
    }
}

// 0x4C3F00
static int wmMatchWorldPosToArea(int x, int y, int* areaIdxPtr)
{
    int v3 = y + gOffsets.viewY;
    int v4 = x + gOffsets.viewX;

    // First, check the car-out-of-gas area (if it exists and is known)
    CityInfo* carCity = &(wmAreaInfoList[CITY_CAR_OUT_OF_GAS]);
    if (carCity->state) {
        CitySizeDescription* citySizeDescription = &(wmSphereData[carCity->size]);
        if (v4 >= carCity->x && v3 >= carCity->y && v4 <= carCity->x + citySizeDescription->frmImage.getWidth() && v3 <= carCity->y + citySizeDescription->frmImage.getHeight()) {
            *areaIdxPtr = CITY_CAR_OUT_OF_GAS;
            return 0;
        }
    }

    // Then normal areas (towns, etc.)
    int index;
    for (index = 0; index < wmMaxAreaNum; index++) {
        // Skip the car area to avoid duplication (already handled)
        if (index == CITY_CAR_OUT_OF_GAS) continue;

        CityInfo* city = &(wmAreaInfoList[index]);
        if (city->state) {
            if (v4 >= city->x && v3 >= city->y) {
                CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
                if (v4 <= city->x + citySizeDescription->frmImage.getWidth() && v3 <= city->y + citySizeDescription->frmImage.getHeight()) {
                    break;
                }
            }
        }
    }

    if (index == wmMaxAreaNum) {
        *areaIdxPtr = -1;
    } else {
        *areaIdxPtr = index;
    }

    return 0;
}

// CE: Safe city overlay drawing with proper bounds checking
static int wmInterfaceDrawCircleOverlaySafe(CityInfo* city, CitySizeDescription* citySizeDescription, unsigned char* dest, int xArg, int yArg)
{
    MessageListItem messageListItem;
    char name[CITY_NAME_SIZE];
    if (wmAreaIsKnown(city->areaId)) {
        wmGetAreaName(city, name);
    } else {
        strncpy(name, getmsg(&wmMsgFile, &messageListItem, 1004), CITY_NAME_SIZE - 1);
        name[CITY_NAME_SIZE - 1] = '\0';
    }

    // Basic dimensions
    int circleWidth = citySizeDescription->frmImage.getWidth();
    int circleHeight = citySizeDescription->frmImage.getHeight();
    int textWidth = fontGetStringWidth(name);
    int textHeight = fontGetLineHeight();
    const int spacing = 3;

    // 1. Relative Ideal Positions (Origin at 0,0 for circle's top-left)
    int xTextRel = (circleWidth - textWidth) / 2;
    int yTextRel = circleHeight + spacing;

    // 2. Content Bounding Box (Relative to circle's 0,0 origin)
    int contentMinXRel = std::min(0, xTextRel);
    int contentMaxXRel = std::max(circleWidth, xTextRel + textWidth);

    int contentActualWidth = contentMaxXRel - contentMinXRel;
    int contentActualHeight = circleHeight + spacing + textHeight;

    // Viewport boundaries
    int viewportLeft = gOffsets.viewX;
    int viewportTop = gOffsets.viewY;
    int viewportRight = gOffsets.viewX + gOffsets.viewWidth;
    int viewportBottom = gOffsets.viewY + gOffsets.viewHeight;

    // Overall screen position for the content bounding box's top-left
    int screenContentBoxX = xArg + contentMinXRel;
    int screenContentBoxY = yArg; // yArg is for circle's top

    // Check if the entire content box is outside the viewport
    if (screenContentBoxX + contentActualWidth < viewportLeft || screenContentBoxX >= viewportRight || screenContentBoxY + contentActualHeight < viewportTop || screenContentBoxY >= viewportBottom) {
        return 0; // Completely outside viewport
    }

    // 3. Positioning Content Bounding Box within wmOverlayOffscreenBuf
    // This is the top-left of where our combined content will sit in the offscreen buffer.
    int bufferContentStartX = (WM_OVERLAY_BUFFER_SIZE - contentActualWidth) / 2;
    int bufferContentStartY = (WM_OVERLAY_BUFFER_SIZE - contentActualHeight) / 2;

    // Clear/prepare the offscreen buffer
    memset(wmOverlayOffscreenBuf, 0, WM_OVERLAY_BUFFER_SIZE * WM_OVERLAY_BUFFER_SIZE);

    // Copy background from main screen buffer to offscreen buffer
    // Determine the part of the screen that corresponds to our offscreen content area
    int bgCopySrcXOnScreen = screenContentBoxX;
    int bgCopySrcYOnScreen = screenContentBoxY;

    int bgCopyClippedSrcX = std::max(bgCopySrcXOnScreen, viewportLeft);
    int bgCopyClippedSrcY = std::max(bgCopySrcYOnScreen, viewportTop);

    int bgCopyClippedEndX = std::min(bgCopySrcXOnScreen + contentActualWidth, viewportRight);
    int bgCopyClippedEndY = std::min(bgCopySrcYOnScreen + contentActualHeight, viewportBottom);

    int bgFinalCopyWidth = bgCopyClippedEndX - bgCopyClippedSrcX;
    int bgFinalCopyHeight = bgCopyClippedEndY - bgCopyClippedSrcY;

    if (bgFinalCopyWidth > 0 && bgFinalCopyHeight > 0) {
        // Offset into the offscreen buffer where this background piece should go
        int bgDstXInBuffer = bufferContentStartX + (bgCopyClippedSrcX - bgCopySrcXOnScreen);
        int bgDstYInBuffer = bufferContentStartY + (bgCopyClippedSrcY - bgCopySrcYOnScreen);

        if (bgDstXInBuffer >= 0 && bgDstYInBuffer >= 0 && bgDstXInBuffer + bgFinalCopyWidth <= WM_OVERLAY_BUFFER_SIZE && bgDstYInBuffer + bgFinalCopyHeight <= WM_OVERLAY_BUFFER_SIZE) {

            blitBufferToBuffer(
                dest + bgCopyClippedSrcY * gOffsets.windowWidth + bgCopyClippedSrcX, // Source from main screen
                bgFinalCopyWidth,
                bgFinalCopyHeight,
                gOffsets.windowWidth,
                wmOverlayOffscreenBuf + bgDstYInBuffer * WM_OVERLAY_BUFFER_SIZE + bgDstXInBuffer, // Dest in offscreen
                WM_OVERLAY_BUFFER_SIZE);
        }
    }

    // 4. Absolute Drawing Coordinates within wmOverlayOffscreenBuf
    // (relative to top-left of wmOverlayOffscreenBuf)
    int circleDrawAbsX = bufferContentStartX - contentMinXRel;
    int circleDrawAbsY = bufferContentStartY; // since content_min_y_rel is 0

    int textDrawAbsX = bufferContentStartX - contentMinXRel + xTextRel;
    int textDrawAbsY = bufferContentStartY + yTextRel;

    // Draw circle onto offscreen buffer
    if (circleDrawAbsX >= 0 && circleDrawAbsY >= 0 && circleDrawAbsX + circleWidth <= WM_OVERLAY_BUFFER_SIZE && circleDrawAbsY + circleHeight <= WM_OVERLAY_BUFFER_SIZE) {
        _dark_translucent_trans_buf_to_buf(
            citySizeDescription->frmImage.getData(),
            circleWidth, circleHeight, circleWidth,
            wmOverlayOffscreenBuf,
            circleDrawAbsX, circleDrawAbsY,
            WM_OVERLAY_BUFFER_SIZE,
            0x10000, circleBlendTable, _commonGrayTable);
    }

    // F1 vanilla has no permanent city labels on the worldmap.
    // The name appears only as a hover tooltip when the mouse is over the
    // party marker (that path is in wmWorldMapFunc's hover block and stays
    // untouched). F2 draws a static label under every circle; suppress it
    // in strict-vanilla F1 mode.
    if (!IS_FALLOUT_1()) {
        if (textDrawAbsX >= 0 && textDrawAbsY >= 0 && textDrawAbsX + textWidth <= WM_OVERLAY_BUFFER_SIZE && textDrawAbsY + textHeight <= WM_OVERLAY_BUFFER_SIZE) {
            fontDrawText(
                wmOverlayOffscreenBuf + textDrawAbsY * WM_OVERLAY_BUFFER_SIZE + textDrawAbsX,
                name, textWidth, WM_OVERLAY_BUFFER_SIZE,
                _colorTable[COL_LIME_GREEN] | FONT_SHADOW);
        }
    }

    // 5. Final Blit to Screen (dest buffer)
    // Source from offscreen buffer (top-left of our centered content)
    int finalBlitSrcXOffscreen = bufferContentStartX;
    int finalBlitSrcYOffscreen = bufferContentStartY;

    // Destination on screen (top-left of where content box should appear)
    int finalBlitDstXScreen = screenContentBoxX;
    int finalBlitDstYScreen = screenContentBoxY;

    // Clip the source region for blitting based on what's visible in the viewport
    // relative to the screen_content_box origin.
    int clippedFinalSrcXOffscreen = finalBlitSrcXOffscreen + std::max(0, viewportLeft - finalBlitDstXScreen);
    int clippedFinalSrcYOffscreen = finalBlitSrcYOffscreen + std::max(0, viewportTop - finalBlitDstYScreen);

    // Clipped destination on screen
    int clippedFinalDstXScreen = std::max(finalBlitDstXScreen, viewportLeft);
    int clippedFinalDstYScreen = std::max(finalBlitDstYScreen, viewportTop);

    // Calculate width and height of the actual region to blit
    int blitWidth = std::min(finalBlitDstXScreen + contentActualWidth, viewportRight) - clippedFinalDstXScreen;
    int blitHeight = std::min(finalBlitDstYScreen + contentActualHeight, viewportBottom) - clippedFinalDstYScreen;

    if (blitWidth > 0 && blitHeight > 0 && clippedFinalSrcXOffscreen >= 0 && clippedFinalSrcYOffscreen >= 0 && clippedFinalSrcXOffscreen + blitWidth <= WM_OVERLAY_BUFFER_SIZE && clippedFinalSrcYOffscreen + blitHeight <= WM_OVERLAY_BUFFER_SIZE && clippedFinalDstXScreen >= 0 && clippedFinalDstYScreen >= 0 && clippedFinalDstXScreen + blitWidth <= gOffsets.windowWidth && clippedFinalDstYScreen + blitHeight <= gOffsets.windowHeight) {
        blitBufferToBuffer(
            wmOverlayOffscreenBuf + clippedFinalSrcYOffscreen * WM_OVERLAY_BUFFER_SIZE + clippedFinalSrcXOffscreen,
            blitWidth, blitHeight,
            WM_OVERLAY_BUFFER_SIZE,
            dest + clippedFinalDstYScreen * gOffsets.windowWidth + clippedFinalDstXScreen,
            gOffsets.windowWidth);
    }
    return 0;
}

// 0x4C3FA8
static int wmInterfaceDrawCircleOverlay(CityInfo* city, CitySizeDescription* citySizeDescription, unsigned char* dest, int x, int y)
{
    _dark_translucent_trans_buf_to_buf(citySizeDescription->frmImage.getData(),
        citySizeDescription->frmImage.getWidth(),
        citySizeDescription->frmImage.getHeight(),
        citySizeDescription->frmImage.getWidth(),
        dest,
        x,
        y,
        gOffsets.windowWidth,
        0x10000,
        circleBlendTable,
        _commonGrayTable);

    // CE: Slightly increase whitespace between cirle and city name.
    int nameY = y + citySizeDescription->frmImage.getHeight() + 3;
    int maxY = gOffsets.cityNameMaxY - fontGetLineHeight();
    if (nameY < maxY) {
        MessageListItem messageListItem;
        char name[40];
        if (wmAreaIsKnown(city->areaId)) {
            // NOTE: Uninline.
            wmGetAreaName(city, name);
        } else {
            strncpy(name, getmsg(&wmMsgFile, &messageListItem, 1004), 40);
        }

        int width = fontGetStringWidth(name);
        fontDrawText(dest + gOffsets.windowWidth * nameY + x + citySizeDescription->frmImage.getWidth() / 2 - width / 2,
            name,
            width,
            gOffsets.windowWidth,
            _colorTable[COL_LIME_GREEN] | FONT_SHADOW);
    }

    return 0;
}

// Helper function that dims specified rectangle in given buffer. It's used to
// slightly darken subtile which is known, but not visited.
//
// 0x4C40A8
static void wmInterfaceDrawSubTileRectFogged(unsigned char* dest, int width, int height, int pitch)
{
    int skipY = pitch - width;

    for (int y = 0; y < height; y++) {
        for (int x = 0; x < width; x++) {
            unsigned char color = *dest;
            *dest++ = intensityColorTable[color][75];
        }
        dest += skipY;
    }
}

// 0x4C40E4
static int wmInterfaceDrawSubTileList(TileInfo* tileInfo, int column, int row, int x, int y, int a6)
{
    SubtileInfo* subtileInfo = &(tileInfo->subtiles[row][column]);

    int destY = y;
    int destX = x;

    int height = WM_SUBTILE_SIZE;
    if (y < gOffsets.viewY) {
        if (y < 0) {
            height = y + 29;
        } else {
            height = WM_SUBTILE_SIZE - (gOffsets.viewY - y);
        }
        destY = gOffsets.viewY;
    }

    if (height + y > gOffsets.viewY + gOffsets.viewHeight) {
        height -= height + y - (gOffsets.viewY + gOffsets.viewHeight);
    }

    int width = WM_SUBTILE_SIZE * a6;
    if (x < gOffsets.viewX) {
        destX = gOffsets.viewX;
        width -= gOffsets.viewX - x;
    }

    if (width + x > gOffsets.viewX + gOffsets.viewWidth) {
        width -= width + x - (gOffsets.viewX + gOffsets.viewWidth);
    }

    if (width > 0 && height > 0) {
        unsigned char* dest = wmBkWinBuf + gOffsets.windowWidth * destY + destX;
        switch (subtileInfo->state) {
        case SUBTILE_STATE_UNKNOWN:
            bufferFill(dest, width, height, gOffsets.windowWidth, _colorTable[COL_BLACK]);
            break;
        case SUBTILE_STATE_KNOWN:
            wmInterfaceDrawSubTileRectFogged(dest, width, height, gOffsets.windowWidth);
            break;
        }
    }

    return 0;
}

// 0x4C41EC
static int wmDrawCursorStopped()
{
    unsigned char* src;
    int width;
    int height;

    bool isWalkingNow = (wmGenData.walkDestinationX != 0 || wmGenData.walkDestinationY != 0);

    if (isWalkingNow) {
        // moving cursor
        if (wmGenData.encounterIconIsVisible) {
            src = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getData();
            width = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getWidth();
            height = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getHeight();
        } else {
            // current location (+)
            src = wmGenData.locationMarkerFrmImage.getData();
            width = wmGenData.locationMarkerFrmImage.getWidth();
            height = wmGenData.locationMarkerFrmImage.getHeight();
        }

        if (wmGenData.worldPosX >= wmWorldOffsetX && wmGenData.worldPosX < wmWorldOffsetX + gOffsets.viewWidth
            && wmGenData.worldPosY >= wmWorldOffsetY && wmGenData.worldPosY < wmWorldOffsetY + gOffsets.viewHeight) {
            blitBufferToBufferTrans(src, width, height, width, wmBkWinBuf + gOffsets.windowWidth * (gOffsets.viewY - wmWorldOffsetY + wmGenData.worldPosY - height / 2) + gOffsets.viewX - wmWorldOffsetX + wmGenData.worldPosX - width / 2, gOffsets.windowWidth);
        }

        if (wmGenData.walkDestinationX >= wmWorldOffsetX && wmGenData.walkDestinationX < wmWorldOffsetX + gOffsets.viewWidth
            && wmGenData.walkDestinationY >= wmWorldOffsetY && wmGenData.walkDestinationY < wmWorldOffsetY + gOffsets.viewHeight) {
            blitBufferToBufferTrans(wmGenData.destinationMarkerFrmImage.getData(),
                wmGenData.destinationMarkerFrmImage.getWidth(),
                wmGenData.destinationMarkerFrmImage.getHeight(),
                wmGenData.destinationMarkerFrmImage.getWidth(),
                wmBkWinBuf + gOffsets.windowWidth * (gOffsets.viewY - wmWorldOffsetY + wmGenData.walkDestinationY - wmGenData.destinationMarkerFrmImage.getHeight() / 2) + gOffsets.viewX - wmWorldOffsetX + wmGenData.walkDestinationX - wmGenData.destinationMarkerFrmImage.getWidth() / 2,
                gOffsets.windowWidth);
        }
    } else {
        if (wmGenData.encounterIconIsVisible) {
            src = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getData();
            width = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getWidth();
            height = wmGenData.encounterCursorFrmImages[wmGenData.encounterCursorId].getHeight();
        } else {
            src = wmGenData.mousePressed ? wmGenData.hotspotPressedFrmImage.getData() : wmGenData.hotspotNormalFrmImage.getData();
            width = wmGenData.hotspotNormalFrmImage.getWidth();
            height = wmGenData.hotspotNormalFrmImage.getHeight();
        }

        if (wmGenData.worldPosX >= wmWorldOffsetX && wmGenData.worldPosX < wmWorldOffsetX + gOffsets.viewWidth
            && wmGenData.worldPosY >= wmWorldOffsetY && wmGenData.worldPosY < wmWorldOffsetY + gOffsets.viewHeight) {
            blitBufferToBufferTrans(src, width, height, width, wmBkWinBuf + gOffsets.windowWidth * (gOffsets.viewY - wmWorldOffsetY + wmGenData.worldPosY - height / 2) + gOffsets.viewX - wmWorldOffsetX + wmGenData.worldPosX - width / 2, gOffsets.windowWidth);
        }
    }

    // Dotted trail rendering.
    if (settings.mod_settings.worldmap_trail_markers && !settings.enhancements.strict_vanilla) {
        static bool wasWalking = false;
        bool isWalkingNow = (wmGenData.walkDestinationX != 0 || wmGenData.walkDestinationY != 0);

        // Clear the trail when the player stops.
        if (wasWalking && !isWalkingNow) {
            gTrailDotCount = 0;
        }
        wasWalking = isWalkingNow;

        for (int i = 0; i < gTrailDotCount; i++) {
            int x = gTrailDots[i].x;
            int y = gTrailDots[i].y;
            if (x >= wmWorldOffsetX && x < wmWorldOffsetX + gOffsets.viewWidth
                && y >= wmWorldOffsetY && y < wmWorldOffsetY + gOffsets.viewHeight) {
                unsigned char* dst = wmBkWinBuf
                    + gOffsets.windowWidth * (gOffsets.viewY - wmWorldOffsetY + y)
                    + (gOffsets.viewX - wmWorldOffsetX + x);
                *dst = _colorTable[COL_RED];
            }
        }
    }

    return 0;
}

// 0x4C4490
static bool wmCursorIsVisible()
{
    return wmGenData.worldPosX >= wmWorldOffsetX
        && wmGenData.worldPosY >= wmWorldOffsetY
        && wmGenData.worldPosX < wmWorldOffsetX + gOffsets.viewWidth
        && wmGenData.worldPosY < wmWorldOffsetY + gOffsets.viewHeight;
}

// Get the display name for an area, supporting both vanilla and mod areas
// Mod areas use dynamic message IDs (0x8000-0xFFFF range), vanilla areas use original offset
static int wmGetAreaName(CityInfo* city, char* name)
{
    MessageListItem messageListItem;

    if (city->areaId < BASE_AREA_MAX) {
        const int base = IS_FALLOUT_1() ? 500 : 1500;
        if (getmsg(&gMapMessageList, &messageListItem, base + city->areaId)) {
            strncpy(name, messageListItem.text, 40);
            return 0;
        }
    } else {
        if (getmsg(&gMapMessageList, &messageListItem, city->areaId)) {
            strncpy(name, messageListItem.text, 40);
            return 0;
        }
    }

    strncpy(name, city->name, 40);
    name[39] = '\0';
    return 0;
}

// Copy city short name.
// Calls wmGetAreaName to handle mod areas
int wmGetAreaIdxName(int areaIdx, char* name)
{
    if (areaIdx < 0 || areaIdx >= wmMaxAreaNum) {
        name[0] = '\0';
        return -1;
    }

    CityInfo* city = &wmAreaInfoList[areaIdx];
    return wmGetAreaName(city, name);
}

// Check if a world area is known/visited by the player
// Enhanced to support mod areas by searching through all area slots
bool wmAreaIsKnown(int areaId)
{
    // Search through all area slots to find the one with matching areaId
    for (int i = 0; i < wmMaxAreaNum; i++) {
        if (wmAreaInfoList[i].areaId == areaId) {
            CityInfo* city = &(wmAreaInfoList[i]);

            // Use the original discovery logic:
            // Area must be visited AND in known state to be considered "known"
            if (city->visitedState) {
                if (city->state == CITY_STATE_KNOWN) {
                    return true;
                }
            }
            return false;
        }
    }

    // Area not found in the area list
    return false;
}

// 0x4C457C
int wmAreaVisitedState(int areaIdx)
{
    if (!cityIsValid(areaIdx)) {
        return 0;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    if (city->visitedState && city->state == CITY_STATE_KNOWN) {
        return city->visitedState;
    }

    return 0;
}

// 0x4C45BC
bool wmMapIsKnown(int mapIdx)
{
    int areaIdx;
    if (wmMatchAreaFromMap(mapIdx, &areaIdx) != 0) {
        return false;
    }

    int entranceIdx;
    if (wmMatchEntranceFromMap(areaIdx, mapIdx, &entranceIdx) != 0) {
        return false;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    EntranceInfo* entrance = &(city->entrances[entranceIdx]);

    if (entrance->state != 1) {
        return false;
    }

    return true;
}

// 0x4C4624
int wmAreaMarkVisited(int areaIdx)
{
    return wmAreaMarkVisitedState(areaIdx, CITY_STATE_VISITED);
}

// 0x4C4634
bool wmAreaMarkVisitedState(int areaIdx, int state)
{
    if (!cityIsValid(areaIdx)) {
        return false;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    int oldVisitedState = city->visitedState;
    if (city->state == CITY_STATE_KNOWN && state != 0) {
        wmMarkSubTileRadiusVisited(city->x, city->y);
    }

    city->visitedState = state;

    SubtileInfo* subtile;
    if (wmFindCurSubTileFromPos(city->x, city->y, &subtile) == -1) {
        return false;
    }

    if (state == 1) {
        subtile->state = SUBTILE_STATE_KNOWN;
    } else if (state == 2 && oldVisitedState == 0) {
        city->visitedState = 1;
    }

    return true;
}

// 0x4C46CC
bool wmAreaSetVisibleState(int areaIdx, int state, bool force)
{
    if (!cityIsValid(areaIdx)) {
        return false;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    if (city->lockState != LOCK_STATE_LOCKED || force) {
        city->state = state;
        return true;
    }

    return false;
}

// 0x4C4710
int wmAreaSetWorldPos(int areaIdx, int x, int y)
{
    if (!cityIsValid(areaIdx)) {
        return -1;
    }

    x += wmOriginX();
    y += wmOriginY();

    if (x < 0 || x >= WM_TILE_WIDTH * wmNumHorizontalTiles) {
        return -1;
    }

    if (y < 0 || y >= WM_TILE_HEIGHT * (wmMaxTileNum / wmNumHorizontalTiles)) {
        return -1;
    }

    CityInfo* city = &(wmAreaInfoList[areaIdx]);
    city->x = x;
    city->y = y;

    return 0;
}

// Returns current town x/y.
//
// 0x4C47A4
int wmGetPartyWorldPos(int* xPtr, int* yPtr)
{
    if (xPtr != nullptr) {
        *xPtr = wmGenData.worldPosX - wmOriginX();
    }

    if (yPtr != nullptr) {
        *yPtr = wmGenData.worldPosY - wmOriginY();
    }

    return 0;
}

// Returns current town.
//
// 0x4C47C0
int wmGetPartyCurArea(int* areaIdxPtr)
{
    if (areaIdxPtr != nullptr) {
        *areaIdxPtr = wmGenData.currentAreaId;
        return 0;
    }

    return -1;
}

// 0x4C47D8
static void wmMarkAllSubTiles(int state)
{
    for (int tileIndex = 0; tileIndex < wmMaxTileNum; tileIndex++) {
        TileInfo* tile = &(wmTileInfoList[tileIndex]);
        for (int column = 0; column < SUBTILE_GRID_HEIGHT; column++) {
            for (int row = 0; row < SUBTILE_GRID_WIDTH; row++) {
                SubtileInfo* subtile = &(tile->subtiles[column][row]);
                subtile->state = state;
            }
        }
    }
}

// 0x4C4850
void wmTownMap()
{
    wmWorldMapFunc(1);
}

// 0x4C485C
static int wmTownMapFunc(int* mapIdxPtr)
{
    *mapIdxPtr = -1;

    if (wmTownMapInit() == -1) {
        wmTownMapExit();
        return -1;
    }

    if (wmGenData.currentAreaId == -1) {
        return -1;
    }

    CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);

    for (;;) {
        sharedFpsLimiter.mark();

        int keyCode = inputGetInput();
        if (keyCode == KEY_CTRL_Q || keyCode == KEY_CTRL_X || keyCode == KEY_F10) {
            showQuitConfirmationDialog();
        }

        if (_game_user_wants_to_quit) {
            break;
        }

        if (keyCode != -1) {
            if (keyCode == KEY_ESCAPE) {
                break;
            }

            if (keyCode >= KEY_1 && keyCode < KEY_1 + city->entrancesLength) {
                EntranceInfo* entrance = &(city->entrances[keyCode - KEY_1]);

                // modConfig: Prevent using number keys to enter unvisited areas on
                // a town map.
                if (settings.mod_settings.town_map_hotkeys_fix) {
                    if (entrance->state == 0 || entrance->x == -1 || entrance->y == -1) {
                        continue;
                    }
                }

                int elevation = entrance->elevation;
                int tile = entrance->tile;
                int rotation = entrance->rotation;

                // F1 ENDGAME
                // Cathedral -> CHILDEAD / Military Base -> MBDEAD once the corresponding
                // endgame event has fired. The dead map's first start point replaces
                // the entrance location.
                *mapIdxPtr = wmF1ApplyDestroyedMapOverride(wmGenData.currentAreaId,
                    entrance->map, &elevation, &tile, &rotation);

                mapSetEnteringLocation(elevation, tile, rotation);

                break;
            }

            if (keyCode >= KEY_CTRL_F1 && keyCode <= KEY_CTRL_F7) {
                int quickDestinationIndex = wmGenData.tabsOffsetY / 27 + keyCode - KEY_CTRL_F1;
                if (quickDestinationIndex < wmLabelCount) {
                    int areaIdx = wmLabelList[quickDestinationIndex];
                    CityInfo* city = &(wmAreaInfoList[areaIdx]);
                    if (!wmAreaIsKnown(city->areaId)) {
                        break;
                    }

                    if (areaIdx != wmGenData.currentAreaId) {
                        // CE: Fix incorrect destination positioning. See
                        // `wmWorldMapFunc` for explanation.
                        CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);
                        int destX = city->x + citySizeDescription->frmImage.getWidth() / 2 - gOffsets.viewX;
                        int destY = city->y + citySizeDescription->frmImage.getHeight() / 2 - gOffsets.viewY;
                        wmPartyInitWalking(destX, destY);

                        wmGenData.mousePressed = false;

                        break;
                    }
                }
            } else {
                if (keyCode == KEY_CTRL_ARROW_UP) {
                    wmInterfaceScrollTabsStart(-gOffsets.destListSpacing);
                } else if (keyCode == KEY_CTRL_ARROW_DOWN) {
                    wmInterfaceScrollTabsStart(gOffsets.destListSpacing);
                } else if (keyCode == 2069) {
                    if (wmTownMapRefresh() == -1) {
                        return -1;
                    }
                }

                if (keyCode == KEY_UPPERCASE_T || keyCode == KEY_LOWERCASE_T || keyCode == KEY_UPPERCASE_W || keyCode == KEY_LOWERCASE_W) {
                    keyCode = KEY_ESCAPE;
                }

                if (keyCode == KEY_ESCAPE) {
                    break;
                }
            }
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    if (wmTownMapExit() == -1) {
        return -1;
    }

    return 0;
}

// 0x4C4A6C
static int wmTownMapInit()
{
    wmTownMapCurArea = wmGenData.currentAreaId;

    CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);

    if (!_townFrmImage.lock(city->mapFid)) {
        return -1;
    }

    int fid = buildFid(OBJ_TYPE_INTERFACE, 4132, 0, 0, 0);
    if (!_townBackgroundFrmImage.lock(fid)) {
        return -1;
    }

    for (int index = 0; index < city->entrancesLength; index++) {
        wmTownMapButtonId[index] = -1;
    }

    for (int index = 0; index < city->entrancesLength; index++) {
        EntranceInfo* entrance = &(city->entrances[index]);
        if (entrance->state == 0) {
            continue;
        }

        if (entrance->x == -1 || entrance->y == -1) {
            continue;
        }

        wmTownMapButtonId[index] = buttonCreate(wmBkWin,
            entrance->x + gOffsets.townMapButtonXOffset,
            entrance->y + gOffsets.townMapButtonYOffset,
            wmGenData.hotspotNormalFrmImage.getWidth(),
            wmGenData.hotspotNormalFrmImage.getHeight(),
            -1,
            2069,
            -1,
            KEY_1 + index,
            wmGenData.hotspotNormalFrmImage.getData(),
            wmGenData.hotspotPressedFrmImage.getData(),
            nullptr,
            BUTTON_FLAG_TRANSPARENT);

        if (wmTownMapButtonId[index] == -1) {
            return -1;
        }
    }

    tickersRemove(wmMouseBkProc);

    if (wmTownMapRefresh() == -1) {
        return -1;
    }

    return 0;
}

// Mod areas use dynamic message IDs, vanilla areas use original 200 + 10*area + entrance formula
// 0x4C4DA4 -> Refresh the town map display with support for both vanilla and mod areas
static int wmTownMapRefresh()
{
    // Render town grid background (handles widescreen adjustments)

    // Handle centering of townmap for widescreen or original image sizes
    int xOffset = gOffsets.townMapBgX;
    int yOffset = gOffsets.townMapBgY;
    if (_townFrmImage.getWidth() < 460 && gameIsWidescreen()) {
        xOffset = 78;
        yOffset = 10;
    }

    if (gameIsWidescreen()) {
        // _townBackgroundFrmImage provides Fallout 1 style background for small townmap sizes
        blitBufferToBuffer(_townBackgroundFrmImage.getData(),
            gOffsets.townBackgroundWidth,
            gOffsets.townBackgroundHeight,
            gOffsets.townBackgroundWidth,
            wmBkWinBuf + gOffsets.windowWidth * gOffsets.viewY + gOffsets.viewX,
            gOffsets.windowWidth);
    }

    // Render main town map frame
    blitBufferToBuffer(_townFrmImage.getData(),
        _townFrmImage.getWidth(),
        _townFrmImage.getHeight(),
        _townFrmImage.getWidth(),
        wmBkWinBuf + gOffsets.windowWidth * (gOffsets.viewY + yOffset)
            + gOffsets.viewX + xOffset,
        gOffsets.windowWidth);

    wmRefreshInterfaceOverlay(false);

    CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);

    // Process all entrances in the current area
    for (int index = 0; index < city->entrancesLength; index++) {
        EntranceInfo* entrance = &(city->entrances[index]);

        // Skip disabled or invalid entrances
        if (entrance->state == 0 || entrance->x == -1 || entrance->y == -1) {
            continue;
        }

        MessageListItem messageListItem;
        const char* displayText = nullptr;

        // Check if this area has a valid offset (mod area with sequential offsets)
        if (city->firstEntranceOffset >= 0) {
            const char* modName = wmGetAreaModName(wmGenData.currentAreaId);
            if (modName && modName[0] != '\0') {
                uint32_t baseId = generate_mod_block_base_id(MOD_BLOCK_WORLDMAP, modName, "worldmap");
                if (baseId != 0) {
                    messageListItem.num = baseId + city->firstEntranceOffset + index;
                    if (messageListGetItem(&wmMsgFile, &messageListItem)) {
                        displayText = messageListItem.text;
                    }
                }
            }
        } else if (wmGenData.currentAreaId < BASE_AREA_MAX) {
            // Vanilla area: use original formula (200 + 10*area + entrance index)
            messageListItem.num = 200 + 10 * wmGenData.currentAreaId + index;
            if (messageListGetItem(&wmMsgFile, &messageListItem)) {
                displayText = messageListItem.text;
            }
        }

        // Fallback for missing messages
        if (!displayText) {
            displayText = "Location";
        }

        // Draw entrance label
        int width = fontGetStringWidth(displayText);
        windowDrawText(wmBkWin,
            displayText,
            width,
            wmGenData.hotspotNormalFrmImage.getWidth() / 2 + entrance->x
                + gOffsets.townMapLabelXOffset - width / 2,
            wmGenData.hotspotNormalFrmImage.getHeight() + entrance->y
                + gOffsets.townMapLabelYOffset,
            _colorTable[COL_LIME_GREEN] | 0x2000000 | FONT_SHADOW);
    }

    windowRefresh(wmBkWin);
    return 0;
}

// 0x4C4D00
static int wmTownMapExit()
{
    _townFrmImage.unlock();
    _townBackgroundFrmImage.unlock();

    if (wmTownMapCurArea != -1) {
        CityInfo* city = &(wmAreaInfoList[wmTownMapCurArea]);
        for (int index = 0; index < city->entrancesLength; index++) {
            if (wmTownMapButtonId[index] != -1) {
                buttonDestroy(wmTownMapButtonId[index]);
                wmTownMapButtonId[index] = -1;
            }
        }
    }

    if (wmInterfaceRefresh() == -1) {
        return -1;
    }

    tickersAdd(wmMouseBkProc);

    return 0;
}

// 0x4C4DA4
int wmCarUseGas(int amount)
{
    if (gameGetGlobalVar(GVAR_NEW_RENO_SUPER_CAR) != 0) {
        amount -= amount * 90 / 100;
    }

    if (gameGetGlobalVar(GVAR_NEW_RENO_CAR_UPGRADE) != 0) {
        amount -= amount * 10 / 100;
    }

    if (gameGetGlobalVar(GVAR_CAR_UPGRADE_FUEL_CELL_REGULATOR) != 0) {
        amount /= 2;
    }

    wmGenData.carFuel -= amount;

    if (wmGenData.carFuel < 0) {
        wmGenData.carFuel = 0;
    }

    return 0;
}

// Returns amount of fuel that does not fit into tank.
//
// 0x4C4E34
int wmCarFillGas(int amount)
{
    if ((amount + wmGenData.carFuel) <= CAR_FUEL_MAX) {
        wmGenData.carFuel += amount;
        return 0;
    }

    int remaining = CAR_FUEL_MAX - wmGenData.carFuel;

    wmGenData.carFuel = CAR_FUEL_MAX;

    return remaining;
}

// 0x4C4E74
int wmCarGasAmount()
{
    return wmGenData.carFuel;
}

// 0x4C4E7C
bool wmCarIsOutOfGas()
{
    return wmGenData.carFuel <= 0;
}

// 0x4C4E8C
int wmCarCurrentArea()
{
    return wmGenData.currentCarAreaId;
}

// 0x4C4E94
int wmCarGiveToParty()
{
    MessageListItem messageListItem;
    memcpy(&messageListItem, &gWorldmapMessageListItem, sizeof(MessageListItem));

    if (wmGenData.carFuel <= 0) {
        // The car is out of power.
        char* msg = getmsg(&wmMsgFile, &messageListItem, 1502);
        displayMonitorAddMessage(msg);
        return -1;
    }

    wmGenData.isInCar = true;

    MapTransition transition;
    memset(&transition, 0, sizeof(transition));

    transition.map = -2;
    mapSetTransition(&transition);

    CityInfo* city = &(wmAreaInfoList[CITY_CAR_OUT_OF_GAS]);
    city->state = CITY_STATE_UNKNOWN;
    city->visitedState = 0;

    return 0;
}

// 0x4C4F28
int wmSfxMaxCount()
{
    int mapIdx = mapGetCurrentMap();
    if (mapIdx < 0 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    MapInfo* map = &(wmMapInfoList[mapIdx]);
    return map->ambientSoundEffectsLength;
}

// 0x4C4F5C
int wmSfxRollNextIdx()
{
    int mapIdx = mapGetCurrentMap();
    if (mapIdx < 0 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    MapInfo* map = &(wmMapInfoList[mapIdx]);

    int totalChances = 0;
    for (int index = 0; index < map->ambientSoundEffectsLength; index++) {
        MapAmbientSoundEffectInfo* sfx = &(map->ambientSoundEffects[index]);
        totalChances += sfx->chance;
    }

    int chance = randomBetween(0, totalChances);
    for (int index = 0; index < map->ambientSoundEffectsLength; index++) {
        MapAmbientSoundEffectInfo* sfx = &(map->ambientSoundEffects[index]);
        if (chance >= sfx->chance) {
            chance -= sfx->chance;
            continue;
        }

        return index;
    }

    return -1;
}

// 0x4C5004
int wmSfxIdxName(int sfxIdx, char** namePtr)
{
    if (namePtr == nullptr) {
        return -1;
    }

    *namePtr = nullptr;

    int mapIdx = mapGetCurrentMap();
    if (mapIdx < 0 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    MapInfo* map = &(wmMapInfoList[mapIdx]);
    if (sfxIdx < 0 || sfxIdx >= map->ambientSoundEffectsLength) {
        return -1;
    }

    MapAmbientSoundEffectInfo* ambientSoundEffectInfo = &(map->ambientSoundEffects[sfxIdx]);
    *namePtr = ambientSoundEffectInfo->name;

    // Remap bird sounds for night.
    int remapped = 0;
    if (strcmp(ambientSoundEffectInfo->name, "brdchir1") == 0) {
        remapped = 1;
    } else if (strcmp(ambientSoundEffectInfo->name, "brdchirp") == 0) {
        remapped = 2;
    }

    if (remapped != 0) {
        int dayPart;

        int gameTimeHour = gameTimeGetHour();
        if (gameTimeHour <= 600 || gameTimeHour >= 1800) {
            dayPart = DAY_PART_NIGHT;
        } else if (gameTimeHour >= 1200) {
            dayPart = DAY_PART_AFTERNOON;
        } else {
            dayPart = DAY_PART_MORNING;
        }

        if (dayPart == DAY_PART_NIGHT) {
            *namePtr = wmRemapSfxList[remapped - 1];
        }
    }

    return 0;
}

// 0x4C50F4
static int wmRefreshInterfaceOverlay(bool shouldRefreshWindow)
{
    blitBufferToBufferTrans(_backgroundFrmImage.getData(),
        gOffsets.windowWidth,
        gOffsets.windowHeight,
        gOffsets.windowWidth,
        wmBkWinBuf,
        gOffsets.windowWidth);

    if (wmElements()->useF1Chrome) {
        wmRefreshTabsF1();
    } else if (wmElements()->hasTownTabs) {
        wmRefreshTabs();
    }

    if (wmElements()->hasDayNightDial) {
        // NOTE: Uninline.
        wmInterfaceDialSyncTime(false);

        wmRefreshInterfaceDial(false);
    }

    if (wmElements()->hasCar && wmGenData.isInCar) {
        unsigned char* data = artGetFrameData(wmGenData.carImageFrm, wmGenData.carImageCurrentFrameIndex, 0);
        if (data == nullptr) {
            return -1;
        }

        blitBufferToBuffer(data,
            wmGenData.carImageFrmWidth,
            wmGenData.carImageFrmHeight,
            wmGenData.carImageFrmWidth,
            wmBkWinBuf + gOffsets.windowWidth * gOffsets.carY + gOffsets.carX,
            gOffsets.windowWidth);

        blitBufferToBufferTrans(wmGenData.carOverlayFrmImage.getData(),
            wmGenData.carOverlayFrmImage.getWidth(),
            wmGenData.carOverlayFrmImage.getHeight(),
            wmGenData.carOverlayFrmImage.getWidth(),
            wmBkWinBuf + gOffsets.windowWidth * gOffsets.carOverlayY + gOffsets.carOverlayX,
            gOffsets.windowWidth);

        wmInterfaceRefreshCarFuel();
    } else if (wmElements()->hasGlobeOverlay) {
        blitBufferToBufferTrans(wmGenData.globeOverlayFrmImage.getData(),
            wmGenData.globeOverlayFrmImage.getWidth(),
            wmGenData.globeOverlayFrmImage.getHeight(),
            wmGenData.globeOverlayFrmImage.getWidth(),
            wmBkWinBuf + gOffsets.windowWidth * gOffsets.globeOverlayY + gOffsets.globeOverlayX,
            gOffsets.windowWidth);
    }

    if (wmElements()->hasDateDisplay) {
        wmInterfaceRefreshDate(false);
    }

    if (shouldRefreshWindow) {
        windowRefresh(wmBkWin);
    }

    return 0;
}

// 0x4C5244
static void wmInterfaceRefreshCarFuel()
{
    if (!wmElements()->hasCar) return;

    int ratio = (gOffsets.carFuelBarHeight * wmGenData.carFuel) / CAR_FUEL_MAX;
    if ((ratio & 1) != 0) {
        ratio -= 1;
    }

    unsigned char* dest = wmBkWinBuf + gOffsets.windowWidth * gOffsets.carFuelBarY + gOffsets.carFuelBarX;

    for (int index = gOffsets.carFuelBarHeight; index > ratio; index--) {
        *dest = 14;
        dest += gOffsets.windowWidth;
    }

    while (ratio > 0) {
        *dest = 196;
        dest += gOffsets.windowWidth;

        *dest = 14;
        dest += gOffsets.windowWidth;

        ratio -= 2;
    }
}

// F1's DrawTownLabels: draws each known city's label at a fixed
// position from the shared label strip. Called from wmRefreshInterfaceOverlay
// when in F1 chrome mode.
static int wmRefreshTabsF1()
{
    FrmImage labelFrm;

    for (int index = 0; index < 12 && index < wmMaxAreaNum; index++) {
        CityInfo* city = &(wmAreaInfoList[index]);
        if (city->labelFid == -1) {
            continue;
        }

        if (!wmAreaIsKnown(city->areaId)) {
            continue;
        }

        if (!labelFrm.lock(city->labelFid)) {
            return -1;
        }

        blitBufferToBufferTrans(
            labelFrm.getData() + labelFrm.getWidth() * city->labelSrcY,
            WM_F1_LABEL_W,
            WM_F1_LABEL_H,
            labelFrm.getWidth(),
            wmBkWinBuf + gOffsets.windowWidth * wmF1BttnYtab[index] + WM_F1_LABEL_X,
            gOffsets.windowWidth);

        labelFrm.unlock();
    }

    return 0;
}

// 0x4C52B0
static int wmRefreshTabs()
{
    if (!wmElements()->hasTownTabs) return 0;

    unsigned char* v30;
    unsigned char* v0;
    int v31;
    CityInfo* city;
    unsigned char* v13;

    // Calculate label position based on interface offsets.
    int labelX = gOffsets.destListX + 22;
    int labelY = gOffsets.destListFirstY;

    // Draw the repeated background.
    if (wmBlitTabsBackground() != 0) {
        return -1;
    }

    v30 = wmBkWinBuf + gOffsets.windowWidth * labelY + labelX;
    v0 = v30 - gOffsets.windowWidth * (wmGenData.tabsOffsetY % gOffsets.destListSpacing);

    v31 = wmGenData.tabsOffsetY / gOffsets.destListSpacing;

    // Top-clipped row.
    if (v31 < wmLabelCount) {
        city = &(wmAreaInfoList[wmLabelList[v31]]);

        int clipTop = wmGenData.tabsOffsetY % gOffsets.destListSpacing;

        unsigned char* dst = v0;

        if (dst < v30 - gOffsets.windowWidth) {
            dst = v30 - gOffsets.windowWidth;
        }

        if (wmDrawCityLabel(
                city,
                dst,
                gOffsets.windowWidth,
                clipTop,
                0)
            != 0) {
            return -1;
        }
    }

    // Middle rows.
    v13 = v0 + gOffsets.windowWidth * gOffsets.destListSpacing;

    int v32 = v31 + 6;

    for (int v14 = v31 + 1; v14 < v32; v14++) {
        if (v14 < wmLabelCount) {
            city = &(wmAreaInfoList[wmLabelList[v14]]);

            if (wmDrawCityLabel(
                    city,
                    v13,
                    gOffsets.windowWidth,
                    0,
                    0)
                != 0) {
                return -1;
            }
        }

        v13 += gOffsets.windowWidth * gOffsets.destListSpacing;
    }

    // Bottom-clipped row.
    if (v31 + 6 < wmLabelCount) {
        city = &(wmAreaInfoList[wmLabelList[v31 + 6]]);

        if (wmDrawCityLabel(
                city,
                v13,
                gOffsets.windowWidth,
                0,
                5)
            != 0) {
            return -1;
        }
    }

    // Draw fixed border.
    blitBufferToBufferTrans(
        wmGenData.tabsBorderFrmImage.getData(),
        119,
        178,
        119,
        wmBkWinBuf + gOffsets.windowWidth * gOffsets.scrollAreaY
            + gOffsets.scrollAreaX,
        gOffsets.windowWidth);

    return 0;
}

// Creates array of cities available as quick destinations.
//
// 0x4C55D4
static int wmMakeTabsLabelList(int** quickDestinationsPtr, int* quickDestinationsLengthPtr)
{
    if (!wmElements()->hasTownTabs) {
        *quickDestinationsPtr = nullptr;
        *quickDestinationsLengthPtr = 0;
        return 0;
    }

    int* quickDestinations = *quickDestinationsPtr;

    // NOTE: Uninline.
    wmFreeTabsLabelList(quickDestinationsPtr, quickDestinationsLengthPtr);

    int capacity = 10;

    quickDestinations = (int*)internal_malloc(sizeof(*quickDestinations) * capacity);
    *quickDestinationsPtr = quickDestinations;

    if (quickDestinations == nullptr) {
        return -1;
    }

    int quickDestinationsLength = *quickDestinationsLengthPtr;

    // No generated labels for small cities and Primitive Tribe and Abbey
    for (int index = 0; index < wmMaxAreaNum; index++) {
        if (wmAreaIsKnown(wmAreaInfoList[index].areaId)
            && wmAreaInfoList[index].size != CITY_SIZE_SMALL
            && !(settings.enhancements.strict_vanilla
                && (wmAreaInfoList[index].areaId == 17
                    || wmAreaInfoList[index].areaId == 18))) {
            quickDestinationsLength++;
            *quickDestinationsLengthPtr = quickDestinationsLength;

            if (capacity <= quickDestinationsLength) {
                capacity += 10;

                quickDestinations = (int*)internal_realloc(quickDestinations, sizeof(*quickDestinations) * capacity);
                if (quickDestinations == nullptr) {
                    return -1;
                }

                *quickDestinationsPtr = quickDestinations;
            }

            quickDestinations[quickDestinationsLength - 1] = index;
        }
    }

    qsort(quickDestinations, quickDestinationsLength, sizeof(*quickDestinations), wmTabsCompareNames);

    return 0;
}

// 0x4C56C8
static int wmTabsCompareNames(const void* a1, const void* a2)
{
    int index1 = *(int*)a1;
    int index2 = *(int*)a2;

    CityInfo* city1 = &(wmAreaInfoList[index1]);
    CityInfo* city2 = &(wmAreaInfoList[index2]);

    return compat_stricmp(city1->name, city2->name);
}

// NOTE: Inlined.
//
// 0x4C5710
static int wmFreeTabsLabelList(int** quickDestinationsListPtr, int* quickDestinationsLengthPtr)
{
    if (*quickDestinationsListPtr != nullptr) {
        internal_free(*quickDestinationsListPtr);
        *quickDestinationsListPtr = nullptr;
    }

    *quickDestinationsLengthPtr = 0;

    return 0;
}

// 0x4C5734
static void wmRefreshInterfaceDial(bool shouldRefreshWindow)
{
    if (!wmElements()->hasDayNightDial || wmGenData.dialFrm == nullptr) return;

    unsigned char* data = artGetFrameData(wmGenData.dialFrm, wmGenData.dialFrmCurrentFrameIndex, 0);
    blitBufferToBufferTrans(data,
        wmGenData.dialFrmWidth,
        wmGenData.dialFrmHeight,
        wmGenData.dialFrmWidth,
        wmBkWinBuf + gOffsets.windowWidth * gOffsets.dialY + gOffsets.dialX,
        gOffsets.windowWidth);

    if (shouldRefreshWindow) {
        Rect rect;
        rect.left = gOffsets.dialX;
        rect.top = gOffsets.dialY - 1; // Minor adjustment
        rect.right = rect.left + wmGenData.dialFrmWidth;
        rect.bottom = rect.top + wmGenData.dialFrmHeight;
        windowRefreshRect(wmBkWin, &rect);
    }
}

// NOTE: Inlined.
//
// 0x4C57BC
static void wmInterfaceDialSyncTime(bool shouldRefreshWindow)
{
    int gameHour;
    int frame;

    gameHour = gameTimeGetHour();
    frame = (gameHour / 100 + 12) % artGetFrameCount(wmGenData.dialFrm);
    if (frame != wmGenData.dialFrmCurrentFrameIndex) {
        wmGenData.dialFrmCurrentFrameIndex = frame;
        wmRefreshInterfaceDial(shouldRefreshWindow);
    }
}

// 0x4C5804
static int wmAreaFindFirstValidMap(int* mapIdxPtr, int* elevationPtr, int* tilePtr, int* rotationPtr)
{
    *mapIdxPtr = -1;

    if (wmGenData.currentAreaId == -1) {
        return -1;
    }

    CityInfo* city = &(wmAreaInfoList[wmGenData.currentAreaId]);
    if (city->entrancesLength == 0) {
        return -1;
    }

    for (int index = 0; index < city->entrancesLength; index++) {
        EntranceInfo* entrance = &(city->entrances[index]);
        if (entrance->state != 0) {
            *mapIdxPtr = entrance->map;
            *elevationPtr = entrance->elevation;
            *tilePtr = entrance->tile;
            *rotationPtr = entrance->rotation;
            return 0;
        }
    }

    // If all entrances are locked, unlock the first one
    EntranceInfo* entrance = &(city->entrances[0]);
    entrance->state = 1;

    *mapIdxPtr = entrance->map;
    *elevationPtr = entrance->elevation;
    *tilePtr = entrance->tile;
    *rotationPtr = entrance->rotation;
    return 0;
}

// 0x4C58C0
int wmMapMusicStart()
{
    do {
        int mapIdx = mapGetCurrentMap();
        if (mapIdx == -1 || mapIdx >= wmMaxMapNum) {
            break;
        }

        MapInfo* map = &(wmMapInfoList[mapIdx]);
        if (strlen(map->music) == 0) {
            break;
        }

        if (_gsound_background_play_level_music(map->music, GSOUND_LIMIT_AFTER) == -1) {
            break;
        }

        return 0;
    } while (0);

    debugPrint("\nWorldMap Error: Couldn't start map Music!");

    return -1;
}

// 0x4C5928
int wmSetMapMusic(int mapIdx, const char* name)
{
    if (mapIdx == -1 || mapIdx >= wmMaxMapNum) {
        return -1;
    }

    if (name == nullptr) {
        return -1;
    }

    debugPrint("\nwmSetMapMusic: %d, %s", mapIdx, name);

    MapInfo* map = &(wmMapInfoList[mapIdx]);

    strncpy(map->music, name, 40);
    map->music[39] = '\0';

    if (mapGetCurrentMap() == mapIdx) {
        backgroundSoundDelete();
        wmMapMusicStart();
    }

    return 0;
}

// 0x4C59A4
int wmMatchAreaContainingMapIdx(int mapIdx, int* areaIdxPtr)
{
    *areaIdxPtr = -1;

    for (int areaIdx = 0; areaIdx < wmMaxAreaNum; areaIdx++) {
        CityInfo* cityInfo = &(wmAreaInfoList[areaIdx]);
        for (int entranceIdx = 0; entranceIdx < cityInfo->entrancesLength; entranceIdx++) {
            EntranceInfo* entranceInfo = &(cityInfo->entrances[entranceIdx]);
            if (entranceInfo->map == mapIdx) {
                *areaIdxPtr = areaIdx;
                return 0;
            }
        }
    }

    return -1;
}

// 0x4C5A1C
int wmTeleportToArea(int areaIdx)
{
    if (!cityIsValid(areaIdx)) {
        return -1;
    }

    wmGenData.currentAreaId = areaIdx;
    wmGenData.walkDestinationX = 0;
    wmGenData.walkDestinationY = 0;
    wmGenData.isWalking = false;

    CityInfo* city = &(wmAreaInfoList[areaIdx]);

    // SFALL: Fix for incorrect positioning after exiting small/medium
    // locations.
    // CE: See `wmWorldMapFunc` for explanation.
    CitySizeDescription* citySizeDescription = &(wmSphereData[city->size]);

    // CE: This function might be called outside |wmWorldmapFunc|, so it's
    // image might not be locked.
    bool wasLocked = citySizeDescription->frmImage.isLocked();
    if (!wasLocked) {
        citySizeDescription->frmImage.lock(citySizeDescription->fid);
    }

    wmGenData.worldPosX = city->x + citySizeDescription->frmImage.getWidth() / 2 - gOffsets.viewX;
    wmGenData.worldPosY = city->y + citySizeDescription->frmImage.getHeight() / 2 - gOffsets.viewY;

    if (!wasLocked) {
        citySizeDescription->frmImage.unlock();
    }

    return 0;
}

void wmFadeOut()
{
    if (!wmFaded) {
        paletteFadeTo(gPaletteBlack);
        wmFaded = true;
    }
}

void wmFadeIn()
{
    if (wmFaded) {
        paletteFadeTo(_cmap);
        wmFaded = false;
    }
}

void wmFadeReset()
{
    wmFaded = false;
    paletteSetEntries(_cmap);
}

void wmBlinkRndEncounterIcon(bool special)
{
    wmGenData.encounterIconIsVisible = true;

    // CE: Original code cycles circled bright and non-circled dark icons.
    int dark;
    int bright;
    if (special) {
        dark = WORLD_MAP_ENCOUNTER_FRM_SPECIAL_DARK;
        bright = WORLD_MAP_ENCOUNTER_FRM_SPECIAL_BRIGHT;
    } else {
        dark = WORLD_MAP_ENCOUNTER_FRM_RANDOM_DARK;
        bright = WORLD_MAP_ENCOUNTER_FRM_RANDOM_BRIGHT;
    }

    for (int index = 0; index < 7; index++) {
        wmGenData.encounterCursorId = index % 2 == 0 ? dark : bright;

        if (wmInterfaceRefresh() == -1) {
            return;
        }

        renderPresent();
        inputBlockForTocks(200);
    }

    wmGenData.encounterIconIsVisible = false;
}

void wmSetPartyWorldPos(int x, int y)
{
    wmGenData.worldPosX = x + wmOriginX();
    wmGenData.worldPosY = y + wmOriginY();
}

void wmCarSetCurrentArea(int area)
{
    wmGenData.currentCarAreaId = area;
}

void wmForceEncounter(int map, unsigned int flags)
{
    if ((wmForceEncounterFlags & (1 << 31)) != 0) {
        return;
    }

    wmForceEncounterMapId = map;
    wmForceEncounterFlags = flags;

    // I don't quite understand the reason why locking needs one more flag.
    if ((wmForceEncounterFlags & ENCOUNTER_FLAG_LOCK) != 0) {
        wmForceEncounterFlags |= (1 << 31);
    } else {
        wmForceEncounterFlags &= ~(1 << 31);
    }
}

int wmGetMapScriptOverride(const char* mapFileName)
{
    for (int i = 0; i < wmMaxMapNum; i++) {
        if (compat_stricmp(wmMapInfoList[i].mapFileName, mapFileName) == 0) {
            return wmMapInfoList[i].overrideScriptIndex;
        }
    }
    return -1;
}

} // namespace fallout
