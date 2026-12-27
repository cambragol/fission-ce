#include "art.h"

#include <stdio.h>

#include "db.h" // for fileOpen, fileClose
#include "xfile.h" // for File type

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <time.h>

#include "animation.h"
#include "color.h"
#include "debug.h"
#include "draw.h"
#include "game.h"
#include "game_version.h"
#include "memory.h"
#include "mod_config.h"
#include "object.h"
#include "png_art.h"
#include "png_writer.h"
#include "proto.h"
#include "settings.h"
#include "window_manager.h"

namespace fallout {

const int MAX_ART_INDICES = 8192;

// Maximum number of PID->head mappings
#define MAX_HEAD_MAPPINGS 256
#define MAX_BG_GVAR_MAPPINGS 256
#define MAX_SCRIPT_MAPS 256

typedef struct ArtListDescription {
    int flags;
    char name[16];
    void* field_18;
    char* fileNames; // Combined: vanilla + variants + mods
    int fileNamesLength; // Total entries

    int vanillaCount; // Original vanilla entries
    int variantCount; // Added variants
    int modCount; // Added mod entries

    // Collision tracking arrays
    bool usedIndices[8192]; // Tracks occupied indices
    const char* artNames[8192]; // Filenames by index for error reporting

    // Collision reporting fields
    bool collisionOccurred; // True if any collisions in this category
    char collisionDetails[8192][128]; // Collision messages per index

    bool categoryFull; // Set when no mod slots available

    // PNG metadata: NULL or MAX_ART_INDICES entries.
    PngArtMeta* modMeta;

    // Original vanilla FRM name (relative to art/<category>/) to inherit
    // metadata from. Empty string means no inheritance. Only set on remap.
    char* inheritedFrmNames;
} ArtListDescription;

typedef struct HeadDescription {
    int goodFidgetCount;
    int neutralFidgetCount;
    int badFidgetCount;
} HeadDescription;

static struct {
    char script[64];
    char head[64];
    int bgGvar; // -1 = none (dynamic from global var)
    int staticBg; // -1 = none (static background index)
} scriptMaps[MAX_SCRIPT_MAPS];
static int scriptMapCount = 0;

static int artReadList(const char* path, char** out_arr, int* out_count);
static int artCacheGetFileSizeImpl(int fid, int* out_size);
static int artCacheReadDataImpl(int fid, int* sizePtr, unsigned char* data);
static void artCacheFreeImpl(void* ptr);
static int artReadFrameData(unsigned char* data, File* stream, int count, int* paddingPtr);
static int artReadHeader(Art* art, File* stream);
static int artGetDataSize(Art* art);
static int paddingForSize(int size);
const char* artGetVariantOverlay(void);

// 0x5002D8
static char gDefaultJumpsuitMaleFileName[] = "hmjmps";

// 0x05002E0
static char gDefaultJumpsuitFemaleFileName[] = "hfjmps";

// 0x5002E8
static char gDefaultTribalMaleFileName[] = "hmwarr";

// 0x5002F0
static char gDefaultTribalFemaleFileName[] = "hfprim";

// 0x510738
static ArtListDescription gArtListDescriptions[OBJ_TYPE_COUNT] = {
    { 0, "items", nullptr, nullptr, 0 },
    { 0, "critters", nullptr, nullptr, 0 },
    { 0, "scenery", nullptr, nullptr, 0 },
    { 0, "walls", nullptr, nullptr, 0 },
    { 0, "tiles", nullptr, nullptr, 0 },
    { 0, "misc", nullptr, nullptr, 0 },
    { 0, "intrface", nullptr, nullptr, 0 },
    { 0, "inven", nullptr, nullptr, 0 },
    { 0, "heads", nullptr, nullptr, 0 },
    { 0, "backgrnd", nullptr, nullptr, 0 },
    { 0, "skilldex", nullptr, nullptr, 0 },
};

// This flag denotes that localized arts should be looked up first. Used
// together with [gArtLanguage].
//
// 0x510898
static bool gArtLanguageInitialized = false;

// 0x51089C
static const char* _head1 = "gggnnnbbbgnb";

// 0x5108A0
static const char* _head2 = "vfngfbnfvppp";

// Current native look base fid.
//
// 0x5108A4
int _art_vault_guy_num = 0;

// Base fids for unarmored dude.
//
// Outfit file names:
// - tribal: "hmwarr", "hfprim"
// - jumpsuit: "hmjmps", "hfjmps"
//
// NOTE: This value could have been done with two separate arrays - one for
// tribal look, and one for jumpsuit look. However in this case it would have
// been accessed differently in 0x49F984, which clearly uses look type as an
// index, not gender.
//
// 0x5108A8
int _art_vault_person_nums[DUDE_NATIVE_LOOK_COUNT][GENDER_COUNT];

// Index of "grid001.frm" in tiles.lst.
//
// 0x5108B8
static int _art_mapper_blank_tile = 1;

// Non-english language name.
//
// This value is used as a directory name to display localized arts.
//
// 0x56C970
static char gArtLanguage[32];

// When non-empty, HD variant art is preferred from
//     art/<category>/<gArtVariantOverlay>/
// instead of the category root. This lets Fallout 1 ship its own HD
// variants without colliding with the Fallout 2 variants that Fission
// provides at the same logical path (e.g. both would otherwise be
// "mainmenu_800.frm"). Empty string disables the mechanism entirely.
static char gArtVariantOverlay[16] = { 0 };

// 0x56C990
Cache gArtCache;

// 0x56C9E4
static char _art_name[COMPAT_MAX_PATH];

// When artBuildFilePath resolves a critter fid to a .png override, this
// holds the corresponding .frm path so the cache callbacks can pass it
// as the metadata-inheritance source.
static char _art_frm_fallback[COMPAT_MAX_PATH] = { 0 };

// head_info
// 0x56CAE8
static HeadDescription* gHeadDescriptions;

// anon_alias
// 0x56CAEC
static int* _anon_alias;

// artCritterFidShouldRunData
// 0x56CAF0
static int* gArtCritterFidShoudRunData;

// A .pal file is 768 bytes of RGB (6-bit per channel) followed by a
// 32768-byte 15-bit-to-index color table. For export we only need the
// RGB portion.
static const int kPaletteRgbSize = 768;

// Error message for mod naming conflicts
void showFatalError(const char* message)
{
    debugPrint("FATAL ART ERROR: %s", message);
    showMesageBox(message); // Corrected spelling
    exit(1);
}

static int findScriptMap(const char* script)
{
    for (int i = 0; i < scriptMapCount; i++)
        if (compat_stricmp(scriptMaps[i].script, script) == 0)
            return i;
    return -1;
}

static void addScriptMap(const char* script, const char* head, int bgGvar, int staticBg)
{
    int idx = findScriptMap(script);
    if (idx != -1) {
        strncpy(scriptMaps[idx].head, head, sizeof(scriptMaps[0].head) - 1);
        scriptMaps[idx].bgGvar = bgGvar;
        scriptMaps[idx].staticBg = staticBg;
        return;
    }
    if (scriptMapCount >= MAX_SCRIPT_MAPS) return;
    strncpy(scriptMaps[scriptMapCount].script, script, sizeof(scriptMaps[0].script) - 1);
    strncpy(scriptMaps[scriptMapCount].head, head, sizeof(scriptMaps[0].head) - 1);
    scriptMaps[scriptMapCount].bgGvar = bgGvar;
    scriptMaps[scriptMapCount].staticBg = staticBg;
    scriptMapCount++;
}

// A head entry can only be associated with the script declared by its
// highest-priority list definition. Remove the previous association before
// applying a later definition, including definitions with no npc_script.
static void removeScriptMapsForHead(const char* head)
{
    for (int index = 0; index < scriptMapCount;) {
        if (compat_stricmp(scriptMaps[index].head, head) == 0) {
            int remaining = scriptMapCount - index - 1;
            if (remaining > 0) {
                memmove(&scriptMaps[index], &scriptMaps[index + 1],
                    sizeof(scriptMaps[0]) * remaining);
            }
            scriptMapCount--;
            memset(&scriptMaps[scriptMapCount], 0, sizeof(scriptMaps[0]));
        } else {
            index++;
        }
    }
}

const char* getHeadForScript(const char* script)
{
    int idx = findScriptMap(script);
    return (idx != -1) ? scriptMaps[idx].head : nullptr;
}

int getBgGvarForScript(const char* script)
{
    int idx = findScriptMap(script);
    return (idx != -1) ? scriptMaps[idx].bgGvar : -1;
}

int getStaticBgForScript(const char* script)
{
    int idx = findScriptMap(script);
    return (idx != -1) ? scriptMaps[idx].staticBg : -1;
}

// Helper to extract base filename without extension
static void getBaseNameWithoutExtension(char* dest, const char* path, size_t size)
{
    // Find last separator
    const char* base = strrchr(path, '/');
    if (!base)
        base = strrchr(path, '\\');
    base = base ? base + 1 : path;

    // Copy base name
    strncpy(dest, base, size - 1);
    dest[size - 1] = '\0';

    // Remove extension
    char* dot = strrchr(dest, '.');
    if (dot)
        *dot = '\0';
}

/**
 * Generates a stable index for mod assets based on filename
 *
 * Provides deterministic index assignment to ensure:
 * - Consistent asset placement
 * - Predictable FID generation
 * - No conflicts with vanilla/variant assets
 */
static void artNormalizeStableName(char* dest, size_t destSize, const char* filename)
{
    if (destSize == 0) {
        return;
    }

    size_t length = 0;
    for (const char* src = filename; *src && length < destSize - 1; src++) {
        const unsigned char c = (unsigned char)*src;
        if ((c >= '0' && c <= '9') || (c >= 'a' && c <= 'z') || c == '_') {
            dest[length++] = (char)c;
        } else if (c >= 'A' && c <= 'Z') {
            dest[length++] = (char)(c + ('a' - 'A'));
        }
    }
    dest[length] = '\0';
}

int artGetStableIndex(const char* filename)
{
    // The normalized name is the logical identity used by the stable index.
    // Keep this helper shared with collision handling so a true modulo collision
    // is not mistaken for a later mod overriding the same asset.
    char normalized[64] = { 0 };
    artNormalizeStableName(normalized, sizeof(normalized), filename);

    // Step 2: 'Hash' generation via base-36 conversion
    // ----------------------------------------------
    // Create a numeric fingerprint of the normalized name by
    // interpreting it as a base-36 number (digits + letters)
    uint64_t hashValue = 0;

    // Process each character in normalized name
    for (char* ptr = normalized; *ptr; ptr++) {
        // Convert character to its base-36 value:
        // - '0'-'9' → 0-9
        // - 'a'-'z' → 10-35
        int digitValue = (*ptr >= '0' && *ptr <= '9') ? *ptr - '0' : *ptr - 'a' + 10;

        // Accumulate hash: shift existing value and add new digit
        hashValue = hashValue * 36 + digitValue;
    }

    // Step 3: Index space calculation
    // -------------------------------
    // Always use extended range (4096-8191) for mod assets
    return 4096 + (hashValue % 4096); // Returns value between 4096-8191
}

int artGetFidWithVariant(int objectType, int baseId, bool useVariant)
{
    if (useVariant && objectType == OBJ_TYPE_INTERFACE) {
        int variantId = artFindVariant(objectType, baseId, settings.graphics.widescreen_variant_suffix.c_str());
        if (variantId >= 0) {
            return buildFid(objectType, variantId, 0, 0, 0);
        }
    }
    return buildFid(objectType, baseId, 0, 0, 0);
}

int artFindVariant(int objectType, int baseIndex, const char* suffix)
{
    if (objectType < 0 || objectType >= OBJ_TYPE_COUNT)
        return -1;

    ArtListDescription* desc = &gArtListDescriptions[objectType];

    // Filename search mode for mod assets
    if (baseIndex == -1) {
        for (int i = 0; i < desc->fileNamesLength; i++) {
            char* candidate = desc->fileNames + (i * FILENAME_LENGTH);
            if (compat_stricmp(candidate, suffix) == 0) {
                return i;
            }
        }
        return -1;
    }

    if (baseIndex < 0 || baseIndex >= desc->fileNamesLength)
        return -1;

    // Get base filename, strip its extension (.frm or .png).
    const char* baseName = desc->fileNames + baseIndex * FILENAME_LENGTH;

    // Extract base without extension
    char base[FILENAME_LENGTH];
    strncpy(base, baseName, FILENAME_LENGTH - 1);
    base[FILENAME_LENGTH - 1] = '\0';

    size_t baseLen = strlen(base);
    if (baseLen >= 4
        && (compat_stricmp(base + baseLen - 4, ".frm") == 0
            || compat_stricmp(base + baseLen - 4, ".png") == 0)) {
        base[baseLen - 4] = '\0';
    }

    // Build the expected variant base name, e.g. "mainmenu_800".
    // Extension is intentionally NOT appended - matching is by base name
    // so both .frm and .png variants resolve.
    char expectedBase[FILENAME_LENGTH];
    int len = snprintf(expectedBase, sizeof(expectedBase), "%s%s",
        base, suffix);
    if (len >= static_cast<int>(sizeof(expectedBase))) {
        debugPrint("Variant name too long: %s%s", base, suffix);
        return -1;
    }

    // Overlay-prefixed expected base, e.g. "fallout1/mainmenu_800".
    char overlayBase[FILENAME_LENGTH];
    bool haveOverlayBase = false;
    if (gArtVariantOverlay[0] != '\0') {
        if (snprintf(overlayBase, sizeof(overlayBase), "%s/%s",
                gArtVariantOverlay, expectedBase)
            < static_cast<int>(sizeof(overlayBase))) {
            haveOverlayBase = true;
        }
    }

    // Compare a candidate's base name (extension stripped) against an
    // expected base name.
    auto matchesBase = [](const char* candidate,
                           const char* expected) -> bool {
        char candBase[FILENAME_LENGTH];
        strncpy(candBase, candidate, FILENAME_LENGTH - 1);
        candBase[FILENAME_LENGTH - 1] = '\0';

        size_t candLen = strlen(candBase);
        if (candLen >= 4
            && (compat_stricmp(candBase + candLen - 4, ".frm") == 0
                || compat_stricmp(candBase + candLen - 4, ".png") == 0)) {
            candBase[candLen - 4] = '\0';
        }
        return compat_stricmp(candBase, expected) == 0;
    };

    // Overlay-prefixed variant first, when an overlay is active.
    if (haveOverlayBase) {
        for (int i = desc->vanillaCount;
             i < desc->vanillaCount + desc->variantCount; i++) {
            const char* candidate = desc->fileNames + i * FILENAME_LENGTH;
            if (matchesBase(candidate, overlayBase)) {
                return i;
            }
        }
    }

    // Plain variant name.
    for (int i = desc->vanillaCount;
         i < desc->vanillaCount + desc->variantCount; i++) {
        const char* candidate = desc->fileNames + i * FILENAME_LENGTH;
        if (matchesBase(candidate, expectedBase)) {
            return i;
        }
    }

    return -1;
}

// 0x418840
// Helper function to process variant assets
static void artProcessVariants(ArtListDescription* desc)
{
    // 2. Process Variant Assets
    // -------------------------
    // Variants are higher-resolution versions of existing assets
    // (e.g. "_800.frm" for 800x500). Variant suffix can be set in fission.cfg.
    //
    // Registration order:
    //   1. If an overlay folder is active and <overlay>/<base><suffix>.frm
    //      exists, register the variant under the overlay-prefixed name.
    //   2. Otherwise, if <base><suffix>.frm exists at the category root,
    //      register it under the plain name.
    //   3. Otherwise no variant is registered for this base asset.
    //
    // The base slot name is never rewritten; the overlay only affects which
    // variant file is registered and under what name.

    if (desc == nullptr) {
        return;
    }

    if (desc->fileNames == nullptr || desc->vanillaCount <= 0) {
        desc->variantCount = 0;
        return;
    }

    // Build the variant suffix, e.g. "_800.frm".
    char suffix[32];
    int suffixLen = snprintf(suffix, sizeof(suffix), "%s.frm",
        settings.graphics.widescreen_variant_suffix.c_str());
    if (suffixLen <= 0 || suffixLen >= static_cast<int>(sizeof(suffix))) {
        desc->variantCount = 0;
        return;
    }

    const int originalCount = desc->vanillaCount;
    int newCount = originalCount;
    int currentCapacity = desc->fileNamesLength;
    char* names = desc->fileNames;

    for (int i = 0; i < originalCount; i++) {
        // Copy the slot name into a local buffer BEFORE any realloc can
        // move `names`. Never touch `names + i * FILENAME_LENGTH` again
        // in this iteration after this point.
        char vanillaName[FILENAME_LENGTH];
        strncpy(vanillaName, names + i * FILENAME_LENGTH, FILENAME_LENGTH - 1);
        vanillaName[FILENAME_LENGTH - 1] = '\0';

        if (vanillaName[0] == '\0') {
            continue;
        }

        // Strip the ".frm" extension, keeping any subfolder prefix:
        //   "fallout1/mainmenu.frm" -> "fallout1/mainmenu"
        //   "mainmenu.frm"          -> "mainmenu"
        char base[FILENAME_LENGTH];
        strncpy(base, vanillaName, FILENAME_LENGTH - 1);
        base[FILENAME_LENGTH - 1] = '\0';

        char* dot = strrchr(base, '.');
        if (dot != nullptr && compat_stricmp(dot, ".frm") == 0) {
            *dot = '\0';
        }

        // Build "<base><suffix>", preserving any subfolder prefix the base
        // slot already had.
        char candidate[FILENAME_LENGTH];
        if (snprintf(candidate, sizeof(candidate), "%s%s",
                base, suffix)
            >= static_cast<int>(sizeof(candidate))) {
            debugPrint("Variant name too long for %s\n", vanillaName);
            continue;
        }

        // Resolve which variant file to register.
        char registered[FILENAME_LENGTH];
        bool variantFound = false;

        // (a) Overlay folder first, e.g. "fallout1/mainmenu_800.frm".
        if (gArtVariantOverlay[0] != '\0') {
            char overlayName[FILENAME_LENGTH];
            if (snprintf(overlayName, sizeof(overlayName), "%s/%s",
                    gArtVariantOverlay, candidate)
                < static_cast<int>(sizeof(overlayName))) {
                char probePath[COMPAT_MAX_PATH];
                if (snprintf(probePath, sizeof(probePath), "%sart/%s/%s",
                        _cd_path_base, desc->name, overlayName)
                    < static_cast<int>(sizeof(probePath))) {
                    File* stream = fileOpen(probePath, "rb");
                    if (stream != nullptr) {
                        fileClose(stream);
                        strncpy(registered, overlayName, sizeof(registered) - 1);
                        registered[sizeof(registered) - 1] = '\0';
                        variantFound = true;
                    }
                }
            }
        }

        // Fall back to the category root, e.g. "mainmenu_800.frm".
        if (!variantFound) {
            char probePath[COMPAT_MAX_PATH];
            if (snprintf(probePath, sizeof(probePath), "%sart/%s/%s",
                    _cd_path_base, desc->name, candidate)
                < static_cast<int>(sizeof(probePath))) {
                File* stream = fileOpen(probePath, "rb");
                if (stream != nullptr) {
                    fileClose(stream);
                    strncpy(registered, candidate, sizeof(registered) - 1);
                    registered[sizeof(registered) - 1] = '\0';
                    variantFound = true;
                }
            }
        }

        if (!variantFound) {
            // No matching variant anywhere - this is the common case.
            // Do NOT fall through: `registered` is uninitialised and the
            // slot write below would copy stack garbage into the list.
            continue;
        }

        // Grow the backing array if needed (chunks of 10, as before).
        if (newCount >= currentCapacity) {
            int newCapacity = currentCapacity + 10;
            char* newNames = (char*)internal_realloc(
                names, static_cast<size_t>(newCapacity) * FILENAME_LENGTH);
            if (newNames == nullptr) {
                debugPrint("Failed to grow variant list for %s\n", desc->name);
                break;
            }
            names = newNames;
            currentCapacity = newCapacity;
        }

        // Write the variant into the next free slot. Zero the whole slot
        // first so no stale bytes leak into comparisons.
        char* dest = names + newCount * FILENAME_LENGTH;
        memset(dest, 0, FILENAME_LENGTH);
        memcpy(dest, registered, strlen(registered));

        newCount++;
    }

    if (newCount != originalCount) {
        desc->fileNames = names;
        desc->fileNamesLength = newCount;
    }

    desc->variantCount = desc->fileNamesLength - desc->vanillaCount;
}

// Splits "name key=value key=value" into name (up to first whitespace)
// and returns a pointer to the metadata portion (or nullptr).
static const char* artSplitNameAndMeta(char* line, char** nameOut)
{
    char* p = line;
    while (*p && !isspace((unsigned char)*p))
        p++;
    if (*p == '\0') {
        *nameOut = line;
        return nullptr;
    }
    *p = '\0';
    char* meta = p + 1;
    while (*meta && isspace((unsigned char)*meta))
        meta++;
    *nameOut = line;
    return (*meta) ? meta : nullptr;
}

// Checks whether a .png replacement exists for the entry currently
// stored at desc->fileNames[index]. If so, stashes the original name
// into inheritedFrmNames[index] (only if not already stashed) and
// rewrites the slot to point at the .png. Returns true on override.
static bool artTryApplyPngOverride(ArtListDescription* desc, int index)
{
    if (desc == nullptr || desc->fileNames == nullptr) {
        return false;
    }
    if (index < 0 || index >= desc->fileNamesLength) {
        return false;
    }

    char* entry = desc->fileNames + index * FILENAME_LENGTH;
    if (entry[0] == '\0') {
        return false;
    }

    size_t entryLen = strlen(entry);

    // Already .png - nothing to do.
    if (entryLen >= 4
        && compat_stricmp(entry + entryLen - 4, ".png") == 0) {
        return false;
    }

    // Build candidate .png name: strip extension, append .png.
    // Preserves any subdirectory prefix.
    char pngEntry[FILENAME_LENGTH];
    strncpy(pngEntry, entry, FILENAME_LENGTH - 1);
    pngEntry[FILENAME_LENGTH - 1] = '\0';

    char* dot = strrchr(pngEntry, '.');
    if (dot != nullptr) {
        *dot = '\0';
    }

    size_t baseLen = strlen(pngEntry);
    if (baseLen + 4 >= FILENAME_LENGTH) {
        return false;
    }
    strcat(pngEntry, ".png");

    // Probe through the game file system.
    char probePath[COMPAT_MAX_PATH];
    if (snprintf(probePath, sizeof(probePath),
            "%sart\\%s\\%s",
            _cd_path_base, desc->name, pngEntry)
        >= (int)sizeof(probePath)) {
        return false;
    }

    File* stream = fileOpen(probePath, "rb");
    if (stream == nullptr) {
        return false;
    }
    fileClose(stream);

    // Stash the original name for metadata inheritance. Only do this
    // once per slot, so that a later override doesn't clobber the
    // first inheritance source.
    if (desc->inheritedFrmNames != nullptr) {
        char* dst = desc->inheritedFrmNames + index * FILENAME_LENGTH;
        if (dst[0] == '\0') {
            strncpy(dst, entry, FILENAME_LENGTH - 1);
            dst[FILENAME_LENGTH - 1] = '\0';
        }
    }

    strncpy(entry, pngEntry, FILENAME_LENGTH - 1);
    entry[FILENAME_LENGTH - 1] = '\0';
    return true;
}

// For every vanilla entry, check whether a sibling .png exists in the
// same art directory. If so, rewrite the entry to point at the .png and
// stash the original .frm name for metadata inheritance. This gives
// modders a zero-config drop-in replacement workflow.
//
// Skips:
//   - entries that are already .png
//   - critters and heads (their entries are base names, not filenames;
//     see notes below)
static void artApplyPngOverrides(ArtListDescription* desc)
{
    if (desc == nullptr || desc->fileNames == nullptr) {
        return;
    }
    if (strcmp(desc->name, "critters") == 0
        || strcmp(desc->name, "heads") == 0) {
        return;
    }

    int limit = desc->vanillaCount + desc->variantCount;
    for (int i = 0; i < limit; i++) {
        artTryApplyPngOverride(desc, i);
    }
}

// Helper function to load and process mod assets with collision handling
static void artLoadModAssets(ArtListDescription* desc, const char* baseDir)
{
    // Search for ALL .lst files in the art category directory
    // This ensures we find fission.lst AND category-specific mod files
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern),
        "%sart%c%s%c*.lst",
        _cd_path_base,
        DIR_SEPARATOR,
        desc->name,
        DIR_SEPARATOR);

    // Find all .lst files in this category directory
    char** foundFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &foundFiles);

    // Initialize mod tracking
    desc->modCount = 0;
    memset(desc->usedIndices, 0, sizeof(desc->usedIndices));

    // Mark existing vanilla and variant indices as occupied
    for (int i = 0; i < desc->fileNamesLength; i++) {
        char* slot = desc->fileNames + i * FILENAME_LENGTH;
        if (slot[0] != '\0') {
            desc->usedIndices[i] = true;
        }
    }

    if (fileCount > 0) {


        // Process each .lst file
        for (int i = 0; i < fileCount; i++) {
            const char* filename = foundFiles[i];

            // Skip the vanilla list file (e.g., "items.lst", "critters.lst")
            char vanillaListName[64];
            snprintf(vanillaListName, sizeof(vanillaListName), "%s.lst", desc->name);
            if (compat_stricmp(filename, vanillaListName) == 0) {
                continue; // Skip the main vanilla list
            }

            // Determine file type
            bool isFissionFile = (strcmp(filename, "fission.lst") == 0);
            bool isCategoryModFile = (strncmp(filename, desc->name, strlen(desc->name)) == 0 && filename[strlen(desc->name)] == '_');

            // Only accept: fission.lst or [category]_*.lst
            if (!isFissionFile && !isCategoryModFile) {
                debugPrint("WARNING: Skipping unrecognized .lst file: %s\n", filename);
                continue;
            }

            // Extract mod name for logging
            const char* modName = "FISSION";
            char cleanModName[256] = { 0 };
            if (isCategoryModFile) {
                modName = filename + strlen(desc->name) + 1; // Skip "[category]_"

                // Remove .lst extension
                strncpy(cleanModName, modName, sizeof(cleanModName) - 1);
                char* dot = strrchr(cleanModName, '.');
                if (dot) {
                    if (strcmp(dot, ".lst") == 0) {
                        *dot = '\0';
                        modName = cleanModName;
                    } else {
                        debugPrint("WARNING: File doesn't end with .lst: %s\n", filename);
                        continue;
                    }
                }
            }

            debugPrint("Loading art assets from %s (mod: %s)\n", filename, modName);

            // Construct full path and load the file
            char fullPath[COMPAT_MAX_PATH];
            snprintf(fullPath, sizeof(fullPath), "%s%s", baseDir, filename);

            char* modEntries = nullptr;
            int modEntryCount = 0;

            File* modStream = fileOpen(fullPath, "rt");
            if (modStream) {
                char line[512];
                while (fileReadString(line, sizeof(line), modStream)) {
                    // Trim leading whitespace
                    char* p = line;
                    while (*p && isspace((unsigned char)*p)) {
                        p++;
                    }

                    // Skip empty lines and comments
                    if (*p == '\0' || *p == '#') {
                        continue;
                    }

                    // Trim trailing whitespace
                    char* end = p + strlen(p) - 1;
                    while (end > p && isspace((unsigned char)*end)) {
                        end--;
                    }
                    *(end + 1) = '\0';

                    if (*p == '\0') {
                        continue;
                    }

                    // Split "name key=value key=value" into name and metadata tokens.
                    char* assetName = nullptr;
                    const char* metaTokens = artSplitNameAndMeta(p, &assetName);

                    // Remap directive: @original=new_path/filename.frm [metadata]
                    if (assetName[0] == '@') {
                        char originalName[FILENAME_LENGTH] = { 0 };
                        char newPath[FILENAME_LENGTH] = { 0 };
                        const char* equalSign = strchr(assetName, '=');

                        if (equalSign && (equalSign - assetName) < FILENAME_LENGTH) {
                            // Extract original name (skip '@' and copy until '=')
                            size_t nameLen = (size_t)(equalSign - assetName - 1);
                            if (nameLen > FILENAME_LENGTH - 1) {
                                nameLen = FILENAME_LENGTH - 1;
                            }
                            strncpy(originalName, assetName + 1, nameLen);
                            originalName[nameLen] = '\0';

                            // Extract new path (after '=')
                            strncpy(newPath, equalSign + 1, FILENAME_LENGTH - 1);
                            newPath[FILENAME_LENGTH - 1] = '\0';

                            // Trim trailing whitespace from the path
                            char* e2 = newPath + strlen(newPath) - 1;
                            while (e2 > newPath && isspace((unsigned char)*e2)) {
                                *e2-- = '\0';
                            }

                            // Find matching vanilla asset to remap.
                            bool remapped = false;
                            for (int idx = 0; idx < desc->vanillaCount; idx++) {
                                char* currentPath = desc->fileNames + idx * FILENAME_LENGTH;
                                char currentBase[FILENAME_LENGTH];
                                getBaseNameWithoutExtension(currentBase, currentPath, sizeof(currentBase));

                                if (compat_stricmp(currentBase, originalName) == 0) {
                                    // Save the original vanilla FRM name for metadata
                                    // inheritance (used by the PNG loader).
                                    if (desc->inheritedFrmNames != nullptr) {
                                        char* dst = desc->inheritedFrmNames + idx * FILENAME_LENGTH;
                                        strncpy(dst, currentPath, FILENAME_LENGTH - 1);
                                        dst[FILENAME_LENGTH - 1] = '\0';
                                    }

                                    // Backup old path for reporting.
                                    char oldPath[FILENAME_LENGTH];
                                    strncpy(oldPath, currentPath, FILENAME_LENGTH);
                                    oldPath[FILENAME_LENGTH - 1] = '\0';

                                    // Perform remapping.
                                    strncpy(currentPath, newPath, FILENAME_LENGTH);
                                    currentPath[FILENAME_LENGTH - 1] = '\0';

                                    // Parse any inline metadata tokens for this remap.
                                    if (metaTokens != nullptr && desc->modMeta != nullptr) {
                                        pngParseMetaTokens(metaTokens, &desc->modMeta[idx]);
                                    }

                                    // Record remapping.
                                    snprintf(desc->collisionDetails[idx], sizeof(desc->collisionDetails[idx]),
                                        "REMAP: %s -> %s", oldPath, newPath);
                                    desc->collisionOccurred = true;
                                    remapped = true;
                                    break; // Only remap first match.
                                }
                            }

                            if (!remapped) {
                                debugPrint("WARNING: Remap target not found: %s\n", originalName);
                            }
                        } else {
                            debugPrint("WARNING: Invalid remap syntax: %s\n", assetName);
                        }
                        continue; // Skip normal processing for remap entries.
                    }

                    // Normal asset processing
                    char* comma = strchr(assetName, ',');
                    if (comma != nullptr) {
                        *comma = '\0';
                    }

                    char baseName[FILENAME_LENGTH];
                    getBaseNameWithoutExtension(baseName, assetName, sizeof(baseName));

                    // Calculate stable index position
                    int index = artGetStableIndex(baseName);

                    // Handle category capacity overflow
                    if (index == -1) {
                        desc->categoryFull = true;
                        char errorMsg[256];
                        snprintf(errorMsg, sizeof(errorMsg),
                            "Art category capacity exceeded\n\n"
                            "Category: %s\n"
                            "Vanilla assets: %d\n"
                            "Variant assets: %d\n"
                            "Total used: %d/%d\n\n"
                            "Cannot add mod asset: %s\n\n"
                            "No available index slots remain.",
                            desc->name,
                            desc->vanillaCount,
                            desc->variantCount,
                            desc->vanillaCount + desc->variantCount,
                            MAX_ART_INDICES,
                            assetName);
                        showFatalError(errorMsg);
                        continue;
                    }

                    // Ensure the fileNames array is large enough
                    if (index >= desc->fileNamesLength) {
                        int newLength = index + 1;
                        char* newNames = (char*)internal_realloc(desc->fileNames,
                            newLength * FILENAME_LENGTH);
                        if (!newNames) {
                            debugPrint("Failed to expand array for %s\n", desc->name);
                            continue;
                        }
                        // Initialize new slots to empty
                        for (int k = desc->fileNamesLength; k < newLength; k++) {
                            char* slot = newNames + k * FILENAME_LENGTH;
                            *slot = '\0';
                        }
                        desc->fileNames = newNames;
                        desc->fileNamesLength = newLength;
                    }

                    char* slot = desc->fileNames + index * FILENAME_LENGTH;
                    bool slotOccupied = (desc->usedIndices[index] && slot[0] != '\0');

                    if (slotOccupied) {
                        char oldAsset[FILENAME_LENGTH];
                        strncpy(oldAsset, slot, FILENAME_LENGTH - 1);
                        oldAsset[FILENAME_LENGTH - 1] = '\0';

                        char oldBaseName[FILENAME_LENGTH];
                        char oldNormalized[64];
                        char newNormalized[64];
                        getBaseNameWithoutExtension(oldBaseName, oldAsset, sizeof(oldBaseName));
                        artNormalizeStableName(oldNormalized, sizeof(oldNormalized), oldBaseName);
                        artNormalizeStableName(newNormalized, sizeof(newNormalized), baseName);

                        if (strcmp(oldNormalized, newNormalized) != 0) {
                            // Different logical asset names landed in the same
                            // hashed slot. This is a real hash collision, not an
                            // override: preserve the first asset and reject the
                            // unrelated definition.
                            char message[256];
                            snprintf(message, sizeof(message),
                                "COLLISION: %s vs %s (from %s)",
                                oldAsset, assetName, modName);

                            if (desc->collisionDetails[index][0] == '\0') {
                                strncpy(desc->collisionDetails[index], message,
                                    sizeof(desc->collisionDetails[index]) - 1);
                            } else {
                                strncat(desc->collisionDetails[index], "\n",
                                    sizeof(desc->collisionDetails[index]) - strlen(desc->collisionDetails[index]) - 1);
                                strncat(desc->collisionDetails[index], message,
                                    sizeof(desc->collisionDetails[index]) - strlen(desc->collisionDetails[index]) - 1);
                            }
                            desc->collisionDetails[index][sizeof(desc->collisionDetails[index]) - 1] = '\0';
                            desc->collisionOccurred = true;
                            debugPrint("  Rejected hash collision: %s -> slot %d (occupied by %s)\n",
                                assetName, index, oldAsset);
                            continue;
                        }

                        // Same logical asset in a later source: the configured
                        // mod load order makes this definition authoritative.
                        char message[256];
                        snprintf(message, sizeof(message),
                            "OVERWRITTEN: %s -> %s (from %s)",
                            oldAsset, assetName, modName);

                        if (desc->collisionDetails[index][0] == '\0') {
                            strncpy(desc->collisionDetails[index], message,
                                sizeof(desc->collisionDetails[index]) - 1);
                        } else {
                            strncat(desc->collisionDetails[index], "\n",
                                sizeof(desc->collisionDetails[index]) - strlen(desc->collisionDetails[index]) - 1);
                            strncat(desc->collisionDetails[index], message,
                                sizeof(desc->collisionDetails[index]) - strlen(desc->collisionDetails[index]) - 1);
                        }
                        desc->collisionDetails[index][sizeof(desc->collisionDetails[index]) - 1] = '\0';
                        desc->collisionOccurred = true;

                        strncpy(slot, assetName, FILENAME_LENGTH - 1);
                        slot[FILENAME_LENGTH - 1] = '\0';

                        debugPrint("  Overwrote asset: %s -> slot %d (was %s)\n",
                            assetName, index, oldAsset);
                        // modCount unchanged
                    } else {
                        // --- New asset ---
                        strncpy(slot, assetName, FILENAME_LENGTH - 1);
                        slot[FILENAME_LENGTH - 1] = '\0';
                        desc->usedIndices[index] = true;
                        desc->modCount++;

                        debugPrint("  Added asset: %s -> slot %d\n", assetName, index);
                    }

                    // Store inline metadata tokens (if any) for this slot.
                    if (metaTokens != nullptr && desc->modMeta != nullptr) {
                        pngParseMetaTokens(metaTokens, &desc->modMeta[index]);
                    }
                    // Drop-in .png replacement: if the modder shipped IFACE_SW.png
                    // alongside IFACE_SW.FRM, prefer the PNG. Stashes the FRM name for
                    // metadata inheritance.
                    artTryApplyPngOverride(desc, index);
                }
                fileClose(modStream);
            } else {
                debugPrint("ERROR: Failed to open mod list %s\n", fullPath);
            }
        }
        fileNameListFree(&foundFiles, fileCount);
    } else {
        debugPrint("No .lst files found in art/%s/\n", desc->name);
    }
}

