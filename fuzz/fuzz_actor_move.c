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

    Invariants asserted after each MoveActor / MoveActorWithCornerAssist call:
      1. actor.position.x and actor.position.y are always finite
      2. A non-finite dx leaves position.x bit-for-bit unchanged (and
         likewise for a non-finite dy and position.y)
      3. Corner assist keeps the position finite and, at a 32 px tile
         size, never moves a box that started clear of walls into one
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../actor.h"
#include "../game.h"

// A small fixed map: solid border, walkable interior split by a wall row
// with a one-tile opening (for corner assist). No file I/O needed since
// TileMap is a plain fixed-size struct.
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
            int solid = (x == 0 || y == 0 || x == s_map.width - 1 || y == s_map.height - 1) ||
                        (y == 5 && x != 3);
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

    /* ----- Invariant 3: corner assist (one-tile openings) keeps the
     * position finite, and with ordinary tile sizes never moves a box that
     * started clear of the walls into one. An extra input byte, when
     * present, decides whether a blocker (an NPC) stands in the opening,
     * so the "opening is occupied" path is exercised too. ----- */
    int blockOpening = (size > need) && (data[need] & 1u);
    Rectangle blocker = blockOpening ? (Rectangle){ 100.0f, 164.0f, 24.0f, 24.0f }
                                     : (Rectangle){ 196.0f, 36.0f, 24.0f, 24.0f };
    Actor assisted = { .position = { px, py }, .width = w, .height = h, .facing = DIR_DOWN };
    Rectangle startBox = { px, py, w, h };
    int startedClear = !BoxCollidesTileMap(&s_map, startBox, 32.0f);
    MoveActorWithCornerAssist(&assisted, dx, dy, &s_map, tileSize, &blocker, 1);
    if (!isfinite(assisted.position.x) || !isfinite(assisted.position.y)) __builtin_trap();
    if (tileSize == 32.0f && startedClear) {
        Rectangle endBox = { assisted.position.x, assisted.position.y, w, h };
        if (BoxCollidesTileMap(&s_map, endBox, 32.0f)) __builtin_trap();
    }
    MoveActorWithCornerAssist(NULL, dx, dy, &s_map, tileSize, NULL, 0);

    /* Also exercise a NULL map (must be treated as solid, never crash). */
    Actor actor2 = { .position = { px, py }, .width = w, .height = h, .facing = DIR_DOWN };
    MoveActor(&actor2, dx, dy, NULL, tileSize);
    if (!isfinite(actor2.position.x)) __builtin_trap();
    if (!isfinite(actor2.position.y)) __builtin_trap();

    return 0;
}
