/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: npc.h
    Description: Window-independent NPC behaviour: townsfolk strolling near
                 their home tile, stopping to look at a nearby player, and
                 finding who the player is talking to
========================================================================= */

#ifndef NPC_H
#define NPC_H

#include <raylib/raylib.h>
#include "actor.h"
#include "tilemap.h"
#include "dialogue.h"

#define NPC_WANDER_SPEED 30.0f   // px/s: an unhurried stroll
#define NPC_LEASH 32.0f          // how far from home (per axis) one strolls
#define NPC_NOTICE_RANGE 56.0f   // stop and look at a player this close
#define NPC_TALK_REACH 24.0f     // how far in front of the player talking reaches
#define CHATTER_RANGE 128.0f     // people pipe up when the player's this close (4 tiles)
#define CHATTER_BUBBLE_TIME 3.5f // a remark stays up this long
#define CHATTER_GAP_MIN 20.0f    // then they keep quiet this long...
#define CHATTER_GAP_MAX 45.0f    // ...to this long
#define CHATTER_FIRST_MAX 12.0f  // the first remark comes within this after arriving
#define CHATTER_MAX_BUBBLES 2    // at most this many people talk at once

// One NPC as it stands in the room. Index i matches map->npcs[i], which
// holds its dialogue, sprite and shop.
typedef struct {
    Actor actor;
    Vector2 home;        // where it was placed; it never strays past NPC_LEASH
    int person;          // turns to look at the player (signposts don't)
    int wanders;         // strolls about (people who don't keep a shop)
    float wanderTimer;   // seconds until the next stroll decision
    int wanderMoving;    // 0 = standing, 1 = walking in actor.facing
    unsigned int rng;    // per-NPC xorshift32 state (never 0)
    float chatterGap;    // seconds until they may pipe up again
    float bubbleTimer;   // > 0 while a remark is showing
    int bubbleMood;      // the remark showing: chatter.lines[bubbleMood][bubbleLine]
    int bubbleLine;
} NpcActor;

// One NpcActor per map NPC (up to max), standing on its tile. Signposts and
// other town-sheet props are neither people nor wanderers; shopkeepers are
// people who stay at their counter. seed varies how they stroll. Returns
// the count, 0 for a NULL argument or max <= 0.
int SpawnNpcActors(const TileMap *map, NpcActor *npcs, int max, unsigned int seed);

// Turn a person left or right to look at the player (the art has one
// frame, mirrored for left, so only the horizontal side shows). Left
// alone when the player is nearly straight above or below, and for
// non-people. NULL arguments are no-ops.
void TurnNpcToward(NpcActor *npc, const Actor *player);

// Advance every NPC by deltaTime seconds: wanderers stroll within
// NPC_LEASH of home, never onto a warp or item tile (so they can't block a
// door or a pickup), and stand still looking at a player within
// NPC_NOTICE_RANGE. Each NPC is blocked by the tile map, the blockers
// (the player, enemies) and the other NPCs. A player of NULL is never
// noticed. NULL npcs or count <= 0 is a no-op.
void UpdateNpcActors(NpcActor *npcs, int count, const Actor *player, const TileMap *map,
                     const Rectangle *blockers, int blockerCount, float deltaTime);

// The NPC the player would talk to: the nearest one whose box overlaps the
// NPC_TALK_REACH-deep strip in front of the player, or -1 if none.
int NpcInFront(const NpcActor *npcs, int count, const Actor *player);

// Ambient chatter, for each NPC i with chatter[i] (one Chatter per NPC):
// remarks run down, and a person within CHATTER_RANGE of the player whose
// quiet spell is over pipes up with a random line suiting the moment (see
// PickChatterMood; not the same line twice running when they have more),
// while fewer than CHATTER_MAX_BUBBLES are talking. Signposts never chat.
// A player of NULL hears nothing new; NULL npcs or chatter, or count <= 0,
// is a no-op.
void UpdateChatter(NpcActor *npcs, const Chatter *chatter, int count, const Actor *player,
                   int night, int raining, float deltaTime);

// Stop a remark mid-bubble (the player has started talking to them).
void HushNpc(NpcActor *npc);

#endif // NPC_H