// Helper function to generate the art list report
static void artGenerateReport()
{
    // Generate a report listing all vanilla, variant and mod assets
    // including overrides and conflicts

    // Create art_list.txt in the game's root directory using direct file operations
    char artListPath[COMPAT_MAX_PATH];
    snprintf(artListPath, sizeof(artListPath), "%sdata%clists%cart_list.txt", _cd_path_base, DIR_SEPARATOR, DIR_SEPARATOR);

    FILE* artListFile = compat_fopen(artListPath, "wt");
    if (artListFile) {
        // Write concise header
        const char* header = "==============================================================================\n"
                             "                      FISSION - ART ASSET REPORT\n"
                             "==============================================================================\n"
                             "This report shows how art assets are loaded - essential for mod debugging, and\n"
                             "finding IDs for mod art assets.\n\n"

                             "Key Features:\n"
                             "- Vanilla assets: Protected in lower slots\n"
                             "- Variant assets: HD versions in protected dedicated slots\n"
                             "- Mod assets: Your content in remaining slots via filename hashing\n"
                             "- Use '@original=new_path' to redirect vanilla assets\n\n"

                             "Conflict Markers:\n"
                             "  »  Remapped vanilla asset\n"
                             "  #  Hash collision (needs fixing)\n\n"

                             "Quick Tips:\n"
                             "- See end of file for Conflict details\n"
                             "- Fix # collisions by renaming files\n"
                             "- Use » remaps only for necessary path changes\n"
                             "- List new assets in mod_*.lst files\n"
                             "==============================================================================\n\n";

        fputs(header, artListFile);

        // Write timestamp
        time_t now = time(0);
        struct tm* t = localtime(&now);
        fprintf(artListFile, "Report Generated: %04d-%02d-%02d %02d:%02d:%02d\n\n",
            t->tm_year + 1900, t->tm_mon + 1, t->tm_mday,
            t->tm_hour, t->tm_min, t->tm_sec);

        // Write asset lists for each category
        for (int objectType = 0; objectType < OBJ_TYPE_COUNT; objectType++) {
            ArtListDescription* desc = &gArtListDescriptions[objectType];
            desc->categoryFull = false; // Initialize as not full

            // Count actual mod assets (non-empty slots in mod range)
            int actualModAssets = 0;
            int modStart = desc->vanillaCount + desc->variantCount;
            for (int i = modStart; i < desc->fileNamesLength; i++) {
                if (desc->fileNames[i * FILENAME_LENGTH] != '\0') {
                    actualModAssets++;
                }
            }

            // Calculate total assets
            int totalAssets = desc->vanillaCount + desc->variantCount + actualModAssets;

            // Category header with accurate counts and ranges
            fprintf(artListFile,
                "[%s] (%d assets)\n"
                "Vanilla: %d assets | Variants: %d assets | Mods: %d assets\n"
                "------------------------------------------------------------\n"
                "Slot Ranges:\n"
                "  Vanilla: 0-%d\n"
                "  Variants: %d-%d\n"
                "  Mods: %d-%d\n"
                "------------------------------------------------------------\n",
                desc->name,
                totalAssets,
                desc->vanillaCount,
                desc->variantCount,
                actualModAssets,
                desc->vanillaCount - 1,
                desc->vanillaCount,
                desc->vanillaCount + desc->variantCount - 1,
                4096, // Start of mods
                MAX_ART_INDICES - 1); // End of mods (8191)

            // Add capacity warning if category is full
            if (desc->categoryFull) {
                fprintf(artListFile,
                    "\n!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n"
                    "! CATEGORY FULL: %d/4096 slots used                      !\n"
                    "! No new mod assets can be added to this category        !\n"
                    "!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!!\n\n",
                    desc->vanillaCount + desc->variantCount);
            }

            // Vanilla assets
            fputs("VANILLA ASSETS:\n", artListFile);
            for (int i = 0; i < desc->vanillaCount; i++) {
                const char* filename = desc->fileNames + i * FILENAME_LENGTH;
                if (filename[0] != '\0') {
                    fprintf(artListFile, "  %5d: %s\n", i, filename);
                }
            }

            // Variant assets
            if (desc->variantCount > 0) {
                fputs("\nVARIANT ASSETS:\n", artListFile);
                for (int i = desc->vanillaCount; i < desc->vanillaCount + desc->variantCount; i++) {
                    const char* filename = desc->fileNames + i * FILENAME_LENGTH;
                    if (filename[0] != '\0') {
                        fprintf(artListFile, "  %5d: %s\n", i, filename);
                    }
                }
            }

            // Mod assets reporting
            if (desc->modCount > 0) {
                fputs("\nMOD ASSETS:\n", artListFile);
                // Only report the extended range (4096-8191)
                for (int i = 4096; i < MAX_ART_INDICES; i++) {
                    const char* filename = desc->fileNames + i * FILENAME_LENGTH;
                    if (filename[0] != '\0') {
                        fprintf(artListFile, "  %5d: %s\n", i, filename);
                    }
                }
            }

            // Add collision/remap details
            if (desc->collisionOccurred) {
                fputs("\n  --- CONFLICT DETAILS ---\n", artListFile);
                for (int i = 0; i < MAX_ART_INDICES; i++) {
                    if (desc->collisionDetails[i][0] != '\0') {
                        char* line = desc->collisionDetails[i];
                        char* line_start = line;
                        char* newline;
                        do {
                            newline = strchr(line_start, '\n');
                            if (newline) *newline = '\0';

                            const char* prefix = "  ! ";
                            if (strstr(line_start, "REMAP:")) {
                                prefix = "  @ ";
                            } else if (strstr(line_start, "OVERWRITTEN:")) {
                                prefix = "  O ";
                            } else if (strstr(line_start, "COLLISION:")) {
                                prefix = "  # ";
                            }

                            fprintf(artListFile, "  %s%5d: %s\n", prefix, i, line_start);

                            if (newline) {
                                *newline = '\n';
                                line_start = newline + 1;
                            }
                        } while (newline && *line_start);
                    }
                }
            }

            // Category separator
            fputs("\n\n", artListFile);
        }

        // Add final summary
        fputs("\n=== SUMMARY ===\n", artListFile);

        // Determine if there are any remaps or collisions
        bool anyRemaps = false;
        bool anyCollisions = false;
        for (int objectType = 0; objectType < OBJ_TYPE_COUNT; objectType++) {
            ArtListDescription* desc = &gArtListDescriptions[objectType];
            for (int i = 0; i < 4096; i++) {
                if (strstr(desc->collisionDetails[i], "REMAP:")) {
                    anyRemaps = true;
                } else if (strstr(desc->collisionDetails[i], "COLLISION:")) {
                    anyCollisions = true;
                }
            }
        }

        if (anyRemaps) {
            fputs("» Remaps: Vanilla assets redirected to new paths\n", artListFile);
        }

        if (anyCollisions) {
            fputs("# Collisions: Hash conflicts detected\n"
                  "  WARNING: May cause asset loading issues!\n"
                  "  Recommendation: Rename files to resolve\n",
                artListFile);
        }

        if (!anyRemaps && !anyCollisions) {
            fputs("No conflicts detected - all assets loaded cleanly\n", artListFile);
        }

        fputs("\nLegend:\n"
              "  !  - Asset remap\n"
              "  #  - Hash collision\n"
              "  »  - Vanilla asset redirected\n",
            artListFile);

        fclose(artListFile);
    }
}

