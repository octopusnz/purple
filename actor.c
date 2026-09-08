/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: actor.c
    Description: Actor movement, tile collision resolution, and walk-cycle
                 animation state
========================================================================= */

#include "actor.h"
#include <math.h>
#include <stddef.h>

#define ANIM_FRAME_DURATION 0.15f

void MoveActor(Actor *actor, float dx, float dy, const TileMap *map, float tileSize)
{
    if (!actor) return;

    // Guard against a pre-existing non-finite position, matching the same
    // guard in ball.c's UpdateBallPosition / paddle.c's UpdatePaddlePosition:
    // ordered comparisons with NaN always return false, which would let a
    // NaN/Inf position silently bypass every collision check below and
    // persist forever (dx/dy of 0 never touches that axis to "fix" it).
    if (!isfinite(actor->position.x)) actor->position.x = 0.0f;
    if (!isfinite(actor->position.y)) actor->position.y = 0.0f;

    // Guard against NaN/Inf deltas: ordered comparisons with NaN always
    // return false, and BoxCollidesTileMap already fails closed on a
    // non-finite box, so treat a non-finite delta as no movement on that
    // axis rather than letting it corrupt actor->position.
    if (!isfinite(dx)) dx = 0.0f;
    if (!isfinite(dy)) dy = 0.0f;

    if (dx != 0.0f) {
        float newX = actor->position.x + dx;
        Rectangle box = { newX, actor->position.y, actor->width, actor->height };
        if (!BoxCollidesTileMap(map, box, tileSize)) {
            actor->position.x = newX;
        }
    }

    if (dy != 0.0f) {
        float newY = actor->position.y + dy;
        Rectangle box = { actor->position.x, newY, actor->width, actor->height };
        if (!BoxCollidesTileMap(map, box, tileSize)) {
            actor->position.y = newY;
        }
    }
}

void UpdateActorAnimation(Actor *actor, int isMoving, float deltaTime)
{
    if (!actor) return;

    // Guard against a pre-existing non-finite timer, matching MoveActor's
    // guard on actor->position: self-heal rather than let it silently
    // bypass the threshold comparison below forever.
    if (!isfinite(actor->animTimer)) actor->animTimer = 0.0f;

    // Guard against a non-finite or negative deltaTime the same way MoveActor
    // guards non-finite deltas: treat it as "no time passed" rather than
    // letting it corrupt animTimer.
    if (!isfinite(deltaTime) || deltaTime < 0.0f) deltaTime = 0.0f;

    if (!isMoving) {
        actor->animFrame = 0;
        actor->animTimer = 0.0f;
        return;
    }

    if (actor->animFrame == 0) {
        // Just started moving: show the first walk frame immediately rather
        // than waiting a full ANIM_FRAME_DURATION.
        actor->animFrame = 1;
        actor->animTimer = 0.0f;
        return;
    }

    actor->animTimer += deltaTime;
    // Guard against overflow: two large-but-finite floats (a huge deltaTime
    // spike added to an already-substantial timer) can sum to Infinity.
    if (!isfinite(actor->animTimer)) {
        actor->animTimer = 0.0f;
        return;
    }
    if (actor->animTimer >= ANIM_FRAME_DURATION) {
        actor->animTimer -= ANIM_FRAME_DURATION;
        actor->animFrame = (actor->animFrame == 1) ? 2 : 1;
    }
}
