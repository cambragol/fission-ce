#include "map.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include <vector>

#include "animation.h"
#include "art.h"
#include "automap.h"
#include "character_editor.h"
#include "color.h"
#include "combat.h"
#include "critter.h"
#include "cycle.h"
#include "debug.h"
#include "display_monitor.h"
#include "draw.h"
#include "elevator.h"
#include "game.h"
#include "game_mouse.h"
#include "game_movie.h"
#include "game_sound.h"
#include "game_version.h"
#include "input.h"
#include "interface.h"
#include "item.h"
#include "light.h"
#include "loadsave.h"
#include "map_edge.h"
#include "memory.h"
#include "message.h"
#include "mod_config.h"
#include "object.h"
#include "palette.h"
#include "party_member.h"
#include "pipboy.h"
#include "proto.h"
#include "proto_instance.h"
#include "queue.h"
#include "random.h"
#include "scripts.h"
#include "settings.h"
#include "svga.h"
#include "text_object.h"
#include "tile.h"
#include "tile_hires_stencil.h"
#include "window_manager.h"
#include "window_manager_private.h"
#include "worldmap.h"

namespace fallout {

#define DIR_SEPARATOR '/'

static char* mapBuildPath(char* name);
static int mapLoad(File* stream);
static int _map_age_dead_critters();
static void _map_fix_critter_combat_data();
static int _map_save();
static int _map_save_file(File* stream);
static void mapMakeMapsDirectory();
static void isoWindowRefreshRect(Rect* rect);
static void isoWindowRefreshRectGame(Rect* rect);
static void isoWindowRefreshRectMapper(Rect* rect);
static int mapGlobalVariablesInit(int count);
static void mapGlobalVariablesFree();
static int mapGlobalVariablesLoad(File* stream);
static int mapLocalVariablesInit(int count);
static void mapLocalVariablesFree();
static int mapLocalVariablesLoad(File* stream);
static void _map_place_dude_and_mouse();
static void square_init();
static void _square_reset();
static int _square_load(File* stream, int flags);
static int mapHeaderWrite(MapHeader* ptr, File* stream);
static int mapHeaderRead(MapHeader* ptr, File* stream);
static void isoBlitVirtualToWindow(Rect* rect);
static void isoComputeCrop();
static int mapFindValidCameraCenter(int startTile);
static void mapSnapZoomToFitEdg();
static void isoScrollSmooth();
static void isoUpdateColMaps();
static void mapReportZoomIfChanged();
static void loadModMapMessages();

// 0x50B058
static char byte_50B058[] = "";

// 0x50B30C
static char _aErrorF2[] = "ERROR! F2";

extern int gModMapNameOffset[];
extern int gModAreaIndex[];

// 0x519540
static IsoWindowRefreshProc* _map_scroll_refresh = isoWindowRefreshRectGame;

// 0x519544
static const int _map_data_elev_flags[ELEVATION_COUNT] = {
    2,
    4,
    8,
};

// 0x519554
static bool gIsoEnabled = false;

// 0x519558
static int gEnteringElevation = 0;

// 0x51955C
static int gEnteringTile = -1;

// 0x519560
static int gEnteringRotation = ROTATION_NE;

// 0x519564
int gMapSid = -1;

// local_vars
// 0x519568
int* gMapLocalVars = nullptr;

// map_vars
// 0x51956C
int* gMapGlobalVars = nullptr;

// local_vars_num
// 0x519570
int gMapLocalVarsLength = 0;

// map_vars_num
// 0x519574
int gMapGlobalVarsLength = 0;

// Current elevation.
//
// 0x519578
int gElevation = 0;

bool gNeedCameraAdjust = false;

// 0x51957C
static char* _errMapName = byte_50B058;

// 0x519584
static int _wmMapIdx = -1;

// 0x614868
static TileData _square_data[ELEVATION_COUNT];

// 0x631D28
static MapTransition gMapTransition;

// 0x631D38
static Rect gIsoWindowRect;

// map.msg
//
// map_msg_file
// 0x631D48
MessageList gMapMessageList;

MessageList gFissionMessageList;

// 0x631D50
static unsigned char* gIsoWindowBuffer;

// Zoom ladder. Values chosen so each step is roughly 25%, endpoints land on
// clean ratios, and the max zoom-out produces an exact 2x1 multiplication.
static constexpr float gZoomLadder[] = {
    0.5f,
    0.625f,
    0.8f,
    1.0f,
    1.25f,
    1.5f,
    2.0f,
};
static constexpr int gZoomLadderSize = sizeof(gZoomLadder) / sizeof(gZoomLadder[0]);

// Entry 0 defines the virtual buffer size.
static constexpr int SCROLL_SLACK_X = 32; // one tile step, virtual px
static constexpr int SCROLL_SLACK_Y = 24;
static constexpr int SUB_STEP_X = 16; // must divide SLACK evenly
static constexpr int SUB_STEP_Y = 12;
static constexpr int SCROLL_INTENT_TIMEOUT_MS = 60;

// Virtual buffer and zoom state.
static unsigned char* gIsoVirtualBuffer = nullptr;
static int gIsoVirtualWidth = 0;
static int gIsoVirtualHeight = 0;

static float gLastReportedZoom = 1.0f;
static float gIsoZoom = 1.0f;
static int gIsoCropX = 0;
static int gIsoCropY = 0;
static int gIsoCropW = 0;
static int gIsoCropH = 0;

// Column-map cache. gIsoColMap* fields are the inputs the cache was built for.
static int* gIsoColMapX = nullptr;
static int* gIsoColMapY = nullptr;
static int gIsoColMapW = 0;
static int gIsoColMapH = 0;
static int gIsoColMapVirtualW = 0;
static int gIsoColMapVirtualH = 0;
static int gIsoColMapCropX = 0;
static int gIsoColMapCropY = 0;

// Sub-tile scroll offset between tile steps. Magnitude < SCROLL_SLACK.
static int gIsoSubOffsetX = 0;
static int gIsoSubOffsetY = 0;
static int gIsoColMapSubX = 0;
static int gIsoColMapSubY = 0;

// Scroll intent, set by mapScroll() and cleared by the ticker on timeout.
static int gIsoScrollIntentX = 0;
static int gIsoScrollIntentY = 0;
static unsigned int gIsoScrollIntentTick = 0;

// Mac specific pinch globals
static float gPinchAccum = 0.0f;
static unsigned int gPinchLastTick = 0;

// 0x631D54
MapHeader gMapHeader;

// 0x631E40
TileData* _square[ELEVATION_COUNT];

// 0x631E4C
int gIsoWindow;

// 0x631E50
static char _scratchStr[40];

// CE: Basically the same problem described in |gMapLocalPointers|, but this
// time Olympus folks use global map variables to store objects (looks like
// only `self_obj`).
static std::vector<void*> gMapGlobalPointers;

// CE: There is a bug in the user-space scripting where they want to store
// pointers to |Object| instances in local vars. This is obviously wrong as it's
// meaningless to save these pointers in file. As a workaround use second array
// to store these pointers.
static std::vector<void*> gMapLocalPointers;

// Scroll blocking 'Camera' functions
static void mapAdjustCameraToValidArea(void)
{
    if (!gDude) return;

    // Ensure stencil is built for current elevation
    tile_hires_stencil_on_center_tile_or_elevation_change();

    int target = mapFindValidCameraCenter(gDude->tile);

    // If no camera position fits the current crop, snap the zoom in toward
    // 1.0 until one does. Never zooms out, never zooms past 1.0
    if (target == -1 && gIsoZoom < 1.0f) {
        const float origZoom = gIsoZoom;

        for (int i = 0; i < gZoomLadderSize; i++) {
            const float z = gZoomLadder[i];
            if (z <= origZoom) continue;
            if (z > 1.0f) break;

            gIsoZoom = z;
            isoComputeCrop();
            target = mapFindValidCameraCenter(gDude->tile);
            if (target != -1) {
                gIsoColMapW = 0;
                gIsoColMapH = 0;
                break;
            }
        }

        if (target == -1) {
            // Nothing fits; restore the original zoom and accept the border.
            gIsoZoom = origZoom;
            isoComputeCrop();
        }
    }

    if (target == -1) {
        // Level is too small even at 1.0. Best we can do is honor the dude's
        // tile; the stencil will draw the black border around it.
        target = gDude->tile;
    }

    bool savedBorder = gTileBorderInitialized;
    gTileBorderInitialized = false;
    tileSetCenter(target, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);
    gTileBorderInitialized = savedBorder;

    tile_hires_stencil_on_center_tile_or_elevation_change();
    tileWindowRefresh();
    mapReportZoomIfChanged();
}

static void mapSetNeedCameraAdjust(bool need)
{
    gNeedCameraAdjust = need;
}

void mapProcessPendingCameraAdjust(void)
{
    if (gNeedCameraAdjust) {
        gNeedCameraAdjust = false;
        mapAdjustCameraToValidArea();
        windowShow(gIsoWindow);
        interfaceBarShow();
        paletteFadeTo(_cmap);
    }
}

void mapScreenToVirtual(int screenX, int screenY, int* virtualX, int* virtualY)
{
    int sx = gIsoCropX + (int)((long long)screenX * gIsoCropW / screenGetWidth());
    int sy = gIsoCropY + (int)((long long)screenY * gIsoCropH / screenGetVisibleHeight());

    if (sx < 0) sx = 0;
    if (sy < 0) sy = 0;
    if (sx >= gIsoVirtualWidth) sx = gIsoVirtualWidth - 1;
    if (sy >= gIsoVirtualHeight) sy = gIsoVirtualHeight - 1;

    *virtualX = sx;
    *virtualY = sy;
}

void mapGetVirtualSize(int* width, int* height)
{
    *width = gIsoVirtualWidth;
    *height = gIsoVirtualHeight;
}

static float isoSnapZoom(float zoom)
{
    if (zoom <= gZoomLadder[0]) return gZoomLadder[0];
    if (zoom >= gZoomLadder[gZoomLadderSize - 1])
        return gZoomLadder[gZoomLadderSize - 1];

    float best = gZoomLadder[0];
    float bestDist = std::abs(zoom - best);
    for (int i = 1; i < gZoomLadderSize; i++) {
        float d = std::abs(zoom - gZoomLadder[i]);
        if (d < bestDist) {
            bestDist = d;
            best = gZoomLadder[i];
        }
    }
    return best;
}

void mapZoomInStep()
{
    float z = mapGetZoom();
    for (int i = 0; i < gZoomLadderSize; i++) {
        if (gZoomLadder[i] > z + 0.001f) {
            mapSetZoom(gZoomLadder[i]);
            return;
        }
    }
}

void mapZoomOutStep()
{
    float z = mapGetZoom();
    for (int i = gZoomLadderSize - 1; i >= 0; i--) {
        if (gZoomLadder[i] < z - 0.001f) {
            mapSetZoom(gZoomLadder[i]);
            return;
        }
    }
}

// MacOS specific pinch handling
void mapHandlePinch(float dDist)
{
    unsigned int now = getTicks();
    if (getTicksSince(gPinchLastTick) > 200) {
        gPinchAccum = 0.0f;
    }
    gPinchLastTick = now;

    gPinchAccum += dDist;

    constexpr float kPinchStep = 0.3f;
    while (gPinchAccum >= kPinchStep) {
        gPinchAccum -= kPinchStep;
        mapZoomInStep();
    }
    while (gPinchAccum <= -kPinchStep) {
        gPinchAccum += kPinchStep;
        mapZoomOutStep();
    }
}

static void mapReportZoomIfChanged()
{
    if (gIsoZoom == gLastReportedZoom) return;
    gLastReportedZoom = gIsoZoom;

    MessageListItem msg;
    const char* fmt = getmsg(&gFissionMessageList, &msg, 600); // Zoom:
    if (fmt == nullptr || fmt[0] == '\0') return;

    char buf[64];
    int percent = (int)(gIsoZoom * 100.0f + 0.5f);
    snprintf(buf, sizeof(buf), fmt, percent);
    displayMonitorAddMessage(buf);
}

void mapResetSubScroll()
{
    gIsoSubOffsetX = 0;
    gIsoSubOffsetY = 0;
}

float mapGetZoom()
{
    return gIsoZoom;
}

// Returns the nearest tile to `startTile` that is a valid camera center for
// the current crop size, or -1 if none exists within a reasonable radius.
// Small maps bypass the stencil entirely, same as tileSetCenter does.
static int mapFindValidCameraCenter(int startTile)
{
    if (tile_hires_stencil_is_map_small()) {
        return startTile;
    }
    if (tile_hires_stencil_is_center_tile_allowed(startTile, gElevation, gIsoCropW, gIsoCropH)) {
        return startTile;
    }

    for (int radius = 1; radius < 100; ++radius) {
        for (int dy = -radius; dy <= radius; ++dy) {
            for (int dx = -radius; dx <= radius; ++dx) {
                if (abs(dx) + abs(dy) != radius) continue;
                int x = (startTile % HEX_GRID_WIDTH) + dx;
                int y = (startTile / HEX_GRID_WIDTH) + dy;
                if (x < 0 || x >= HEX_GRID_WIDTH || y < 0 || y >= HEX_GRID_HEIGHT) continue;
                int cand = y * HEX_GRID_WIDTH + x;
                if (tile_hires_stencil_is_center_tile_allowed(cand, gElevation, gIsoCropW, gIsoCropH)) {
                    return cand;
                }
            }
        }
    }
    return -1;
}

void mapSetZoom(float zoom)
{
    if (!gIsoVirtualBuffer) return;

    zoom = isoSnapZoom(zoom);
    if (zoom == gIsoZoom) return;

    float oldZoom = gIsoZoom;
    gIsoZoom = zoom;
    isoComputeCrop(); // updates stencil view size

    // The gate is now stricter (zoom out) or more permissive (zoom in).
    // Re-validate the current camera position for the new crop size.
    int target = mapFindValidCameraCenter(gCenterTile);
    if (target == -1) {
        // No legal position exists at this zoom. Revert.
        gIsoZoom = oldZoom;
        isoComputeCrop();
        return;
    }

    if (target != gCenterTile) {
        // Slide the camera to the nearest legal position. Use
        // IGNORE_SCROLL_RESTRICTIONS to bypass tileSetCenter's own gate
        // (we've already consulted it) and the border check, mirroring what
        // mapAdjustCameraToValidArea does.
        bool savedBorder = gTileBorderInitialized;
        gTileBorderInitialized = false;
        tileSetCenter(target, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS | TILE_SET_CENTER_REFRESH_WINDOW);
        gTileBorderInitialized = savedBorder;
    } else {
        tileWindowRefresh();
    }

    gIsoColMapW = 0;
    gIsoColMapH = 0;

    mapReportZoomIfChanged();
    isoBlitVirtualToWindow(nullptr);
    windowRefresh(gIsoWindow);
}

static void isoComputeCrop()
{
    gIsoCropW = (int)(screenGetWidth() / gIsoZoom);
    gIsoCropH = (int)(screenGetVisibleHeight() / gIsoZoom);

    if (gIsoCropW < 1) gIsoCropW = 1;
    if (gIsoCropH < 1) gIsoCropH = 1;
    if (gIsoCropW > gIsoVirtualWidth) gIsoCropW = gIsoVirtualWidth;
    if (gIsoCropH > gIsoVirtualHeight) gIsoCropH = gIsoVirtualHeight;

    gIsoCropX = (gIsoVirtualWidth - gIsoCropW) / 2;
    gIsoCropY = (gIsoVirtualHeight - gIsoCropH) / 2;

    tile_hires_stencil_set_view_size(gIsoCropW, gIsoCropH);

    // Restrict tile rendering to the region that can actually be sampled by
    // isoBlitVirtualToWindow between two consecutive refreshes.
    Rect r;
    r.left = gIsoCropX - SCROLL_SLACK_X;
    r.top = gIsoCropY - SCROLL_SLACK_Y;
    r.right = gIsoCropX + gIsoCropW + SCROLL_SLACK_X - 1;
    r.bottom = gIsoCropY + gIsoCropH + SCROLL_SLACK_Y - 1;

    if (r.left < 0) r.left = 0;
    if (r.top < 0) r.top = 0;
    if (r.right > gIsoVirtualWidth - 1) r.right = gIsoVirtualWidth - 1;
    if (r.bottom > gIsoVirtualHeight - 1) r.bottom = gIsoVirtualHeight - 1;

    tileSetRefreshRect(&r);
}

// iso_init
// 0x481CA0
int isoInit()
{
    tileScrollLimitingDisable();
    tileScrollBlockingDisable();

    // NOTE: Uninline.
    square_init();

    gIsoWindow = windowCreate(0, 0, screenGetWidth(), screenGetVisibleHeight(), 256, 10);
    if (gIsoWindow == -1) {
        debugPrint("win_add failed in iso_init\n");
        return -1;
    }

    gIsoWindowBuffer = windowGetBuffer(gIsoWindow);
    if (gIsoWindowBuffer == nullptr) {
        debugPrint("win_get_buf failed in iso_init\n");
        return -1;
    }

    if (windowGetRect(gIsoWindow, &gIsoWindowRect) != 0) {
        debugPrint("win_get_rect failed in iso_init\n");
        return -1;
    }

    if (artInit() != 0) {
        debugPrint("art_init failed in iso_init\n");
        return -1;
    }

    debugPrint(">art_init\t\t");

    // Virtual buffer must cover the max possible view (physical window),
    // not just the current play-area content width. Otherwise zoom-out has
    // no room to grow, and play-area-derived zoom starts too tight.
    int maxW = screenGetWidth();
    int maxH = screenGetHeight();
    if (gSdlWindow != nullptr) {
        int ww = 0, wh = 0;
        SDL_GetWindowSize(gSdlWindow, &ww, &wh);
        if (ww > maxW) maxW = ww;
        if (wh > maxH) maxH = wh;
    }
    // Buffer covers the widest zoom-out level in the ladder (see gZoomLadder).
    gIsoVirtualWidth = (int)(screenGetWidth() / gZoomLadder[0]) + 2 * SCROLL_SLACK_X;
    gIsoVirtualHeight = (int)(screenGetVisibleHeight() / gZoomLadder[0]) + 2 * SCROLL_SLACK_Y;

    gIsoVirtualBuffer = (unsigned char*)internal_malloc(gIsoVirtualWidth * gIsoVirtualHeight);
    if (gIsoVirtualBuffer == nullptr) {
        debugPrint("virtual iso buffer allocation failed in isoInit\n");
        return -1;
    }

    if (tileInit(_square, SQUARE_GRID_WIDTH, SQUARE_GRID_HEIGHT,
            HEX_GRID_WIDTH, HEX_GRID_HEIGHT,
            gIsoVirtualBuffer,
            gIsoVirtualWidth, gIsoVirtualHeight, gIsoVirtualWidth,
            isoWindowRefreshRect)
        != 0) {
        debugPrint("tile_init failed in iso_init\n");
        return -1;
    }

    debugPrint(">tile_init\t\t");

    if (objectsInit(gIsoVirtualBuffer, gIsoVirtualWidth, gIsoVirtualHeight, gIsoVirtualWidth) != 0) {
        debugPrint("obj_init failed in iso_init\n");
        return -1;
    }

    debugPrint(">obj_init\t\t");

    colorCycleInit();
    debugPrint(">cycle_init\t\t");

    tileScrollBlockingEnable();
    tileScrollLimitingEnable();

    if (interfaceInit() != 0) {
        debugPrint("intface_init failed in iso_init\n");
        return -1;
    }

    debugPrint(">intface_init\t\t");

    // SFALL
    elevatorsInit();

    mapMakeMapsDirectory();

    // NOTE: Uninline.
    mapSetEnteringLocation(-1, -1, -1);

    // Baseline zoom is 1.0 for every play area. The play area already
    // determines the physical size of the visible game window via
    // screenGetWidth/Height; zoom is relative to that.
    gIsoZoom = 1.0f;
    isoComputeCrop();

    gIsoColMapW = 0;
    gIsoColMapH = 0;

    return 0;
}

// 0x481ED4
void isoReset()
{
    // NOTE: Uninline.
    mapGlobalVariablesFree();

    // NOTE: Uninline.
    mapLocalVariablesFree();

    artReset();
    tileReset();
    objectsReset();
    colorCycleReset();
    interfaceReset();

    // NOTE: Uninline.
    mapSetEnteringLocation(-1, -1, -1);
}

// 0x481F48
void isoExit()
{
    interfaceFree();
    colorCycleFree();
    objectsExit();
    tileExit();
    artExit();

    if (gIsoColMapX) {
        free(gIsoColMapX);
        gIsoColMapX = nullptr;
    }
    if (gIsoColMapY) {
        free(gIsoColMapY);
        gIsoColMapY = nullptr;
    }
    gIsoColMapW = gIsoColMapH = 0;

    if (gIsoVirtualBuffer) {
        internal_free(gIsoVirtualBuffer);
        gIsoVirtualBuffer = nullptr;
    }
    gIsoVirtualWidth = gIsoVirtualHeight = 0;

    mapEdgeFree();

    windowDestroy(gIsoWindow);

    // NOTE: Uninline.
    mapGlobalVariablesFree();

    // NOTE: Uninline.
    mapLocalVariablesFree();
}

// 0x481FB4
void mapInit()
{
    if (compat_stricmp(settings.system.executable.c_str(), "mapper") == 0) {
        _map_scroll_refresh = isoWindowRefreshRectMapper;
    }

    if (messageListInit(&gMapMessageList)) {
        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "%smap.msg", asc_5186C8);

        // modified for mods
        if (!messageListLoad(&gMapMessageList, path)) {
            debugPrint("\nError loading map_msg_file!");
        }

        // Load mod map name messages
        loadModMapMessages();

    } else {
        debugPrint("\nError initing map_msg_file!");
    }

