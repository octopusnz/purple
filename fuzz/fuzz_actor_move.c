/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_actor_move.c
    Description: Coverage-guided fuzz testing for MoveActor

    Exercises MoveActor against a small fixed in-code TileMap fixture (no
    file I/O needed) with fuzzer-controlled deltas, tile size, and starting
    actor geometry: NaN/Inf/huge/negative dx, dy, tileSize, position, width,
    and height.

    Invariants asserted after each MoveActor call:
      1. actor.position.x and actor.position.y are always finite
      2. A non-finite dx leaves position.x bit-for-bit unchanged (and
         likewise for a non-finite dy and position.y)
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../actor.h"

// A small fixed map: solid border, walkable interior. No file I/O needed
// since TileMap is a plain fixed-size struct.
static TileMap s_map;

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;

    memset(&s_map, 0, sizeof(s_map));
    s_map.width = 8;
    s_map.height = 8;
    for (int y = 0; y < s_map.height; ++y) {
        for (int x = 0; x < s_map.width; ++x) {
            int solid = (x == 0 || y == 0 || x == s_map.width - 1 || y == s_map.height - 1);
            s_map.tiles[y][x] = (unsigned short)solid;
            s_map.collision[y][x] = (unsigned char)solid;
        }
    }
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    float dx = 0.0f, dy = 0.0f, tileSize = 32.0f;
    float px = 64.0f, py = 64.0f, w = 8.0f, h = 8.0f;

    size_t need = sizeof(dx) + sizeof(dy) + sizeof(tileSize) +
                  sizeof(px) + sizeof(py) + sizeof(w) + sizeof(h);
    if (size < need) return 0;

    size_t off = 0;
    memcpy(&dx, data + off, sizeof(dx)); off += sizeof(dx);
    memcpy(&dy, data + off, sizeof(dy)); off += sizeof(dy);
    memcpy(&tileSize, data + off, sizeof(tileSize)); off += sizeof(tileSize);
    memcpy(&px, data + off, sizeof(px)); off += sizeof(px);
    memcpy(&py, data + off, sizeof(py)); off += sizeof(py);
    memcpy(&w, data + off, sizeof(w)); off += sizeof(w);
    memcpy(&h, data + off, sizeof(h));

    Actor actor = { .position = { px, py }, .width = w, .height = h, .facing = DIR_DOWN };
    float startX = actor.position.x;
    float startY = actor.position.y;
    int startXFinite = isfinite(startX);
    int startYFinite = isfinite(startY);
    int dxFinite = isfinite(dx);
    int dyFinite = isfinite(dy);

    MoveActor(&actor, dx, dy, &s_map, tileSize);

    /* ----- Invariant 1: position is always finite ----- */
    if (!isfinite(actor.position.x)) __builtin_trap();
    if (!isfinite(actor.position.y)) __builtin_trap();

    /* ----- Invariant 2: given an already-valid position, a non-finite
     * delta leaves that axis untouched. (A non-finite *starting* position
     * is instead corrected to 0.0f -- see invariant 1 -- which is a
     * deliberate change, not a violation.) ----- */
    if (startXFinite && !dxFinite && actor.position.x != startX) __builtin_trap();
    if (startYFinite && !dyFinite && actor.position.y != startY) __builtin_trap();

    /* Also exercise a NULL map (must be treated as solid, never crash). */
    Actor actor2 = { .position = { px, py }, .width = w, .height = h, .facing = DIR_DOWN };
    MoveActor(&actor2, dx, dy, NULL, tileSize);
    if (!isfinite(actor2.position.x)) __builtin_trap();
    if (!isfinite(actor2.position.y)) __builtin_trap();

    return 0;
}
