/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: tilemap.h
    Description: Tile map parsing, tile/box collision queries, warp (room
                 transition) triggers, NPC placement, item placement, and enemy
                 spawn placement
========================================================================= */

#ifndef TILEMAP_H
#define TILEMAP_H

#include <raylib/raylib.h>
#include <stdio.h>

#define TILEMAP_MAX_WIDTH 64
#define TILEMAP_MAX_HEIGHT 64
#define TILEMAP_MAX_WARPS 16
#define TILEMAP_MAX_NPCS 24
#define TILEMAP_MAX_ITEMS 8
#define TILEMAP_MAX_ENEMIES 16
#define TILEMAP_MAX_PATH_LEN 64
#define TILEMAP_MAX_ITEM_NAME_LEN 32
#define TILEMAP_MAX_SHOP_LEN 16
#define TILEMAP_MAX_TILE_ID 9999  // tile/overlay/sprite ids are in [0, this]

typedef struct {
    int triggerX, triggerY;                // tile coords in *this* map
    char destMap[TILEMAP_MAX_PATH_LEN];    // resource subpath, e.g. "maps/town.map"
    int destTileX, destTileY;              // tile coords to spawn at in destMap
} Warp;

typedef struct {
    int tileX, tileY;                      // tile coords in *this* map
    char dialogueFile[TILEMAP_MAX_PATH_LEN]; // resource subpath, e.g. "dialogue/mayor.txt"
    int sprite;                            // art id (see DecodeTileArt); 0 = default
    char shop[TILEMAP_MAX_SHOP_LEN];       // shop they run (see FindShop); "" = none
} Npc;

typedef struct {
    int tileX, tileY;                      // tile coords in *this* map
    int itemId;                            // unique across all maps by authoring convention
    char name[TILEMAP_MAX_ITEM_NAME_LEN];  // display name, e.g. "Rusty Key"
} Item;

// Enemy kinds a map can place. Spelled in map files by name (see
// LoadTileMap), so new kinds don't renumber existing maps.
typedef enum {
    ENEMY_SLIME
} EnemyType;

typedef struct {
    int tileX, tileY;                      // spawn tile coords in *this* map
    EnemyType type;
} EnemySpawn;

// The drifting background life a map shows (see main.c's particles).
// Spelled in map files by name, like enemy types.
typedef enum {
    AMBIENT_NONE,         // 0: maps without an AMBIENT section
    AMBIENT_BUTTERFLIES,  // outdoors by day
    AMBIENT_FIREFLIES,    // deep woods
    AMBIENT_DUST          // motes in the air indoors
} AmbientKind;

typedef struct {
    int width;   // 0 when unloaded/invalid
    int height;  // 0 when unloaded/invalid
    unsigned short tiles[TILEMAP_MAX_HEIGHT][TILEMAP_MAX_WIDTH];     // ground art id
    unsigned short overlay[TILEMAP_MAX_HEIGHT][TILEMAP_MAX_WIDTH];   // art drawn over ground; 0 = none
    unsigned char collision[TILEMAP_MAX_HEIGHT][TILEMAP_MAX_WIDTH];  // 0 walkable, 1 solid
    int warpCount;
    Warp warps[TILEMAP_MAX_WARPS];
    int npcCount;
    Npc npcs[TILEMAP_MAX_NPCS];
    int itemCount;
    Item items[TILEMAP_MAX_ITEMS];
    int enemyCount;
    EnemySpawn enemies[TILEMAP_MAX_ENEMIES];
    AmbientKind ambient;
    int outdoors;  // 1: under the sky, so the weather shows here
} TileMap;

// Parse a map from a text file at path into *map. Returns 1 on success.
// On any failure (missing file, bad header, wrong dimensions, non-numeric or
// out-of-range cell, wrong row/column count, malformed OVERLAY, WARPS,
// NPCS, ITEMS, or ENEMIES section) returns 0 and zeroes *map (width = height = 0) rather than
// leaving a partially-populated map. Parsing is strict: numbers must be
// whole in-range ints (no trailing text, no overflow), each entry line must
// have exactly its field count, a line longer than the read buffer is
// rejected, and string fields that don't fit (destMap, dialogueFile, item
// name) are rejected rather than truncated. destMap and item names may not
// contain ';', since both are written into the save file.
// Tile and overlay cells are ids in [0, TILEMAP_MAX_TILE_ID]; what an id
// looks like is the renderer's business (see DecodeTileArt in game.h).
// An optional OVERLAY grid (same shape as TILES) may sit between COLLISION
// and WARPS; without it the overlay is all 0. An NPC line may carry a 4th
// field, its sprite id in [0, TILEMAP_MAX_TILE_ID]; without it sprite is 0.
// After the sprite, a 5th field may name the shop the NPC runs (non-empty,
// shorter than TILEMAP_MAX_SHOP_LEN); without it shop is "". The name isn't
// checked against the shop list here (see FindShop in economy.h).
// After ITEMS, an optional ENEMIES section ("ENEMIES", a count, then one
// "tileX,tileY,type" line each, type currently only "slime") may follow;
// maps that end after ITEMS have no enemies. Last, an optional AMBIENT
// section ("AMBIENT", then one of "butterflies", "fireflies" or "dust")
// names the map's ambience; without it ambient is AMBIENT_NONE. After
// that, an optional "OUTDOORS" line marks the map as under the sky (the
// weather shows there); without it outdoors is 0. Blank lines at the end are
// ignored, but any other trailing text (e.g. a misspelled marker) fails the
// load rather than silently dropping a room's enemies.
int LoadTileMap(TileMap *map, const char *path);

// Parses a map from an already-open stream, from its current position to
// its end, with the same format and guarantees as LoadTileMap (on failure
// the map is left empty). The caller owns and closes fp. LoadTileMap is a
// thin wrapper that opens the file; the fuzzer feeds this an in-memory
// stream so it never touches the disk.
int LoadTileMapFromStream(TileMap *map, FILE *fp);

// True if tile (tx,ty) is solid. Out-of-bounds coordinates are solid (a
// player can't walk off the edge of the map). A NULL map is solid.
int IsTileSolid(const TileMap *map, int tx, int ty);

// True if the world-space axis-aligned box overlaps any solid tile, given
// the pixel size of one tile. A NULL map, or a box with any non-finite
// (NaN/Inf) field, is treated as solid (fail closed).
int BoxCollidesTileMap(const TileMap *map, Rectangle box, float tileSize);

// Returns the warp triggered at tile (tx,ty), or NULL if there isn't one.
// The returned pointer aliases map->warps and is valid as long as map is.
// A NULL map returns NULL.
const Warp* FindWarpAt(const TileMap *map, int tx, int ty);

// Returns the item placed at tile (tx,ty), or NULL if there isn't one.
// The returned pointer aliases map->items and is valid as long as map is.
// A NULL map returns NULL.
const Item* FindItemAt(const TileMap *map, int tx, int ty);

#endif // TILEMAP_H