static void artLoadModCritterData()
{
    ArtListDescription* desc = &gArtListDescriptions[OBJ_TYPE_CRITTER];

    // Build search pattern for all .lst files in the critters directory
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern),
        "%sart%c%s%c*.lst",
        _cd_path_base,
        DIR_SEPARATOR,
        desc->name,
        DIR_SEPARATOR);

    char** foundFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &foundFiles);
    if (fileCount <= 0)
        return;


    for (int i = 0; i < fileCount; i++) {
        const char* lstFilename = foundFiles[i];

        // Skip the main vanilla list - it was already handled
        char vanillaListName[64];
        snprintf(vanillaListName, sizeof(vanillaListName), "%s.lst", desc->name);
        if (compat_stricmp(lstFilename, vanillaListName) == 0)
            continue;

        // Build full path to the .lst file
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "%sart%c%s%c%s",
            _cd_path_base,
            DIR_SEPARATOR,
            desc->name,
            DIR_SEPARATOR,
            lstFilename);

        File* stream = fileOpen(fullPath, "rt");
        if (!stream) {
            debugPrint("Warning: Could not open mod list %s\n", fullPath);
            continue;
        }

        debugPrint("Loading critter alias data from %s\n", lstFilename);

        char line[256];
        while (fileReadString(line, sizeof(line), stream)) {
            // Trim leading/trailing whitespace
            char* p = line;
            while (*p && isspace((unsigned char)*p))
                p++;
            if (*p == '\0' || *p == '#')
                continue; // skip empty lines and comments

            char* filename = p;
            char* comma1 = strchr(p, ',');
            if (!comma1) {
                // No comma - assume no extra data, default to 0,0
                int alias = 0;
                int runFlag = 0;

                // Find the index of this filename
                int index = -1;
                for (int idx = 0; idx < MAX_ART_INDICES; idx++) {
                    const char* stored = desc->fileNames + idx * FILENAME_LENGTH;
                    if (stored[0] != '\0' && compat_stricmp(stored, filename) == 0) {
                        index = idx;
                        break;
                    }
                }
                if (index != -1) {
                    _anon_alias[index] = alias;
                    gArtCritterFidShoudRunData[index] = runFlag;
                }
                continue;
            }

            *comma1 = '\0';
            char* aliasStr = comma1 + 1;

            char* comma2 = strchr(aliasStr, ',');
            if (!comma2) {
                // Only one comma: filename,alias (runFlag defaults to 0)
                int alias = atoi(aliasStr);
                int runFlag = 0;

                int index = -1;
                for (int idx = 0; idx < MAX_ART_INDICES; idx++) {
                    const char* stored = desc->fileNames + idx * FILENAME_LENGTH;
                    if (stored[0] != '\0' && compat_stricmp(stored, filename) == 0) {
                        index = idx;
                        break;
                    }
                }
                if (index != -1) {
                    _anon_alias[index] = alias;
                    gArtCritterFidShoudRunData[index] = runFlag;
                }
                continue;
            }

            *comma2 = '\0';
            char* runFlagStr = comma2 + 1;

            // Trim each part (helper lambda)
            auto trim = [](char* s) -> char* {
                while (*s && isspace((unsigned char)*s))
                    s++;
                char* end = s + strlen(s) - 1;
                while (end > s && isspace((unsigned char)*end))
                    end--;
                *(end + 1) = '\0';
                return s;
            };
            filename = trim(filename);
            aliasStr = trim(aliasStr);
            runFlagStr = trim(runFlagStr);

            int alias = atoi(aliasStr);
            int runFlag = atoi(runFlagStr);

            // Find the index
            int index = -1;
            for (int idx = 0; idx < MAX_ART_INDICES; idx++) {
                const char* stored = desc->fileNames + idx * FILENAME_LENGTH;
                if (stored[0] != '\0' && compat_stricmp(stored, filename) == 0) {
                    index = idx;
                    break;
                }
            }

            if (index != -1) {
                _anon_alias[index] = alias;
                gArtCritterFidShoudRunData[index] = runFlag;
            } else {
                debugPrint("  Warning: Could not find critter filename '%s' from mod list\n", filename);
            }
        }

        fileClose(stream);
    }

    fileNameListFree(&foundFiles, fileCount);
}

