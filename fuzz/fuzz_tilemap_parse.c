/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_tilemap_parse.c
    Description: Coverage-guided fuzz testing for tile map parsing
    (LoadTileMapFromStream, fed from memory)
    and the IsTileSolid / BoxCollidesTileMap / FindWarpAt /
    FindItemAt queries.

    Exercises the line-based tile map parser in tilemap.c with arbitrary
    byte sequences:
      - Malformed WIDTH/HEIGHT headers (non-numeric, out-of-range, missing)
      - Missing/misspelled TILES, COLLISION, WARPS, NPCS, or ITEMS markers
      - Rows with too few/too many columns, non-numeric cells, out-of-range
        values (>255 for TILES, anything but 0/1 for COLLISION)
      - Malformed WARPS/NPCS/ITEMS/ENEMIES/AMBIENT sections and OUTDOORS
        marker: bad count, missing fields, non-numeric or negative
        coordinates/itemId, an out-of-bounds tile, an empty
        destMap/dialogueFile/itemName, an unknown ambience
      - Lines longer than the parser's line buffer (truncation path)
      - Binary content and embedded null bytes
      - Truncated files (EOF mid-header, mid-grid, mid-WARPS, mid-NPCS, or
        mid-ITEMS)

    Invariants asserted after each LoadTileMap call:
      1. map.width and map.height are within [0, TILEMAP_MAX_*]
      2. On failure (return 0), map.width == 0 && map.height == 0
      3. Every collision cell within bounds is 0 or 1
      4. IsTileSolid / BoxCollidesTileMap / FindWarpAt /
         FindItemAt never crash or invoke undefined behaviour for
         adversarial coordinates/boxes, including values derived from the
         fuzzer input and fixed NaN/Inf/huge/negative cases
      5. map.warpCount is within [0, TILEMAP_MAX_WARPS], and every warp's
         destMap is a null-terminated string within its buffer
      6. map.npcCount is within [0, TILEMAP_MAX_NPCS], and every NPC's
         dialogueFile and shop are null-terminated strings within their
         buffers
      7. map.itemCount is within [0, TILEMAP_MAX_ITEMS], and every item's
         name is a null-terminated string within its buffer
      8. Warp destMaps and item names are non-empty and free of ';'
      9. map.enemyCount is within [0, TILEMAP_MAX_ENEMIES], and every
         enemy spawn is inside the map with a known type
      10. Every tile, overlay and NPC sprite id is within
          [0, TILEMAP_MAX_TILE_ID]
      11. map.ambient is a known AmbientKind (AMBIENT_NONE on failure), and
          map.outdoors is 0 or 1 (0 on failure)
========================================================================= */

// fmemopen is POSIX.1-2008, not C99: glibc hides it under -std=c99 unless
// asked. Must come before any system header.
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>
#include <math.h>
#include "../tilemap.h"

// Parses the input as a map file straight from memory: no temp file, so
// the fuzzer never waits on the disk (a filesystem stall once held an
// fopen for 31 s and was reported as a parser timeout) and runs faster.
static int LoadTileMapFromBytes(TileMap *map, const uint8_t *data, size_t size)
{
    // POSIX lets fmemopen refuse a zero-length buffer, so an empty input is
    // a one-byte stream whose byte is read off first: the parser then sees
    // exactly what an empty file gives it, immediate end of file.
    static char emptyByte[1];
    // A read-only ("r") stream never writes, so casting away const is safe.
    FILE *fp = (size == 0) ? fmemopen(emptyByte, 1, "r")
                           : fmemopen((void *)(uintptr_t)data, size, "r");
    if (!fp) return -1;
    if (size == 0) (void)fgetc(fp);
    int ok = LoadTileMapFromStream(map, fp);
    fclose(fp);
    return ok;
}