    if (messageListInit(&gFissionMessageList)) {
        char fissionPath[COMPAT_MAX_PATH];
        snprintf(fissionPath, sizeof(fissionPath), "%s%s", asc_5186C8, "fission.msg");
        if (!messageListLoad(&gFissionMessageList, fissionPath)) {
            debugPrint("\nError loading fission msg_file!");
        }
    } else {
        debugPrint("\nError initing fission msg_file!");
    }

    mapNewMap();
    tickersAdd(gameMouseRefresh);
    tickersAdd(isoScrollSmooth);
    _gmouse_disable(0);
    windowShow(gIsoWindow);

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_MAP, &gMapMessageList);
}

// 0x482084
void mapExit()
{
    windowHide(gIsoWindow);
    gameMouseSetCursor(MOUSE_CURSOR_ARROW);
    tickersRemove(isoScrollSmooth);
    tickersRemove(gameMouseRefresh);

    messageListRepositorySetStandardMessageList(STANDARD_MESSAGE_LIST_MAP, nullptr);
    if (!messageListFree(&gMapMessageList)) {
        debugPrint("\nError exiting map_msg_file!");
    }
    if (!messageListFree(&gFissionMessageList)) {
        debugPrint("\nError exiting fission_msg_file!");
    }
}

// 0x4820C0
void isoEnable()
{
    if (!gIsoEnabled) {
        textObjectsEnable();
        if (!gameUiIsDisabled()) {
            _gmouse_enable();
        }
        tickersAdd(_object_animate);
        tickersAdd(_dude_fidget);
        _scr_enable_critters();
        gIsoEnabled = true;
    }
}

