#ifndef TILE_H
#define TILE_H

#include "geometry.h"
#include "map.h"

namespace fallout {

#define TILE_SET_CENTER_REFRESH_WINDOW 0x01
#define TILE_SET_CENTER_FLAG_IGNORE_SCROLL_RESTRICTIONS 0x02
#define TILE_SET_CENTER_FLAG_IGNORE_STENCIL 0x04

// A MAP floor/roof tile word is 16 bits: bits 0-11 store the art index,
// bits 12-14 retain the existing tile flags, and bit 15 marks an extended
// FISSION art index. Extended indices store (index - 4096) in bits 0-11.
#define TILE_WORD_ART_INDEX_MASK 0x0FFF
#define TILE_WORD_FLAGS_MASK 0x7000
#define TILE_WORD_EXTENDED_ART_FLAG 0x8000
#define TILE_EXTENDED_ART_BASE 4096
#define TILE_EXTENDED_ART_LIMIT 8192

static inline int tileWordGetArtIndex(unsigned short tileWord)
{
    return (tileWord & TILE_WORD_ART_INDEX_MASK)
        + ((tileWord & TILE_WORD_EXTENDED_ART_FLAG) != 0 ? TILE_EXTENDED_ART_BASE : 0);
}

static inline unsigned short tileWordSetArtIndex(unsigned short tileWord, int artIndex)
{
    if (artIndex < 0 || artIndex >= TILE_EXTENDED_ART_LIMIT) {
        return tileWord;
    }

    unsigned short result = tileWord & TILE_WORD_FLAGS_MASK;
    result |= (unsigned short)(artIndex & TILE_WORD_ART_INDEX_MASK);
    if (artIndex >= TILE_EXTENDED_ART_BASE) {
        result |= TILE_WORD_EXTENDED_ART_FLAG;
    }
    return result;
}

typedef void(TileWindowRefreshProc)(Rect* rect);
typedef void(TileWindowRefreshElevationProc)(Rect* rect, int elevation);

extern const int _off_tile[6];
extern const int dword_51D984[6];
extern int gHexGridSize;
extern int gCenterTile;

extern bool gTileBorderInitialized;
extern int gTileBorderMinX;
extern int gTileBorderMinY;
extern int gTileBorderMaxX;
extern int gTileBorderMaxY;

int tileInit(TileData** squareGrid, int squareGridWidth, int squareGridHeight, int hexGridWidth, int hexGridHeight, unsigned char* buf, int windowWidth, int windowHeight, int windowPitch, TileWindowRefreshProc* windowRefreshProc);
void _tile_reset_();
void tileReset();
void tileExit();
void tileDisable();
void tileEnable();
void tileWindowRefreshRect(Rect* rect, int elevation);
void tileWindowRefresh();
void tileSetViewport(unsigned char* buffer, int width, int height, int pitch);
int tileSetCenter(int tile, int flags);
void tile_toggle_roof(bool refresh);
int tileRoofIsVisible();
int tileToScreenXY(int tile, int* x, int* y);
int tileFromScreenXY(int x, int y, bool ignoreBounds = false);
int tileDistanceBetween(int tile1, int tile2);
bool tileIsInFrontOf(int tile1, int tile2);
bool tileIsToRightOf(int tile1, int tile2);
int tileGetTileInDirection(int tile, int rotation, int distance);
int tileGetRotationTo(int tile1, int tile2);
int _tile_num_beyond(int from, int to, int distance);
bool tileIsEdge(int tile);
void tileScrollBlockingEnable();
void tileScrollBlockingDisable();
bool tileScrollBlockingIsEnabled();
void tileScrollLimitingEnable();
void tileScrollLimitingDisable();
bool tileScrollLimitingIsEnabled();
int squareTileToScreenXY(int squareTile, int* coordX, int* coordY, int elevation);
int squareTileToRoofScreenXY(int squareTile, int* screenX, int* screenY, int elevation);
int squareTileFromScreenXY(int screenX, int screenY, int elevation);
void squareTileScreenToCoord(int screenX, int screenY, int elevation, int* coordX, int* coordY);
void squareTileScreenToCoordRoof(int screenX, int screenY, int elevation, int* coordX, int* coordY);
void tileRenderRoofsInRect(Rect* rect, int elevation);
void tile_fill_roof(int x, int y, int elevation, bool on);
void tileRenderFloorsInRect(Rect* rect, int elevation);
bool _square_roof_intersect(int x, int y, int elevation);
void _grid_render(Rect* rect, int elevation);
int _tile_scroll_to(int tile, int flags);
void tileSetRefreshRect(const Rect* rect);

static bool tileIsValid(int tile)
{
    return tile >= 0 && tile < gHexGridSize;
}

} // namespace fallout

#endif /* TILE_H */