// Probe IsTileSolid/BoxCollidesTileMap/FindWarpAt/FindItemAt with
// a coordinate/box pair; must never crash or trap regardless of map state
// or input values.
static void ProbeCollision(const TileMap *map, int tx, int ty, Rectangle box, float tileSize)
{
    (void)IsTileSolid(map, tx, ty);
    (void)BoxCollidesTileMap(map, box, tileSize);
    (void)FindWarpAt(map, tx, ty);
    (void)FindItemAt(map, tx, ty);
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    TileMap map;
    int ok = LoadTileMapFromBytes(&map, data, size);
    if (ok < 0) return 0;  // no stream (out of memory): nothing to check

    /* ----- Invariant 1: dimensions must be within the fixed capacity ----- */
    if (map.width < 0 || map.width > TILEMAP_MAX_WIDTH) __builtin_trap();
    if (map.height < 0 || map.height > TILEMAP_MAX_HEIGHT) __builtin_trap();

    /* ----- Invariant 2: failure implies an empty, zeroed map ----- */
    if (!ok && (map.width != 0 || map.height != 0)) __builtin_trap();

    /* ----- Invariant 3: collision cells are always 0 or 1 ----- */
    for (int y = 0; y < map.height; ++y) {
        for (int x = 0; x < map.width; ++x) {
            unsigned char c = map.collision[y][x];
            if (c != 0 && c != 1) __builtin_trap();
        }
    }

    /* ----- Invariant 4: collision queries never crash ----- */
    // Derive adversarial-but-varied probe values from the fuzzer input so
    // libFuzzer can explore coordinate/box edge cases alongside the parser.
    int32_t itx = 0, ity = 0;
    float bx = 0.0f, by = 0.0f, bw = 0.0f, bh = 0.0f, tsize = 32.0f;
    size_t need = sizeof(itx) + sizeof(ity) + sizeof(bx) + sizeof(by) +
                  sizeof(bw) + sizeof(bh) + sizeof(tsize);
    if (size >= need) {
        size_t off = 0;
        memcpy(&itx, data + off, sizeof(itx)); off += sizeof(itx);
        memcpy(&ity, data + off, sizeof(ity)); off += sizeof(ity);
        memcpy(&bx, data + off, sizeof(bx)); off += sizeof(bx);
        memcpy(&by, data + off, sizeof(by)); off += sizeof(by);
        memcpy(&bw, data + off, sizeof(bw)); off += sizeof(bw);
        memcpy(&bh, data + off, sizeof(bh)); off += sizeof(bh);
        memcpy(&tsize, data + off, sizeof(tsize));
    }
    Rectangle box = { bx, by, bw, bh };
    ProbeCollision(&map, (int)itx, (int)ity, box, tsize);

    // Fixed edge cases: NaN/Inf/huge/negative, and NULL map.
    ProbeCollision(&map, -1, -1, (Rectangle){ 0.0f, 0.0f, 32.0f, 32.0f }, 32.0f);
    ProbeCollision(&map, INT32_MAX, INT32_MAX, (Rectangle){ NAN, 0.0f, 32.0f, 32.0f }, 32.0f);
    ProbeCollision(&map, INT32_MIN, INT32_MIN, (Rectangle){ 0.0f, INFINITY, 32.0f, 32.0f }, 32.0f);
    ProbeCollision(&map, 0, 0, (Rectangle){ 0.0f, 0.0f, -1.0f, 32.0f }, 32.0f);
    ProbeCollision(&map, 0, 0, (Rectangle){ 0.0f, 0.0f, 32.0f, 32.0f }, 0.0f);
    ProbeCollision(&map, 0, 0, (Rectangle){ 1e30f, 1e30f, 1e30f, 1e30f }, 32.0f);
    ProbeCollision(NULL, itx, ity, box, tsize);

    /* ----- Invariant 5: warpCount is bounded and every destMap is a
     * bounded, null-terminated string ----- */
    if (map.warpCount < 0 || map.warpCount > TILEMAP_MAX_WARPS) __builtin_trap();
    for (int i = 0; i < map.warpCount; ++i) {
        if (strlen(map.warps[i].destMap) >= TILEMAP_MAX_PATH_LEN) __builtin_trap();
    }

    /* ----- Invariant 6: npcCount is bounded and every dialogueFile is a
     * bounded, null-terminated string ----- */
    if (map.npcCount < 0 || map.npcCount > TILEMAP_MAX_NPCS) __builtin_trap();
    for (int i = 0; i < map.npcCount; ++i) {
        if (strlen(map.npcs[i].dialogueFile) >= TILEMAP_MAX_PATH_LEN) __builtin_trap();
        if (strlen(map.npcs[i].shop) >= TILEMAP_MAX_SHOP_LEN) __builtin_trap();
    }

    /* ----- Invariant 7: itemCount is bounded and every name is a bounded,
     * null-terminated string ----- */
    if (map.itemCount < 0 || map.itemCount > TILEMAP_MAX_ITEMS) __builtin_trap();
    for (int i = 0; i < map.itemCount; ++i) {
        if (strlen(map.items[i].name) >= TILEMAP_MAX_ITEM_NAME_LEN) __builtin_trap();
    }

    /* ----- Invariant 8: strings that end up in the save file (warp
     * destMaps become its mapPath; item names are saved verbatim) are
     * non-empty and free of the save format's ';' delimiter ----- */
    for (int i = 0; i < map.warpCount; ++i) {
        if (map.warps[i].destMap[0] == '\0' || strchr(map.warps[i].destMap, ';')) __builtin_trap();
    }
    for (int i = 0; i < map.itemCount; ++i) {
        if (map.items[i].name[0] == '\0' || strchr(map.items[i].name, ';')) __builtin_trap();
    }

    /* ----- Invariant 9: enemyCount is bounded, and every enemy spawn is
     * inside the map with a known type ----- */
    if (map.enemyCount < 0 || map.enemyCount > TILEMAP_MAX_ENEMIES) __builtin_trap();
    for (int i = 0; i < map.enemyCount; ++i) {
        const EnemySpawn *e = &map.enemies[i];
        if (e->tileX < 0 || e->tileY < 0 || e->tileX >= map.width || e->tileY >= map.height) {
            __builtin_trap();
        }
        if (e->type != ENEMY_SLIME) __builtin_trap();
    }

    /* ----- Invariant 10: every tile, overlay and NPC sprite id is within
     * [0, TILEMAP_MAX_TILE_ID] ----- */
    for (int y = 0; y < map.height; ++y) {
        for (int x = 0; x < map.width; ++x) {
            if (map.tiles[y][x] > TILEMAP_MAX_TILE_ID) __builtin_trap();
            if (map.overlay[y][x] > TILEMAP_MAX_TILE_ID) __builtin_trap();
        }
    }
    for (int i = 0; i < map.npcCount; ++i) {
        if (map.npcs[i].sprite < 0 || map.npcs[i].sprite > TILEMAP_MAX_TILE_ID) __builtin_trap();
    }

    /* ----- Invariant 11: the ambience is one the renderer knows ----- */
    if (map.ambient != AMBIENT_NONE && map.ambient != AMBIENT_BUTTERFLIES &&
        map.ambient != AMBIENT_FIREFLIES && map.ambient != AMBIENT_DUST) {
        __builtin_trap();
    }
    if (map.width == 0 && map.ambient != AMBIENT_NONE) __builtin_trap();
    if (map.outdoors != 0 && map.outdoors != 1) __builtin_trap();
    if (map.width == 0 && map.outdoors != 0) __builtin_trap();

    return 0;
}
