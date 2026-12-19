#include "elevator.h"

#include <ctype.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <time.h>

#include <algorithm>

#include "art.h"
#include "cycle.h"
#include "debug.h"
#include "delay.h"
#include "draw.h"
#include "game_mouse.h"
#include "game_sound.h"
#include "game_version.h"
#include "geometry.h"
#include "input.h"
#include "interface.h"
#include "kb.h"
#include "map.h"
#include "memory.h"
#include "mod_config.h"
#include "object.h"
#include "pipboy.h"
#include "platform_compat.h"
#include "proto.h"
#include "scripts.h"
#include "settings.h"
#include "svga.h"
#include "tile.h"
#include "touch.h"
#include "window_manager.h"
#include "worldmap.h"

namespace fallout {

// The maximum number of elevator levels.
#define ELEVATOR_LEVEL_MAX (4)

// Max number of elevators that can be loaded from elevators.ini. This limit is
// emposed by Sfall.
#define ELEVATORS_MAX 50

// Distance within which a stub and elevator art become associated as a scripted elevator
#define AUTOMATIC_ELEVATOR_STUB_DISTANCE 7

// Maximum number of elevator objects tracked on one elevation.
#define AUTOMATIC_ELEVATOR_CANDIDATE_MAX 64

// Maximum distance between elevator positions to be considered part of the same 'shaft'.
#define AUTOMATIC_ELEVATOR_STACK_DISTANCE 15

#define AUTOMATIC_ELEVATOR_DEFINITION_MAX 32
#define AUTOMATIC_ELEVATOR_APPEARANCE_COUNT 3
#define AUTOMATIC_ELEVATOR_DEFAULT_BACKGROUND_FRM 148

typedef struct AutomaticElevatorAppearance {
    char artworkName[FILENAME_LENGTH];
    int backgroundFrmId[AUTOMATIC_ELEVATOR_APPEARANCE_COUNT];
    int panelFrmId[AUTOMATIC_ELEVATOR_APPEARANCE_COUNT];
} AutomaticElevatorAppearance;

static AutomaticElevatorAppearance
    gAutomaticElevatorAppearances[AUTOMATIC_ELEVATOR_DEFINITION_MAX];

static int gAutomaticElevatorAppearanceCount = 0;

static AutomaticElevatorAppearance* elevatorAutomaticAppearanceGet(
    const char* artworkName,
    bool create)
{
    if (artworkName == nullptr || artworkName[0] == '\0') {
        return nullptr;
    }

    for (int i = 0; i < gAutomaticElevatorAppearanceCount; i++) {
        if (compat_stricmp(
                gAutomaticElevatorAppearances[i].artworkName,
                artworkName)
            == 0) {
            return &gAutomaticElevatorAppearances[i];
        }
    }

    if (!create
        || gAutomaticElevatorAppearanceCount
            >= AUTOMATIC_ELEVATOR_DEFINITION_MAX
        || strlen(artworkName) >= FILENAME_LENGTH) {
        return nullptr;
    }

    AutomaticElevatorAppearance* appearance = &gAutomaticElevatorAppearances[gAutomaticElevatorAppearanceCount];

    memset(appearance, 0, sizeof(*appearance));

    strcpy(appearance->artworkName, artworkName);

    for (int i = 0; i < AUTOMATIC_ELEVATOR_APPEARANCE_COUNT; i++) {
        appearance->backgroundFrmId[i] = -1;
        appearance->panelFrmId[i] = -1;
    }

    gAutomaticElevatorAppearanceCount++;

    return appearance;
}

typedef enum ElevatorFrm {
    ELEVATOR_FRM_BUTTON_DOWN,
    ELEVATOR_FRM_BUTTON_UP,
    ELEVATOR_FRM_GAUGE,
    ELEVATOR_FRM_COUNT,
} ElevatorFrm;

typedef struct ElevatorBackground {
    int backgroundFrmId;
    int panelFrmId;
} ElevatorBackground;

typedef struct ElevatorDescription {
    int map;
    int elevation;
    int tile;
} ElevatorDescription;

typedef struct ElevatorLevelData {
    int map;
    int elevation;
    int tile;
    char label;
} ElevatorLevelData;

typedef struct ElevatorData {
    int id;
    int legacyId;
    char name[64];

    int backgroundFrmId;
    int panelFrmId;
    int levelCount;

    ElevatorLevelData levels[ELEVATOR_LEVEL_MAX];
    // Legacy sfall elevator.ini gauge adjustments.
    int gaugeAdjustCount;
    int gaugeAdjustMinElevation[2];
    int gaugeAdjustMaxElevation[2];
    int gaugeAdjustAmount[2];
    bool gaugeAdjustHasMin[2];
    bool gaugeAdjustHasMax[2];

    // new gauge adjustments for FISSION mods
    int gaugePositionForLevel[ELEVATOR_LEVEL_MAX];
    bool hasGaugePositionForLevel[ELEVATOR_LEVEL_MAX];

    // Mod definition tracking for elevators_list.txt.
    bool isModAdded;
    char addedByMod[64];
    char addedSection[32];

    bool isModOverridden;
    char lastOverrideMod[64];
    char lastOverrideSection[32];
} ElevatorData;

static ElevatorData* gElevatorData = nullptr;
static int gElevatorDataCount = 0;
static int gElevatorDataCapacity = 0;
static const int gElevatorDefaultGaugeAdjustMinElevation = 4;
static const int gElevatorDefaultGaugeAdjustAmount = -3;

static void elevatorDataInit(ElevatorData* elevator)
{
    memset(elevator, 0, sizeof(ElevatorData));

    elevator->id = -1;
    elevator->legacyId = -1;
    elevator->backgroundFrmId = -1;
    elevator->panelFrmId = -1;

    for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
        elevator->levels[level].map = -1;
        elevator->levels[level].tile = -1;
        elevator->levels[level].label = '\0';
    }
}

static int elevatorDataReserve(int requiredCount)
{
    ElevatorData* newData;
    int newCapacity;

    if (requiredCount <= gElevatorDataCapacity) {
        return 0;
    }

    newCapacity = (gElevatorDataCapacity == 0) ? 16 : gElevatorDataCapacity;

    while (newCapacity < requiredCount) {
        newCapacity *= 2;
    }

    if (gElevatorData == nullptr) {
        newData = (ElevatorData*)internal_malloc(sizeof(*gElevatorData) * newCapacity);
    } else {
        newData = (ElevatorData*)internal_realloc(gElevatorData, sizeof(*gElevatorData) * newCapacity);
    }

    if (newData == nullptr) {
        return -1;
    }

    gElevatorData = newData;
    gElevatorDataCapacity = newCapacity;

    return 0;
}

static ElevatorData* elevatorDataAdd(int id, int legacyId, const char* name)
{
    ElevatorData* elevator;

    if (elevatorDataReserve(gElevatorDataCount + 1) == -1) {
        return nullptr;
    }

    elevator = &gElevatorData[gElevatorDataCount];
    elevatorDataInit(elevator);

    elevator->id = id;
    elevator->legacyId = legacyId;

    if (name != nullptr) {
        strncpy(elevator->name, name, sizeof(elevator->name) - 1);
        elevator->name[sizeof(elevator->name) - 1] = '\0';
    }

    gElevatorDataCount++;

    return elevator;
}

static ElevatorData* elevatorDataFind(int id)
{
    int index;

    for (index = 0; index < gElevatorDataCount; index++) {
        if (gElevatorData[index].id == id) {
            return &(gElevatorData[index]);
        }
    }

    return nullptr;
}