// Helper function to initialize critter data
static int artInitCritterData()
{
    _anon_alias = (int*)internal_malloc(MAX_ART_INDICES * sizeof(int));
    if (_anon_alias == nullptr) {
        gArtListDescriptions[OBJ_TYPE_CRITTER].fileNamesLength = 0;
        debugPrint("Out of memory for anon_alias in art_init\n");
        return -1;
    }
    memset(_anon_alias, 0, MAX_ART_INDICES * sizeof(int));

    gArtCritterFidShoudRunData = (int*)internal_malloc(MAX_ART_INDICES * sizeof(int));
    if (gArtCritterFidShoudRunData == nullptr) {
        gArtListDescriptions[OBJ_TYPE_CRITTER].fileNamesLength = 0;
        debugPrint("Out of memory for artCritterFidShouldRunData in art_init\n");
        return -1;
    }
    memset(gArtCritterFidShoudRunData, 0, MAX_ART_INDICES * sizeof(int));

    for (int critterIndex = 0; critterIndex < gArtListDescriptions[OBJ_TYPE_CRITTER].fileNamesLength; critterIndex++) {
        gArtCritterFidShoudRunData[critterIndex] = 0;
    }

    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s%s\\%s.lst", _cd_path_base, "art\\", gArtListDescriptions[OBJ_TYPE_CRITTER].name, gArtListDescriptions[OBJ_TYPE_CRITTER].name);

    File* stream = fileOpen(path, "rt");
    if (stream == nullptr) {
        debugPrint("Unable to open %s in art_init\n", path);
        return -1;
    }

    // modConfig: Modify player model settings.
    const char* jumpsuitMaleFileName = settings.mod_settings.dude_native_look_jumpsuit_male.empty() ? gDefaultJumpsuitMaleFileName : settings.mod_settings.dude_native_look_jumpsuit_male.c_str();
    const char* jumpsuitFemaleFileName = settings.mod_settings.dude_native_look_jumpsuit_female.empty() ? gDefaultJumpsuitFemaleFileName : settings.mod_settings.dude_native_look_jumpsuit_female.c_str();
    const char* tribalMaleFileName = settings.mod_settings.dude_native_look_tribal_male.empty() ? gDefaultTribalMaleFileName : settings.mod_settings.dude_native_look_tribal_male.c_str();
    const char* tribalFemaleFileName = settings.mod_settings.dude_native_look_tribal_female.empty() ? gDefaultTribalFemaleFileName : settings.mod_settings.dude_native_look_tribal_female.c_str();

    char* critterFileNames = gArtListDescriptions[OBJ_TYPE_CRITTER].fileNames;
    for (int critterIndex = 0; critterIndex < gArtListDescriptions[OBJ_TYPE_CRITTER].fileNamesLength; critterIndex++) {
        if (compat_stricmp(critterFileNames, jumpsuitMaleFileName) == 0) {
            _art_vault_person_nums[DUDE_NATIVE_LOOK_JUMPSUIT][GENDER_MALE] = critterIndex;
        } else if (compat_stricmp(critterFileNames, jumpsuitFemaleFileName) == 0) {
            _art_vault_person_nums[DUDE_NATIVE_LOOK_JUMPSUIT][GENDER_FEMALE] = critterIndex;
        }

        if (compat_stricmp(critterFileNames, tribalMaleFileName) == 0) {
            _art_vault_person_nums[DUDE_NATIVE_LOOK_TRIBAL][GENDER_MALE] = critterIndex;
            _art_vault_guy_num = critterIndex;
        } else if (compat_stricmp(critterFileNames, tribalFemaleFileName) == 0) {
            _art_vault_person_nums[DUDE_NATIVE_LOOK_TRIBAL][GENDER_FEMALE] = critterIndex;
        }

        critterFileNames += FILENAME_LENGTH;
    }

    char string[200];
    for (int critterIndex = 0; critterIndex < gArtListDescriptions[OBJ_TYPE_CRITTER].fileNamesLength; critterIndex++) {
        if (!fileReadString(string, sizeof(string), stream)) {
            break;
        }

        char* sep1 = strchr(string, ',');
        if (sep1 != nullptr) {
            _anon_alias[critterIndex] = atoi(sep1 + 1);

            char* sep2 = strchr(sep1 + 1, ',');
            if (sep2 != nullptr) {
                gArtCritterFidShoudRunData[critterIndex] = atoi(sep2 + 1);
            } else {
                gArtCritterFidShoudRunData[critterIndex] = 0;
            }
        } else {
            _anon_alias[critterIndex] = _art_vault_guy_num;
            gArtCritterFidShoudRunData[critterIndex] = 1;
        }
    }

    artLoadModCritterData();

    fileClose(stream);
    return 0;
}

// Helper function to load mod head data
static void artLoadModHeadData(ArtListDescription* desc)
{
    // Build search pattern for all .lst files in the heads directory
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern),
        "%sart%c%s%c*.lst",
        _cd_path_base,
        DIR_SEPARATOR,
        desc->name,
        DIR_SEPARATOR);

    char** foundFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &foundFiles);
    if (fileCount <= 0)
        return;


    for (int i = 0; i < fileCount; i++) {
        const char* lstFilename = foundFiles[i];

        // Skip the main vanilla list - it was already handled
        char vanillaListName[64];
        snprintf(vanillaListName, sizeof(vanillaListName), "%s.lst", desc->name);
        if (compat_stricmp(lstFilename, vanillaListName) == 0)
            continue;

        // Build full path to the .lst file
        char fullPath[COMPAT_MAX_PATH];
        snprintf(fullPath, sizeof(fullPath), "%sart%c%s%c%s",
            _cd_path_base,
            DIR_SEPARATOR,
            desc->name,
            DIR_SEPARATOR,
            lstFilename);

        File* stream = fileOpen(fullPath, "rt");
        if (!stream) {
            debugPrint("Warning: Could not open mod head list %s\n", fullPath);
            continue;
        }

        debugPrint("Loading head fidget data from %s\n", lstFilename);

        char line[256];
        while (fileReadString(line, sizeof(line), stream)) {
            // Trim leading/trailing whitespace
            char* p = line;
            while (*p && isspace((unsigned char)*p))
                p++;
            if (*p == '\0' || *p == '#')
                continue; // skip empty lines and comments

            // Format: filename,good,neutral,bad override [casdy,3,3,3 npc_pid=0x1000059 ...]
            char* filename = p;
            char* comma1 = strchr(p, ',');
            if (!comma1) {
                debugPrint("  Warning: Invalid line (missing commas): %s\n", line);
                continue;
            }
            *comma1 = '\0';
            char* goodStr = comma1 + 1;

            char* comma2 = strchr(goodStr, ',');
            if (!comma2) {
                debugPrint("  Warning: Invalid line (missing second comma): %s\n", line);
                continue;
            }
            *comma2 = '\0';
            char* neutralStr = comma2 + 1;

            char* comma3 = strchr(neutralStr, ',');
            if (!comma3) {
                debugPrint("  Warning: Invalid line (missing third comma): %s\n", line);
                continue;
            }
            *comma3 = '\0';
            char* badStr = comma3 + 1;

            // Trim each part
            auto trim = [](char* s) -> char* {
                while (*s && isspace(*s))
                    s++;
                char* end = s + strlen(s) - 1;
                while (end > s && isspace(*end))
                    end--;
                *(end + 1) = '\0';
                return s;
            };
            filename = trim(filename);
            goodStr = trim(goodStr);
            neutralStr = trim(neutralStr);
            badStr = trim(badStr);

            int good = atoi(goodStr);
            int neutral = atoi(neutralStr);
            int bad = atoi(badStr);

            // Find the index of this filename in the head list
            int index = -1;
            for (int idx = 0; idx < MAX_ART_INDICES; idx++) {
                const char* stored = desc->fileNames + idx * FILENAME_LENGTH;
                if (stored[0] != '\0' && compat_stricmp(stored, filename) == 0) {
                    index = idx;
                    break;
                }
            }

            if (index == -1) {
                debugPrint("  Warning: Could not find head filename '%s' from mod list\n", filename);
                continue;
            }

            // The list entry replaces all metadata for this head, including
            // its previous npc_script association.
            removeScriptMapsForHead(filename);

            // Store fidget counts
            gHeadDescriptions[index].goodFidgetCount = good;
            gHeadDescriptions[index].neutralFidgetCount = neutral;
            gHeadDescriptions[index].badFidgetCount = bad;
            debugPrint("  Head %d (%s): good=%d, neutral=%d, bad=%d\n",
                index, filename, good, neutral, bad);

            // Parse optional npc_script, bg_gvar, background tokens
            char* rest = badStr;
            // Move past the third number
            while (*rest && !isspace(*rest))
                rest++;
            while (*rest && isspace(*rest))
                rest++;

            char current_script[64] = { 0 };
            bool have_script = false;

            while (*rest) {
                // Skip whitespace
                while (*rest && isspace(*rest))
                    rest++;
                if (!*rest) break;

                char* eq = strchr(rest, '=');
                if (!eq) {
                    // No '=', skip to next space
                    while (*rest && !isspace(*rest))
                        rest++;
                    continue;
                }

                // Extract key
                char* key_start = rest;
                char* key_end = eq;
                while (key_end > key_start && isspace(*(key_end - 1)))
                    key_end--;
                size_t klen = key_end - key_start;
                char key[64];
                strncpy(key, key_start, klen);
                key[klen] = '\0';

                // Move to value
                rest = eq + 1;
                while (*rest && isspace(*rest))
                    rest++;
                char* val_start = rest;
                while (*rest && !isspace(*rest))
                    rest++;
                char saved = *rest;
                *rest = '\0';

                if (strcmp(key, "npc_script") == 0) {
                    strncpy(current_script, val_start, sizeof(current_script) - 1);
                    current_script[sizeof(current_script) - 1] = '\0';
                    have_script = true;
                    // Add mapping with default -1 for bgGvar and staticBg
                    addScriptMap(current_script, filename, -1, -1);
                } else if (strcmp(key, "bg_gvar") == 0) {
                    if (have_script) {
                        int gvar = atoi(val_start);
                        // Update the current script's bgGvar
                        for (int i = 0; i < scriptMapCount; i++) {
                            if (strcmp(scriptMaps[i].script, current_script) == 0) {
                                scriptMaps[i].bgGvar = gvar;
                                break;
                            }
                        }
                    }
                } else if (strcmp(key, "background") == 0) {
                    if (have_script) {
                        int bg = atoi(val_start);
                        // Update the current script's staticBg
                        for (int i = 0; i < scriptMapCount; i++) {
                            if (strcmp(scriptMaps[i].script, current_script) == 0) {
                                scriptMaps[i].staticBg = bg;
                                break;
                            }
                        }
                    }
                } else {
                    debugPrint("Unknown token: %s\n", key);
                }

                *rest = saved;
            }
        }
        fileClose(stream);
    }

    fileNameListFree(&foundFiles, fileCount);
}

// Helper function to initialize head data
static int artInitHeadData()
{
    // Declare desc
    ArtListDescription* desc = &gArtListDescriptions[OBJ_TYPE_HEAD];

    // Allocate gHeadDescriptions for MAX_ART_INDICES (8192)
    gHeadDescriptions = (HeadDescription*)internal_malloc(sizeof(*gHeadDescriptions) * MAX_ART_INDICES);
    if (gHeadDescriptions == nullptr) {
        debugPrint("Out of memory for head_info in art_init\n");
        return -1;
    }

    // Initialize all to default counts (0)
    for (int i = 0; i < MAX_ART_INDICES; i++) {
        gHeadDescriptions[i].goodFidgetCount = 0;
        gHeadDescriptions[i].neutralFidgetCount = 0;
        gHeadDescriptions[i].badFidgetCount = 0;
    }

    // Load vanilla heads.lst
    char path[COMPAT_MAX_PATH];
    snprintf(path, sizeof(path), "%s%s%s\\%s.lst", _cd_path_base, "art\\", desc->name, desc->name);

    File* stream = fileOpen(path, "rt");
    if (stream == nullptr) {
        debugPrint("Unable to open %s in art_init\n", path);
        return -1;
    }

    char string[200];
    for (int headIndex = 0; headIndex < desc->vanillaCount; headIndex++) {
        if (!fileReadString(string, sizeof(string), stream)) {
            break;
        }

        // Parse line: filename,good,neutral,bad (or just filename with defaults)
        char* sep1 = strchr(string, ',');
        if (sep1 != nullptr) {
            *sep1 = '\0';
        } else {
            sep1 = string;
        }

        char* sep2 = strchr(sep1 + 1, ',');
        if (sep2 != nullptr) {
            *sep2 = '\0';
        } else {
            sep2 = sep1;
        }

        gHeadDescriptions[headIndex].goodFidgetCount = atoi(sep1 + 1);

        char* sep3 = strchr(sep2 + 1, ',');
        if (sep3 != nullptr) {
            *sep3 = '\0';
        } else {
            sep3 = sep2;
        }

        gHeadDescriptions[headIndex].neutralFidgetCount = atoi(sep2 + 1);

        char* sep4 = strpbrk(sep3 + 1, " ,;\t\n");
        if (sep4 != nullptr) {
            *sep4 = '\0';
        }

        gHeadDescriptions[headIndex].badFidgetCount = atoi(sep3 + 1);
    }

    fileClose(stream);

    // Now load mod head data
    artLoadModHeadData(desc);

    return 0;
}