// 0x482104
bool isoDisable()
{
    if (!gIsoEnabled) {
        return false;
    }

    _scr_disable_critters();
    tickersRemove(_dude_fidget);
    tickersRemove(_object_animate);
    _gmouse_disable(0);
    textObjectsDisable();

    gIsoEnabled = false;

    return true;
}

// 0x482148
bool isoIsDisabled()
{
    return gIsoEnabled == false;
}

static void mapSnapZoomToFitEdg()
{
    if (!mapEdgeIsLoaded()) return;
    if (gIsoZoom >= 1.0f) return;

    float targetZoom = 1.0f; // best-effort fallback
    for (int i = 0; i < gZoomLadderSize; i++) {
        float z = gZoomLadder[i];
        if (z < gIsoZoom) continue;
        if (z > 1.0f) break;
        int testW = (int)(screenGetWidth() / z);
        int testH = (int)(screenGetVisibleHeight() / z);
        if (mapEdgeViewportFitsInAnyZone(gElevation, testW, testH)) {
            targetZoom = z;
            break;
        }
    }

    if (targetZoom != gIsoZoom) {
        gIsoZoom = targetZoom;
        isoComputeCrop();
    }
    mapReportZoomIfChanged();
}

// map_set_elevation
// 0x482158
int mapSetElevation(int elevation)
{
    if (!elevationIsValid(elevation)) {
        return -1;
    }

    bool gameMouseWasVisible = false;
    if (gameMouseGetCursor() != MOUSE_CURSOR_WAIT_PLANET) {
        gameMouseWasVisible = gameMouseObjectsIsVisible();
        gameMouseObjectsHide();
        gameMouseSetCursor(MOUSE_CURSOR_NONE);
    }

    if (elevation != gElevation) {
        wmMapMarkMapEntranceState(gMapHeader.index, elevation, 1);
    }

    gElevation = elevation;

    reg_anim_clear(gDude);
    _dude_stand(gDude, gDude->rotation, gDude->fid);
    _partyMemberSyncPosition();

    if (gMapSid != -1) {
        scriptsExecMapUpdateProc();
    }

    if (gameMouseWasVisible) {
        gameMouseObjectsShow();
    }

    mapSnapZoomToFitEdg();

    tile_hires_stencil_on_center_tile_or_elevation_change();

    // Hide map window to avoid showing camera movement when moving between maps
    if (!wmFaded) { // don't hide when fading from worldmap
        windowHide(gIsoWindow);
        mapSetNeedCameraAdjust(true);
    }

    return 0;
}

// 0x482220
int mapSetGlobalVar(int var, ProgramValue& value)
{
    if (var < 0 || var >= gMapGlobalVarsLength) {
        debugPrint("ERROR: attempt to reference map var out of range: %d", var);
        return -1;
    }

    if (value.opcode == VALUE_TYPE_PTR) {
        gMapGlobalVars[var] = 0;
        gMapGlobalPointers[var] = value.pointerValue;
    } else {
        gMapGlobalVars[var] = value.integerValue;
        gMapGlobalPointers[var] = nullptr;
    }

    return 0;
}

// 0x482250
int mapGetGlobalVar(int var, ProgramValue& value)
{
    if (var < 0 || var >= gMapGlobalVarsLength) {
        debugPrint("ERROR: attempt to reference map var out of range: %d", var);
        return -1;
    }

    if (gMapGlobalPointers[var] != nullptr) {
        value.opcode = VALUE_TYPE_PTR;
        value.pointerValue = gMapGlobalPointers[var];
    } else {
        value.opcode = VALUE_TYPE_INT;
        value.integerValue = gMapGlobalVars[var];
    }

    return 0;
}

// 0x482280
int mapSetLocalVar(int var, ProgramValue& value)
{
    if (var < 0 || var >= gMapLocalVarsLength) {
        debugPrint("ERROR: attempt to reference local var out of range: %d", var);
        return -1;
    }

    if (value.opcode == VALUE_TYPE_PTR) {
        gMapLocalVars[var] = 0;
        gMapLocalPointers[var] = value.pointerValue;
    } else {
        gMapLocalVars[var] = value.integerValue;
        gMapLocalPointers[var] = nullptr;
    }

    return 0;
}

// 0x4822B0
int mapGetLocalVar(int var, ProgramValue& value)
{
    if (var < 0 || var >= gMapLocalVarsLength) {
        debugPrint("ERROR: attempt to reference local var out of range: %d", var);
        return -1;
    }

    if (gMapLocalPointers[var] != nullptr) {
        value.opcode = VALUE_TYPE_PTR;
        value.pointerValue = gMapLocalPointers[var];
    } else {
        value.opcode = VALUE_TYPE_INT;
        value.integerValue = gMapLocalVars[var];
    }

    return 0;
}

// Make a room to store more local variables.
//
// 0x4822E0
int mapAllocLocalVars(const int numNewVars)
{
    int oldMapLocalVarsLength = gMapLocalVarsLength;
    gMapLocalVarsLength += numNewVars;

    int* vars = (int*)internal_realloc(gMapLocalVars, sizeof(*vars) * gMapLocalVarsLength);
    if (vars == nullptr) {
        debugPrint("\nError: Ran out of memory!");
    }

    gMapLocalVars = vars;
    memset((unsigned char*)vars + sizeof(*vars) * oldMapLocalVarsLength, 0, sizeof(*vars) * numNewVars);

    gMapLocalPointers.resize(gMapLocalVarsLength);

    return oldMapLocalVarsLength;
}

// 0x48234C
void mapSetStart(int tile, int elevation, int rotation)
{
    gMapHeader.enteringTile = tile;
    gMapHeader.enteringElevation = elevation;
    gMapHeader.enteringRotation = rotation;
}

// 0x4824CC
char* mapGetName(int map, int elevation)
{
    if (map < 0 || map >= wmMapMaxCount()) {
        return nullptr;
    }

    if (!elevationIsValid(elevation)) {
        return nullptr;
    }

    MessageListItem messageListItem;

    if (map >= MOD_MAP_START && map < MOD_MAP_MAX) {
        int offset = gModMapNameOffset[map];
        if (offset >= 0) {
            // Get the area containing this map to retrieve the mod name
            int areaIdx = wmGetAreaContainingMap(map);
            if (areaIdx != -1) {
                const char* modName = wmGetAreaModName(areaIdx);
                if (modName && modName[0] != '\0') {
                    uint32_t mapBaseId = generate_mod_block_base_id(MOD_BLOCK_MAP, modName, "maps");
                    if (mapBaseId != 0) {
                        uint32_t msgId = mapBaseId + offset + elevation;
                        return getmsg(&gMapMessageList, &messageListItem, msgId);
                    }
                }
            }
        }
        return _aErrorF2;
    } else {
        // Vanilla map: use original formula (map * 3 + elevation + 200)
        int messageId = map * 3 + elevation + 200;
        return getmsg(&gMapMessageList, &messageListItem, messageId);
    }
}

