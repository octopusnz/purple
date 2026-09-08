/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_actor_animation.c
    Description: Coverage-guided fuzz testing for UpdateActorAnimation

    Exercises UpdateActorAnimation with a sequence of (isMoving, deltaTime)
    steps applied to the same Actor, decoded from fuzzer bytes: NaN/Inf/huge/
    negative deltaTime, and every isMoving byte value (not just 0/1).

    Invariants asserted after every step:
      1. actor.animFrame is one of {0, 1, 2}
      2. actor.animTimer is finite and >= 0.0f
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../actor.h"

typedef struct {
    uint8_t isMoving;
    float deltaTime;
} Step;

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    Actor actor = { .position = { 0.0f, 0.0f }, .width = 8.0f, .height = 8.0f,
                     .facing = DIR_DOWN, .animFrame = 0, .animTimer = 0.0f };

    size_t stepSize = sizeof(Step);
    size_t steps = size / stepSize;

    for (size_t i = 0; i < steps; ++i) {
        Step step;
        memcpy(&step, data + i * stepSize, stepSize);

        UpdateActorAnimation(&actor, step.isMoving, step.deltaTime);

        /* ----- Invariant 1: animFrame is always one of {0, 1, 2} ----- */
        if (actor.animFrame != 0 && actor.animFrame != 1 && actor.animFrame != 2) {
            __builtin_trap();
        }

        /* ----- Invariant 2: animTimer is always finite and non-negative ----- */
        if (!isfinite(actor.animTimer)) __builtin_trap();
        if (actor.animTimer < 0.0f) __builtin_trap();
    }

    /* Also exercise a NULL actor: must never crash. */
    UpdateActorAnimation(NULL, 1, 0.016f);

    return 0;
}
