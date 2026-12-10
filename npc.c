/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: npc.c
    Description: Window-independent NPC behaviour: townsfolk strolling near
                 their home tile, stopping to look at a nearby player, and
                 finding who the player is talking to
========================================================================= */

#include "npc.h"
#include "combat.h"
#include "game.h"
#include <math.h>
#include <stddef.h>

// The most keep-out tiles (warps, then items) one NPC checks.
#define NPC_MAX_KEEP_OUT (TILEMAP_MAX_WARPS + TILEMAP_MAX_ITEMS)
// Horizontal offset (px) below which a person doesn't turn: the player is
// about straight above or below.
#define NPC_TURN_DEADZONE 4.0f

static Rectangle ActorBox(const Actor *actor)
{
    return (Rectangle){ actor->position.x, actor->position.y, actor->width, actor->height };
}

static Vector2 ActorCentre(const Actor *actor)
{
    return (Vector2){ actor->position.x + actor->width / 2.0f,
                      actor->position.y + actor->height / 2.0f };
}

// xorshift32, as enemy wandering uses: never yields 0 from a nonzero state.
static unsigned int NextNpcRandom(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

int SpawnNpcActors(const TileMap *map, NpcActor *npcs, int max, unsigned int seed)
{
    if (!map || !npcs || max <= 0) return 0;
    int count = (map->npcCount < max) ? map->npcCount : max;
    for (int i = 0; i < count; ++i) {
        const Npc *npc = &map->npcs[i];
        Vector2 home = TileSpawnPosition(npc->tileX, npc->tileY);
        int person = DecodeTileArt(npc->sprite, NULL) != ART_SHEET_TOWN;
        npcs[i] = (NpcActor){
            .actor = { .position = home, .width = PLAYER_SIZE, .height = PLAYER_SIZE,
                       .facing = DIR_DOWN },
            .home = home,
            .person = person,
            .wanders = person && npc->shop[0] == '\0',
            // Mixed with the index so NPCs sharing a seed don't stroll in
            // step; "| 1" keeps the state nonzero.
            .rng = (seed ^ ((unsigned int)(i + 1) * 2246822519u)) | 1u
        };
        // Stagger the first decision so everyone doesn't set off at once,
        // and likewise the first remark.
        npcs[i].wanderTimer = (float)(NextNpcRandom(&npcs[i].rng) % 2001u) / 1000.0f;
        npcs[i].chatterGap = CHATTER_FIRST_MAX * (float)(NextNpcRandom(&npcs[i].rng) % 1001u) / 1000.0f;
    }
    return count;
}

void TurnNpcToward(NpcActor *npc, const Actor *player)
{
    if (!npc || !player || !npc->person) return;
    float ox = ActorCentre(player).x - ActorCentre(&npc->actor).x;
    if (!isfinite(ox) || fabsf(ox) < NPC_TURN_DEADZONE) return;
    npc->actor.facing = (ox < 0.0f) ? DIR_LEFT : DIR_RIGHT;
}

// Pick the next stroll: stand about (more often than not; townsfolk are in
// no hurry) or walk a random way, for 1-3 seconds.
static void ChooseStroll(NpcActor *npc)
{
    unsigned int r = NextNpcRandom(&npc->rng);
    npc->wanderMoving = (r % 5u) < 2u;  // walk 2/5 of the time
    if (npc->wanderMoving) npc->actor.facing = (Direction)((r >> 3u) % 4u);
    npc->wanderTimer = 1.0f + (float)((r >> 5u) % 2001u) / 1000.0f;
}

// Clamp a step so the NPC stays within NPC_LEASH of home on that axis.
static float LeashStep(float position, float home, float step)
{
    float lo = home - NPC_LEASH;
    float hi = home + NPC_LEASH;
    float next = position + step;
    // Stop at the edge; one somehow already past it may still head back.
    if (step > 0.0f && next > hi) return (position < hi) ? hi - position : 0.0f;
    if (step < 0.0f && next < lo) return (position > lo) ? lo - position : 0.0f;
    return step;
}

// Warp and item tiles, which NPCs keep off so they never stand in a door
// or on a pickup. Returns the count written (at most NPC_MAX_KEEP_OUT).
static int KeepOutTiles(const TileMap *map, Rectangle *out)
{
    int n = 0;
    int warps = map->warpCount < TILEMAP_MAX_WARPS ? map->warpCount : TILEMAP_MAX_WARPS;
    int items = map->itemCount < TILEMAP_MAX_ITEMS ? map->itemCount : TILEMAP_MAX_ITEMS;
    for (int i = 0; i < warps; ++i) {
        out[n++] = (Rectangle){ (float)map->warps[i].triggerX * TILE_SIZE,
                                (float)map->warps[i].triggerY * TILE_SIZE, TILE_SIZE, TILE_SIZE };
    }
    for (int i = 0; i < items; ++i) {
        out[n++] = (Rectangle){ (float)map->items[i].tileX * TILE_SIZE,
                                (float)map->items[i].tileY * TILE_SIZE, TILE_SIZE, TILE_SIZE };
    }
    return n;
}

static void UpdateNpc(NpcActor *npc, const Actor *player, const TileMap *map,
                      const Rectangle *blockers, int blockerCount,
                      const Rectangle *keepOut, int keepOutCount, float deltaTime)
{
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    float moveDt = ClampFrameTime(deltaTime);
    float dx = 0.0f;
    float dy = 0.0f;

    int noticed = 0;
    if (player && npc->person) {
        Vector2 a = ActorCentre(&npc->actor);
        Vector2 b = ActorCentre(player);
        float distSq = (b.x - a.x) * (b.x - a.x) + (b.y - a.y) * (b.y - a.y);
        noticed = isfinite(distSq) && distSq <= NPC_NOTICE_RANGE * NPC_NOTICE_RANGE;
    }

    if (noticed) {
        // Stop for a chat; the next stroll is picked once the player leaves.
        npc->wanderMoving = 0;
        npc->wanderTimer = 0.0f;
        TurnNpcToward(npc, player);
    } else if (npc->wanders) {
        npc->wanderTimer -= dt;
        if (npc->wanderTimer <= 0.0f) ChooseStroll(npc);
        if (npc->wanderMoving) {
            int tx, ty;
            FacingTileOffset(npc->actor.facing, &tx, &ty);
            dx = LeashStep(npc->actor.position.x, npc->home.x, (float)tx * NPC_WANDER_SPEED * moveDt);
            dy = LeashStep(npc->actor.position.y, npc->home.y, (float)ty * NPC_WANDER_SPEED * moveDt);
            // At the end of its leash: stand and think again.
            if (dx == 0.0f && dy == 0.0f) npc->wanderMoving = 0;
        }
    }

    Vector2 before = npc->actor.position;
    if (dx != 0.0f || dy != 0.0f) {
        MoveActorWithBlockers(&npc->actor, dx, dy, map, TILE_SIZE, blockers, blockerCount);
        // Never step onto a door or pickup it wasn't already on.
        Rectangle now = ActorBox(&npc->actor);
        Rectangle was = { before.x, before.y, npc->actor.width, npc->actor.height };
        for (int k = 0; k < keepOutCount; ++k) {
            if (BoxesOverlap(now, keepOut[k]) && !BoxesOverlap(was, keepOut[k])) {
                npc->actor.position = before;
                npc->wanderMoving = 0;
                break;
            }
        }
    }
    // Walks only while actually getting somewhere, so one stuck against a
    // wall or a person stands still instead of marching on the spot.
    int moved = npc->actor.position.x != before.x || npc->actor.position.y != before.y;
    UpdateActorAnimation(&npc->actor, moved, dt);
}

void UpdateNpcActors(NpcActor *npcs, int count, const Actor *player, const TileMap *map,
                     const Rectangle *blockers, int blockerCount, float deltaTime)
{
    if (!npcs || count <= 0 || !map) return;
    if (count > TILEMAP_MAX_NPCS) count = TILEMAP_MAX_NPCS;
    if (!blockers || blockerCount < 0) blockerCount = 0;
    // The player and every enemy, at most.
    if (blockerCount > TILEMAP_MAX_ENEMIES + 1) blockerCount = TILEMAP_MAX_ENEMIES + 1;

    Rectangle keepOut[NPC_MAX_KEEP_OUT];
    int keepOutCount = KeepOutTiles(map, keepOut);

    // The fixed blockers, then (rebuilt per NPC) every other NPC where it
    // stands now -- so each sees the ones already moved this frame.
    Rectangle all[TILEMAP_MAX_ENEMIES + 1 + TILEMAP_MAX_NPCS];
    for (int b = 0; b < blockerCount; ++b) all[b] = blockers[b];
    for (int i = 0; i < count; ++i) {
        int n = blockerCount;
        for (int j = 0; j < count; ++j) {
            if (j != i) all[n++] = ActorBox(&npcs[j].actor);
        }
        UpdateNpc(&npcs[i], player, map, all, n, keepOut, keepOutCount, deltaTime);
    }
}

int NpcInFront(const NpcActor *npcs, int count, const Actor *player)
{
    if (!npcs || !player || count <= 0) return -1;
    if (count > TILEMAP_MAX_NPCS) count = TILEMAP_MAX_NPCS;
    Rectangle self = ActorBox(player);
    Rectangle reach;
    switch (player->facing) {
        case DIR_UP:    reach = (Rectangle){ self.x, self.y - NPC_TALK_REACH, self.width, NPC_TALK_REACH }; break;
        case DIR_DOWN:  reach = (Rectangle){ self.x, self.y + self.height, self.width, NPC_TALK_REACH }; break;
        case DIR_LEFT:  reach = (Rectangle){ self.x - NPC_TALK_REACH, self.y, NPC_TALK_REACH, self.height }; break;
        case DIR_RIGHT: reach = (Rectangle){ self.x + self.width, self.y, NPC_TALK_REACH, self.height }; break;
        default: return -1;
    }
    Vector2 centre = ActorCentre(player);
    int best = -1;
    float bestDistSq = 0.0f;
    for (int i = 0; i < count; ++i) {
        if (!BoxesOverlap(reach, ActorBox(&npcs[i].actor))) continue;
        Vector2 c = ActorCentre(&npcs[i].actor);
        float distSq = (c.x - centre.x) * (c.x - centre.x) + (c.y - centre.y) * (c.y - centre.y);
        if (best < 0 || distSq < bestDistSq) {
            best = i;
            bestDistSq = distSq;
        }
    }
    return best;
}

void HushNpc(NpcActor *npc)
{
    if (npc) npc->bubbleTimer = 0.0f;
}

void UpdateChatter(NpcActor *npcs, const Chatter *chatter, int count, const Actor *player,
                   int night, int raining, float deltaTime)
{
    if (!npcs || !chatter || count <= 0) return;
    if (count > TILEMAP_MAX_NPCS) count = TILEMAP_MAX_NPCS;
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;

    int talking = 0;
    for (int i = 0; i < count; ++i) {
        NpcActor *npc = &npcs[i];
        npc->bubbleTimer = fmaxf(0.0f, npc->bubbleTimer - dt);
        npc->chatterGap = fmaxf(0.0f, npc->chatterGap - dt);
        if (npc->bubbleTimer > 0.0f) talking++;
    }
    if (!player) return;

    Vector2 p = ActorCentre(player);
    for (int i = 0; i < count && talking < CHATTER_MAX_BUBBLES; ++i) {
        NpcActor *npc = &npcs[i];
        if (!npc->person || npc->bubbleTimer > 0.0f || npc->chatterGap > 0.0f) continue;
        Vector2 c = ActorCentre(&npc->actor);
        float distSq = (c.x - p.x) * (c.x - p.x) + (c.y - p.y) * (c.y - p.y);
        if (!isfinite(distSq) || distSq > CHATTER_RANGE * CHATTER_RANGE) continue;
        int mood = PickChatterMood(&chatter[i], night, raining);
        if (mood < 0) continue;
        int lines = chatter[i].lineCount[mood];
        if (lines > CHATTER_MAX_LINES) lines = CHATTER_MAX_LINES;
        if (npc->rng == 0u) npc->rng = 1u;
        int pick = (int)(NextNpcRandom(&npc->rng) % (unsigned int)lines);
        // Something different from last time, when there's a choice.
        if (lines > 1 && mood == npc->bubbleMood && pick == npc->bubbleLine) {
            pick = (pick + 1) % lines;
        }
        npc->bubbleMood = mood;
        npc->bubbleLine = pick;
        npc->bubbleTimer = CHATTER_BUBBLE_TIME;
        float gap = (float)(NextNpcRandom(&npc->rng) % 1001u) / 1000.0f;
        npc->chatterGap = CHATTER_BUBBLE_TIME + CHATTER_GAP_MIN + (CHATTER_GAP_MAX - CHATTER_GAP_MIN) * gap;
        talking++;
    }
}