// TODO: Check, probably returns true if map1 and map2 represents the same city.
//
// 0x482528
bool mapAreSameArea(int map1, int map2)
{
    if (map1 < 0 || map1 >= wmMapMaxCount()) {
        return false;
    }

    if (map2 < 0 || map2 >= wmMapMaxCount()) {
        return false;
    }

    // For mod maps (?160), use city name comparison
    if (map1 >= 160 || map2 >= 160) {
        char* cityName1 = mapGetCityName(map1);
        char* cityName2 = mapGetCityName(map2);

        // If either city name is null or the error string, they're not the same
        if (!cityName1 || !cityName2) {
            return 0;
        }

        // Check for "ERROR! F2" error string
        const char* errorStr = "ERROR! F2";
        if (strcmp(cityName1, errorStr) == 0 || strcmp(cityName2, errorStr) == 0) {
            return 0;
        }

        // Compare city names
        return strcmp(cityName1, cityName2) == 0;
    }

    // For vanilla maps (<160), use the original logic
    if (!wmMapIdxIsSaveable(map1)) {
        return false;
    }

    if (!wmMapIdxIsSaveable(map2)) {
        return false;
    }

    int city1;
    if (wmMatchAreaContainingMapIdx(map1, &city1) == -1) {
        return false;
    }

    int city2;
    if (wmMatchAreaContainingMapIdx(map2, &city2) == -1) {
        return false;
    }

    return city1 == city2;
}

// TODO: probably can be replaced with mapAreSameArea
// 0x4825CC
int _get_map_idx_same(int map1, int map2)
{
    // Check bounds
    if (map1 < 0 || map1 >= wmMapMaxCount() || map2 < 0 || map2 >= wmMapMaxCount()) {
        return -1;
    }

    // For mod maps (?160), use city name comparison
    if (map1 >= 160 || map2 >= 160) {
        // If one is mod and one is vanilla, they're not the same
        if ((map1 < 160 && map2 >= 160) || (map1 >= 160 && map2 < 160)) {
            return -1;
        }

        // Both are mod maps, compare city names
        char* cityName1 = mapGetCityName(map1);
        char* cityName2 = mapGetCityName(map2);

        if (!cityName1 || !cityName2) {
            return -1;
        }

        // Check for error string
        const char* errorStr = "ERROR! F2";
        if (strcmp(cityName1, errorStr) == 0 || strcmp(cityName2, errorStr) == 0) {
            return -1;
        }

        if (strcmp(cityName1, cityName2) == 0) {
            // Return 0 to indicate they're the same (non-negative, not -1)
            return 0;
        }
        return -1;
    }

    // Original logic for vanilla maps
    int city1 = -1;
    if (wmMatchAreaContainingMapIdx(map1, &city1) == -1) {
        return -1;
    }

    int city2 = -2;
    if (wmMatchAreaContainingMapIdx(map2, &city2) == -1) {
        return -1;
    }

    if (city1 != city2) {
        return -1;
    }

    return city1; // Return the city index as original
}

// 0x48261C
char* mapGetCityName(int map)
{
    int city;
    if (wmMatchAreaContainingMapIdx(map, &city) == -1) {
        return _aErrorF2;
    }

    MessageListItem messageListItem;

    if (city >= MOD_AREA_START && city < MOD_AREA_MAX) {
        // mod path unchanged
        int idx = gModAreaIndex[city];
        if (idx >= 0) {
            const char* modName = wmGetAreaModName(city);
            if (modName && modName[0] != '\0') {
                uint32_t areaBaseId = generate_mod_block_base_id(MOD_BLOCK_AREA, modName, "areas");
                if (areaBaseId != 0) {
                    uint32_t msgId = areaBaseId + idx;
                    return getmsg(&gMapMessageList, &messageListItem, msgId);
                }
            }
        }
        return _aErrorF2;
    }

    // Vanilla area: short-name block lives at different offsets in the two games.
    // F1: {500}..., F2: {1500}...
    const int base = IS_FALLOUT_1() ? 500 : 1500;
    messageListItem.num = base + city;
    char* name = getmsg(&gMapMessageList, &messageListItem, messageListItem.num);
    return name ? name : _aErrorF2;
}

// 0x48268C
char* mapDescriptionById(int map)
{
    int city;
    if (wmMatchAreaContainingMapIdx(map, &city) == 0) {
        wmGetAreaIdxName(city, _scratchStr);
    } else {
        strcpy(_scratchStr, _errMapName);
    }

    return _scratchStr;
}

// 0x4826B8
int mapGetCurrentMap()
{
    return gMapHeader.index;
}

// 0x4826C0
int mapScroll(int dx, int dy)
{
    if (dx == 0 && dy == 0) return -1;
    gIsoScrollIntentX = dx;
    gIsoScrollIntentY = dy;
    gIsoScrollIntentTick = getTicks();
    return 0;
}

// 0x482900
static char* mapBuildPath(char* name)
{
    // 0x631E78
    static char map_path[COMPAT_MAX_PATH];

    if (*name != '\\') {
        // NOTE: Uppercased from "maps".
        snprintf(map_path, sizeof(map_path), "MAPS\\%s", name);
        return map_path;
    }
    return name;
}

// 0x482924
int mapSetEnteringLocation(int elevation, int tile_num, int orientation)
{
    gEnteringElevation = elevation;
    gEnteringTile = tile_num;
    gEnteringRotation = orientation;
    return 0;
}

// 0x482938
void mapNewMap()
{
    mapSetElevation(0);
    tileSetCenter(20100, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS);
    memset(&gMapTransition, 0, sizeof(gMapTransition));
    gMapHeader.enteringElevation = 0;
    gMapHeader.enteringRotation = 0;
    gMapHeader.localVariablesCount = 0;
    gMapHeader.version = 20;
    gMapHeader.name[0] = '\0';
    gMapHeader.enteringTile = 20100;
    _obj_remove_all();
    animationStop();
    mapEdgeFree();

    // NOTE: Uninline.
    mapGlobalVariablesFree();

    // NOTE: Uninline.
    mapLocalVariablesFree();

    _square_reset();
    _map_place_dude_and_mouse();
    tileWindowRefresh();
}

// 0x482A68
int mapLoadByName(char* fileName)
{
    int rc;

    // Convert to uppercase for consistent file handling
    compat_strupr(fileName);

    debugPrint("\nmapLoadByName: Loading map %s", fileName);

    rc = -1;

    // First check if there's a saved version of this map
    char* extension = strstr(fileName, ".MAP");
    if (extension != nullptr) {
        // Temporarily change extension to .SAV to check for saved map
        strcpy(extension, ".SAV");

        const char* filePath = mapBuildPath(fileName);
        File* stream = fileOpen(filePath, "rb");

        // Restore original extension
        strcpy(extension, ".MAP");

        if (stream != nullptr) {
            debugPrint("\nmapLoadByName: Found saved map, loading %s", filePath);
            fileClose(stream);
            rc = mapLoadSaved(fileName);
            wmMapMusicStart();
        } else {
            debugPrint("\nmapLoadByName: No saved map found for %s", fileName);
        }
    }

    // If no saved map found or loading failed, try loading fresh .MAP file
    if (rc == -1) {
        const char* filePath = mapBuildPath(fileName);

        debugPrint("\nmapLoadByName: Attempting to load fresh map %s", filePath);

        File* stream = fileOpen(filePath, "rb");
        if (stream != nullptr) {
            debugPrint("\nmapLoadByName: Map file opened successfully, loading data");

            rc = mapLoad(stream);
            fileClose(stream);

            debugPrint("\nmapLoadByName: Map load result: %d, header name: %s",
                rc, gMapHeader.name);

            if (rc == 0) {
                // Success - update map header and clear combat target
                strcpy(gMapHeader.name, fileName);
                gDude->data.critter.combat.whoHitMe = nullptr;

                debugPrint("\nmapLoadByName: Map loaded successfully");
            } else {
                debugPrint("\nmapLoadByName: Map load failed with code %d", rc);
            }
        } else {
            debugPrint("\nmapLoadByName: ERROR - Map file not found or cannot open: %s", filePath);
        }
    }

    debugPrint("\nmapLoadByName: Completed with return code %d", rc);
    return rc;
}

// 0x482B34
int mapLoadById(int map)
{
    scriptSetFixedParam(gMapSid, map);

    char name[16];
    if (wmMapIdxToName(map, name, sizeof(name)) == -1) {
        return -1;
    }

    _wmMapIdx = map;
    int rc = mapLoadByName(name);

    wmMapMusicStart();

    return rc;
}