static void artEnsureDirRecursive(const char* path)
{
    char tmp[COMPAT_MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    size_t len = strlen(tmp);
    for (size_t i = 1; i < len; i++) {
        if (tmp[i] == '/' || tmp[i] == '\\') {
            char saved = tmp[i];
            tmp[i] = '\0';
            struct stat st;
            if (stat(tmp, &st) != 0) {
                compat_mkdir(tmp);
            }
            tmp[i] = saved;
        }
    }
    struct stat st;
    if (stat(tmp, &st) != 0) {
        compat_mkdir(tmp);
    }
}

static void artEnsureParentDir(const char* path)
{
    char tmp[COMPAT_MAX_PATH];
    strncpy(tmp, path, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';

    char* lastSep = strrchr(tmp, '/');
    char* lastAlt = strrchr(tmp, '\\');
    if (lastAlt != nullptr && (lastSep == nullptr || lastAlt > lastSep)) {
        lastSep = lastAlt;
    }
    if (lastSep == nullptr) {
        return;
    }
    *lastSep = '\0';
    artEnsureDirRecursive(tmp);
}

static void artExportOneFrm(const char* frmPath, const char* outPath)
{
    // Skip if already exported. Preserves modder edits across runs.
    struct stat st;
    if (stat(outPath, &st) == 0) {
        return;
    }

    // Defensive: never attempt to read a PNG as an FRM.
    size_t frmLen = strlen(frmPath);
    if (frmLen >= 4
        && compat_stricmp(frmPath + frmLen - 4, ".png") == 0) {
        return;
    }

    debugPrint("artExport: loading %s\n", frmPath);

    Art* art = artLoad(frmPath);
    if (art == nullptr) {
        debugPrint("artExport: failed to load %s\n", frmPath);
        return;
    }

    // Rotation detection: any FRM with more than one distinct dataOffsets
    // block is normalized to 6 rotations.
    int blocks = 0;
    int prev = -1;
    for (int i = 0; i < ROTATION_COUNT; i++) {
        if (art->dataOffsets[i] != prev) {
            blocks++;
            prev = art->dataOffsets[i];
        }
    }
    int rotations = (blocks > 1) ? ROTATION_COUNT : 1;

    int frames = art->frameCount;
    if (frames <= 0) {
        internal_free(art);
        return;
    }

    // Scan every frame in every rotation to determine cell size. Individual
    // frames can vary in width and height; frame 0 is not authoritative.
    int frameW = 0;
    int frameH = 0;
    for (int rot = 0; rot < rotations; rot++) {
        for (int f = 0; f < frames; f++) {
            ArtFrame* fr = artGetFrame(art, f, rot);
            if (fr == nullptr) {
                continue;
            }
            if (fr->width > frameW) frameW = fr->width;
            if (fr->height > frameH) frameH = fr->height;
        }
    }

    if (frameW <= 0 || frameH <= 0) {
        debugPrint("artExport: no valid frames in %s\n", frmPath);
        internal_free(art);
        return;
    }
    if (frameW > 4096 || frameH > 4096) {
        debugPrint("artExport: refusing absurd frame size %dx%d in %s\n",
            frameW, frameH, frmPath);
        internal_free(art);
        return;
    }

    int sheetW = frames * frameW;
    int sheetH = rotations * frameH;

    unsigned char* sheet = (unsigned char*)internal_malloc(
        (size_t)sheetW * (size_t)sheetH);
    if (sheet == nullptr) {
        internal_free(art);
        return;
    }
    memset(sheet, 0, (size_t)sheetW * (size_t)sheetH);

    for (int rot = 0; rot < rotations; rot++) {
        for (int f = 0; f < frames; f++) {
            ArtFrame* fr = artGetFrame(art, f, rot);
            if (fr == nullptr) {
                continue;
            }
            unsigned char* src = (unsigned char*)fr + sizeof(ArtFrame);
            int fw = fr->width;
            int fh = fr->height;
            int copyW = (fw < frameW) ? fw : frameW;
            int copyH = (fh < frameH) ? fh : frameH;

            for (int y = 0; y < copyH; y++) {
                unsigned char* dstRow = sheet
                    + ((size_t)(rot * frameH + y) * (size_t)sheetW)
                    + (size_t)f * (size_t)frameW;
                memcpy(dstRow, src + (size_t)y * (size_t)fw, (size_t)copyW);
            }
        }
    }

    artEnsureParentDir(outPath);

    // If a sibling .pal exists, use its colors for the exported PNG's
    // PLTE chunk. Otherwise fall back to the global palette. This makes
    // the PNG look in an editor the way the FRM looks in-game.
    unsigned char localPaletteRgb[kPaletteRgbSize];
    const unsigned char* paletteForExport = _cmap;
    if (pngLoadSiblingPalette(frmPath, localPaletteRgb, nullptr)) {
        paletteForExport = localPaletteRgb;
        debugPrint("artExport: using local palette for %s\n", frmPath);
    }

    if (pngWriteIndexed(outPath, sheetW, sheetH, sheet, paletteForExport, 0)) {
        debugPrint("artExport: %s (%dx%d, %d frame%s, %d rotation%s)\n",
            outPath, sheetW, sheetH,
            frames, frames == 1 ? "" : "s",
            rotations, rotations == 1 ? "" : "s");
    } else {
        debugPrint("artExport: FAILED %s\n", outPath);
    }

    internal_free(sheet);
    internal_free(art);
}

static void artExportCategory(ArtListDescription* desc)
{
    if (desc == nullptr || desc->fileNames == nullptr) {
        return;
    }

    int totalEntries = desc->vanillaCount + desc->variantCount;

    for (int i = 0; i < totalEntries; i++) {
        const char* entry = desc->fileNames + i * FILENAME_LENGTH;
        if (entry[0] == '\0') {
            continue;
        }

        // Skip entries that are already PNGs. These are modder overrides
        // or prior exports; there is no FRM to export from.
        size_t entryLen = strlen(entry);
        if (entryLen >= 4
            && compat_stricmp(entry + entryLen - 4, ".png") == 0) {
            continue;
        }

        // Source FRM path. This is dat-relative; fileOpen resolves it
        // through the archive and the data/ override tree.
        char frmPath[COMPAT_MAX_PATH];
        snprintf(frmPath, sizeof(frmPath), "%sart%c%s%c%s",
            _cd_path_base, DIR_SEPARATOR, desc->name, DIR_SEPARATOR, entry);

        File* f = fileOpen(frmPath, "rb");
        if (f == nullptr) {
            continue;
        }
        fileClose(f);

        // Output PNG path: data/art/<category>/<name>.png. This is the
        // loose-file override tree at the game root, which fileOpen
        // checks before falling back to the archives.
        char outName[FILENAME_LENGTH];
        strncpy(outName, entry, FILENAME_LENGTH - 1);
        outName[FILENAME_LENGTH - 1] = '\0';
        char* dot = strrchr(outName, '.');
        if (dot != nullptr) {
            *dot = '\0';
        }
        size_t baseLen = strlen(outName);
        if (baseLen + 4 >= FILENAME_LENGTH) {
            continue;
        }
        strcat(outName, ".png");

        char outPath[COMPAT_MAX_PATH];
        snprintf(outPath, sizeof(outPath), "%sdata/art/%s/%s",
            _cd_path_base, desc->name, outName);

        artExportOneFrm(frmPath, outPath);
    }
}

static void artExportCritters()
{
    const int kMaxAnimType = 64;

    ArtListDescription* desc = &gArtListDescriptions[OBJ_TYPE_CRITTER];

    debugPrint("artExport: critters (%d vanilla entries)\n", desc->vanillaCount);

    int totalExported = 0;

    for (int i = 0; i < desc->vanillaCount; i++) {
        const char* base = desc->fileNames + i * FILENAME_LENGTH;
        if (base[0] == '\0') {
            continue;
        }

        size_t baseLen = strlen(base);
        if (baseLen >= 4
            && compat_stricmp(base + baseLen - 4, ".png") == 0) {
            continue;
        }

        int thisCritter = 0;

        for (int anim = 0; anim < kMaxAnimType; anim++) {
            for (int wpn = 0; wpn < WEAPON_ANIMATION_COUNT; wpn++) {
                char codeA, codeB;
                if (_art_get_code(anim, wpn, &codeA, &codeB) == -1) {
                    continue;
                }

                char frmName[FILENAME_LENGTH];
                snprintf(frmName, sizeof(frmName), "%s%c%c.frm",
                    base, codeA, codeB);

                char frmPath[COMPAT_MAX_PATH];
                snprintf(frmPath, sizeof(frmPath), "%sart%c%s%c%s",
                    _cd_path_base, DIR_SEPARATOR, desc->name,
                    DIR_SEPARATOR, frmName);

                File* f = fileOpen(frmPath, "rb");
                if (f == nullptr) {
                    continue;
                }
                fileClose(f);
                thisCritter++;

                char pngName[FILENAME_LENGTH];
                snprintf(pngName, sizeof(pngName), "%s%c%c.png",
                    base, codeA, codeB);

                char pngPath[COMPAT_MAX_PATH];
                snprintf(pngPath, sizeof(pngPath), "%sdata/art/%s/%s",
                    _cd_path_base, desc->name, pngName);

                artExportOneFrm(frmPath, pngPath);
            }
        }

        if (thisCritter > 0) {
            debugPrint("artExport: %s -> %d files\n", base, thisCritter);
        } else {
            debugPrint("artExport: %s -> no files found\n", base);
        }
        totalExported += thisCritter;
    }

    debugPrint("artExport: critters complete (%d FRMs total)\n", totalExported);
}

static void artExportHeads()
{
    ArtListDescription* desc = &gArtListDescriptions[OBJ_TYPE_HEAD];

    debugPrint("artExport: heads (%d vanilla entries)\n", desc->vanillaCount);

    int totalExported = 0;

    for (int i = 0; i < desc->vanillaCount; i++) {
        const char* base = desc->fileNames + i * FILENAME_LENGTH;
        if (base[0] == '\0') {
            continue;
        }

        int thisHead = 0;

        for (int animType = 0; animType < 12; animType++) {
            char c1 = _head1[animType];
            char c2 = _head2[animType];

            if (c2 == 'f') {
                // Numbered form: <base><c1>f<N>.frm, N = 0..7
                for (int wc = 0; wc < 8; wc++) {
                    char frmName[FILENAME_LENGTH];
                    snprintf(frmName, sizeof(frmName), "%s%cf%d.frm",
                        base, c1, wc);

                    char frmPath[COMPAT_MAX_PATH];
                    snprintf(frmPath, sizeof(frmPath), "%sart%c%s%c%s",
                        _cd_path_base, DIR_SEPARATOR, desc->name,
                        DIR_SEPARATOR, frmName);

                    File* f = fileOpen(frmPath, "rb");
                    if (f == nullptr) continue;
                    fileClose(f);
                    thisHead++;

                    char pngName[FILENAME_LENGTH];
                    snprintf(pngName, sizeof(pngName), "%s%cf%d.png",
                        base, c1, wc);

                    char pngPath[COMPAT_MAX_PATH];
                    snprintf(pngPath, sizeof(pngPath), "%sdata/art/%s/%s",
                        _cd_path_base, desc->name, pngName);

                    artExportOneFrm(frmPath, pngPath);
                }
            } else {
                char frmName[FILENAME_LENGTH];
                snprintf(frmName, sizeof(frmName), "%s%c%c.frm",
                    base, c1, c2);

                char frmPath[COMPAT_MAX_PATH];
                snprintf(frmPath, sizeof(frmPath), "%sart%c%s%c%s",
                    _cd_path_base, DIR_SEPARATOR, desc->name,
                    DIR_SEPARATOR, frmName);

                File* f = fileOpen(frmPath, "rb");
                if (f == nullptr) continue;
                fileClose(f);
                thisHead++;

                char pngName[FILENAME_LENGTH];
                snprintf(pngName, sizeof(pngName), "%s%c%c.png",
                    base, c1, c2);

                char pngPath[COMPAT_MAX_PATH];
                snprintf(pngPath, sizeof(pngPath), "%sdata/art/%s/%s",
                    _cd_path_base, desc->name, pngName);

                artExportOneFrm(frmPath, pngPath);
            }
        }

        if (thisHead > 0) {
            debugPrint("artExport: head %s -> %d files\n", base, thisHead);
        }
        totalExported += thisHead;
    }

    debugPrint("artExport: heads complete (%d FRMs total)\n", totalExported);
}

static bool artExportCategorySelected(const char* categoryName,
    const char* filter)
{
    if (filter == nullptr || filter[0] == '\0') {
        return true;
    }

    if (compat_stricmp(filter, categoryName) == 0) {
        return true;
    }

    // Convenience aliases
    if (compat_stricmp(categoryName, "intrface") == 0
        && compat_stricmp(filter, "interface") == 0) {
        return true;
    }
    if (compat_stricmp(categoryName, "critters") == 0
        && compat_stricmp(filter, "critter") == 0) {
        return true;
    }
    if (compat_stricmp(categoryName, "items") == 0
        && compat_stricmp(filter, "item") == 0) {
        return true;
    }

    return false;
}

static void artExportAllPngs(const char* categoryFilter)
{
    if (categoryFilter != nullptr && categoryFilter[0] != '\0') {
        debugPrint("artExport: starting export (filter: %s)\n", categoryFilter);
    } else {
        debugPrint("artExport: starting export (all categories)\n");
    }

    for (int t = 0; t < OBJ_TYPE_COUNT; t++) {
        if (t == OBJ_TYPE_CRITTER || t == OBJ_TYPE_HEAD) {
            continue;
        }
        if (!artExportCategorySelected(gArtListDescriptions[t].name, categoryFilter)) {
            continue;
        }
        artExportCategory(&gArtListDescriptions[t]);
    }

    if (artExportCategorySelected("critters", categoryFilter)) {
        artExportCritters();
    }

    if (artExportCategorySelected("heads", categoryFilter)) {
        artExportHeads();
    }

    debugPrint("artExport: complete\n");
}

// Main art initialization function (refactored)
int artInit()
{
    // Fallout 1 overrides its HD variant set from a subfolder so it cannot
    // collide with the Fallout 2 variants inside fission.dat. Non-F1 runs
    // leave this empty, which disables the overlay mechanism completely.
    gArtVariantOverlay[0] = '\0';
    if (IS_FALLOUT_1()) {
        strncpy(gArtVariantOverlay, "fallout1", sizeof(gArtVariantOverlay) - 1);
        gArtVariantOverlay[sizeof(gArtVariantOverlay) - 1] = '\0';
        debugPrint("art_init: variant overlay enabled: %s\n", gArtVariantOverlay);
    }

    char path[COMPAT_MAX_PATH];

    // Initialize art cache
    int cacheSize = settings.system.art_cache_size;
    if (!cacheInit(&gArtCache, artCacheGetFileSizeImpl, artCacheReadDataImpl, artCacheFreeImpl, cacheSize << 20)) {
        debugPrint("cache_init failed in art_init\n");
        return -1;
    }

    // Initialize language settings
    const char* language = settings.system.language.c_str();
    if (compat_stricmp(language, ENGLISH) != 0) {
        strcpy(gArtLanguage, language);
        gArtLanguageInitialized = true;
    }

    // Process each art category
    bool critterDbSelected = false;
    for (int objectType = 0; objectType < OBJ_TYPE_COUNT; objectType++) {
        ArtListDescription* desc = &gArtListDescriptions[objectType];
        desc->flags = 0;

        // Initialize collision tracking for all indices
        desc->collisionOccurred = false;
        for (int i = 0; i < MAX_ART_INDICES; i++) { // 8192
            desc->collisionDetails[i][0] = '\0';
        }

        // 1. Load VANILLA assets
        // Fallout 1 override: for the interface category, prefer the list stored in
        // art/intrface/fallout1/intrface.lst when running Fallout 1 content.
        // If it is not present, we silently fall back to the normal intrface.lst.
        bool loadedOverrideList = false;

        if (objectType == OBJ_TYPE_INTERFACE && IS_FALLOUT_1()) {
            char f1Path[COMPAT_MAX_PATH];
            snprintf(f1Path, sizeof(f1Path), "%sart\\%s\\fallout1\\%s.lst",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                gArtListDescriptions[objectType].name);

            int f1Size = 0;
            if (dbGetFileSize(f1Path, &f1Size) != -1) {
                snprintf(path, sizeof(path), "%s", f1Path);
                debugPrint("art_init: Using Fallout 1 interface list: %s\n", f1Path);
                loadedOverrideList = true;
            } else {
                debugPrint("art_init: Fallout 1 interface list not found (%s); "
                           "falling back to vanilla intrface.lst\n",
                    f1Path);
            }
        }

        if (!loadedOverrideList) {
            snprintf(path, sizeof(path), "%s%s%s\\%s.lst", _cd_path_base, "art\\",
                gArtListDescriptions[objectType].name, gArtListDescriptions[objectType].name);
        }

        if (artReadList(path, &(desc->fileNames), &(desc->fileNamesLength)) != 0) {
            debugPrint("art_read_lst failed in art_init\n");
            cacheFree(&gArtCache);
            return -1;
        }
        desc->vanillaCount = desc->fileNamesLength; // Store vanilla count

        // Allocate PNG metadata and inheritance arrays now - the override
        // pass below needs inheritedFrmNames to be ready.
        if (desc->modMeta == nullptr) {
            desc->modMeta = (PngArtMeta*)internal_malloc(
                sizeof(PngArtMeta) * MAX_ART_INDICES);
            for (int i = 0; i < MAX_ART_INDICES; i++) {
                pngMetaReset(&desc->modMeta[i]);
            }
        }
        if (desc->inheritedFrmNames == nullptr) {
            desc->inheritedFrmNames = (char*)internal_malloc(
                FILENAME_LENGTH * MAX_ART_INDICES);
            memset(desc->inheritedFrmNames, 0, FILENAME_LENGTH * MAX_ART_INDICES);
        }

        // Process variant assets FIRST, so variant slots exist in the
        // list when the PNG override pass runs.
        artProcessVariants(desc);

        // Apply .png drop-in overrides across vanilla + variants.
        artApplyPngOverrides(desc);

        // MOD: Expand art lists to 8192 entries
        if (desc->fileNamesLength < MAX_ART_INDICES) {
            char* newNames = (char*)internal_realloc(desc->fileNames,
                MAX_ART_INDICES * FILENAME_LENGTH);
            if (newNames) {
                desc->fileNames = newNames;
                // Initialize new slots to empty
                for (int i = desc->fileNamesLength; i < MAX_ART_INDICES; i++) {
                    char* slot = desc->fileNames + i * FILENAME_LENGTH;
                    *slot = '\0';
                }
            }
        }
        desc->fileNamesLength = MAX_ART_INDICES;

        // Load MOD Assets
        // Build base directory path for this art category
        char baseDir[COMPAT_MAX_PATH];
        snprintf(baseDir, sizeof(baseDir), "%sart%c%s%c",
            _cd_path_base,
            DIR_SEPARATOR,
            desc->name,
            DIR_SEPARATOR);

        artLoadModAssets(desc, baseDir);
    }

    // Initialize critter-specific data
    if (artInitCritterData() != 0) {
        cacheFree(&gArtCache);
        return -1;
    }

    // Initialize tile data (blank tile)
    char* tileFileNames = gArtListDescriptions[OBJ_TYPE_TILE].fileNames;
    for (int tileIndex = 0; tileIndex < gArtListDescriptions[OBJ_TYPE_TILE].fileNamesLength; tileIndex++) {
        if (compat_stricmp(tileFileNames, "grid001.frm") == 0) {
            _art_mapper_blank_tile = tileIndex;
        }
        tileFileNames += FILENAME_LENGTH;
    }

    // Initialize head data
    if (artInitHeadData() != 0) {
        cacheFree(&gArtCache);
        return -1;
    }

    // Generate the art list report
    artGenerateReport();

    const char* exportPng = settings.debug.export_png.c_str();

    const char* categoryFilter = nullptr;
    char categoryBuf[64] = { 0 };
    bool doExport = false;

    if (exportPng[0] != '\0'
        && compat_stricmp(exportPng, "0") != 0
        && compat_stricmp(exportPng, "false") != 0
        && compat_stricmp(exportPng, "no") != 0) {
        if (compat_stricmp(exportPng, "1") == 0
            || compat_stricmp(exportPng, "true") == 0
            || compat_stricmp(exportPng, "yes") == 0
            || compat_stricmp(exportPng, "all") == 0) {
            doExport = true;
        } else {
            doExport = true;
            strncpy(categoryBuf, exportPng, sizeof(categoryBuf) - 1);
            categoryFilter = categoryBuf;
        }
    }

    if (doExport) {
        settings.debug.export_png = "0";
        artExportAllPngs(categoryFilter);
    }

    return 0;
}

// 0x418EB8
void artReset()
{
}

// 0x418EBC
void artExit()
{
    cacheFree(&gArtCache);

    internal_free(_anon_alias);
    internal_free(gArtCritterFidShoudRunData);

    for (int index = 0; index < OBJ_TYPE_COUNT; index++) {
        internal_free(gArtListDescriptions[index].fileNames);
        gArtListDescriptions[index].fileNames = nullptr;

        internal_free(gArtListDescriptions[index].field_18);
        gArtListDescriptions[index].field_18 = nullptr;

        internal_free(gArtListDescriptions[index].modMeta);
        gArtListDescriptions[index].modMeta = nullptr;

        internal_free(gArtListDescriptions[index].inheritedFrmNames);
        gArtListDescriptions[index].inheritedFrmNames = nullptr;
    }

    internal_free(gHeadDescriptions);
}

// 0x418F1C
char* artGetObjectTypeName(int objectType)
{
    return objectType >= OBJ_TYPE_ITEM && objectType < OBJ_TYPE_COUNT ? gArtListDescriptions[objectType].name : nullptr;
}

// 0x418F34
int artIsObjectTypeHidden(int objectType)
{
    return objectType >= OBJ_TYPE_ITEM && objectType < OBJ_TYPE_COUNT ? gArtListDescriptions[objectType].flags & 1 : 0;
}

// 0x418F7C
int artGetFidgetCount(int headFid)
{
    if (FID_TYPE(headFid) != OBJ_TYPE_HEAD) {
        return 0;
    }

    int head = artGetIndex(headFid);

    if (head > gArtListDescriptions[OBJ_TYPE_HEAD].fileNamesLength) {
        return 0;
    }

    HeadDescription* headDescription = &(gHeadDescriptions[head]);

    int fidget = (headFid & 0xFF0000) >> 16;
    switch (fidget) {
    case FIDGET_GOOD:
        return headDescription->goodFidgetCount;
    case FIDGET_NEUTRAL:
        return headDescription->neutralFidgetCount;
    case FIDGET_BAD:
        return headDescription->badFidgetCount;
    }
    return 0;
}

// 0x418FFC
void artRender(int fid, unsigned char* dest, int width, int height, int pitch)
{
    // NOTE: Original code is different. For unknown reason it directly calls
    // many art functions, for example instead of [artLock] it calls lower level
    // [cacheLock], instead of [artGetWidth] is calls [artGetFrame], then get
    // width from frame's struct field. I don't know if this was intentional or
    // not. I've replaced these calls with higher level functions where
    // appropriate.

    CacheEntry* handle;
    Art* frm = artLock(fid, &handle);
    if (frm == nullptr) {
        return;
    }

    unsigned char* frameData = artGetFrameData(frm, 0, 0);
    int frameWidth = artGetWidth(frm, 0, 0);
    int frameHeight = artGetHeight(frm, 0, 0);

    int remainingWidth = width - frameWidth;
    int remainingHeight = height - frameHeight;
    if (remainingWidth < 0 || remainingHeight < 0) {
        if (height * frameWidth >= width * frameHeight) {
            blitBufferToBufferStretchTrans(frameData,
                frameWidth,
                frameHeight,
                frameWidth,
                dest + pitch * ((height - width * frameHeight / frameWidth) / 2),
                width,
                width * frameHeight / frameWidth,
                pitch);
        } else {
            blitBufferToBufferStretchTrans(frameData,
                frameWidth,
                frameHeight,
                frameWidth,
                dest + (width - height * frameWidth / frameHeight) / 2,
                height * frameWidth / frameHeight,
                height,
                pitch);
        }
    } else {
        blitBufferToBufferTrans(frameData,
            frameWidth,
            frameHeight,
            frameWidth,
            dest + pitch * (remainingHeight / 2) + remainingWidth / 2,
            pitch);
    }

    artUnlock(handle);
}

// mapper2.exe: 0x40A03C
int art_list_str(int fid, char* name)
{
    // TODO: Incomplete.

    return -1;
}

// 0x419160
Art* artLock(int fid, CacheEntry** handlePtr)
{
    if (handlePtr == nullptr) {
        return nullptr;
    }

    Art* art = nullptr;
    cacheLock(&gArtCache, fid, (void**)&art, handlePtr);
    return art;
}

// 0x419188
unsigned char* artLockFrameData(int fid, int frame, int direction, CacheEntry** handlePtr)
{
    Art* art;
    ArtFrame* frm;

    art = nullptr;
    if (handlePtr) {
        cacheLock(&gArtCache, fid, (void**)&art, handlePtr);
    }

    if (art != nullptr) {
        frm = artGetFrame(art, frame, direction);
        if (frm != nullptr) {

            return (unsigned char*)frm + sizeof(*frm);
        }
    }

    return nullptr;
}

// 0x4191CC
unsigned char* artLockFrameDataReturningSize(int fid, CacheEntry** handlePtr, int* widthPtr, int* heightPtr)
{
    *handlePtr = nullptr;

    Art* art = nullptr;
    cacheLock(&gArtCache, fid, (void**)&art, handlePtr);

    if (art == nullptr) {
        return nullptr;
    }

    // NOTE: Uninline.
    *widthPtr = artGetWidth(art, 0, 0);
    if (*widthPtr == -1) {
        return nullptr;
    }

    // NOTE: Uninline.
    *heightPtr = artGetHeight(art, 0, 0);
    if (*heightPtr == -1) {
        return nullptr;
    }

    // NOTE: Uninline.
    return artGetFrameData(art, 0, 0);
}

// 0x419260
int artUnlock(CacheEntry* handle)
{
    return cacheUnlock(&gArtCache, handle);
}

// 0x41927C
int artCacheFlush()
{
    return cacheFlush(&gArtCache);
}

// 0x4192B0
int artCopyFileName(int objectType, int id, char* dest)
{
    ArtListDescription* ptr;

    if (objectType < OBJ_TYPE_ITEM || objectType >= OBJ_TYPE_COUNT) {
        return -1;
    }

    ptr = &(gArtListDescriptions[objectType]);

    if (id >= ptr->fileNamesLength) {
        return -1;
    }

    strcpy(dest, ptr->fileNames + id * FILENAME_LENGTH);

    return 0;
}

// 0x419314
int _art_get_code(int animation, int weaponType, char* weaponCodePtr, char* animationCodePtr)
{
    if (weaponType < 0 || weaponType >= WEAPON_ANIMATION_COUNT) {
        return -1;
    }

    if (animation >= ANIM_TAKE_OUT && animation <= ANIM_FIRE_CONTINUOUS) {
        *animationCodePtr = 'c' + (animation - ANIM_TAKE_OUT);
        if (weaponType == WEAPON_ANIMATION_NONE) {
            return -1;
        }

        *weaponCodePtr = 'd' + (weaponType - 1);
        return 0;
    } else if (animation == ANIM_PRONE_TO_STANDING) {
        *animationCodePtr = 'h';
        *weaponCodePtr = 'c';
        return 0;
    } else if (animation == ANIM_BACK_TO_STANDING) {
        *animationCodePtr = 'j';
        *weaponCodePtr = 'c';
        return 0;
    } else if (animation == ANIM_CALLED_SHOT_PIC) {
        *animationCodePtr = 'a';
        *weaponCodePtr = 'n';
        return 0;
    } else if (animation >= FIRST_SF_DEATH_ANIM) {
        *animationCodePtr = 'a' + (animation - FIRST_SF_DEATH_ANIM);
        *weaponCodePtr = 'r';
        return 0;
    } else if (animation >= FIRST_KNOCKDOWN_AND_DEATH_ANIM) {
        *animationCodePtr = 'a' + (animation - FIRST_KNOCKDOWN_AND_DEATH_ANIM);
        *weaponCodePtr = 'b';
        return 0;
    } else if (animation == ANIM_THROW_ANIM) {
        if (weaponType == WEAPON_ANIMATION_KNIFE) {
            // knife
            *weaponCodePtr = 'd';
            *animationCodePtr = 'm';
        } else if (weaponType == WEAPON_ANIMATION_SPEAR) {
            // spear
            *weaponCodePtr = 'g';
            *animationCodePtr = 'm';
        } else {
            // other -> probably rock or grenade
            *weaponCodePtr = 'a';
            *animationCodePtr = 's';
        }
        return 0;
    } else if (animation == ANIM_DODGE_ANIM) {
        if (weaponType <= 0) {
            *weaponCodePtr = 'a';
            *animationCodePtr = 'n';
        } else {
            *weaponCodePtr = 'd' + (weaponType - 1);
            *animationCodePtr = 'e';
        }
        return 0;
    }

    *animationCodePtr = 'a' + animation;
    if (animation <= ANIM_WALK && weaponType > 0) {
        *weaponCodePtr = 'd' + (weaponType - 1);
        return 0;
    }
    *weaponCodePtr = 'a';

    return 0;
}

static bool artPathExists(const char* path)
{
    int fileSize;
    return dbGetFileSize(path, &fileSize) != -1;
}

// 0x419428
char* artBuildFilePath(int fid)
{
    // Step 1: Unpack FID components
    int rotation = FID_ROTATION(fid);
    int aliasedFid = artAliasFid(fid);
    if (aliasedFid != -1) {
        fid = aliasedFid;
    }

    // Clear global buffer
    *_art_name = '\0';

    _art_frm_fallback[0] = '\0';

    // Extract FID components
    int id = artGetIndex(fid);
    int animType = FID_ANIM_TYPE(fid);
    int weaponCode = (fid & 0xF000) >> 12;
    int objectType = FID_TYPE(fid);

    // Validate object type
    if (objectType < OBJ_TYPE_ITEM || objectType >= OBJ_TYPE_COUNT) {
        return nullptr;
    }

    // Validate art ID
    if (id >= gArtListDescriptions[objectType].fileNamesLength) {
        return nullptr;
    }

    // Calculate filename offset
    int nameOffset = id * FILENAME_LENGTH;

    // Handle special cases first
    if (objectType == OBJ_TYPE_CRITTER) {
        char animCode, weaponCodeChar;
        if (_art_get_code(animType, weaponCode, &animCode, &weaponCodeChar) == -1) {
            return nullptr;
        }

        const char* base = gArtListDescriptions[objectType].fileNames + nameOffset;

        // Build the normal direction-specific FRM path.
        char frmPath[COMPAT_MAX_PATH];

        if (rotation != 0) {
            snprintf(frmPath, sizeof(frmPath),
                "%sart\\%s\\%s%c%c.fr%c",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                base, animCode, weaponCodeChar, rotation + '0');
        } else {
            snprintf(frmPath, sizeof(frmPath),
                "%sart\\%s\\%s%c%c.frm",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                base, animCode, weaponCodeChar);
        }

        // PNG sheets are shared across directions.
        // Use the rotation-zero FRM as their common metadata source.
        char inheritFrmPath[COMPAT_MAX_PATH];

        snprintf(inheritFrmPath, sizeof(inheritFrmPath),
            "%sart\\%s\\%s%c%c.frm",
            _cd_path_base,
            gArtListDescriptions[objectType].name,
            base, animCode, weaponCodeChar);

        // If the base FRM isn't available, retain the directional path.
        File* inheritProbe = fileOpen(inheritFrmPath, "rb");

        if (inheritProbe != nullptr) {
            fileClose(inheritProbe);
        } else {
            strncpy(inheritFrmPath, frmPath, sizeof(inheritFrmPath) - 1);
            inheritFrmPath[sizeof(inheritFrmPath) - 1] = '\0';
        }

        // Probe for a data/art/critters/<base><a><w>.png override.
        char pngPath[COMPAT_MAX_PATH];
        snprintf(pngPath, sizeof(pngPath),
            "%sdata/art/%s/%s%c%c.png",
            _cd_path_base,
            gArtListDescriptions[objectType].name,
            base, animCode, weaponCodeChar);

        File* probe = fileOpen(pngPath, "rb");
        if (probe != nullptr) {
            fileClose(probe);

            // Use the shared FRM as the PNG's inheritance source.
            strncpy(_art_frm_fallback, inheritFrmPath,
                sizeof(_art_frm_fallback) - 1);
            _art_frm_fallback[sizeof(_art_frm_fallback) - 1] = '\0';

            strncpy(_art_name, pngPath, sizeof(_art_name) - 1);
            _art_name[sizeof(_art_name) - 1] = '\0';
            return _art_name;
        }

        // No PNG. Return the direction-specific FRM path as before.
        strncpy(_art_name, frmPath, sizeof(_art_name) - 1);
        _art_name[sizeof(_art_name) - 1] = '\0';
        return _art_name;

    } else if (objectType == OBJ_TYPE_HEAD) { // Heads
        const char* base = gArtListDescriptions[objectType].fileNames + nameOffset;
        char c1 = _head1[animType];
        char c2 = _head2[animType];

        // Build the FRM path (same naming logic as before). This becomes
        // the metadata inheritance source if a PNG override is applied.
        char frmPath[COMPAT_MAX_PATH];

        if (c2 == 'f') {
            snprintf(frmPath, sizeof(frmPath),
                "%sart\\%s\\%s%cf%d.frm",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                base, c1, weaponCode);
        } else {
            snprintf(frmPath, sizeof(frmPath),
                "%sart\\%s\\%s%c%c.frm",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                base, c1, c2);
        }

        // Same path, .png extension. fileOpen resolves data/ internally.
        char pngPath[COMPAT_MAX_PATH];
        strncpy(pngPath, frmPath, sizeof(pngPath) - 1);
        pngPath[sizeof(pngPath) - 1] = '\0';
        size_t plen = strlen(pngPath);
        if (plen >= 4) {
            strcpy(pngPath + plen - 4, ".png");
        }

        File* probe = fileOpen(pngPath, "rb");
        if (probe != nullptr) {
            fileClose(probe);
            strncpy(_art_frm_fallback, frmPath, sizeof(_art_frm_fallback) - 1);
            _art_frm_fallback[sizeof(_art_frm_fallback) - 1] = '\0';
            strncpy(_art_name, pngPath, sizeof(_art_name) - 1);
            _art_name[sizeof(_art_name) - 1] = '\0';
            return _art_name;
        }

        strncpy(_art_name, frmPath, sizeof(_art_name) - 1);
        _art_name[sizeof(_art_name) - 1] = '\0';
        return _art_name;

    } else { // All other types
        const char* fileName = gArtListDescriptions[objectType].fileNames + nameOffset;
        char basePath[COMPAT_MAX_PATH];

        // MOD FIX: Handle paths with subdirectories
        if (strchr(fileName, '/') || strchr(fileName, '\\')) {
            // File is in a subdirectory - use direct path
            snprintf(basePath, sizeof(basePath),
                "%sart\\%s\\%s",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                fileName);
        } else {
            // Standard file - append .frm if needed
            snprintf(basePath, sizeof(basePath),
                "%sart\\%s\\%s",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                fileName);

            size_t len = strlen(basePath);
            bool hasKnownExt = (len >= 4 && (compat_stricmp(basePath + len - 4, ".frm") == 0 || compat_stricmp(basePath + len - 4, ".png") == 0));
            if (!hasKnownExt) {
                if (len < sizeof(basePath) - 5) {
                    strcat(basePath, ".frm");
                } else {
                    debugPrint("Path too long: %s", basePath);
                    return nullptr;
                }
            }
        }

        // IS_FALLOUT_1() interface art override.
        // Preserve the normal art index, but prefer files in the Fallout 1 folder.
        // PNG is preferred over FRM, just as with the normal PNG override system.
        if (objectType == OBJ_TYPE_INTERFACE && IS_FALLOUT_1()) {
            char f1PngPath[COMPAT_MAX_PATH];
            char f1FrmPath[COMPAT_MAX_PATH];
            char f1FallbackPath[COMPAT_MAX_PATH];
            char f1FileName[FILENAME_LENGTH];
            char* extension;

            // Start with the filename currently selected by the art system.
            strncpy(f1FileName, fileName, sizeof(f1FileName) - 1);
            f1FileName[sizeof(f1FileName) - 1] = '\0';

            // Remove its extension so we can check both formats.
            extension = strrchr(f1FileName, '.');
            if (extension != NULL) {
                *extension = '\0';
            }

            // Build both possible Fallout 1 paths.
            snprintf(f1PngPath, sizeof(f1PngPath),
                "%sart\\%s\\fallout1\\%s.png",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                f1FileName);

            snprintf(f1FrmPath, sizeof(f1FrmPath),
                "%sart\\%s\\fallout1\\%s.frm",
                _cd_path_base,
                gArtListDescriptions[objectType].name,
                f1FileName);

            // Prefer the Fallout 1 PNG.
            if (artPathExists(f1PngPath)) {
                // If a matching Fallout 1 FRM exists, use it as the PNG's
                // inherited frame information.
                if (artPathExists(f1FrmPath)) {
                    strncpy(_art_frm_fallback, f1FrmPath,
                        sizeof(_art_frm_fallback) - 1);
                    _art_frm_fallback[sizeof(_art_frm_fallback) - 1] = '\0';
                } else {
                    // Otherwise retain the normal vanilla FRM fallback.
                    strncpy(_art_frm_fallback, basePath,
                        sizeof(_art_frm_fallback) - 1);
                    _art_frm_fallback[sizeof(_art_frm_fallback) - 1] = '\0';

                    extension = strrchr(_art_frm_fallback, '.');
                    if (extension != NULL) {
                        strcpy(extension, ".frm");
                    }
                }

                strncpy(basePath, f1PngPath, sizeof(basePath) - 1);
                basePath[sizeof(basePath) - 1] = '\0';
            }
            // Otherwise, use the Fallout 1 FRM if available.
            else if (artPathExists(f1FrmPath)) {
                strncpy(basePath, f1FrmPath, sizeof(basePath) - 1);
                basePath[sizeof(basePath) - 1] = '\0';
            }
        }

        // Copy to global buffer
        strncpy(_art_name, basePath, sizeof(_art_name));
        _art_name[sizeof(_art_name) - 1] = '\0';

        // Normalize path separators (cross-platform fix)
        for (char* p = _art_name; *p; p++) {
            if (*p == '\\')
                *p = '/';
        }
    }

    return _art_name;
}

// art_read_lst
// 0x419664
static int artReadList(const char* path, char** artListPtr, int* artListSizePtr)
{
    File* stream = fileOpen(path, "rt");
    if (!stream) {
        return -1;
    }

    // First pass: count valid non-empty lines
    int validLineCount = 0;
    char buffer[256];

    while (fileReadString(buffer, sizeof(buffer), stream)) {
        char* p = buffer;
        // Trim leading whitespace
        while (*p && isspace((unsigned char)*p))
            p++;

        // Count non-empty lines
        if (*p != '\0')
            validLineCount++;
    }

    // Handle empty file case
    if (validLineCount == 0) {
        fileClose(stream);
        return -1;
    }

    // Allocate memory for filenames
    char* artList = (char*)internal_malloc(FILENAME_LENGTH * validLineCount);
    *artListPtr = artList;
    *artListSizePtr = validLineCount;

    if (!artList) {
        fileClose(stream);
        return -1;
    }

    // Reset file pointer for second pass
    fileSeek(stream, 0, SEEK_SET);
    int storedCount = 0;

    // Second pass: extract filenames
    while (fileReadString(buffer, sizeof(buffer), stream)) {
        char* start = buffer;
        // Trim leading whitespace
        while (*start && isspace((unsigned char)*start))
            start++;

        // Skip empty lines
        if (*start == '\0')
            continue;

        // Trim trailing whitespace
        char* end = start + strlen(start) - 1;
        while (end > start && isspace((unsigned char)*end))
            end--;
        *(end + 1) = '\0';

        // Truncate at first delimiter
        char* delimiter = strpbrk(start, " ,;\r\t\n");
        if (delimiter)
            *delimiter = '\0';

        // Validate filename length
        size_t len = strlen(start);
        if (len == 0 || len >= FILENAME_LENGTH)
            continue;

        // Store filename
        strncpy(artList, start, FILENAME_LENGTH - 1);
        artList[FILENAME_LENGTH - 1] = '\0';
        artList += FILENAME_LENGTH;
        storedCount++;
    }

    // Update actual count
    *artListSizePtr = storedCount;

    fileClose(stream);
    return 0;
}

// 0x419760
int artGetFramesPerSecond(Art* art)
{
    if (art == nullptr) {
        return 10;
    }

    return art->framesPerSecond == 0 ? 10 : art->framesPerSecond;
}

// 0x419778
int artGetActionFrame(Art* art)
{
    return art == nullptr ? -1 : art->actionFrame;
}

// 0x41978C
int artGetFrameCount(Art* art)
{
    return art == nullptr ? -1 : art->frameCount;
}

// 0x4197A0
int artGetWidth(Art* art, int frame, int direction)
{
    ArtFrame* frm;

    frm = artGetFrame(art, frame, direction);
    if (frm == nullptr) {
        return -1;
    }

    return frm->width;
}

// 0x4197B8
int artGetHeight(Art* art, int frame, int direction)
{
    ArtFrame* frm;

    frm = artGetFrame(art, frame, direction);
    if (frm == nullptr) {
        return -1;
    }

    return frm->height;
}

// 0x4197D4
int artGetSize(Art* art, int frame, int direction, int* widthPtr, int* heightPtr)
{
    ArtFrame* frm;

    frm = artGetFrame(art, frame, direction);
    if (frm == nullptr) {
        if (widthPtr != nullptr) {
            *widthPtr = 0;
        }

        if (heightPtr != nullptr) {
            *heightPtr = 0;
        }

        return -1;
    }

    if (widthPtr != nullptr) {
        *widthPtr = frm->width;
    }

    if (heightPtr != nullptr) {
        *heightPtr = frm->height;
    }

    return 0;
}

// 0x419820
int artGetFrameOffsets(Art* art, int frame, int direction, int* xPtr, int* yPtr)
{
    ArtFrame* frm;

    frm = artGetFrame(art, frame, direction);
    if (frm == nullptr) {
        return -1;
    }

    *xPtr = frm->x;
    *yPtr = frm->y;

    return 0;
}

// 0x41984C
int artGetRotationOffsets(Art* art, int rotation, int* xPtr, int* yPtr)
{
    if (art == nullptr) {
        return -1;
    }

    *xPtr = art->xOffsets[rotation];
    *yPtr = art->yOffsets[rotation];

    return 0;
}

// 0x419870
unsigned char* artGetFrameData(Art* art, int frame, int direction)
{
    ArtFrame* frm;

    frm = artGetFrame(art, frame, direction);
    if (frm == nullptr) {
        return nullptr;
    }

    return (unsigned char*)frm + sizeof(*frm);
}

// 0x419880
ArtFrame* artGetFrame(Art* art, int frame, int rotation)
{
    if (rotation < 0 || rotation >= 6) {
        return nullptr;
    }

    if (art == nullptr) {
        return nullptr;
    }

    if (frame < 0 || frame >= art->frameCount) {
        return nullptr;
    }

    ArtFrame* frm = (ArtFrame*)((unsigned char*)art + sizeof(*art) + art->dataOffsets[rotation] + art->padding[rotation]);
    for (int index = 0; index < frame; index++) {
        frm = (ArtFrame*)((unsigned char*)frm + sizeof(*frm) + frm->size + paddingForSize(frm->size));
    }
    return frm;
}

// 0x4198C8
bool artExists(int fid)
{
    bool result = false;

    char* filePath = artBuildFilePath(fid);
    if (filePath != nullptr) {
        int fileSize;
        if (dbGetFileSize(filePath, &fileSize) != -1) {
            result = true;
        }
    }

    return result;
}

// NOTE: Exactly the same implementation as `artExists`.
//
// 0x419930
bool _art_fid_valid(int fid)
{
    bool result = false;

    char* filePath = artBuildFilePath(fid);
    if (filePath != nullptr) {
        int fileSize;
        if (dbGetFileSize(filePath, &fileSize) != -1) {
            result = true;
        }
    }

    return result;
}

// 0x419998
int _art_alias_num(int index)
{
    return _anon_alias[index];
}

// 0x4199AC
int artCritterFidShouldRun(int fid)
{
    if (FID_TYPE(fid) == OBJ_TYPE_CRITTER) {
        return gArtCritterFidShoudRunData[artGetIndex(fid)];
    }

    return 0;
}

// 0x4199D4
// fixed for death_animation crash
int artAliasFid(int fid)
{
    int type = FID_TYPE(fid);
    int anim = FID_ANIM_TYPE(fid);
    if (type == OBJ_TYPE_CRITTER) {
        if (anim == ANIM_ELECTRIFY
            || anim == ANIM_BURNED_TO_NOTHING
            || anim == ANIM_ELECTRIFIED_TO_NOTHING
            || anim == ANIM_ELECTRIFY_SF
            || anim == ANIM_BURNED_TO_NOTHING_SF
            || anim == ANIM_ELECTRIFIED_TO_NOTHING_SF
            || anim == ANIM_FIRE_DANCE
            || anim == ANIM_CALLED_SHOT_PIC) {

            int idx = artGetIndex(fid); // full index of original (0-8191)
            int alias = _anon_alias[idx]; // full alias index (0-8191)

            // Extract rotation bits (bits 28-30) from original fid
            int rotation_bits = fid & 0x70000000;
            // Weapon code bits (bits 12-15)
            int weapon_bits = fid & 0xF000;
            // Object type (critter) = 1 << 24 = 0x1000000
            int type_bits = OBJ_TYPE_CRITTER << 24;
            // Animation bits (bits 16-23)
            int anim_bits = (anim << 16) & 0xFF0000;

            // Alias index: split into low 12 bits and high bit if >=4096
            int alias_low = alias & 0xFFF;
            int alias_high = (alias >= 4096) ? 0x80000000 : 0;

            // Combine all parts
            return rotation_bits | type_bits | anim_bits | weapon_bits | alias_low | alias_high;
        }
    }
    return -1;
}

// Returns true if `path` ends in `ext` (case-insensitive).
static bool artPathEndsWith(const char* path, const char* ext)
{
    size_t len = strlen(path);
    size_t extLen = strlen(ext);
    if (len < extLen) return false;
    return compat_stricmp(path + len - extLen, ext) == 0;
}

// Returns the PNG metadata for a fid, or NULL if none.
static const PngArtMeta* artGetModMetaForFid(int fid)
{
    int objectType = FID_TYPE(fid);
    if (objectType < 0 || objectType >= OBJ_TYPE_COUNT) return nullptr;
    ArtListDescription* desc = &gArtListDescriptions[objectType];
    if (!desc->modMeta) return nullptr;
    int id = artGetIndex(fid);
    if (id < 0 || id >= MAX_ART_INDICES) return nullptr;
    const PngArtMeta* m = &desc->modMeta[id];
    return m->hasAnyMeta ? m : nullptr;
}

// Returns the vanilla FRM full path to inherit metadata from, or NULL.
static const char* artGetInheritPathForFid(int fid)
{
    int objectType = FID_TYPE(fid);
    if (objectType < 0 || objectType >= OBJ_TYPE_COUNT) return nullptr;
    ArtListDescription* desc = &gArtListDescriptions[objectType];

    // Explicit stash from artApplyPngOverrides or the remap directive.
    if (desc->inheritedFrmNames) {
        int id = artGetIndex(fid);
        if (id >= 0 && id < MAX_ART_INDICES) {
            const char* name = desc->inheritedFrmNames + id * FILENAME_LENGTH;
            if (name[0] != '\0') {
                static char buf[COMPAT_MAX_PATH];
                snprintf(buf, sizeof(buf), "%sart\\%s\\%s",
                    _cd_path_base, desc->name, name);
                return buf;
            }
        }
    }

    // Critters and heads both set _art_frm_fallback in artBuildFilePath
    // when they resolve to a .png override. Any object type that uses
    // that mechanism should return it here.
    if (_art_frm_fallback[0] != '\0') {
        return _art_frm_fallback;
    }

    return nullptr;
}

// Gets the data size of an inherited FRM file.
// Returns 0 on success, -1 if the FRM cannot be opened or read.
static int artGetInheritedFrmSize(const char* frmPath, int* sizePtr)
{
    if (frmPath == nullptr || sizePtr == nullptr) {
        return -1;
    }

    File* stream = fileOpen(frmPath, "rb");
    if (stream == nullptr) {
        return -1;
    }

    Art art;
    int result = -1;

    if (artReadHeader(&art, stream) == 0) {
        *sizePtr = artGetDataSize(&art);
        result = 0;
    }

    fileClose(stream);
    return result;
}

static int artCacheGetFileSizeImpl(int fid, int* sizePtr)
{
    int result = -1;

    char* artFilePath = artBuildFilePath(fid);
    if (artFilePath == nullptr) {
        return result;
    }

    // PNG path.
    if (artPathEndsWith(artFilePath, ".png")) {
        const PngArtMeta* meta = artGetModMetaForFid(fid);
        const char* inheritFrom = artGetInheritPathForFid(fid);

        int size = 0;

        // Normal PNG loading.
        if (pngGetArtSize(artFilePath, meta, inheritFrom, &size) == 0) {
            *sizePtr = size;
            return 0;
        }

        // Invalid PNG override: fall back to its inherited FRM.
        if (inheritFrom != nullptr
            && artGetInheritedFrmSize(inheritFrom, &size) == 0) {
            *sizePtr = size;
            return 0;
        }

        return -1;
    }

    // FRM path (original behavior).
    bool loaded = false;
    File* stream = nullptr;

    if (gArtLanguageInitialized) {
        // Skip past "art/" to get the relative path within art directory.
        const char* relativePath = artFilePath;
        if (strncmp(artFilePath, "art/", 4) == 0
            || strncmp(artFilePath, "art\\", 4) == 0) {
            relativePath = artFilePath + 4;
        }

        char localizedPath[COMPAT_MAX_PATH];
        snprintf(localizedPath, sizeof(localizedPath),
            "art\\%s\\%s", gArtLanguage, relativePath);

        stream = fileOpen(localizedPath, "rb");
    }

    if (stream == nullptr) {
        stream = fileOpen(artFilePath, "rb");
    }

    if (stream != nullptr) {
        Art art;
        if (artReadHeader(&art, stream) == 0) {
            *sizePtr = artGetDataSize(&art);
            result = 0;
        }
        fileClose(stream);
    }

    return result;
}

static int artCacheReadDataImpl(int fid, int* sizePtr, unsigned char* data)
{
    int result = -1;

    char* artFileName = artBuildFilePath(fid);
    if (artFileName == nullptr) {
        return result;
    }

    // PNG path.
    if (artPathEndsWith(artFileName, ".png")) {
        const PngArtMeta* meta = artGetModMetaForFid(fid);
        const char* inheritFrom = artGetInheritPathForFid(fid);

        int expectedSize = 0;

        // Try loading the PNG override first.
        if (pngGetArtSize(artFileName, meta, inheritFrom,
                &expectedSize)
            == 0) {
            if (pngReadArt(artFileName, data, expectedSize,
                    meta, inheritFrom)
                == 0) {
                *sizePtr = artGetDataSize((Art*)data);
                return 0;
            }
        }

        // PNG rejected or failed to load: use the inherited FRM.
        if (inheritFrom != nullptr && artRead(inheritFrom, data) == 0) {
            *sizePtr = artGetDataSize((Art*)data);
            return 0;
        }

        return -1;
    }

    // FRM path (original behavior).
    bool loaded = false;

    if (gArtLanguageInitialized) {
        // Skip past "art/" to get the relative path within art directory.
        const char* relativePath = artFileName;
        if (strncmp(artFileName, "art/", 4) == 0
            || strncmp(artFileName, "art\\", 4) == 0) {
            relativePath = artFileName + 4;
        }

        char localizedPath[COMPAT_MAX_PATH];
        snprintf(localizedPath, sizeof(localizedPath),
            "art\\%s\\%s", gArtLanguage, relativePath);

        if (artRead(localizedPath, data) == 0) {
            loaded = true;
        }
    }

    if (!loaded) {
        if (artRead(artFileName, data) == 0) {
            loaded = true;
        }
    }

    if (loaded) {
        *sizePtr = artGetDataSize((Art*)data);
        result = 0;
    }

    return result;
}

// 0x419C80
static void artCacheFreeImpl(void* ptr)
{
    internal_free(ptr);
}

/* FID Structure:
    3 bits for rotation
    4 bits for object type
    8 bits for animation type
    4 bits for weapon code
    12 bits for frame ID
*/
static int buildFidInternal(unsigned short frmId, unsigned char weaponCode, unsigned char animType, unsigned char objectType, unsigned char rotation)
{
    unsigned int ext_flag = 0;

    // Handle extended indices (4096-8191)
    if (frmId >= 4096 && frmId < 8192) {
        ext_flag = 0x80000000; // Set bit 31
        frmId -= 4096; // Store index relative to 0-4095 range
    } else if (frmId >= 8192) {
        // Error handling for out-of-range indices
        debugPrint("WARNING: art index %d exceeds maximum allowed value (8191)", frmId);
    }

    return ext_flag | ((rotation << 28) & 0x70000000) | (objectType << 24) | ((animType << 16) & 0xFF0000) | ((weaponCode << 12) & 0xF000) | (frmId & 0xFFF); // Last 12 bits store the index
}

// 0x419C88
int buildFid(int objectType, int frmId, int animType, int weaponCode, int rotation)
{
    // Always use rotation 0 (NE) for non-critters, for certain critter animations.
    if (objectType != OBJ_TYPE_CRITTER
        || animType == ANIM_FIRE_DANCE
        || animType < ANIM_FALL_BACK
        || animType > ANIM_FALL_FRONT_BLOOD) {
        rotation = ROTATION_NE;
    } else if (!artExists(buildFidInternal(frmId, weaponCode, animType, OBJ_TYPE_CRITTER, rotation))) {
        rotation = rotation != ROTATION_E
                && artExists(buildFidInternal(frmId, weaponCode, animType, OBJ_TYPE_CRITTER, ROTATION_E))
            ? ROTATION_E
            : ROTATION_NE;
    }
    // Changed: Removed static_cast since frmId is now properly handled as int
    return buildFidInternal(frmId, weaponCode, animType, objectType, rotation);
}

// 0x419D60
static int artReadFrameData(unsigned char* data, File* stream, int count, int* paddingPtr)
{
    unsigned char* ptr = data;
    int padding = 0;
    for (int index = 0; index < count; index++) {
        ArtFrame* frame = (ArtFrame*)ptr;

        if (fileReadInt16(stream, &(frame->width)) == -1)
            return -1;
        if (fileReadInt16(stream, &(frame->height)) == -1)
            return -1;
        if (fileReadInt32(stream, &(frame->size)) == -1)
            return -1;
        if (fileReadInt16(stream, &(frame->x)) == -1)
            return -1;
        if (fileReadInt16(stream, &(frame->y)) == -1)
            return -1;
        if (fileRead(ptr + sizeof(ArtFrame), frame->size, 1, stream) != 1)
            return -1;

        ptr += sizeof(ArtFrame) + frame->size;
        ptr += paddingForSize(frame->size);
        padding += paddingForSize(frame->size);
    }

    *paddingPtr = padding;

    return 0;
}

// 0x419E1C
static int artReadHeader(Art* art, File* stream)
{
    if (fileReadInt32(stream, &(art->field_0)) == -1)
        return -1;
    if (fileReadInt16(stream, &(art->framesPerSecond)) == -1)
        return -1;
    if (fileReadInt16(stream, &(art->actionFrame)) == -1)
        return -1;
    if (fileReadInt16(stream, &(art->frameCount)) == -1)
        return -1;
    if (fileReadInt16List(stream, art->xOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileReadInt16List(stream, art->yOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileReadInt32List(stream, art->dataOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileReadInt32(stream, &(art->dataSize)) == -1)
        return -1;

    // CE: Fix malformed `frm` files with `dataSize` set to 0 in Nevada.
    if (art->dataSize == 0) {
        art->dataSize = fileGetSize(stream);
    }

    return 0;
}

// NOTE: Original function was slightly different, but never used. Basically
// it's a memory allocating variant of `artRead` (which reads data into given
// buffer). This function is useful to load custom `frm` files since `Art` now
// needs more memory then it's on-disk size (due to memory padding).
//
// 0x419EC0
Art* artLoad(const char* path)
{
    File* stream = fileOpen(path, "rb");
    if (stream == nullptr) {
        return nullptr;
    }

    Art header;
    if (artReadHeader(&header, stream) != 0) {
        fileClose(stream);
        return nullptr;
    }

    fileClose(stream);

    unsigned char* data = reinterpret_cast<unsigned char*>(internal_malloc(artGetDataSize(&header)));
    if (data == nullptr) {
        return nullptr;
    }

    if (artRead(path, data) != 0) {
        internal_free(data);
        return nullptr;
    }

    return reinterpret_cast<Art*>(data);
}

// 0x419FC0
int artRead(const char* path, unsigned char* data)
{
    File* stream = fileOpen(path, "rb");
    if (stream == nullptr) {
        return -2;
    }

    Art* art = (Art*)data;
    if (artReadHeader(art, stream) != 0) {
        fileClose(stream);
        return -3;
    }

    int currentPadding = paddingForSize(sizeof(Art));
    int previousPadding = 0;

    for (int index = 0; index < ROTATION_COUNT; index++) {
        art->padding[index] = currentPadding;

        if (index == 0 || art->dataOffsets[index - 1] != art->dataOffsets[index]) {
            art->padding[index] += previousPadding;
            currentPadding += previousPadding;
            if (artReadFrameData(data + sizeof(Art) + art->dataOffsets[index] + art->padding[index], stream, art->frameCount, &previousPadding) != 0) {
                fileClose(stream);
                return -5;
            }
        }
    }

    fileClose(stream);
    return 0;
}

// NOTE: Unused.
//
// 0x41A070
int artWriteFrameData(unsigned char* data, File* stream, int count)
{
    unsigned char* ptr = data;
    for (int index = 0; index < count; index++) {
        ArtFrame* frame = (ArtFrame*)ptr;

        if (fileWriteInt16(stream, frame->width) == -1)
            return -1;
        if (fileWriteInt16(stream, frame->height) == -1)
            return -1;
        if (fileWriteInt32(stream, frame->size) == -1)
            return -1;
        if (fileWriteInt16(stream, frame->x) == -1)
            return -1;
        if (fileWriteInt16(stream, frame->y) == -1)
            return -1;
        if (fileWrite(ptr + sizeof(ArtFrame), frame->size, 1, stream) != 1)
            return -1;

        ptr += sizeof(ArtFrame) + frame->size;
        ptr += paddingForSize(frame->size);
    }

    return 0;
}

// NOTE: Unused.
//
// 0x41A138
int artWriteHeader(Art* art, File* stream)
{
    if (fileWriteInt32(stream, art->field_0) == -1)
        return -1;
    if (fileWriteInt16(stream, art->framesPerSecond) == -1)
        return -1;
    if (fileWriteInt16(stream, art->actionFrame) == -1)
        return -1;
    if (fileWriteInt16(stream, art->frameCount) == -1)
        return -1;
    if (fileWriteInt16List(stream, art->xOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileWriteInt16List(stream, art->yOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileWriteInt32List(stream, art->dataOffsets, ROTATION_COUNT) == -1)
        return -1;
    if (fileWriteInt32(stream, art->dataSize) == -1)
        return -1;

    return 0;
}

// NOTE: Unused.
//
// 0x41A1E8
int artWrite(const char* path, unsigned char* data)
{
    if (data == nullptr) {
        return -1;
    }

    File* stream = fileOpen(path, "wb");
    if (stream == nullptr) {
        return -1;
    }

    Art* art = (Art*)data;
    if (artWriteHeader(art, stream) == -1) {
        fileClose(stream);
        return -1;
    }

    for (int index = 0; index < ROTATION_COUNT; index++) {
        if (index == 0 || art->dataOffsets[index - 1] != art->dataOffsets[index]) {
            if (artWriteFrameData(data + sizeof(Art) + art->dataOffsets[index] + art->padding[index], stream, art->frameCount) != 0) {
                fileClose(stream);
                return -1;
            }
        }
    }

    fileClose(stream);
    return 0;
}

static int artGetDataSize(Art* art)
{
    int dataSize = sizeof(*art) + art->dataSize;

    for (int index = 0; index < ROTATION_COUNT; index++) {
        if (index == 0 || art->dataOffsets[index - 1] != art->dataOffsets[index]) {
            // Assume worst case - every frame is unaligned and need
            // max padding.
            dataSize += (sizeof(int) - 1) * art->frameCount;
        }
    }

    return dataSize;
}

static int paddingForSize(int size)
{
    return (sizeof(int) - size % sizeof(int)) % sizeof(int);
}

FrmImage::FrmImage()
{
    _key = nullptr;
    _data = nullptr;
    _width = 0;
    _height = 0;
}

FrmImage::~FrmImage()
{
    unlock();
}

bool FrmImage::lock(unsigned int fid)
{
    if (isLocked()) {
        return false;
    }

    _data = artLockFrameDataReturningSize(fid, &_key, &_width, &_height);
    if (!_data) {
        return false;
    }

    return true;
}

void FrmImage::unlock()
{
    if (isLocked()) {
        artUnlock(_key);
        _key = nullptr;
        _data = nullptr;
        _width = 0;
        _height = 0;
    }
}

} // namespace fallout
