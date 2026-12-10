/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: game.h
    Description: Window-independent game rules (spawn placement, camera
                 clamping, facing/tile helpers, warp triggering) split out
                 of main.c so they can be unit tested without raylib's window
========================================================================= */

#ifndef GAME_H
#define GAME_H

#include <raylib/raylib.h>
#include "actor.h"
#include "tilemap.h"

#define TILE_SIZE 32.0f
#define PLAYER_SIZE 24.0f

// World-space position that centers a PLAYER_SIZE actor within tile
// (tileX, tileY). Used for the initial spawn, warp arrivals, and NPCs.
Vector2 TileSpawnPosition(int tileX, int tileY);

// Tile offset one step in front of a facing direction. An out-of-range
// facing value yields (0,0). NULL out-pointers are ignored.
void FacingTileOffset(Direction facing, int *dx, int *dy);

// Tile containing the center of the actor's collision box. A NULL actor or
// NULL out-pointer is a no-op.
void ActorCenterTile(const Actor *actor, int *tileX, int *tileY);

// Clamp a camera target to the map's pixel bounds so the view never shows
// outside the map. On an axis where the map is no larger than the screen,
// center on that axis instead of clamping.
Vector2 ClampCameraTarget(Vector2 target, float mapWidthPx, float mapHeightPx,
                          int screenWidth, int screenHeight);

// True if a PLAYER_SIZE actor placed with TileSpawnPosition(tileX, tileY)
// would sit entirely in walkable space on *map (inside the map, not
// overlapping any solid tile). An actor spawned anywhere else could never
// move, since every step would collide.
int IsValidSpawnTile(const TileMap *map, int tileX, int tileY);

// Pick a safe spawn tile, in priority order: the requested (*tileX,*tileY),
// then the map center, then the first valid tile in row-major order.
// Writes the choice back through tileX/tileY and returns 1, or returns 0
// (leaving them unchanged) if the map has no valid spawn tile at all or any
// argument is NULL.
int ResolveSpawnTile(const TileMap *map, int *tileX, int *tileY);

// The warp to trigger when the player's tile goes from (prevX,prevY) to
// (tileX,tileY), or NULL. Warps fire only on *entering* a trigger tile, not
// while standing on one, so arriving on (or failing to leave via) a warp
// tile can't loop: the player must step off and back on to trigger it again.
const Warp* WarpTriggeredOnEnter(const TileMap *map, int prevX, int prevY,
                                 int tileX, int tileY);

// The range of tiles a screen-sized view centered on cameraTarget (zoom 1,
// as main.c's camera) can show, clamped to the map: columns *x0..*x1 and
// rows *y0..*y1, inclusive. Returns 0 (outputs untouched) if no tile is
// visible, an argument is NULL, or cameraTarget isn't finite.
int VisibleTileRange(const TileMap *map, Vector2 cameraTarget, int screenWidth,
                     int screenHeight, int *x0, int *y0, int *x1, int *y1);

// True if the two boxes' interiors overlap. Boxes that only touch along an
// edge don't overlap (matching BoxCollidesTileMap's flush-is-free rule).
int BoxesOverlap(Rectangle a, Rectangle b);

// MoveActor, plus solid blockers that aren't part of the tile map (e.g.
// NPCs). Each axis is resolved independently, like MoveActor, and a step on
// an axis is undone if it makes the actor overlap a blocker it wasn't
// already overlapping -- so an actor that starts inside a blocker (spawned
// on an NPC's tile) can still walk out instead of being stuck. A NULL actor
// is a no-op; NULL blockers or count <= 0 means no blockers.
void MoveActorWithBlockers(Actor *actor, float dx, float dy, const TileMap *map,
                           float tileSize, const Rectangle *blockers, int count);

// MoveActorWithBlockers, with corner assist for one-tile openings (doors,
// garden gates): when a single-axis move (only dx or only dy non-zero) is
// blocked, and the tile straight ahead of the actor's centre is open (not
// solid, no blocker in it), the actor slides sideways toward that tile's
// centre line by up to the blocked step's length instead -- so walking
// into a doorway doesn't need pixel-perfect lining up. Nothing slides when
// the move wasn't blocked, the opening isn't in front of the actor's
// centre, or both dx and dy are non-zero. Same NULL handling as
// MoveActorWithBlockers.
void MoveActorWithCornerAssist(Actor *actor, float dx, float dy, const TileMap *map,
                               float tileSize, const Rectangle *blockers, int count);

// Who the player has talked to this session, so each NPC opens with their
// first conversation and then varies (see NextConversation). Kept per
// dialogue file -- one per NPC -- across rooms, and not saved: a new
// session starts every NPC from their first conversation again.
#define TALK_MEMORY_MAX 64

typedef struct {
    char dialogueFile[TILEMAP_MAX_PATH_LEN];
    int talks;  // conversations had this session
    int last;   // index of the last one
} TalkRecord;

typedef struct {
    int count;
    TalkRecord records[TALK_MEMORY_MAX];
    unsigned int rng;  // xorshift32 state (never 0)
} TalkMemory;

// Nobody talked to yet; seed varies which conversations come up (0 is
// allowed).
void InitTalkMemory(TalkMemory *memory, unsigned int seed);

// Which of an NPC's conversationCount conversations to play now, and
// remember it: the first (0) the first time this session, then a random
// one that isn't the one just played. One conversation is always 0. If
// the memory is full, a newcomer gets a random one each time. Returns 0
// for a NULL argument or conversationCount <= 1.
int NextConversation(TalkMemory *memory, const char *dialogueFile, int conversationCount);

// Map art ids (tile, overlay and NPC sprite cells) name a tile on one of
// the two 12x11 Kenney sheets: 1000 + n is Tiny Town tile n, 2000 + n is
// Tiny Dungeon tile n (n = row * 12 + column). 0 means "nothing here".
#define ART_SHEET_TILES 132
#define ART_TOWN_BASE 1000
#define ART_DUNGEON_BASE 2000

typedef enum {
    ART_SHEET_NONE,     // 0, or an id that names no sheet tile
    ART_SHEET_TOWN,
    ART_SHEET_DUNGEON
} ArtSheet;

// Which sheet art id `id` is on, writing its tile index to *index (when
// index isn't NULL and the id is known). Unknown ids return ART_SHEET_NONE.
ArtSheet DecodeTileArt(int id, int *index);

#endif // GAME_H