// 0x482B74
static int mapLoad(File* stream)
{
    ScopedGameMode gm(GameMode::kMap);

    _map_save_in_game(true);
    if (backgoundSoundIsPlaying() && (settings.enhancements.strict_vanilla || !settings.enhancements.gapless_music)) {
        // playing the loading sound might interrupt continuous music playback
        backgroundSoundLoad("wind2", GSOUND_LIMIT_AFTER, GSOUND_MEMORY, GSOUND_LOOP);
    }
    isoDisable();
    _partyMemberPrepLoad();
    _gmouse_disable_scrolling();

    int savedMouseCursorId = gameMouseGetCursor();
    gameMouseSetCursor(MOUSE_CURSOR_WAIT_PLANET);
    fileSetReadProgressHandler(gameMouseRefreshImmediately, 32768);
    tileDisable();

    int rc = 0;
    int overrideScript = -1; // declare early
    char baseNameForOverride[16];
    char* dot = nullptr;

    windowFill(gIsoWindow,
        0,
        0,
        windowGetWidth(gIsoWindow),
        windowGetHeight(gIsoWindow),
        _colorTable[COL_BLACK]);
    windowRefresh(gIsoWindow);
    animationStop();
    scriptsDisable();

    gMapSid = -1;

    const char* error = nullptr;

    error = "Invalid file handle";
    if (stream == nullptr) {
        goto err;
    }

    error = "Error reading header";
    if (mapHeaderRead(&gMapHeader, stream) != 0) {
        goto err;
    }

    error = "Invalid map version";
    if (gMapHeader.version != 19 && gMapHeader.version != 20 && gMapHeader.version != 21) {
        goto err;
    }

    mapEdgeLoad(gMapHeader.name);

    // Use the map defaults only for entrance values that were not supplied.
    // Change from default, but fixes odd handling of Broken Hills residential
    // (Also NCR: Downtown, San Fran Dock, and Destroyed Arroyo Bridge, which
    // all set their elevation to -1 but declare an entering tile)
    if (gEnteringElevation == -1) {
        gEnteringElevation = gMapHeader.enteringElevation;
    }

    if (gEnteringTile == -1) {
        gEnteringTile = gMapHeader.enteringTile;
    }

    if (gEnteringRotation == -1) {
        gEnteringRotation = gMapHeader.enteringRotation;
    }

    // Strip extension and get override
    strncpy(baseNameForOverride, gMapHeader.name, sizeof(baseNameForOverride));
    baseNameForOverride[sizeof(baseNameForOverride) - 1] = '\0';
    dot = strchr(baseNameForOverride, '.');
    if (dot) *dot = '\0';
    compat_strlwr(baseNameForOverride);

    overrideScript = wmGetMapScriptOverride(baseNameForOverride);
    if (overrideScript != -1) {
        // Convert 0-based config value to 1-based header value
        gMapHeader.scriptIndex = overrideScript + 1;
    }

    _obj_remove_all();

    if (gMapHeader.globalVariablesCount < 0) {
        gMapHeader.globalVariablesCount = 0;
    }

    if (gMapHeader.localVariablesCount < 0) {
        gMapHeader.localVariablesCount = 0;
    }

    error = "Error allocating global vars";
    // NOTE: Uninline.
    if (mapGlobalVariablesInit(gMapHeader.globalVariablesCount) != 0) {
        goto err;
    }

    error = "Error loading global vars";
    // NOTE: Uninline.
    if (mapGlobalVariablesLoad(stream) != 0) {
        goto err;
    }

    error = "Error allocating local vars";
    // NOTE: Uninline.
    if (mapLocalVariablesInit(gMapHeader.localVariablesCount) != 0) {
        goto err;
    }

    error = "Error loading local vars";
    // NOTE: Uninline.
    if (mapLocalVariablesLoad(stream) != 0) {
        goto err;
    }

    if (_square_load(stream, gMapHeader.flags) != 0) {
        goto err;
    }

    error = "Error reading scripts";
    if (scriptLoadAll(stream) != 0) {
        goto err;
    }

    error = "Error reading objects";
    if (objectLoadAll(stream) != 0) {
        goto err;
    }

    // unhide any NPCs left with OBJECT_GHOST_HIDDEN
    animationUnhideGhosts();

    if ((gMapHeader.flags & 1) == 0) {
        _map_fix_critter_combat_data();
    }

    error = "Error setting map elevation";
    if (mapSetElevation(gEnteringElevation) != 0) {
        goto err;
    }

    error = "Error setting tile center";
    if (tileSetCenter(gEnteringTile, TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS | TILE_SET_CENTER_FLAG_IGNORE_STENCIL) != 0) {
        goto err;
    }

    lightSetAmbientIntensity(LIGHT_INTENSITY_MAX, false);
    objectSetLocation(gDude, gCenterTile, gElevation, nullptr);
    objectSetRotation(gDude, gEnteringRotation, nullptr);
    gMapHeader.index = wmMapMatchNameToIdx(gMapHeader.name);

    if ((gMapHeader.flags & 1) == 0) {
        char path[COMPAT_MAX_PATH];
        snprintf(path, sizeof(path), "maps\\%s", gMapHeader.name);

        char* extension = strstr(path, ".MAP");
        if (extension == nullptr) {
            extension = strstr(path, ".map");
        }

        if (extension != nullptr) {
            *extension = '\0';
        }

        strcat(path, ".GAM");
        globalVarsRead(path, "MAP_GLOBAL_VARS:", &gMapGlobalVarsLength, &gMapGlobalVars);
        if (gMapHeader.globalVariablesCount != gMapGlobalVarsLength) {
            assert(gMapHeader.globalVariablesCount == gMapGlobalPointers.size());
            gMapGlobalPointers.resize(gMapGlobalVarsLength);
        }
        gMapHeader.globalVariablesCount = gMapGlobalVarsLength;
    }

    scriptsEnable();

    if (gMapHeader.scriptIndex > 0) {
        error = "Error creating new map script";
        if (scriptAdd(&gMapSid, SCRIPT_TYPE_SYSTEM) == -1) {
            goto err;
        }

        Object* object;
        int fid = buildFid(OBJ_TYPE_MISC, 12, 0, 0, 0);
        objectCreateWithFidPid(&object, fid, -1);
        object->flags |= (OBJECT_LIGHT_THRU | OBJECT_NO_SAVE | OBJECT_HIDDEN);
        objectSetLocation(object, 1, 0, nullptr);
        object->sid = gMapSid;
        scriptSetFixedParam(gMapSid, (gMapHeader.flags & 1) == 0);

        Script* script;
        scriptGetScript(gMapSid, &script);
        script->index = gMapHeader.scriptIndex - 1; // convert to 0-based
        script->flags |= SCRIPT_FLAG_NO_SAVE;
        object->id = scriptsNewObjectId();
        script->ownerId = object->id;
        script->owner = object;

        if (!gSuppressMapEnterScript) {
            _scr_spatials_disable();
            scriptExecProc(gMapSid, SCRIPT_PROC_MAP_ENTER);
            _scr_spatials_enable();

            error = "Error Setting up random encounter";
            if (wmSetupRandomEncounter() == -1) {
                goto err;
            }
        }
    }
    gSuppressMapEnterScript = false;

    error = nullptr;

err:
    gSuppressMapEnterScript = false;
    if (error != nullptr) {
        char message[100]; // TODO: Size is probably wrong.
        snprintf(message, sizeof(message), "%s while loading map.", error);
        debugPrint(message);
        mapNewMap();
        rc = -1;
    } else {
        _obj_preload_art_cache(gMapHeader.flags);
    }

    _partyMemberRecoverLoad();
    _proto_dude_update_gender();
    _map_place_dude_and_mouse();
    fileSetReadProgressHandler(nullptr, 0);
    isoEnable();
    _gmouse_disable_scrolling();
    gameMouseSetCursor(MOUSE_CURSOR_WAIT_PLANET);

    if (scriptsExecStartProc() == -1) {
        debugPrint("\n   Error: scr_load_all_scripts failed!");
    }

    scriptsExecMapEnterProc();
    scriptsExecMapUpdateProc();
    tileEnable();

    if (gMapTransition.map > 0) {
        if (gMapTransition.rotation >= 0) {
            objectSetRotation(gDude, gMapTransition.rotation, nullptr);
        }
    } else {
        tileWindowRefresh();
    }

    gameTimeScheduleUpdateEvent();

    if (_gsound_sfx_q_start() == -1) {
        rc = -1;
    }

    wmMapMarkVisited(gMapHeader.index);
    wmMapMarkMapEntranceState(gMapHeader.index, gElevation, 1);

    if (wmCheckGameAreaEvents() != 0) {
        rc = -1;
    }

    fileSetReadProgressHandler(nullptr, 0);

    if (gameUiIsDisabled() == 0) {
        _gmouse_enable_scrolling();
    }

    gameMouseSetCursor(savedMouseCursorId);

    // NOTE: Uninline.
    mapSetEnteringLocation(-1, -1, -1);

    tile_hires_stencil_init();

    gMapHeader.version = 20;

    mapAdjustCameraToValidArea();

    return rc;
}

// 0x483188
int mapLoadSaved(char* fileName)
{
    debugPrint("\nMAP: Loading SAVED map.");

    char mapName[16]; // TODO: Size is probably wrong.
    _strmfe(mapName, fileName, "SAV");

    int rc = mapLoadByName(mapName);

    if (gameTimeGetTime() >= gMapHeader.lastVisitTime) {
        if (((gameTimeGetTime() - gMapHeader.lastVisitTime) / GAME_TIME_TICKS_PER_HOUR) >= 24) {
            objectUnjamAll();
        }

        if (_map_age_dead_critters() == -1) {
            debugPrint("\nError: Critter aging failed on map load!");
            return -1;
        }
    }

    if (!wmMapIsSaveable()) {
        debugPrint("\nDestroying RANDOM encounter map.");

        char mapName[16];
        strcpy(mapName, gMapHeader.name);

        _strmfe(gMapHeader.name, mapName, "SAV");

        _MapDirEraseFile_("MAPS\\", gMapHeader.name);

        strcpy(gMapHeader.name, mapName);
    }

    return rc;
}

