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

#endif // GAME_H
