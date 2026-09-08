/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: actor.h
    Description: Actor movement, tile collision resolution, and walk-cycle
                 animation state
========================================================================= */

#ifndef ACTOR_H
#define ACTOR_H

#include <raylib/raylib.h>
#include "tilemap.h"

typedef enum {
    DIR_DOWN,  // 0: default facing
    DIR_UP,
    DIR_LEFT,
    DIR_RIGHT
} Direction;

typedef struct {
    Vector2 position;  // top-left corner of the collision box, world-space pixels
    float width;
    float height;
    Direction facing;
    int animFrame;     // 0 = idle, 1/2 = walk-cycle frame (matches sprite sheet columns)
    float animTimer;   // seconds accumulated in the current walk frame
} Actor;

// Move the actor by (dx, dy) pixels this frame, resolving X and Y against the
// tile map independently so it can slide along a wall instead of sticking to
// it. Non-finite (NaN/Inf) dx or dy is treated as zero movement on that axis.
// A NULL actor is a no-op.
void MoveActor(Actor *actor, float dx, float dy, const TileMap *map, float tileSize);

// Advance the actor's walk-cycle animation state for one frame. isMoving
// should reflect whether movement was attempted this frame, not whether it
// was actually blocked by a wall (a bumped-into-wall actor still animates as
// if walking). deltaTime is the frame time in seconds (e.g. raylib's
// GetFrameTime()); non-finite or negative values are treated as zero. A NULL
// actor is a no-op.
void UpdateActorAnimation(Actor *actor, int isMoving, float deltaTime);

#endif // ACTOR_H
