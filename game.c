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
#include <math.h>
#include <stddef.h>
#include <string.h>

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

// Clamp the tiles covering [lo, hi) world pixels to [0, count - 1].
// Returns 0 if the span misses the map entirely.
static int VisibleSpan(float lo, float hi, int count, int *first, int *last)
{
    float maxPx = (float)count * TILE_SIZE;
    if (hi <= 0.0f || lo >= maxPx) return 0;
    int a = (lo <= 0.0f) ? 0 : (int)(lo / TILE_SIZE);
    int b = (hi >= maxPx) ? count - 1 : (int)floorf(hi / TILE_SIZE);
    if (b > count - 1) b = count - 1;
    *first = a;
    *last = b;
    return 1;
}

int VisibleTileRange(const TileMap *map, Vector2 cameraTarget, int screenWidth,
                     int screenHeight, int *x0, int *y0, int *x1, int *y1)
{
    if (!map || !x0 || !y0 || !x1 || !y1) return 0;
    if (!isfinite(cameraTarget.x) || !isfinite(cameraTarget.y)) return 0;
    if (map->width <= 0 || map->height <= 0 || screenWidth <= 0 || screenHeight <= 0) return 0;

    float halfW = (float)screenWidth / 2.0f;
    float halfH = (float)screenHeight / 2.0f;
    int ax, bx, ay, by;
    if (!VisibleSpan(cameraTarget.x - halfW, cameraTarget.x + halfW, map->width, &ax, &bx)) return 0;
    if (!VisibleSpan(cameraTarget.y - halfH, cameraTarget.y + halfH, map->height, &ay, &by)) return 0;
    *x0 = ax;
    *x1 = bx;
    *y0 = ay;
    *y1 = by;
    return 1;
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

// True if any blocker overlaps tile (tx,ty).
static int BlockerInTile(int tx, int ty, float tileSize, const Rectangle *blockers, int count)
{
    if (!blockers) return 0;
    Rectangle tile = { (float)tx * tileSize, (float)ty * tileSize, tileSize, tileSize };
    for (int i = 0; i < count; ++i) {
        if (BoxesOverlap(tile, blockers[i])) return 1;
    }
    return 0;
}

void MoveActorWithCornerAssist(Actor *actor, float dx, float dy, const TileMap *map,
                               float tileSize, const Rectangle *blockers, int count)
{
    if (!actor) return;
    MoveActorWithBlockers(actor, dx, dy, map, tileSize, blockers, count);

    int vertical = (dx == 0.0f && dy != 0.0f);
    int horizontal = (dy == 0.0f && dx != 0.0f);
    if (!vertical && !horizontal) return;
    if (!map || !isfinite(tileSize) || tileSize <= 0.0f) return;
    if (!isfinite(dx) || !isfinite(dy)) return;

    // `before` isn't kept: a blocked move is one that left the actor flush
    // against something, i.e. one more step along the axis still collides.
    Actor probe = *actor;
    MoveActorWithBlockers(&probe, dx, dy, map, tileSize, blockers, count);
    float moved = vertical ? probe.position.y - actor->position.y
                           : probe.position.x - actor->position.x;
    if (moved != 0.0f) return;  // not blocked

    float centreX = actor->position.x + actor->width / 2.0f;
    float centreY = actor->position.y + actor->height / 2.0f;
    // Converting a float outside int's range (or infinite, or NaN) to int
    // is undefined, and so is stepping past INT_MIN/INT_MAX below. No map
    // comes near a billion tiles, so a centre that far out gets no assist.
    float tileXf = floorf(centreX / tileSize);
    float tileYf = floorf(centreY / tileSize);
    const float tileIndexLimit = 1.0e9f;
    if (!(fabsf(tileXf) < tileIndexLimit && fabsf(tileYf) < tileIndexLimit)) return;
    int tx = (int)tileXf;
    int ty = (int)tileYf;
    int aheadX = tx + (horizontal ? (dx > 0.0f ? 1 : -1) : 0);
    int aheadY = ty + (vertical ? (dy > 0.0f ? 1 : -1) : 0);
    if (IsTileSolid(map, aheadX, aheadY)) return;
    if (BlockerInTile(aheadX, aheadY, tileSize, blockers, count)) return;

    // Slide along the other axis toward the centre line of the opening.
    float step = fabsf(vertical ? dy : dx);
    float offset = vertical ? ((float)tx + 0.5f) * tileSize - centreX
                            : ((float)ty + 0.5f) * tileSize - centreY;
    if (offset > step) offset = step;
    if (offset < -step) offset = -step;
    if (offset == 0.0f) return;
    if (vertical) {
        MoveActorWithBlockers(actor, offset, 0.0f, map, tileSize, blockers, count);
    } else {
        MoveActorWithBlockers(actor, 0.0f, offset, map, tileSize, blockers, count);
    }
}

ArtSheet DecodeTileArt(int id, int *index)
{
    ArtSheet sheet = ART_SHEET_NONE;
    int base = 0;
    if (id >= ART_TOWN_BASE && id < ART_TOWN_BASE + ART_SHEET_TILES) {
        sheet = ART_SHEET_TOWN;
        base = ART_TOWN_BASE;
    } else if (id >= ART_DUNGEON_BASE && id < ART_DUNGEON_BASE + ART_SHEET_TILES) {
        sheet = ART_SHEET_DUNGEON;
        base = ART_DUNGEON_BASE;
    }
    if (sheet != ART_SHEET_NONE && index) *index = id - base;
    return sheet;
}

void InitTalkMemory(TalkMemory *memory, unsigned int seed)
{
    if (!memory) return;
    memset(memory, 0, sizeof(*memory));
    memory->rng = seed | 1u;  // xorshift32 must never hold 0
}

// xorshift32, as combat.c's enemy wandering uses.
static unsigned int NextTalkRandom(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

int NextConversation(TalkMemory *memory, const char *dialogueFile, int conversationCount)
{
    if (!memory || !dialogueFile) return 0;
    if (memory->rng == 0u) memory->rng = 1u;

    TalkRecord *record = NULL;
    for (int i = 0; i < memory->count; ++i) {
        if (strcmp(memory->records[i].dialogueFile, dialogueFile) == 0) {
            record = &memory->records[i];
            break;
        }
    }
    if (!record && memory->count < TALK_MEMORY_MAX &&
        strlen(dialogueFile) < sizeof(memory->records[0].dialogueFile)) {
        record = &memory->records[memory->count++];
        memcpy(record->dialogueFile, dialogueFile, strlen(dialogueFile) + 1);
        record->talks = 0;
        record->last = 0;
    }
    if (conversationCount <= 1) {
        if (record) record->talks++;
        return 0;
    }

    int choice;
    if (record && record->talks == 0) {
        choice = 0;
    } else if (record) {
        // Any of the others: pick among count - 1 and step over `last`.
        unsigned int pick = NextTalkRandom(&memory->rng) % (unsigned int)(conversationCount - 1);
        choice = (int)pick;
        if (choice >= record->last) choice++;
    } else {
        choice = (int)(NextTalkRandom(&memory->rng) % (unsigned int)conversationCount);
    }
    if (record) {
        record->talks++;
        record->last = choice;
    }
    return choice;
}