static bool elevatorApplyDefinitionOverride(
    Config* config,
    const char* section,
    ElevatorData* elevator)
{
    ElevatorData updated = *elevator;
    char* stringValue;
    int intValue;

    // Optional general properties.
    if (configGetString(config, section, "Name", &stringValue)) {
        if (stringValue[0] == '\0') {
            return false;
        }

        strncpy(updated.name, stringValue, sizeof(updated.name) - 1);
        updated.name[sizeof(updated.name) - 1] = '\0';
    }

    if (configGetInt(config, section, "BackgroundFrm", &intValue)) {
        updated.backgroundFrmId = intValue;
    }

    if (configGetInt(config, section, "PanelFrm", &intValue)) {
        updated.panelFrmId = intValue;
    }

    if (configGetInt(config, section, "LevelCount", &intValue)) {
        if (intValue < 1 || intValue > ELEVATOR_LEVEL_MAX) {
            return false;
        }

        updated.levelCount = intValue;
    }

    // Optional properties for each floor.
    for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
        char key[48];

        snprintf(key, sizeof(key), "Level%dKey", level + 1);

        if (configGetString(config, section, key, &stringValue)) {
            if (stringValue[0] == '\0') {
                return false;
            }

            updated.levels[level].label = stringValue[0];
        }

        snprintf(key, sizeof(key), "Level%dMap", level + 1);

        if (configGetString(config, section, key, &stringValue)) {
            int map = wmMapFindIndexByLookupName(stringValue);

            if (map == -1) {
                return false;
            }

            updated.levels[level].map = map;
        }

        snprintf(key, sizeof(key), "Level%dElevation", level + 1);

        if (configGetInt(config, section, key, &intValue)) {
            updated.levels[level].elevation = intValue;
        }

        snprintf(key, sizeof(key), "Level%dTile", level + 1);

        if (configGetInt(config, section, key, &intValue)) {
            updated.levels[level].tile = intValue;
        }

        // Optional gauge position override.
        snprintf(key, sizeof(key), "GaugePositionForLevel%d", level + 1);

        if (configGetInt(config, section, key, &intValue)) {
            updated.gaugePositionForLevel[level] = intValue;
            updated.hasGaugePositionForLevel[level] = true;
        }
    }

    *elevator = updated;

    return true;
}

static int elevatorGenerateModId(const char* modName, const char* section)
{
    char combined[320];
    uint32_t hash = 5381;

    snprintf(combined, sizeof(combined), "%s:%s", modName, section);

    for (const unsigned char* p = (const unsigned char*)combined; *p != '\0'; p++) {
        hash = ((hash << 5) + hash) + (uint32_t)tolower(*p);
    }

    // Keep mod IDs positive and separate from the original vanilla IDs.
    return (int)(0x40000000u | (hash & 0x3FFFFFFFu));
}

static bool elevatorAutomaticArtIdIsValid(int artId)
{
    if (artId < 0) {
        return false;
    }

    // First check that the ID exists in the interface artwork list.
    char fileName[FILENAME_LENGTH];

    if (artCopyFileName(OBJ_TYPE_INTERFACE, artId, fileName) != 0) {
        return false;
    }

    // Then check that the actaul artwork can be loaded.
    FrmImage testImage;

    int fid = buildFid(OBJ_TYPE_INTERFACE, artId, 0, 0, 0);

    if (!testImage.lock(fid)) {
        return false;
    }

    testImage.unlock();

    return true;
}

static int elevatorsLoadDefinitionFile(const char* filename, const char* modName)
{
    Config config;

    if (!configInit(&config)) {
        return -1;
    }

    if (!configRead(&config, filename, true)) {
        configFree(&config);
        return 0;
    }

    // Reset shared settings when loading the game's built-in definitions.
    if (modName == nullptr) {
        // Start with a clean automatic elevator appearance registry.
        gAutomaticElevatorAppearanceCount = 0;
    }

    int loadedCount = 0;
    int sectionCount = configGetSectionCount(&config);

    for (int sectionIndex = 0; sectionIndex < sectionCount; sectionIndex++) {
        char section[256];

        if (!configGetSectionKey(&config, sectionIndex, section, sizeof(section))) {
            continue;
        }

        // Automatic elevator sections are identified by their scenery artwork. Change?
        const char automaticPrefix[] = "AutomaticElevator:";

        if (strncmp(section, automaticPrefix,
                sizeof(automaticPrefix) - 1)
            == 0) {

            const char* artworkName = section + sizeof(automaticPrefix) - 1;

            AutomaticElevatorAppearance* appearance = elevatorAutomaticAppearanceGet(artworkName, true);

            if (appearance == nullptr) {
                continue;
            }

            // Each button count has its own background and panel artwork.
            for (int buttons = 2; buttons <= 4; buttons++) {
                int index = buttons - 2;
                int value;
                char key[48];

                snprintf(key, sizeof(key),
                    "BackgroundFrm%dButtons", buttons);

                if (configGetInt(&config, section, key, &value)) {
                    if (value == -1) {
                        // Explicitly restore the default background.
                        appearance->backgroundFrmId[index] = -1;
                    } else if (elevatorAutomaticArtIdIsValid(value)) {
                        appearance->backgroundFrmId[index] = value;
                    }
                }

                snprintf(key, sizeof(key),
                    "PanelFrm%dButtons", buttons);

                if (configGetInt(&config, section, key, &value)) {
                    if (value == -1) {
                        // Explicitly remove the optional panel.
                        appearance->panelFrmId[index] = -1;
                    } else if (elevatorAutomaticArtIdIsValid(value)) {
                        appearance->panelFrmId[index] = value;
                    }
                }
            }

            loadedCount++;
            continue;
        }

        // Existing explicit elevator sections use numeric names.
        if (section[0] < '0' || section[0] > '9') {
            continue;
        }

        bool numericSection = true;

        for (int i = 0; section[i] != '\0'; i++) {
            if (section[i] < '0' || section[i] > '9') {
                numericSection = false;
                break;
            }
        }

        if (!numericSection) {
            continue;
        }

        // A LegacyId section partially overrides an existing elevator.
        if (modName != nullptr) {
            int legacyId;

            if (configGetInt(&config, section, "LegacyId", &legacyId)) {
                ElevatorData* elevator = nullptr;

                if (legacyId >= 0) {
                    elevator = elevatorDataFind(legacyId);
                }

                if (elevator != nullptr
                    && elevatorApplyDefinitionOverride(&config, section, elevator)) {
                    elevator->isModOverridden = true;

                    strncpy(elevator->lastOverrideMod, modName,
                        sizeof(elevator->lastOverrideMod) - 1);
                    elevator->lastOverrideMod[sizeof(elevator->lastOverrideMod) - 1] = '\0';

                    strncpy(elevator->lastOverrideSection, section,
                        sizeof(elevator->lastOverrideSection) - 1);
                    elevator->lastOverrideSection[sizeof(elevator->lastOverrideSection) - 1] = '\0';
                }

                // LegacyId sections are overrides, never new elevators.
                continue;
            }
        }

        ElevatorData loaded;
        elevatorDataInit(&loaded);

        char* name;

        // LegacyId should be optional for new mod elevators. It's an override in this case.
        configGetInt(&config, section, "LegacyId", &loaded.legacyId);

        if (!configGetString(&config, section, "Name", &name)
            || !configGetInt(&config, section, "BackgroundFrm", &loaded.backgroundFrmId)
            || !configGetInt(&config, section, "PanelFrm", &loaded.panelFrmId)
            || !configGetInt(&config, section, "LevelCount", &loaded.levelCount)) {
            continue;
        }

        if (loaded.legacyId >= 0) {
            loaded.id = loaded.legacyId;
        } else if (modName != nullptr && modName[0] != '\0') {
            loaded.id = elevatorGenerateModId(modName, section);
        } else {
            continue;
        }

        strncpy(loaded.name, name, sizeof(loaded.name) - 1);
        loaded.name[sizeof(loaded.name) - 1] = '\0';

        if (loaded.levelCount < 1
            || loaded.levelCount > ELEVATOR_LEVEL_MAX) {
            continue;
        }

        bool valid = true;

        for (int level = 0; level < loaded.levelCount; level++) {
            char key[40];
            char* value;

            snprintf(key, sizeof(key), "Level%dKey", level + 1);

            if (!configGetString(&config, section, key, &value)
                || value[0] == '\0') {
                valid = false;
                break;
            }

            loaded.levels[level].label = value[0];

            snprintf(key, sizeof(key), "Level%dMap", level + 1);

            if (!configGetString(&config, section, key, &value)) {
                valid = false;
                break;
            }

            loaded.levels[level].map = wmMapFindIndexByLookupName(value);

            if (loaded.levels[level].map == -1) {
                valid = false;
                break;
            }

            snprintf(key, sizeof(key), "Level%dElevation", level + 1);

            if (!configGetInt(&config, section, key,
                    &loaded.levels[level].elevation)) {
                valid = false;
                break;
            }

            snprintf(key, sizeof(key), "Level%dTile", level + 1);

            if (!configGetInt(&config, section, key,
                    &loaded.levels[level].tile)) {
                valid = false;
                break;
            }
        }

        if (!valid) {
            continue;
        }

        // Read optional gauge position overrides.
        for (int level = 0; level < loaded.levelCount; level++) {
            char key[48];

            snprintf(key, sizeof(key), "GaugePositionForLevel%d", level + 1);

            if (configGetInt(&config, section, key, &loaded.gaugePositionForLevel[level])) {
                loaded.hasGaugePositionForLevel[level] = true;
            }
        }

        ElevatorData* elevator = elevatorDataFind(loaded.id);

        if (elevator == nullptr) {
            elevator = elevatorDataAdd(loaded.id, loaded.legacyId, loaded.name);
        }

        if (elevator == nullptr) {
            configFree(&config);
            return -1;
        }

        // Preserve gauge position overrides from earlier definition files.
        for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
            if (elevator->hasGaugePositionForLevel[level]
                && !loaded.hasGaugePositionForLevel[level]) {
                loaded.gaugePositionForLevel[level] = elevator->gaugePositionForLevel[level];
                loaded.hasGaugePositionForLevel[level] = true;
            }
        }

        *elevator = loaded;

        if (modName != nullptr) {
            elevator->isModAdded = true;

            strncpy(elevator->addedByMod, modName,
                sizeof(elevator->addedByMod) - 1);
            elevator->addedByMod[sizeof(elevator->addedByMod) - 1] = '\0';

            strncpy(elevator->addedSection, section,
                sizeof(elevator->addedSection) - 1);
            elevator->addedSection[sizeof(elevator->addedSection) - 1] = '\0';
        }

        loadedCount++;
    }

    configFree(&config);

    return loadedCount;
}