// 0x48328C
static int _map_age_dead_critters()
{
    if (!wmMapDeadBodiesAge()) {
        return 0;
    }

    int hoursSinceLastVisit = (gameTimeGetTime() - gMapHeader.lastVisitTime) / GAME_TIME_TICKS_PER_HOUR;
    if (hoursSinceLastVisit == 0) {
        return 0;
    }

    Object* obj = objectFindFirst();
    while (obj != nullptr) {
        if (PID_TYPE(obj->pid) == OBJ_TYPE_CRITTER
            && obj != gDude
            && !objectIsPartyMember(obj)
            && !critterIsDead(obj)) {
            obj->data.critter.combat.maneuver &= ~CRITTER_MANUEVER_FLEEING;
            if (critterGetKillType(obj) != KILL_TYPE_ROBOT && !critterFlagCheck(obj->pid, CRITTER_NO_HEAL)) {
                critterHealByHours(obj, hoursSinceLastVisit);
            }
        }
        obj = objectFindNext();
    }

    int agingType;
    if (hoursSinceLastVisit > 21 * 24) {
        agingType = 2;
    } else if (hoursSinceLastVisit > 14 * 24) {
        agingType = 1;
    } else {
        return 0;
    }

    int capacity = 100;
    int count = 0;
    Object** objects = (Object**)internal_malloc(sizeof(*objects) * capacity);

    obj = objectFindFirst();
    while (obj != nullptr) {
        int type = PID_TYPE(obj->pid);
        if (type == OBJ_TYPE_CRITTER) {
            if (obj != gDude && critterIsDead(obj)) {
                if (critterGetKillType(obj) != KILL_TYPE_ROBOT && !critterFlagCheck(obj->pid, CRITTER_NO_AGE)) {
                    objects[count++] = obj;

                    if (count >= capacity) {
                        capacity *= 2;
                        objects = (Object**)internal_realloc(objects, sizeof(*objects) * capacity);
                        if (objects == nullptr) {
                            debugPrint("\nError: Out of Memory!");
                            return -1;
                        }
                    }
                }
            }
        } else if (agingType == 2 && type == OBJ_TYPE_MISC && obj->fid == 0x500000B) {
            objects[count++] = obj;
            if (count >= capacity) {
                capacity *= 2;
                objects = (Object**)internal_realloc(objects, sizeof(*objects) * capacity);
                if (objects == nullptr) {
                    debugPrint("\nError: Out of Memory!");
                    return -1;
                }
            }
        }
        obj = objectFindNext();
    }

    int rc = 0;
    for (int index = 0; index < count; index++) {
        Object* obj = objects[index];
        if (PID_TYPE(obj->pid) == OBJ_TYPE_CRITTER) {
            if (!critterFlagCheck(obj->pid, CRITTER_NO_DROP)) {
                itemDropAll(obj, obj->tile);
            }

            Object* blood;
            if (objectCreateWithPid(&blood, 0x5000004) == -1) {
                rc = -1;
                break;
            }

            objectSetLocation(blood, obj->tile, obj->elevation, nullptr);

            Proto* proto;
            protoGetProto(obj->pid, &proto);

            int frame = randomBetween(0, 3);
            if ((proto->critter.flags & CRITTER_FLAT)) {
                frame += 6;
            } else {
                if (critterGetKillType(obj) != KILL_TYPE_RAT
                    && critterGetKillType(obj) != KILL_TYPE_MANTIS) {
                    frame += 3;
                }
            }

            objectSetFrame(blood, frame, nullptr);
        }

        reg_anim_clear(obj);
        objectDestroy(obj, nullptr);
    }

    internal_free(objects);

    return rc;
}

// 0x48358C
int mapGetLoadedAreaId()
{
    int city = -1;
    if (wmMatchAreaContainingMapIdx(gMapHeader.index, &city) == -1) {
        city = -1;
    }
    return city;
}

// 0x4835B4
int mapSetTransition(MapTransition* transition)
{
    if (transition == nullptr) {
        return -1;
    }

    // unhide any stray NPCs left with OBJECT_GHOST_HIDDEN
    animationUnhideGhosts();

    memcpy(&gMapTransition, transition, sizeof(gMapTransition));

    if (gMapTransition.map == 0) {
        gMapTransition.map = -2;
    }

    if (isInCombat()) {
        _game_user_wants_to_quit = 1;
    }

    return 0;
}

// 0x4835F8
int mapHandleTransition()
{
    if (gMapTransition.map == 0) {
        return 0;
    }

    gameMouseObjectsHide();

    gameMouseSetCursor(MOUSE_CURSOR_NONE);

    if (gMapTransition.map == -1) {
        if (!isInCombat()) {
            animationStop();
            // SFALL: Remove text floaters when moving to the world map
            textObjectsReset();
            wmTownMap(); // nb this is a world map transition
            memset(&gMapTransition, 0, sizeof(gMapTransition));
        }
    } else if (gMapTransition.map == -2) {
        if (!isInCombat()) {
            animationStop();
            // SFALL: Remove text floaters when moving to the world map
            textObjectsReset();
            wmWorldMap();
            memset(&gMapTransition, 0, sizeof(gMapTransition));
        }
    } else {
        if (!isInCombat()) {
            if (gMapTransition.map != gMapHeader.index || gElevation == gMapTransition.elevation) {
                // SFALL: Remove text floaters after moving to another map.
                textObjectsReset();

                mapLoadById(gMapTransition.map);
            }

            if (gMapTransition.tile != -1 && gMapTransition.tile != 0
                && gMapHeader.index != MAP_MODOC_BEDNBREAKFAST && gMapHeader.index != MAP_THE_SQUAT_A
                && elevationIsValid(gMapTransition.elevation)) {
                objectSetLocation(gDude, gMapTransition.tile, gMapTransition.elevation, nullptr);
                mapSetElevation(gMapTransition.elevation);
                objectSetRotation(gDude, gMapTransition.rotation, nullptr);
            }

            if (tileSetCenter(gDude->tile, TILE_SET_CENTER_REFRESH_WINDOW | TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS) == -1) {
                debugPrint("\nError: map: attempt to center out-of-bounds!");
            }

            memset(&gMapTransition, 0, sizeof(gMapTransition));

            int city = -1;
            wmMatchAreaContainingMapIdx(gMapHeader.index, &city);
            if (wmTeleportToArea(city) == -1) {
                debugPrint("\nError: couldn't make jump on worldmap for map jump!");
            }
        }
    }

    return 0;
}

// 0x483784
static void _map_fix_critter_combat_data()
{
    for (Object* object = objectFindFirst(); object != nullptr; object = objectFindNext()) {
        if (object->pid == -1) {
            continue;
        }

        if (PID_TYPE(object->pid) != OBJ_TYPE_CRITTER) {
            continue;
        }

        if (object->data.critter.combat.whoHitMeCid == -1) {
            object->data.critter.combat.whoHitMe = nullptr;
        }
    }
}

// map_save
// 0x483850
static int _map_save()
{
    char temp[80];
    temp[0] = '\0';

    strcat(temp, settings.system.master_patches_path.c_str());
    compat_mkdir(temp);

    strcat(temp, "\\MAPS");
    compat_mkdir(temp);

    int rc = -1;
    if (gMapHeader.name[0] != '\0') {
        char* mapFileName = mapBuildPath(gMapHeader.name);
        File* stream = fileOpen(mapFileName, "wb");
        if (stream != nullptr) {
            rc = _map_save_file(stream);
            fileClose(stream);
        } else {
            snprintf(temp, sizeof(temp), "Unable to open %s to write!", gMapHeader.name);
            debugPrint(temp);
        }

        if (rc == 0) {
            snprintf(temp, sizeof(temp), "%s saved.", gMapHeader.name);
            debugPrint(temp);
        }
    } else {
        debugPrint("\nError: map_save: map header corrupt!");
    }

    return rc;
}

// 0x483980
static int _map_save_file(File* stream)
{
    if (stream == nullptr) {
        return -1;
    }

    scriptsDisable();

    bool hasExtendedTileArt = false;

    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        bool hasNonDefaultTile = false;
        for (int tile = 0; tile < SQUARE_GRID_SIZE; tile++) {
            const unsigned int square = (unsigned int)_square[elevation]->field_0[tile];
            const unsigned short floorWord = (unsigned short)(square & 0xFFFF);
            const unsigned short roofWord = (unsigned short)(square >> 16);

            if ((floorWord & TILE_WORD_EXTENDED_ART_FLAG) != 0
                || (roofWord & TILE_WORD_EXTENDED_ART_FLAG) != 0) {
                hasExtendedTileArt = true;
            }

            if (tileWordGetArtIndex(floorWord) != 1
                || tileWordGetArtIndex(roofWord) != 1) {
                hasNonDefaultTile = true;
            }
        }

        if (!hasNonDefaultTile) {
            Object* object = objectFindFirstAtElevation(elevation);
            if (object != nullptr) {
                // TODO: Implementation is slightly different, check in debugger.
                while (object != nullptr && (object->flags & OBJECT_NO_SAVE)) {
                    object = objectFindNextAtElevation();
                }

                if (object != nullptr) {
                    gMapHeader.flags &= ~_map_data_elev_flags[elevation];
                } else {
                    gMapHeader.flags |= _map_data_elev_flags[elevation];
                }
            } else {
                gMapHeader.flags |= _map_data_elev_flags[elevation];
            }
        } else {
            gMapHeader.flags &= ~_map_data_elev_flags[elevation];
        }
    }

    // Version 21 marks maps that use extended floor/roof art indices.
    // Older FISSION builds reject this version instead of rendering the
    // extended tile words as ordinary 12-bit indices.
    gMapHeader.version = hasExtendedTileArt ? 21 : 20;

    gMapHeader.localVariablesCount = gMapLocalVarsLength;
    gMapHeader.globalVariablesCount = gMapGlobalVarsLength;
    gMapHeader.darkness = 1;

    mapHeaderWrite(&gMapHeader, stream);

    if (gMapHeader.globalVariablesCount != 0) {
        fileWriteInt32List(stream, gMapGlobalVars, gMapHeader.globalVariablesCount);
    }

    if (gMapHeader.localVariablesCount != 0) {
        fileWriteInt32List(stream, gMapLocalVars, gMapHeader.localVariablesCount);
    }

    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        if ((gMapHeader.flags & _map_data_elev_flags[elevation]) == 0) {
            _db_fwriteLongCount(stream, _square[elevation]->field_0, SQUARE_GRID_SIZE);
        }
    }

    char err[80];

    if (scriptSaveAll(stream) == -1) {
        snprintf(err, sizeof(err), "Error saving scripts in %s", gMapHeader.name);
        _win_msg(err, 80, 80, _colorTable[COL_PURE_RED]);
    }

    if (objectSaveAll(stream) == -1) {
        snprintf(err, sizeof(err), "Error saving objects in %s", gMapHeader.name);
        _win_msg(err, 80, 80, _colorTable[COL_PURE_RED]);
    }

    scriptsEnable();

    return 0;
}

