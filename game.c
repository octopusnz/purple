/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: game.c
    Description: Window-independent game rules (spawn placement, camera
                 clamping, facing/tile helpers, warp triggering) split out
                 of main.c so they can be unit tested without raylib's window
========================================================================= */

#include "game.h"
#include <stddef.h>

Vector2 TileSpawnPosition(int tileX, int tileY)
{
    return (Vector2){
        (float)tileX * TILE_SIZE + (TILE_SIZE - PLAYER_SIZE) / 2.0f,
        (float)tileY * TILE_SIZE + (TILE_SIZE - PLAYER_SIZE) / 2.0f
    };
}

void FacingTileOffset(Direction facing, int *dx, int *dy)
{
    if (!dx || !dy) return;
    *dx = 0;
    *dy = 0;
    switch (facing) {
        case DIR_UP:    *dy = -1; break;
        case DIR_DOWN:  *dy = 1;  break;
        case DIR_LEFT:  *dx = -1; break;
        case DIR_RIGHT: *dx = 1;  break;
        default: break;
    }
}

void ActorCenterTile(const Actor *actor, int *tileX, int *tileY)
{
    if (!actor || !tileX || !tileY) return;
    *tileX = (int)((actor->position.x + actor->width / 2.0f) / TILE_SIZE);
    *tileY = (int)((actor->position.y + actor->height / 2.0f) / TILE_SIZE);
}

Vector2 ClampCameraTarget(Vector2 target, float mapWidthPx, float mapHeightPx,
                          int screenWidth, int screenHeight)
{
    float halfW = (float)screenWidth / 2.0f;
    float halfH = (float)screenHeight / 2.0f;

    if (mapWidthPx <= (float)screenWidth) {
        target.x = mapWidthPx / 2.0f;
    } else {
        if (target.x < halfW) target.x = halfW;
        if (target.x > mapWidthPx - halfW) target.x = mapWidthPx - halfW;
    }

    if (mapHeightPx <= (float)screenHeight) {
        target.y = mapHeightPx / 2.0f;
    } else {
        if (target.y < halfH) target.y = halfH;
        if (target.y > mapHeightPx - halfH) target.y = mapHeightPx - halfH;
    }

    return target;
}

int IsValidSpawnTile(const TileMap *map, int tileX, int tileY)
{
    if (!map) return 0;
    // Bounds-check before building the box: TileSpawnPosition's int->float
    // math is fine for any in-range tile, and this rejects huge values from
    // a corrupt save before they reach it.
    if (tileX < 0 || tileY < 0 || tileX >= map->width || tileY >= map->height) return 0;
    Vector2 pos = TileSpawnPosition(tileX, tileY);
    Rectangle box = { pos.x, pos.y, PLAYER_SIZE, PLAYER_SIZE };
    return !BoxCollidesTileMap(map, box, TILE_SIZE);
}

int ResolveSpawnTile(const TileMap *map, int *tileX, int *tileY)
{
    if (!map || !tileX || !tileY) return 0;

    if (IsValidSpawnTile(map, *tileX, *tileY)) return 1;

    int cx = map->width / 2;
    int cy = map->height / 2;
    if (IsValidSpawnTile(map, cx, cy)) {
        *tileX = cx;
        *tileY = cy;
        return 1;
    }

    for (int y = 0; y < map->height; ++y) {
        for (int x = 0; x < map->width; ++x) {
            if (IsValidSpawnTile(map, x, y)) {
                *tileX = x;
                *tileY = y;
                return 1;
            }
        }
    }
    return 0;
}

const Warp* WarpTriggeredOnEnter(const TileMap *map, int prevX, int prevY,
                                 int tileX, int tileY)
{
    if (prevX == tileX && prevY == tileY) return NULL;
    return FindWarpAt(map, tileX, tileY);
}

int BoxesOverlap(Rectangle a, Rectangle b)
{
    return a.x < b.x + b.width && b.x < a.x + a.width &&
           a.y < b.y + b.height && b.y < a.y + a.height;
}

static Rectangle ActorBox(const Actor *actor)
{
    return (Rectangle){ actor->position.x, actor->position.y, actor->width, actor->height };
}

// True if `after` overlaps any blocker that `before` didn't.
static int HitsNewBlocker(Rectangle before, Rectangle after,
                          const Rectangle *blockers, int count)
{
    for (int i = 0; i < count; ++i) {
        if (BoxesOverlap(after, blockers[i]) && !BoxesOverlap(before, blockers[i])) return 1;
    }
    return 0;
}

void MoveActorWithBlockers(Actor *actor, float dx, float dy, const TileMap *map,
                           float tileSize, const Rectangle *blockers, int count)
{
    if (!actor) return;
    if (!blockers || count <= 0) {
        MoveActor(actor, dx, dy, map, tileSize);
        return;
    }

    // A zero move first, so MoveActor's non-finite position self-heal runs
    // before `before` is captured (otherwise a revert could restore NaN).
    MoveActor(actor, 0.0f, 0.0f, map, tileSize);

    Rectangle before = ActorBox(actor);
    MoveActor(actor, dx, 0.0f, map, tileSize);
    if (HitsNewBlocker(before, ActorBox(actor), blockers, count)) {
        actor->position.x = before.x;
    }

    before = ActorBox(actor);
    MoveActor(actor, 0.0f, dy, map, tileSize);
    if (HitsNewBlocker(before, ActorBox(actor), blockers, count)) {
        actor->position.y = before.y;
    }
}