static void elevatorsLoadModFiles()
{
    // Load elevator definitions in the same order as the active mods.
    for (int i = 0; i < gLoadedModsCount; i++) {
        const ModInfo* mod = &gLoadedMods[i];

        // Disabled mods should be ignored.
        if (!mod->enabled) {
            continue;
        }

        // Use the internal mod name for its configuration filename.
        const char* modName = mod->name;

        if (modName[0] == '\0') {
            modName = mod->datName;
        }

        if (modName[0] == '\0') {
            continue;
        }

        // Chekc for this mod's elevator definitions.
        char filename[COMPAT_MAX_PATH];

        snprintf(filename, sizeof(filename),
            "data%celevators_%s.cfg",
            DIR_SEPARATOR,
            modName);

        if (elevatorsLoadDefinitionFile(filename, modName) == -1) {
            break;
        }
    }
}

// Generate a report of mod-added and mod-overridden elevators.
static void elevatorsGenerateListDebug()
{
    char debugPath[COMPAT_MAX_PATH];

    snprintf(debugPath, sizeof(debugPath),
        "./data%clists%celevators_list.txt",
        DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* debugStream = compat_fopen(debugPath, "wt");

    if (debugStream == nullptr) {
        debugPrint("\nelevatorsGenerateListDebug: Could not create elevators_list.txt");
        return;
    }

    int addedCount = 0;
    int overriddenCount = 0;
    int totalCount = 0;

    for (int i = 0; i < gElevatorDataCount; i++) {
        ElevatorData* elevator = &gElevatorData[i];

        if (elevator->isModAdded || elevator->isModOverridden) {
            totalCount++;
        }

        if (elevator->isModAdded) {
            addedCount++;
        }

        if (elevator->isModOverridden) {
            overriddenCount++;
        }
    }

    fprintf(debugStream,
        "==============================================================================\n"
        "                    FISSION - ELEVATOR MOD DATA REPORT\n"
        "==============================================================================\n"
        "Mod-added and mod-overridden elevator definitions.\n"
        "Source files: data/elevators.txt and data/elevators_<modName>.cfg\n"
        "==============================================================================\n\n");

    time_t now = time(nullptr);
    struct tm* timeInfo = localtime(&now);

    if (timeInfo != nullptr) {
        fprintf(debugStream, "Report generated: %04d-%02d-%02d %02d:%02d:%02d\n\n",
            timeInfo->tm_year + 1900,
            timeInfo->tm_mon + 1,
            timeInfo->tm_mday,
            timeInfo->tm_hour,
            timeInfo->tm_min,
            timeInfo->tm_sec);
    }

    fprintf(debugStream,
        "Total Entries: %d (Added: %d, Overridden: %d)\n\n",
        totalCount, addedCount, overriddenCount);

    if (totalCount == 0) {
        fprintf(debugStream, "No mod-added or mod-overridden elevators found.\n");
    }

    for (int i = 0; i < gElevatorDataCount; i++) {
        ElevatorData* elevator = &gElevatorData[i];

        if (!elevator->isModAdded && !elevator->isModOverridden) {
            continue;
        }

        fprintf(debugStream,
            "\n==============================================================================\n");

        if (elevator->isModAdded && elevator->isModOverridden) {
            fprintf(debugStream, "             MOD-ADDED ELEVATOR (LATER OVERRIDDEN)\n");
        } else if (elevator->isModAdded) {
            fprintf(debugStream, "                    MOD-ADDED ELEVATOR\n");
        } else {
            fprintf(debugStream, "                   EXISTING ELEVATOR OVERRIDE\n");
        }

        fprintf(debugStream,
            "==============================================================================\n");

        fprintf(debugStream, "Elevator ID: %d\n", elevator->id);
        fprintf(debugStream, "Name: %s\n", elevator->name);

        if (elevator->isModAdded) {
            fprintf(debugStream,
                "Added by: %s [section %s]\n",
                elevator->addedByMod,
                elevator->addedSection);
        }

        if (elevator->isModOverridden) {
            fprintf(debugStream,
                "Last overridden by: %s [section %s]\n",
                elevator->lastOverrideMod,
                elevator->lastOverrideSection);
        }

        fprintf(debugStream, "LegacyId: %d\n", elevator->legacyId);

        fprintf(debugStream,
            "BackgroundFrm: %d, PanelFrm: %d\n",
            elevator->backgroundFrmId,
            elevator->panelFrmId);

        fprintf(debugStream, "LevelCount: %d\n", elevator->levelCount);

        for (int level = 0; level < elevator->levelCount; level++) {
            ElevatorLevelData* floor = &elevator->levels[level];

            if (floor->label != '\0') {
                fprintf(debugStream,
                    "  Level %d: label='%c', map=%d, elevation=%d, tile=%d",
                    level + 1,
                    floor->label,
                    floor->map,
                    floor->elevation,
                    floor->tile);
            } else {
                fprintf(debugStream,
                    "  Level %d: map=%d, elevation=%d, tile=%d",
                    level + 1,
                    floor->map,
                    floor->elevation,
                    floor->tile);
            }

            if (elevator->hasGaugePositionForLevel[level]) {
                fprintf(debugStream,
                    ", gauge_position=%d",
                    elevator->gaugePositionForLevel[level]);
            }

            fprintf(debugStream, "\n");
        }

        fprintf(debugStream, "\n");
    }

    fprintf(debugStream,
        "==============================================================================\n"
        "NOTES:\n"
        "- Elevator ID is the runtime ID used by FISSION.\n"
        "- Mod-added elevator IDs are generated from the mod name and section name.\n"
        "- Gauge positions are zero-based selector positions.\n"
        "- Map values are map indices; see maps_list.txt for map details.\n"
        "==============================================================================\n");

    fclose(debugStream);

    debugPrint("\nelevatorsGenerateListDebug: Generated elevators_list.txt with %d entries",
        totalCount);
}

static int elevatorWindowInit(ElevatorData* elevator);
static void elevatorWindowFree();
static int elevatorGetLevelFromKeyCode(ElevatorData* elevatorData, int keyCode);

// 0x43E950
static const int gElevatorFrmIds[ELEVATOR_FRM_COUNT] = {
    141, // ebut_in.frm - map elevator screen
    142, // ebut_out.frm - map elevator screen
    149, // gaj000.frm - map elevator screen
};

// 0x43E95C
static ElevatorBackground gElevatorBackgrounds[ELEVATORS_MAX] = {
    { 143, -1 },
    { 143, 150 },
    { 144, -1 },
    { 144, 145 },
    { 146, -1 },
    { 146, 147 },
    { 146, -1 },
    { 146, 151 },
    { 148, -1 },
    { 146, -1 },
    { 146, -1 },
    { 146, 147 },
    { 388, -1 },
    { 143, 150 },
    { 148, -1 },
    { 148, -1 },
    { 148, -1 },
    { 143, 150 },
    { 143, 150 },
    { 143, 150 },
    { 143, 150 },
    { 143, 150 },
    { 143, 150 },
    { 143, 150 },
};

// Number of levels for eleveators.
//
// 0x43EA1C
static int gElevatorLevels[ELEVATORS_MAX] = {
    4,
    2,
    3,
    2,
    3,
    2,
    3,
    3,
    3,
    3,
    3,
    2,
    4,
    2,
    3,
    3,
    3,
    2,
    2,
    2,
    2,
    2,
    2,
    2,
};

// 0x43EA7C
static ElevatorDescription gElevatorDescriptions[ELEVATORS_MAX][ELEVATOR_LEVEL_MAX] = {
    {
        { MAP_KLAMATH_GRAZE, 0, 18940 },
        { MAP_KLAMATH_GRAZE, 1, 18936 },
        { MAP_VAULTCITY_COURTYARD, 0, 21340 },
        { MAP_VAULTCITY_COURTYARD, 1, 21340 },
    },
    {
        { MAP_KLAMATH_TRAPCAVES, 0, 20502 },
        { MAP_KLAMATH_GRAZE, 0, 14912 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_GECKO_JUNKYARD, 0, 12498 },
        { MAP_GECKO_JUNKYARD, 1, 20094 },
        { MAP_GECKO_ACCESS_TUNNELS, 0, 17312 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_GECKO_ACCESS_TUNNELS, 0, 16140 },
        { MAP_GECKO_ACCESS_TUNNELS, 1, 16140 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_MILITARY_BASE_12, 0, 14920 },
        { MAP_MILITARY_BASE_12, 1, 15120 },
        { MAP_MILITARY_BASE_34, 0, 12944 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_MILITARY_BASE_34, 0, 24520 },
        { MAP_MILITARY_BASE_34, 1, 25316 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NCR_DOWNTOWN, 0, 22526 },
        { MAP_NCR_DOWNTOWN, 1, 22526 },
        { MAP_NCR_DOWNTOWN, 2, 22526 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NCR_DOWNTOWN, 2, 14086 },
        { MAP_NCR_COUNCIL_1, 0, 14086 },
        { MAP_NCR_COUNCIL_1, 2, 14086 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_VAULT_13, 0, 14104 },
        { MAP_VAULT_13, 1, 22504 },
        { MAP_VAULT_13, 2, 17312 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_KLAMATH_1, 0, 13704 },
        { MAP_KLAMATH_1, 1, 23302 },
        { MAP_KLAMATH_1, 2, 17308 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_SIERRA_123, 0, 19300 },
        { MAP_SIERRA_123, 1, 19300 },
        { MAP_SIERRA_123, 2, 20110 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_SIERRA_123, 2, 20118 },
        { MAP_SIERRA_4, 0, 21710 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_SIERRA_123, 0, 20122 },
        { MAP_SIERRA_123, 1, 20124 },
        { MAP_SIERRA_123, 2, 20940 },
        { MAP_SIERRA_4, 0, 22540 },
    },
    {
        { MAP_KLAMATH_TOXICCAVES, 1, 16052 },
        { MAP_KLAMATH_TOXICCAVES, 2, 14480 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_DEN_ENTRANCE, 0, 14104 },
        { MAP_DEN_ENTRANCE, 1, 22504 },
        { MAP_DEN_ENTRANCE, 2, 17312 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_VAULT_CITY_VAULT, 0, 14104 },
        { MAP_VAULT_CITY_VAULT, 1, 22504 },
        { MAP_VAULT_CITY_VAULT, 2, 17312 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_VAULT_15, 0, 13704 },
        { MAP_VAULT_15, 1, 23302 },
        { MAP_VAULT_15, 2, 17308 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_VAULT_15_EAST_ENTRANCE, 0, 17285 },
        { MAP_VAULT_15, 0, 19472 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NAVARRO_ENTRANCE, 2, 10701 },
        { MAP_NAVARRO_ENTRANCE, 1, 10705 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NAVARRO_ENTRANCE, 2, 14697 },
        { MAP_NAVARRO_ENTRANCE, 1, 15099 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NAVARRO_ENTRANCE, 2, 23877 },
        { MAP_NAVARRO_ENTRANCE, 1, 25481 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_NAVARRO_ENTRANCE, 2, 26130 },
        { MAP_NAVARRO_ENTRANCE, 1, 24721 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_SAN_FRAN_CHINATOWN, 0, 23953 },
        { MAP_SHI_TEMPLE, 1, 16526 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
    {
        { MAP_REDDING_WANAMINGO_ENT, 0, 13901 },
        { MAP_REDDING_WANAMINGO_12, 1, 17923 },
        { MAP_RND_DESERT_1, 0, -1 },
        { MAP_RND_DESERT_1, 0, -1 },
    },
};

// NOTE: These values are also used as key bindings.
//
// 0x43EEFC
static char gElevatorLevelLabels[ELEVATORS_MAX][ELEVATOR_LEVEL_MAX] = {
    { '1', '2', '3', '4' },
    { 'G', '1', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '6', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '\0', '\0' },
    { '1', '2', '3', '4' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
    { '1', '2', '\0', '\0' },
};

// F1 CE's elevator data, from game/elevator.cc. Used when IS_FALLOUT_1().
// Twelve elevators, same enum order as FISSION's first twelve slots.
// Map IDs are F1 MAP_COUNT indices, which match our converted maps.txt.

static const ElevatorBackground gElevatorBackgroundsF1[12] = {
    { 143, -1 }, // BROTHERHOOD_OF_STEEL_MAIN
    { 143, 150 }, // BROTHERHOOD_OF_STEEL_SURFACE
    { 144, -1 }, // MASTER_UPPER
    { 144, 145 }, // MASTER_LOWER
    { 146, -1 }, // MILITARY_BASE_UPPER
    { 146, 147 }, // MILITARY_BASE_LOWER
    { 146, -1 }, // GLOW_UPPER
    { 146, 151 }, // GLOW_LOWER
    { 148, -1 }, // VAULT_13
    { 148, -1 }, // NECROPOLIS
    { 148, -1 }, // SIERRA_1
    { 146, 152 }, // SIERRA_2
};

static const int gElevatorLevelsF1[12] = {
    4,
    2,
    3,
    2,
    3,
    2,
    3,
    3,
    3,
    3,
    3,
    3,
};

static const ElevatorDescription gElevatorDescriptionsF1[12][ELEVATOR_LEVEL_MAX] = {
    {
        { 14, 0, 18940 },
        { 14, 1, 18936 },
        { 15, 0, 21340 },
        { 15, 1, 21340 },
    },
    {
        { 13, 0, 20502 },
        { 14, 0, 14912 },
        { 0, 0, -1 },
        { 0, 0, -1 },
    },
    {
        { 33, 0, 12498 },
        { 33, 1, 20094 },
        { 34, 0, 17312 },
        { 0, 0, -1 },
    },
    {
        { 34, 0, 16140 },
        { 34, 1, 16140 },
        { 0, 0, -1 },
        { 0, 0, -1 },
    },
    {
        { 31, 0, 14920 },
        { 31, 1, 14920 },
        { 32, 0, 12944 },
        { 0, 0, -1 },
    },
    {
        { 32, 0, 24520 },
        { 32, 1, 24520 },
        { 0, 0, -1 },
        { 0, 0, -1 },
    },
    {
        { 42, 0, 22526 },
        { 42, 1, 22526 },
        { 42, 2, 22526 },
        { 0, 0, -1 },
    },
    {
        { 42, 2, 14086 },
        { 43, 0, 14086 },
        { 43, 2, 14086 },
        { 0, 0, -1 },
    },
    {
        { 6, 0, 14104 },
        { 6, 1, 22504 },
        { 6, 2, 17312 },
        { 0, 0, -1 },
    },
    {
        { 9, 0, 13704 },
        { 9, 1, 23302 },
        { 9, 2, 17308 },
        { 0, 0, -1 },
    },
    {
        { 9, 0, 13704 },
        { 9, 1, 23302 },
        { 9, 2, 17308 },
        { 0, 0, -1 },
    },
    {
        { 43, 0, 14130 },
        { 43, 1, 14130 },
        { 43, 2, 14130 },
        { 0, 0, -1 },
    },
};

static const char gElevatorLevelLabelsF1[12][ELEVATOR_LEVEL_MAX] = {
    { '1', '2', '3', '4' },
    { 'G', '1', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '\0', '\0' },
    { '1', '2', '3', '\0' },
    { '3', '4', '6', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '1', '2', '3', '\0' },
    { '4', '5', '6', '\0' },
};

static int elevatorsBuildRegistryFromLegacyTables()
{
    if (gElevatorData != nullptr) {
        internal_free(gElevatorData);
        gElevatorData = nullptr;
        gElevatorDataCount = 0;
        gElevatorDataCapacity = 0;
    }

    // Fallout 1 has its own fallback definitions, loaded separately.
    if (IS_FALLOUT_1()) {
        return 0;
    }

    for (int index = 0; index < ELEVATORS_MAX; index++) {
        ElevatorData* elevator = elevatorDataAdd(index, index, nullptr);

        if (elevator == nullptr) {
            debugPrint("\nelevatorsBuildRegistryFromLegacyTables: Memory allocation failed.");

            if (gElevatorData != nullptr) {
                internal_free(gElevatorData);
                gElevatorData = nullptr;
            }

            gElevatorDataCount = 0;
            gElevatorDataCapacity = 0;

            return -1;
        }

        elevator->backgroundFrmId = gElevatorBackgrounds[index].backgroundFrmId;
        elevator->panelFrmId = gElevatorBackgrounds[index].panelFrmId;

        elevator->levelCount = gElevatorLevels[index];

        if (elevator->levelCount < 0) {
            elevator->levelCount = 0;
        }

        if (elevator->levelCount > ELEVATOR_LEVEL_MAX) {
            elevator->levelCount = ELEVATOR_LEVEL_MAX;
        }

        for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
            elevator->levels[level].map = gElevatorDescriptions[index][level].map;
            elevator->levels[level].elevation = gElevatorDescriptions[index][level].elevation;
            elevator->levels[level].tile = gElevatorDescriptions[index][level].tile;
            elevator->levels[level].label = gElevatorLevelLabels[index][level];
        }
    }

    debugPrint("\nelevatorsBuildRegistryFromLegacyTables: Loaded %d elevators.", gElevatorDataCount);

    return 0;
}

// 0x51862C
static const char* gElevatorSoundEffects[ELEVATOR_LEVEL_MAX - 1][ELEVATOR_LEVEL_MAX] = {
    {
        "ELV1_1",
        "ELV1_1",
        "ERROR",
        "ERROR",
    },
    {
        "ELV1_2",
        "ELV1_2",
        "ELV1_1",
        "ERROR",
    },
    {
        "ELV1_3",
        "ELV1_3",
        "ELV2_3",
        "ELV1_1",
    },
};

// 0x570A54
static int gElevatorWindow;

// 0x570A6C
static unsigned char* gElevatorWindowBuffer;

// 0x570A70
static bool gElevatorWindowIsoWasEnabled;

static FrmImage _elevatorFrmImages[ELEVATOR_FRM_COUNT];
static FrmImage _elevatorBackgroundFrmImage;
static FrmImage _elevatorPanelFrmImage;

static int elevatorShowSelection(
    ElevatorData* elevatorData,
    int gaugeLevel,
    int* selectedLevelPtr);

static int elevatorDiscoverAutomatic(
    ElevatorData* elevatorData,
    const char* artworkName,
    int clickedTile,
    int* currentLevelPtr)
{
    if (elevatorData == nullptr
        || artworkName == nullptr
        || currentLevelPtr == nullptr
        || gElevation < 0
        || gElevation >= ELEVATION_COUNT) {
        return -1;
    }

    int stubCount[ELEVATION_COUNT] = { 0 };
    int stubTiles[ELEVATION_COUNT][AUTOMATIC_ELEVATOR_CANDIDATE_MAX];

    int candidateCount[ELEVATION_COUNT] = { 0 };
    int candidateTiles[ELEVATION_COUNT][AUTOMATIC_ELEVATOR_CANDIDATE_MAX];

    *currentLevelPtr = -1;
    elevatorData->levelCount = 0;

    // First pass: collect all original scripted elevator markers.
    Object* object = objectFindFirst();

    while (object != nullptr) {
        if (FID_TYPE(object->fid) == OBJ_TYPE_SCENERY) {
            char fileName[FILENAME_LENGTH];

            if (artCopyFileName(
                    OBJ_TYPE_SCENERY,
                    artGetIndex(object->fid),
                    fileName)
                == 0) {

                int elevation = object->elevation;

                if (elevation >= 0 && elevation < ELEVATION_COUNT
                    && strncmp(fileName, "elevstub", 8) == 0) {

                    if (stubCount[elevation]
                        >= AUTOMATIC_ELEVATOR_CANDIDATE_MAX) {
                        return -1;
                    }

                    stubTiles[elevation][stubCount[elevation]] = object->tile;

                    stubCount[elevation]++;
                }
            }
        }

        object = objectFindNext();
    }

    // Second pass: collect eligible elevator artwork on every elevation.
    object = objectFindFirst();

    while (object != nullptr) {
        if (FID_TYPE(object->fid) == OBJ_TYPE_SCENERY) {
            char fileName[FILENAME_LENGTH];

            if (artCopyFileName(
                    OBJ_TYPE_SCENERY,
                    artGetIndex(object->fid),
                    fileName)
                == 0) {

                // Remove the file extension before comparing artwork names.
                char* extension = strrchr(fileName, '.');
                if (extension != nullptr) {
                    *extension = '\0';
                }

                int elevation = object->elevation;

                if (elevation >= 0 && elevation < ELEVATION_COUNT
                    && compat_stricmp(fileName, artworkName) == 0) {

                    bool scriptedElevator = false;

                    for (int stub = 0; stub < stubCount[elevation]; stub++) {
                        if (tileDistanceBetween(
                                object->tile,
                                stubTiles[elevation][stub])
                            <= AUTOMATIC_ELEVATOR_STUB_DISTANCE) {
                            scriptedElevator = true;
                            break;
                        }
                    }

                    if (!scriptedElevator) {
                        if (candidateCount[elevation]
                            >= AUTOMATIC_ELEVATOR_CANDIDATE_MAX) {
                            return -1;
                        }

                        candidateTiles[elevation]
                                      [candidateCount[elevation]]
                            = object->tile;

                        candidateCount[elevation]++;
                    }
                }
            }
        }

        object = objectFindNext();
    }

    // Locate the exact elevator the player clicked.
    int clickedCandidateCount = 0;

    for (int i = 0; i < candidateCount[gElevation]; i++) {
        if (candidateTiles[gElevation][i] == clickedTile) {
            clickedCandidateCount++;
        }
    }

    if (clickedCandidateCount != 1) {
        return -1;
    }

    // Match the clicked elevator with a corresponding candidate
    // on each other elevation.
    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        int candidateTotal = candidateCount[elevation];

        // This 'shaft' does not necessarily serve every elevation.
        if (candidateTotal == 0) {
            continue;
        }

        int selectedArtworkTile = -1;

        if (elevation == gElevation) {
            selectedArtworkTile = clickedTile;
        } else {
            int bestIndex = -1;
            int bestDistance = -1;
            bool nearestIsAmbiguous = false;

            // Find the nearest candidate to the clicked elevator.
            for (int i = 0; i < candidateTotal; i++) {
                int distance = tileDistanceBetween(
                    clickedTile,
                    candidateTiles[elevation][i]);

                if (bestDistance == -1 || distance < bestDistance) {
                    bestDistance = distance;
                    bestIndex = i;
                    nearestIsAmbiguous = false;
                } else if (distance == bestDistance) {
                    nearestIsAmbiguous = true;
                }
            }

            if (bestIndex == -1 || nearestIsAmbiguous) {
                return -1;
            }

            int possibleTile = candidateTiles[elevation][bestIndex];

            // If there is only one elevator on each elevation,
            // there is no competing shaft to confuse the association.
            if (!(candidateCount[gElevation] == 1
                    && candidateTotal == 1)) {

                if (bestDistance > AUTOMATIC_ELEVATOR_STACK_DISTANCE) {
                    return -1;
                }

                // Check the relationship in the opposite direction.
                // The selected candidate must also be closest to the
                // elevator the player originally clicked.
                int reverseBestIndex = -1;
                int reverseBestDistance = -1;
                bool reverseIsAmbiguous = false;

                for (int i = 0; i < candidateCount[gElevation]; i++) {
                    int distance = tileDistanceBetween(
                        possibleTile,
                        candidateTiles[gElevation][i]);

                    if (reverseBestDistance == -1
                        || distance < reverseBestDistance) {
                        reverseBestDistance = distance;
                        reverseBestIndex = i;
                        reverseIsAmbiguous = false;
                    } else if (distance == reverseBestDistance) {
                        reverseIsAmbiguous = true;
                    }
                }

                if (reverseIsAmbiguous
                    || reverseBestIndex == -1
                    || candidateTiles[gElevation][reverseBestIndex]
                        != clickedTile) {
                    return -1;
                }
            }

            selectedArtworkTile = possibleTile;
        }

        // Add the matched elevator location to the virtual elevator.
        int level = elevatorData->levelCount;

        if (level >= ELEVATOR_LEVEL_MAX) {
            return -1;
        }

        elevatorData->levels[level].map = gMapHeader.index;
        elevatorData->levels[level].elevation = elevation;

        elevatorData->levels[level].tile = tileGetTileInDirection(
            selectedArtworkTile,
            ROTATION_SE,
            3);

        elevatorData->levels[level].label = '1' + level;

        if (elevation == gElevation) {
            *currentLevelPtr = level;
        }

        elevatorData->levelCount++;
    }

    if (elevatorData->levelCount < 2) {
        return -1;
    }

    if (*currentLevelPtr == -1) {
        return -1;
    }

    return 0;
}

static int elevatorAutomaticAppearanceApply(
    ElevatorData* elevatorData,
    const char* artworkName)
{
    if (elevatorData == nullptr
        || artworkName == nullptr
        || elevatorData->levelCount < 2
        || elevatorData->levelCount > 4) {
        return -1;
    }

    // Start with the standard appearance.
    elevatorData->backgroundFrmId = AUTOMATIC_ELEVATOR_DEFAULT_BACKGROUND_FRM;

    elevatorData->panelFrmId = -1;

    AutomaticElevatorAppearance* appearance = elevatorAutomaticAppearanceGet(artworkName, false);

    if (appearance == nullptr) {
        return 0;
    }

    int index = elevatorData->levelCount - 2;

    if (appearance->backgroundFrmId[index] >= 0) {
        elevatorData->backgroundFrmId = appearance->backgroundFrmId[index];
    }

    if (appearance->panelFrmId[index] >= 0) {
        elevatorData->panelFrmId = appearance->panelFrmId[index];
    }

    return 0;
}

// Finds an automatic elevator, shows its floor selcetor, and handles travel.
static int elevatorRunAutomatic(const char* artworkName, int clickedTile)
{
    ElevatorData elevatorData;
    elevatorDataInit(&elevatorData);

    int currentLevel = -1;

    // Discover the floors belonging to the clicked elevator shaft.
    if (elevatorDiscoverAutomatic(
            &elevatorData,
            artworkName,
            clickedTile,
            &currentLevel)
        == -1) {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    // Select the appropriate appearance for the discovered button count.
    if (elevatorAutomaticAppearanceApply(
            &elevatorData,
            artworkName)
        == -1) {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    int selectedLevel = -1;

    int result = elevatorShowSelection(
        &elevatorData,
        currentLevel,
        &selectedLevel);

    // The selector failed to open or encountered an error.
    if (result == -1) {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    // The selector opened successfully, but the player pressed Escape.
    if (selectedLevel == -1) {
        return ELEVATOR_AUTOMATIC_CANCELLED;
    }

    // Reject any unexpected selection value.
    if (selectedLevel < 0
        || selectedLevel >= elevatorData.levelCount) {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    // Use the normal map transition so companions are placed as usual.
    MapTransition transition;
    memset(&transition, 0, sizeof(transition));

    transition.map = elevatorData.levels[selectedLevel].map;
    transition.elevation = elevatorData.levels[selectedLevel].elevation;
    transition.tile = elevatorData.levels[selectedLevel].tile;
    transition.rotation = gDude->rotation;

    mapSetTransition(&transition);

    return ELEVATOR_AUTOMATIC_TRAVELLED;
}

// Opens and handles an automatically detected elevator.
int elevatorUseAutomatic(const char* artworkName, int clickedTile)
{
    if (artworkName == nullptr || artworkName[0] == '\0') {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    // Remove the artwork file extensoin before looking up its definition.
    char baseName[FILENAME_LENGTH];

    strncpy(baseName, artworkName, sizeof(baseName) - 1);
    baseName[sizeof(baseName) - 1] = '\0';

    char* extension = strrchr(baseName, '.');
    if (extension != nullptr) {
        *extension = '\0';
    }

    // Only artwork registered in elevators.txt can be automatic elevators.
    if (elevatorAutomaticAppearanceGet(baseName, false) == nullptr) {
        return ELEVATOR_AUTOMATIC_NOT_HANDLED;
    }

    return elevatorRunAutomatic(baseName, clickedTile);
}

// Applies the original Fallout 2 elevator gauge adjustments.
static void elevatorApplyFallout2GaugeAdjustments(int elevator, int* elevationPtr)
{
    switch (elevator) {
    case 4:
        if (*elevationPtr == 4) {
            *elevationPtr -= 2;
        }
        break;

    case 5:
        if (*elevationPtr >= 2) {
            *elevationPtr -= 2;
        }
        break;

    case 11:
        if (*elevationPtr <= 2) {
            *elevationPtr -= 2;
        } else if (*elevationPtr >= 3) {
            *elevationPtr -= 3;
        }
        break;
    }
}

// Presents elevator dialog for the player to pick a desired level.
//
// 0x43EF5C

int elevatorSelectLevel(int elevator, int* mapPtr, int* elevationPtr, int* tilePtr)
{
    ElevatorData* elevatorData = elevatorDataFind(elevator);

    if (elevatorData == nullptr
        || elevatorData->levelCount < 2
        || elevatorData->levelCount > ELEVATOR_LEVEL_MAX) {
        return -1;
    }

    int index;
    int currentLevelIndex = -1;

    for (index = 0; index < elevatorData->levelCount; index++) {
        if (elevatorData->levels[index].map == *mapPtr) {
            break;
        }
    }

    if (index < elevatorData->levelCount) {
        currentLevelIndex = *elevationPtr + index;

        if (currentLevelIndex >= 0
            && currentLevelIndex < elevatorData->levelCount
            && elevatorData->levels[currentLevelIndex].tile != -1) {
            *elevationPtr += index;
        } else {
            currentLevelIndex = -1;
        }
    }

    if (IS_FALLOUT_1()) {
        // F1's Glow elevator has a special adjustment on entry.
        if (elevator == ELEVATOR_GLOW_LOWER && *mapPtr == 42) {
            *elevationPtr -= 2;
        }
    } else {
        // Apply the original Fallout 2 elevator-specific adjustments.
        elevatorApplyFallout2GaugeAdjustments(elevator, elevationPtr);

        // Apply additional legacy sfall adjustments.
        for (int rule = 0; rule < elevatorData->gaugeAdjustCount; rule++) {
            bool matches = true;

            if (elevatorData->gaugeAdjustHasMin[rule]
                && *elevationPtr < elevatorData->gaugeAdjustMinElevation[rule]) {
                matches = false;
            }

            if (elevatorData->gaugeAdjustHasMax[rule]
                && *elevationPtr > elevatorData->gaugeAdjustMaxElevation[rule]) {
                matches = false;
            }

            if (matches) {
                *elevationPtr += elevatorData->gaugeAdjustAmount[rule];
            }
        }

        // Apply the shared Fallout 2 adjustment afterwards.
        if (*elevationPtr >= gElevatorDefaultGaugeAdjustMinElevation) {
            *elevationPtr += gElevatorDefaultGaugeAdjustAmount;
        }
    }

    // An explicit per-level setting takes precedence over vanilla adjustments.
    if (currentLevelIndex >= 0
        && elevatorData->hasGaugePositionForLevel[currentLevelIndex]) {
        *elevationPtr = elevatorData->gaugePositionForLevel[currentLevelIndex];
    }

    int selectedLevel = -1;

    if (elevatorShowSelection(elevatorData, *elevationPtr, &selectedLevel) == -1) {
        return -1;
    }

    if (selectedLevel != -1) {
        ElevatorLevelData* description = &(elevatorData->levels[selectedLevel]);

        *mapPtr = description->map;
        *elevationPtr = description->elevation;
        *tilePtr = description->tile;
    } else {
        // F1 CE: the Glow lower elevator adjusts the elevation on entry.
        // Undo that adjustment on cancel so the player stays on their floor.
        if (IS_FALLOUT_1() && elevator == ELEVATOR_GLOW_LOWER) {
            *elevationPtr += 2;
        }
    }

    return 0;
}

// 0x43F324

static int elevatorWindowInit(ElevatorData* elevatorData)
{
    if (elevatorData == nullptr) {
        return -1;
    }

    gElevatorWindowIsoWasEnabled = isoDisable();
    colorCycleDisable();

    gameMouseSetCursor(MOUSE_CURSOR_ARROW);
    gameMouseObjectsHide();

    gameMouseSetCursor(MOUSE_CURSOR_ARROW);
    scriptsDisable();

    int index;
    for (index = 0; index < ELEVATOR_FRM_COUNT; index++) {
        int fid = buildFid(OBJ_TYPE_INTERFACE, gElevatorFrmIds[index], 0, 0, 0);
        if (!_elevatorFrmImages[index].lock(fid)) {
            break;
        }
    }

    if (index != ELEVATOR_FRM_COUNT) {
        for (int reversedIndex = index - 1; reversedIndex >= 0; reversedIndex--) {
            _elevatorFrmImages[reversedIndex].unlock();
        }

        scriptsEnable();

        if (gElevatorWindowIsoWasEnabled) {
            isoEnable();
        }

        colorCycleEnable();
        gameMouseSetCursor(MOUSE_CURSOR_ARROW);
        return -1;
    }

    bool backgroundsLoaded = true;

    int backgroundFid = buildFid(OBJ_TYPE_INTERFACE, elevatorData->backgroundFrmId, 0, 0, 0);
    if (_elevatorBackgroundFrmImage.lock(backgroundFid)) {
        if (elevatorData->panelFrmId != -1) {
            int panelFid = buildFid(OBJ_TYPE_INTERFACE, elevatorData->panelFrmId, 0, 0, 0);
            if (!_elevatorPanelFrmImage.lock(panelFid)) {
                backgroundsLoaded = false;
            }
        }
    } else {
        backgroundsLoaded = false;
    }

    if (!backgroundsLoaded) {
        _elevatorBackgroundFrmImage.unlock();
        _elevatorPanelFrmImage.unlock();

        for (int index = 0; index < ELEVATOR_FRM_COUNT; index++) {
            _elevatorFrmImages[index].unlock();
        }

        scriptsEnable();

        if (gElevatorWindowIsoWasEnabled) {
            isoEnable();
        }

        colorCycleEnable();
        gameMouseSetCursor(MOUSE_CURSOR_ARROW);
        return -1;
    }

    int elevatorWindowX = (screenGetWidth() - _elevatorBackgroundFrmImage.getWidth()) / 2;
    int elevatorWindowY = (screenGetHeight() - INTERFACE_BAR_HEIGHT - 1 - _elevatorBackgroundFrmImage.getHeight()) / 2;
    gElevatorWindow = windowCreate(
        elevatorWindowX,
        elevatorWindowY,
        _elevatorBackgroundFrmImage.getWidth(),
        _elevatorBackgroundFrmImage.getHeight(),
        256,
        WINDOW_MODAL | WINDOW_DONT_MOVE_TOP);
    if (gElevatorWindow == -1) {
        _elevatorBackgroundFrmImage.unlock();
        _elevatorPanelFrmImage.unlock();

        for (int index = 0; index < ELEVATOR_FRM_COUNT; index++) {
            _elevatorFrmImages[index].unlock();
        }

        scriptsEnable();

        if (gElevatorWindowIsoWasEnabled) {
            isoEnable();
        }

        colorCycleEnable();
        gameMouseSetCursor(MOUSE_CURSOR_ARROW);
        return -1;
    }

    gElevatorWindowBuffer = windowGetBuffer(gElevatorWindow);
    memcpy(gElevatorWindowBuffer, _elevatorBackgroundFrmImage.getData(), _elevatorBackgroundFrmImage.getWidth() * _elevatorBackgroundFrmImage.getHeight());

    if (_elevatorPanelFrmImage.isLocked()) {
        blitBufferToBuffer(_elevatorPanelFrmImage.getData(),
            _elevatorPanelFrmImage.getWidth(),
            _elevatorPanelFrmImage.getHeight(),
            _elevatorPanelFrmImage.getWidth(),
            gElevatorWindowBuffer + _elevatorBackgroundFrmImage.getWidth() * (_elevatorBackgroundFrmImage.getHeight() - _elevatorPanelFrmImage.getHeight()),
            _elevatorBackgroundFrmImage.getWidth());
    }

    int y = 40;
    for (int level = 0; level < elevatorData->levelCount; level++) {
        int btn = buttonCreate(gElevatorWindow,
            13,
            y,
            _elevatorFrmImages[ELEVATOR_FRM_BUTTON_DOWN].getWidth(),
            _elevatorFrmImages[ELEVATOR_FRM_BUTTON_DOWN].getHeight(),
            -1,
            -1,
            -1,
            500 + level,
            _elevatorFrmImages[ELEVATOR_FRM_BUTTON_UP].getData(),
            _elevatorFrmImages[ELEVATOR_FRM_BUTTON_DOWN].getData(),
            nullptr,
            BUTTON_FLAG_TRANSPARENT);
        if (btn != -1) {
            buttonSetCallbacks(btn, _gsound_red_butt_press, nullptr);
        }
        y += 60;
    }

    return 0;
}

// 0x43F6D0
static void elevatorWindowFree()
{
    windowDestroy(gElevatorWindow);

    _elevatorBackgroundFrmImage.unlock();
    _elevatorPanelFrmImage.unlock();

    for (int index = 0; index < ELEVATOR_FRM_COUNT; index++) {
        _elevatorFrmImages[index].unlock();
    }

    scriptsEnable();

    if (gElevatorWindowIsoWasEnabled) {
        isoEnable();
    }

    colorCycleEnable();

    gameMouseSetCursor(MOUSE_CURSOR_ARROW);
}

// 0x43F73C

static int elevatorGetLevelFromKeyCode(ElevatorData* elevatorData, int keyCode)
{
    if (elevatorData == nullptr) {
        return 0;
    }

    for (int index = 0; index < elevatorData->levelCount; index++) {
        char c = elevatorData->levels[index].label;
        if (c == '\0') {
            break;
        }

        // Compare the pressed key with this floor's label.
        if (tolower((unsigned char)c)
            == tolower((unsigned char)(keyCode & 0xFF))) {
            return index + 1;
        }
    }

    return 0;
}

// Opens the elevator window and handles floor selection.
// The caller remains decides what the selected floor means.
static int elevatorShowSelection(
    ElevatorData* elevatorData,
    int gaugeLevel,
    int* selectedLevelPtr)
{
    if (elevatorData == nullptr || selectedLevelPtr == nullptr) {
        return -1;
    }

    *selectedLevelPtr = -1;

    if (elevatorWindowInit(elevatorData) == -1) {
        return -1;
    }

    touch_set_touchscreen_mode(true);

    int gaugeSliceSize = (_elevatorFrmImages[ELEVATOR_FRM_GAUGE].getWidth()
                             * _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getHeight())
        / 13;

    float gaugeUnitsPerLevel = 12.0f / (float)(elevatorData->levelCount - 1);

    blitBufferToBuffer(
        _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getData()
            + gaugeSliceSize * (int)((float)gaugeLevel * gaugeUnitsPerLevel),
        _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getWidth(),
        _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getHeight() / 13,
        _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getWidth(),
        gElevatorWindowBuffer + _elevatorBackgroundFrmImage.getWidth() * 41 + 121,
        _elevatorBackgroundFrmImage.getWidth());

    windowRefresh(gElevatorWindow);

    bool done = false;
    int keyCode;

    while (!done) {
        sharedFpsLimiter.mark();

        keyCode = inputGetInput();

        if (keyCode == KEY_ESCAPE) {
            done = true;
        }

        if (keyCode >= 500 && keyCode < 504) {
            done = true;
        }

        if (keyCode > 0 && keyCode < 500) {
            int level = elevatorGetLevelFromKeyCode(elevatorData, keyCode);

            if (level != 0) {
                keyCode = 500 + level - 1;
                done = true;
            }
        }

        renderPresent();
        sharedFpsLimiter.throttle();
    }

    if (keyCode != KEY_ESCAPE) {
        int selectedLevel = keyCode - 500;

        if (gaugeLevel != selectedLevel) {
            float levelStep = (float)(elevatorData->levelCount - 1) / 12.0f;

            unsigned int delay = (unsigned int)(levelStep * 276.92307);

            if (selectedLevel < gaugeLevel) {
                levelStep = -levelStep;
            }

            int numberOfLevelsTravelled = selectedLevel - gaugeLevel;

            if (numberOfLevelsTravelled < 0) {
                numberOfLevelsTravelled = -numberOfLevelsTravelled;
            }

            soundPlayFile(gElevatorSoundEffects[elevatorData->levelCount - 2][numberOfLevelsTravelled]);

            float targetGaugePosition = (float)selectedLevel * gaugeUnitsPerLevel;
            float currentGaugePosition = (float)gaugeLevel * gaugeUnitsPerLevel;

            do {
                sharedFpsLimiter.mark();

                unsigned int tick = getTicks();
                currentGaugePosition += levelStep;

                blitBufferToBuffer(
                    _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getData()
                        + gaugeSliceSize * (int)currentGaugePosition,
                    _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getWidth(),
                    _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getHeight() / 13,
                    _elevatorFrmImages[ELEVATOR_FRM_GAUGE].getWidth(),
                    gElevatorWindowBuffer + _elevatorBackgroundFrmImage.getWidth() * 41 + 121,
                    _elevatorBackgroundFrmImage.getWidth());

                windowRefresh(gElevatorWindow);

                delay_ms(delay - (getTicks() - tick));

                renderPresent();
                sharedFpsLimiter.throttle();
            } while ((levelStep <= 0.0 || currentGaugePosition < targetGaugePosition)
                && (levelStep > 0.0 || currentGaugePosition > targetGaugePosition));

            inputPauseForTocks(200);
        }

        *selectedLevelPtr = selectedLevel;
    }

    elevatorWindowFree();
    touch_set_touchscreen_mode(false);

    return 0;
}

static void elevatorsInitFallout1()
{
    for (int index = 0; index < 12; index++) {
        ElevatorData* elevator = elevatorDataFind(index);

        if (elevator == nullptr) {
            elevator = elevatorDataAdd(index, index, nullptr);
        }

        if (elevator == nullptr) {
            debugPrint("\nelevatorsInitFallout1: Could not add elevator %d.", index);
            return;
        }

        elevator->backgroundFrmId = gElevatorBackgroundsF1[index].backgroundFrmId;
        elevator->panelFrmId = gElevatorBackgroundsF1[index].panelFrmId;
        elevator->levelCount = gElevatorLevelsF1[index];

        for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
            elevator->levels[level].map = gElevatorDescriptionsF1[index][level].map;
            elevator->levels[level].elevation = gElevatorDescriptionsF1[index][level].elevation;
            elevator->levels[level].tile = gElevatorDescriptionsF1[index][level].tile;
            elevator->levels[level].label = gElevatorLevelLabelsF1[index][level];
        }
    }

    debugPrint("\nelevatorsInitFallout1: Loaded 12 Fallout 1 elevators.");
}

void elevatorsInit()
{
    // Build the fallback registry before applying configuration overrides.
    if (elevatorsBuildRegistryFromLegacyTables() == -1) {
        return;
    }

    // Fallout 1 has its own original elevator definitions.
    if (IS_FALLOUT_1()) {
        elevatorsInitFallout1();
    }
}

void elevatorsLoadDefinitions()
{
    // Load the game's main elevator definitions.
    const char* definitionFile;

    if (IS_FALLOUT_1()) {
        definitionFile = GAME_DATA_PATH("fallout1/elevators.txt");
    } else {
        definitionFile = GAME_DATA_PATH("elevators.txt");
    }

    elevatorsLoadDefinitionFile(definitionFile, nullptr);

    // Apply legacy sfall elevator configuration as an override.
    const char* elevatorsFileName = settings.mod_settings.elevators_file.empty()
        ? nullptr
        : settings.mod_settings.elevators_file.c_str();

    if (elevatorsFileName != nullptr) {
        Config elevatorsConfig;
        if (configInit(&elevatorsConfig)) {
            if (configRead(&elevatorsConfig, elevatorsFileName, false)) {
                char sectionKey[4];
                char key[32];

                // Apply the settings for each existing elevator.
                for (int index = 0; index < ELEVATORS_MAX; index++) {
                    ElevatorData* elevatorData = elevatorDataFind(index);
                    if (elevatorData == nullptr) {
                        continue;
                    }

                    snprintf(sectionKey, sizeof(sectionKey), "%d", index);

                    if (index >= ELEVATOR_COUNT) {
                        int levels = 0;
                        configGetInt(&elevatorsConfig, sectionKey, "ButtonCount", &levels);

                        if (levels < 2) {
                            levels = 2;
                        }
                        if (levels > ELEVATOR_LEVEL_MAX) {
                            levels = ELEVATOR_LEVEL_MAX;
                        }

                        elevatorData->levelCount = levels;
                    }

                    configGetInt(&elevatorsConfig, sectionKey, "MainFrm", &elevatorData->backgroundFrmId);
                    configGetInt(&elevatorsConfig, sectionKey, "ButtonsFrm", &elevatorData->panelFrmId);

                    for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
                        snprintf(key, sizeof(key), "ID%d", level + 1);
                        configGetInt(&elevatorsConfig, sectionKey, key, &elevatorData->levels[level].map);

                        snprintf(key, sizeof(key), "Elevation%d", level + 1);
                        configGetInt(&elevatorsConfig, sectionKey, key, &elevatorData->levels[level].elevation);

                        snprintf(key, sizeof(key), "Tile%d", level + 1);
                        configGetInt(&elevatorsConfig, sectionKey, key, &elevatorData->levels[level].tile);
                    }

                    // Read legacy sfall gauge adjustment rules.
                    for (int rule = 0; rule < 2; rule++) {
                        char gaugeKey[48];
                        int amount;

                        snprintf(gaugeKey, sizeof(gaugeKey),
                            "GaugeAdjust%dMinElevation", rule + 1);

                        if (configGetInt(&elevatorsConfig, sectionKey, gaugeKey,
                                &elevatorData->gaugeAdjustMinElevation[rule])) {
                            elevatorData->gaugeAdjustHasMin[rule] = true;
                        }

                        snprintf(gaugeKey, sizeof(gaugeKey),
                            "GaugeAdjust%dMaxElevation", rule + 1);

                        if (configGetInt(&elevatorsConfig, sectionKey, gaugeKey,
                                &elevatorData->gaugeAdjustMaxElevation[rule])) {
                            elevatorData->gaugeAdjustHasMax[rule] = true;
                        }

                        snprintf(gaugeKey, sizeof(gaugeKey),
                            "GaugeAdjust%dAmount", rule + 1);

                        if (configGetInt(&elevatorsConfig, sectionKey, gaugeKey, &amount)) {
                            elevatorData->gaugeAdjustAmount[rule] = amount;
                            elevatorData->gaugeAdjustCount = rule + 1;
                        }
                    }
                }

                // The Image setting reuses another elevator's appearance,
                // floor count and floor labels.
                for (int index = 0; index < ELEVATORS_MAX; index++) {
                    snprintf(sectionKey, sizeof(sectionKey), "%d", index);

                    int type;
                    if (configGetInt(&elevatorsConfig, sectionKey, "Image", &type)) {
                        if (type < 0) {
                            type = 0;
                        }
                        if (type >= ELEVATORS_MAX) {
                            type = ELEVATORS_MAX - 1;
                        }

                        if (index != type) {
                            ElevatorData* elevatorData = elevatorDataFind(index);
                            ElevatorData* sourceData = elevatorDataFind(type);

                            if (elevatorData != nullptr && sourceData != nullptr) {
                                elevatorData->backgroundFrmId = sourceData->backgroundFrmId;
                                elevatorData->panelFrmId = sourceData->panelFrmId;
                                elevatorData->levelCount = sourceData->levelCount;

                                for (int level = 0; level < ELEVATOR_LEVEL_MAX; level++) {
                                    elevatorData->levels[level].label = sourceData->levels[level].label;
                                }
                            }
                        }
                    }
                }
            }

            configFree(&elevatorsConfig);
        }
    }

    // Load additional elevators and overrides supplied by mods.
    elevatorsLoadModFiles();

    // Generate the final elevator report.
    elevatorsGenerateListDebug();
}

} // namespace fallout