// 0x483C98
int _map_save_in_game(bool isLeavingMap)
{
    if (gMapHeader.name[0] == '\0') {
        return 0;
    }

    animationStop();
    _partyMemberSaveProtos();

    if (isLeavingMap) {
        _queue_leaving_map();
        _partyMemberPrepLoad();
        _partyMemberPrepItemSaveAll();
        scriptsExecMapExitProc();

        if (gMapSid != -1) {
            Script* script;
            scriptGetScript(gMapSid, &script);
        }

        gameTimeScheduleUpdateEvent();
        _obj_reset_roof();
    }

    gMapHeader.flags |= 0x01;
    gMapHeader.lastVisitTime = gameTimeGetTime();

    char name[16];

    if (isLeavingMap && !wmMapIsSaveable()) {
        debugPrint("\nNot saving RANDOM encounter map.");

        strcpy(name, gMapHeader.name);
        _strmfe(gMapHeader.name, name, "SAV");
        _MapDirEraseFile_("MAPS\\", gMapHeader.name);
        strcpy(gMapHeader.name, name);
    } else {
        debugPrint("\n Saving \".SAV\" map.");

        strcpy(name, gMapHeader.name);
        _strmfe(gMapHeader.name, name, "SAV");
        if (_map_save() == -1) {
            return -1;
        }

        strcpy(gMapHeader.name, name);

        automapSaveCurrent();

        if (isLeavingMap) {
            gMapHeader.name[0] = '\0';
            _obj_remove_all();
            _proto_remove_all();
            _square_reset();
            gameTimeScheduleUpdateEvent();
        }
    }

    return 0;
}

// 0x483E28
static void mapMakeMapsDirectory()
{
    char path[COMPAT_MAX_PATH];

    strcpy(path, settings.system.master_patches_path.c_str());
    compat_mkdir(path);

    strcat(path, "\\MAPS");
    compat_mkdir(path);
}

static void loadModMapMessages()
{
    char searchPattern[COMPAT_MAX_PATH];
    snprintf(searchPattern, sizeof(searchPattern), "text%c%s%cgame%cmap_*.msg",
        DIR_SEPARATOR, settings.system.language.c_str(), DIR_SEPARATOR, DIR_SEPARATOR);

    char** foundFiles = nullptr;
    int fileCount = fileNameListInitInLoadOrder(searchPattern, &foundFiles);
    if (fileCount == 0) {
        // Fallback to English if current language has no mod map files
        if (compat_stricmp(settings.system.language.c_str(), ENGLISH) != 0) {
            snprintf(searchPattern, sizeof(searchPattern), "text%cenglish%cgame%cmap_*.msg",
                DIR_SEPARATOR, DIR_SEPARATOR, DIR_SEPARATOR);
            fileCount = fileNameListInitInLoadOrder(searchPattern, &foundFiles);
        }
    }

    for (int i = 0; i < fileCount; i++) {
        const char* filename = foundFiles[i];
        // Extract mod name from filename: map_<ModName>.msg
        char mod_name[64] = { 0 };
        const char* prefix = "map_";
        if (strncmp(filename, prefix, strlen(prefix)) != 0) {
            continue;
        }
        const char* dot = strchr(filename + strlen(prefix), '.');
        if (!dot) {
            continue;
        }
        size_t mod_len = dot - (filename + strlen(prefix));
        if (mod_len == 0 || mod_len >= sizeof(mod_name)) {
            continue;
        }
        strncpy(mod_name, filename + strlen(prefix), mod_len);
        mod_name[mod_len] = '\0';

        // Compute base IDs for maps and areas
        uint32_t mapBaseId = generate_mod_block_base_id(MOD_BLOCK_MAP, mod_name, "maps");
        uint32_t areaBaseId = generate_mod_block_base_id(MOD_BLOCK_AREA, mod_name, "areas");
        if (mapBaseId == 0 || areaBaseId == 0) {
            debugPrint("Failed to generate base IDs for mod %s\n", mod_name);
            continue;
        }

        // Relative path for messageListLoadCombined
        char relPath[COMPAT_MAX_PATH];
        snprintf(relPath, sizeof(relPath), "game%c%s", DIR_SEPARATOR, filename);

        // Load the combined file (threshold 1500)
        if (!messageListLoadCombined(&gMapMessageList, relPath, mapBaseId, areaBaseId, 1500)) {
            debugPrint("Failed to load combined map file: %s\n", relPath);
        } else {
            debugPrint("Loaded combined map file: %s (mapBase=%u, areaBase=%u)\n", filename, mapBaseId, areaBaseId);
        }
    }

    if (fileCount > 0) {
        fileNameListFree(&foundFiles, 0);
    }
}

static void isoScrollSmooth()
{
    // Expire intent when input stops arriving.
    if ((gIsoScrollIntentX != 0 || gIsoScrollIntentY != 0)
        && getTicksSince(gIsoScrollIntentTick) > SCROLL_INTENT_TIMEOUT_MS) {
        gIsoScrollIntentX = 0;
        gIsoScrollIntentY = 0;
    }

    bool active = (gIsoScrollIntentX != 0 || gIsoScrollIntentY != 0);

    if (!active) {
        if (gIsoSubOffsetX == 0 && gIsoSubOffsetY == 0) return;

        // Snap forward
        int dirX = (gIsoSubOffsetX > 0) - (gIsoSubOffsetX < 0);
        int dirY = (gIsoSubOffsetY > 0) - (gIsoSubOffsetY < 0);

        int cx, cy;
        tileToScreenXY(gCenterTile, &cx, &cy);
        cx += dirX * 32 + 4;
        cy += dirY * 24 + 3;
        int newTile = tileFromScreenXY(cx, cy);

        if (newTile != -1) {
            int savedSubX = gIsoSubOffsetX;
            int savedSubY = gIsoSubOffsetY;
            gIsoSubOffsetX = 0;
            gIsoSubOffsetY = 0;

            if (tileSetCenter(newTile, TILE_SET_CENTER_REFRESH_WINDOW) == 0) {
                return;
            }

            gIsoSubOffsetX = savedSubX;
            gIsoSubOffsetY = savedSubY;
        }

        return;
    }

    int newSubX = gIsoSubOffsetX + gIsoScrollIntentX * SUB_STEP_X;
    int newSubY = gIsoSubOffsetY + gIsoScrollIntentY * SUB_STEP_Y;
    int stepsX = 0, stepsY = 0;

    while (newSubX >= SCROLL_SLACK_X) {
        newSubX -= SCROLL_SLACK_X;
        stepsX++;
    }
    while (newSubX <= -SCROLL_SLACK_X) {
        newSubX += SCROLL_SLACK_X;
        stepsX--;
    }
    while (newSubY >= SCROLL_SLACK_Y) {
        newSubY -= SCROLL_SLACK_Y;
        stepsY++;
    }
    while (newSubY <= -SCROLL_SLACK_Y) {
        newSubY += SCROLL_SLACK_Y;
        stepsY--;
    }

    if (stepsX != 0 || stepsY != 0) {
        // Commit the new sub-offset BEFORE tileSetCenter.
        int savedSubX = gIsoSubOffsetX;
        int savedSubY = gIsoSubOffsetY;
        gIsoSubOffsetX = newSubX;
        gIsoSubOffsetY = newSubY;

        int cx, cy;
        tileToScreenXY(gCenterTile, &cx, &cy);
        cx += stepsX * 32 + 4;
        cy += stepsY * 24 + 3;
        int newTile = tileFromScreenXY(cx, cy);

        if (newTile == -1
            || tileSetCenter(newTile, TILE_SET_CENTER_REFRESH_WINDOW) == -1) {
            // Blocked at a map edge. Restore the previous sub-offset.
            gIsoSubOffsetX = savedSubX;
            gIsoSubOffsetY = savedSubY;
            return;
        }

        // tileSetCenter rendered and blitted using the new sub-offset. Done.
        return;
    }

    // No tile step this frame: move the sub-offset and re-blit.
    gIsoSubOffsetX = newSubX;
    gIsoSubOffsetY = newSubY;
    isoUpdateColMaps();
    isoBlitVirtualToWindow(nullptr);
    windowRefresh(gIsoWindow);
}

static void isoUpdateColMaps()
{
    int dstW = screenGetWidth();
    int dstH = screenGetVisibleHeight();

    if (gIsoColMapW == dstW && gIsoColMapH == dstH
        && gIsoColMapVirtualW == gIsoCropW && gIsoColMapVirtualH == gIsoCropH
        && gIsoColMapCropX == gIsoCropX && gIsoColMapCropY == gIsoCropY
        && gIsoColMapSubX == gIsoSubOffsetX && gIsoColMapSubY == gIsoSubOffsetY) {
        return;
    }

    if (gIsoColMapX) {
        free(gIsoColMapX);
        gIsoColMapX = nullptr;
    }
    if (gIsoColMapY) {
        free(gIsoColMapY);
        gIsoColMapY = nullptr;
    }

    gIsoColMapW = dstW;
    gIsoColMapH = dstH;
    gIsoColMapVirtualW = gIsoCropW;
    gIsoColMapVirtualH = gIsoCropH;
    gIsoColMapCropX = gIsoCropX;
    gIsoColMapCropY = gIsoCropY;
    gIsoColMapSubX = gIsoSubOffsetX;
    gIsoColMapSubY = gIsoSubOffsetY;

    gIsoColMapX = (int*)malloc(sizeof(int) * dstW);
    gIsoColMapY = (int*)malloc(sizeof(int) * dstH);

    for (int x = 0; x < dstW; x++) {
        int sx = gIsoCropX + gIsoSubOffsetX + (int)((long long)x * gIsoCropW / dstW);
        if (sx < 0) sx = 0;
        if (sx >= gIsoVirtualWidth) sx = gIsoVirtualWidth - 1;
        gIsoColMapX[x] = sx;
    }
    for (int y = 0; y < dstH; y++) {
        int sy = gIsoCropY + gIsoSubOffsetY + (int)((long long)y * gIsoCropH / dstH);
        if (sy < 0) sy = 0;
        if (sy >= gIsoVirtualHeight) sy = gIsoVirtualHeight - 1;
        gIsoColMapY[y] = sy;
    }
}

static void isoBlitVirtualToWindow(Rect* rect)
{
    (void)rect; // rect is in virtual coords; scaled path always does a full frame.

    int dstW = screenGetWidth();
    int dstH = screenGetVisibleHeight();

    if (gIsoZoom == 1.0f) {
        const int srcX0 = gIsoCropX + gIsoSubOffsetX;
        const int srcY0 = gIsoCropY + gIsoSubOffsetY;

        for (int y = 0; y < dstH; y++) {
            const unsigned char* src = gIsoVirtualBuffer + (srcY0 + y) * gIsoVirtualWidth + srcX0;
            unsigned char* dst = gIsoWindowBuffer + y * dstW;
            memcpy(dst, src, dstW);
        }
        return;
    }

    isoUpdateColMaps();

    const int* colX = gIsoColMapX;

    for (int y = 0; y < dstH; y++) {
        const unsigned char* srcRow = gIsoVirtualBuffer + gIsoColMapY[y] * gIsoVirtualWidth;
        unsigned char* dstRow = gIsoWindowBuffer + y * dstW;
        for (int x = 0; x < dstW; x++) {
            dstRow[x] = srcRow[colX[x]];
        }
    }
}

static void isoWindowRefreshRect(Rect* rect)
{
    (void)rect;
    isoBlitVirtualToWindow(nullptr);
    windowRefreshRect(gIsoWindow, &gIsoWindowRect);
}

static void isoWindowRefreshRectGame(Rect* rect)
{
    Rect rectToUpdate;
    if (rectIntersection(rect, &gIsoWindowRect, &rectToUpdate) == -1) {
        return;
    }

    bufferFill(gIsoVirtualBuffer + rectToUpdate.top * gIsoVirtualWidth + rectToUpdate.left,
        rectGetWidth(&rectToUpdate),
        rectGetHeight(&rectToUpdate),
        gIsoVirtualWidth,
        0);

    tileRenderFloorsInRect(&rectToUpdate, gElevation);
    _obj_render_pre_roof(&rectToUpdate, gElevation);
    tileRenderRoofsInRect(&rectToUpdate, gElevation);
    _obj_render_post_roof(&rectToUpdate, gElevation);

    tile_hires_stencil_draw(&rectToUpdate, gIsoVirtualBuffer, gIsoVirtualWidth, gIsoVirtualHeight);

    if (gIsoZoom != 1.0f) {
        isoBlitVirtualToWindow(nullptr);
    }
}

// 0x483F44
static void isoWindowRefreshRectMapper(Rect* rect)
{
    Rect rectToUpdate;
    if (rectIntersection(rect, &gIsoWindowRect, &rectToUpdate) == -1) {
        return;
    }

    bufferFill(gIsoWindowBuffer + rectToUpdate.top * rectGetWidth(&gIsoWindowRect) + rectToUpdate.left,
        rectGetWidth(&rectToUpdate),
        rectGetHeight(&rectToUpdate),
        rectGetWidth(&gIsoWindowRect),
        0);

    tileRenderFloorsInRect(&rectToUpdate, gElevation);
    _grid_render(&rectToUpdate, gElevation);
    _obj_render_pre_roof(&rectToUpdate, gElevation);
    tileRenderRoofsInRect(&rectToUpdate, gElevation);
    _obj_render_post_roof(&rectToUpdate, gElevation);

    tile_hires_stencil_draw(&rectToUpdate, gIsoWindowBuffer, rectGetWidth(&gIsoWindowRect), rectGetHeight(&gIsoWindowRect));
}

// NOTE: Inlined.
//
// 0x483FE4
static int mapGlobalVariablesInit(int count)
{
    mapGlobalVariablesFree();

    if (count != 0) {
        gMapGlobalVars = (int*)internal_malloc(sizeof(*gMapGlobalVars) * count);
        if (gMapGlobalVars == nullptr) {
            return -1;
        }

        gMapGlobalPointers.resize(count);
    }

    gMapGlobalVarsLength = count;

    return 0;
}

// 0x484038
static void mapGlobalVariablesFree()
{
    if (gMapGlobalVars != nullptr) {
        internal_free(gMapGlobalVars);
        gMapGlobalVars = nullptr;
        gMapGlobalVarsLength = 0;
    }

    gMapGlobalPointers.clear();
}

// NOTE: Inlined.
//
// 0x48405C
static int mapGlobalVariablesLoad(File* stream)
{
    if (fileReadInt32List(stream, gMapGlobalVars, gMapGlobalVarsLength) != 0) {
        return -1;
    }

    return 0;
}

// NOTE: Inlined.
//
// 0x484080
static int mapLocalVariablesInit(int count)
{
    mapLocalVariablesFree();

    if (count != 0) {
        gMapLocalVars = (int*)internal_malloc(sizeof(*gMapLocalVars) * count);
        if (gMapLocalVars == nullptr) {
            return -1;
        }

        gMapLocalPointers.resize(count);
    }

    gMapLocalVarsLength = count;

    return 0;
}

// 0x4840D4
static void mapLocalVariablesFree()
{
    if (gMapLocalVars != nullptr) {
        internal_free(gMapLocalVars);
        gMapLocalVars = nullptr;
        gMapLocalVarsLength = 0;
    }

    gMapLocalPointers.clear();
}

// NOTE: Inlined.
//
// 0x4840F8
static int mapLocalVariablesLoad(File* stream)
{
    if (fileReadInt32List(stream, gMapLocalVars, gMapLocalVarsLength) != 0) {
        return -1;
    }

    return 0;
}

// 0x48411C
static void _map_place_dude_and_mouse()
{
    _obj_clear_seen();

    if (gDude != nullptr) {
        if (FID_ANIM_TYPE(gDude->fid) != ANIM_STAND) {
            objectSetFrame(gDude, 0, nullptr);
            gDude->fid = buildFid(OBJ_TYPE_CRITTER, artGetIndex(gDude->fid), ANIM_STAND, (gDude->fid & 0xF000) >> 12, gDude->rotation + 1);
        }

        if (gDude->tile == -1) {
            objectSetLocation(gDude, gCenterTile, gElevation, nullptr);
            objectSetRotation(gDude, gMapHeader.enteringRotation, nullptr);
        }

        objectSetLight(gDude, 4, 0x10000, nullptr);
        gDude->flags |= OBJECT_NO_SAVE;

        _dude_stand(gDude, gDude->rotation, gDude->fid);
        _partyMemberSyncPosition();
    }

    gameMouseResetBouncingCursorFid();
    gameMouseObjectsShow();
}

// NOTE: Inlined.
//
// 0x4841F0
static void square_init()
{
    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        _square[elevation] = &(_square_data[elevation]);
    }
}

// 0x484210
static void _square_reset()
{
    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        int* p = _square[elevation]->field_0;
        for (int y = 0; y < SQUARE_GRID_HEIGHT; y++) {
            for (int x = 0; x < SQUARE_GRID_WIDTH; x++) {
                // TODO: Strange math, initially right, but need to figure it out and
                // check subsequent calls.
                unsigned int square = (unsigned int)*p;
                unsigned short roofWord = (unsigned short)(square >> 16);
                unsigned short floorWord = (unsigned short)(square & 0xFFFF);

                roofWord = tileWordSetArtIndex(roofWord, 1);
                floorWord = tileWordSetArtIndex(floorWord, 1);

                *p = ((unsigned int)roofWord << 16) | floorWord;

                p++;
            }
        }
    }
}

// 0x48431C
static int _square_load(File* stream, int flags)
{
    int upperTileWord;
    int upperTileFlags;
    int upperTileArtId;
    int lowerTileWord;

    _square_reset();

    for (int elevation = 0; elevation < ELEVATION_COUNT; elevation++) {
        if ((flags & _map_data_elev_flags[elevation]) == 0) {
            int* arr = _square[elevation]->field_0;
            if (_db_freadIntCount(stream, arr, SQUARE_GRID_SIZE) != 0) {
                return -1;
            }

            for (int tile = 0; tile < SQUARE_GRID_SIZE; tile++) {
                upperTileWord = arr[tile];
                upperTileWord &= ~(0xFFFF);
                upperTileWord >>= 16;

                upperTileFlags = (upperTileWord & 0xF000) >> 12;
                upperTileFlags &= ~(0x01);

                upperTileArtId = upperTileWord & 0xFFF;
                lowerTileWord = arr[tile] & 0xFFFF;
                arr[tile] = ((upperTileArtId | (upperTileFlags << 12)) << 16) | lowerTileWord;
            }
        }
    }

    return 0;
}

// 0x4843B8
static int mapHeaderWrite(MapHeader* ptr, File* stream)
{
    if (fileWriteInt32(stream, ptr->version) == -1)
        return -1;
    if (fileWriteFixedLengthString(stream, ptr->name, 16) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->enteringTile) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->enteringElevation) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->enteringRotation) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->localVariablesCount) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->scriptIndex) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->flags) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->darkness) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->globalVariablesCount) == -1)
        return -1;
    if (fileWriteInt32(stream, ptr->index) == -1)
        return -1;
    if (fileWriteUInt32(stream, ptr->lastVisitTime) == -1)
        return -1;
    if (fileWriteInt32List(stream, ptr->field_3C, 44) == -1)
        return -1;

    return 0;
}

// 0x4844B4
static int mapHeaderRead(MapHeader* ptr, File* stream)
{
    if (fileReadInt32(stream, &(ptr->version)) == -1)
        return -1;
    if (fileReadFixedLengthString(stream, ptr->name, 16) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->enteringTile)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->enteringElevation)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->enteringRotation)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->localVariablesCount)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->scriptIndex)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->flags)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->darkness)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->globalVariablesCount)) == -1)
        return -1;
    if (fileReadInt32(stream, &(ptr->index)) == -1)
        return -1;
    if (fileReadUInt32(stream, &(ptr->lastVisitTime)) == -1)
        return -1;
    if (fileReadInt32List(stream, ptr->field_3C, 44) == -1)
        return -1;

    return 0;
}

} // namespace fallout
