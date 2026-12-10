/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: tilemap.c
    Description: Tile map parsing, tile/box collision queries, warp (room
                 transition) triggers, NPC placement, item placement, and
                 enemy spawn placement
========================================================================= */

#include "tilemap.h"
#include "fileio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TILEMAP_LINE_BUFFER 512

static void ClearMap(TileMap *map)
{
    memset(map, 0, sizeof(*map));
}

// Parse exactly `width` comma-separated integers in [0, maxValue] from line
// into out[0..width-1]. On failure, cells before the bad one may already
// have been written. Rejects missing fields, non-numeric fields,
// out-of-range values, and any trailing garbage after the last field
// (which also rejects extra columns).
static int ParseRow(const char *line, int width, unsigned short *out, long maxValue)
{
    const char *p = line;
    for (int i = 0; i < width; ++i) {
        // strtol alone would also accept a leading '+' or newline; require
        // an optional '-' then a digit (after spaces/tabs) like ParseWholeInt.
        while (*p == ' ' || *p == '\t') ++p;
        const char *digits = (*p == '-') ? p + 1 : p;
        if (*digits < '0' || *digits > '9') return 0;

        char *endptr = NULL;
        long value = strtol(p, &endptr, 10);
        if (value < 0 || value > maxValue) return 0;
        out[i] = (unsigned short)value;
        p = endptr;

        while (*p == ' ' || *p == '\t') ++p;
        if (i < width - 1) {
            if (*p != ',') return 0;
            ++p;
        } else {
            if (*p != '\0') return 0;
        }
    }
    return 1;
}

// ParseRow into a byte grid row (collision), via a 16-bit scratch row.
static int ParseRowBytes(const char *line, int width, unsigned char *out, long maxValue)
{
    unsigned short cells[TILEMAP_MAX_WIDTH];
    if (maxValue > 255 || width > TILEMAP_MAX_WIDTH) return 0;
    if (!ParseRow(line, width, cells, maxValue)) return 0;
    for (int i = 0; i < width; ++i) out[i] = (unsigned char)cells[i];
    return 1;
}

// Parse a non-negative coordinate/id field.
static int ParseNonNegative(const char *field, int *out)
{
    int value = 0;
    if (!ParseWholeInt(field, &value) || value < 0) return 0;
    *out = value;
    return 1;
}

// String fields written into the save file (warp destinations become the
// save's mapPath; item names are saved verbatim) must not contain the save
// format's ';' delimiter, or they'd be cut short on the next load.
static int IsSaveSafe(const char *s)
{
    return strchr(s, ';') == NULL;
}

// Parse "triggerX,triggerY,destMap,destTileX,destTileY" into *warp. Rejects
// a wrong field count, malformed/negative numbers, and an empty, oversized
// (never silently truncated), or ';'-containing destMap. Does not know
// about map dimensions -- LoadTileMap checks the trigger tile against
// width/height, the same layering ParseRow uses (value range here, grid
// bounds in the caller).
static int ParseWarpLine(char *line, Warp *warp)
{
    char *f[5];
    Warp w;
    if (!SplitFields(line, ',', f, 5)) return 0;
    if (!ParseNonNegative(f[0], &w.triggerX) || !ParseNonNegative(f[1], &w.triggerY) ||
        !ParseNonNegative(f[3], &w.destTileX) || !ParseNonNegative(f[4], &w.destTileY)) {
        return 0;
    }
    if (!CopyBoundedString(w.destMap, sizeof(w.destMap), f[2]) || !IsSaveSafe(w.destMap)) {
        return 0;
    }
    *warp = w;
    return 1;
}

// Parse "tileX,tileY,dialogueFile[,sprite[,shop]]" into *npc. Rejects a
// wrong field count, malformed/negative coordinates, an empty or oversized
// dialogueFile, a sprite id outside [0, TILEMAP_MAX_TILE_ID], and an empty
// or oversized shop name. Grid bounds are checked by LoadTileMap, as for
// warps.
static int ParseNpcLine(char *line, Npc *npc)
{
    char *f[5];
    Npc n;
    int fields = 1;
    for (const char *p = line; *p; ++p) fields += (*p == ',');
    if (fields < 3 || fields > 5) return 0;
    if (!SplitFields(line, ',', f, fields)) return 0;
    if (!ParseNonNegative(f[0], &n.tileX) || !ParseNonNegative(f[1], &n.tileY)) return 0;
    if (!CopyBoundedString(n.dialogueFile, sizeof(n.dialogueFile), f[2])) return 0;
    n.sprite = 0;
    if (fields >= 4 &&
        (!ParseNonNegative(f[3], &n.sprite) || n.sprite > TILEMAP_MAX_TILE_ID)) {
        return 0;
    }
    n.shop[0] = '\0';
    if (fields == 5 && !CopyBoundedString(n.shop, sizeof(n.shop), f[4])) return 0;
    *npc = n;
    return 1;
}

// Parse "tileX,tileY,itemId,itemName" into *item. Rejects a wrong field
// count, malformed/negative numbers, and an empty, oversized (never
// silently truncated), or ';'-containing name. Grid bounds are checked by
// LoadTileMap, as for warps.
static int ParseItemLine(char *line, Item *item)
{
    char *f[4];
    Item it;
    if (!SplitFields(line, ',', f, 4)) return 0;
    if (!ParseNonNegative(f[0], &it.tileX) || !ParseNonNegative(f[1], &it.tileY) ||
        !ParseNonNegative(f[2], &it.itemId)) {
        return 0;
    }
    if (!CopyBoundedString(it.name, sizeof(it.name), f[3]) || !IsSaveSafe(it.name)) return 0;
    *item = it;
    return 1;
}

// Parse "tileX,tileY,type" into *enemy (type currently only "slime").
static int ParseEnemyLine(char *line, EnemySpawn *enemy)
{
    char *f[3];
    EnemySpawn e;
    if (!SplitFields(line, ',', f, 3)) return 0;
    if (!ParseNonNegative(f[0], &e.tileX) || !ParseNonNegative(f[1], &e.tileY)) return 0;
    if (strcmp(f[2], "slime") == 0) {
        e.type = ENEMY_SLIME;
    } else {
        return 0;
    }
    *enemy = e;
    return 1;
}

// Like ReadLine, but skips empty lines. Used only at the end of the file,
// where trailing blank lines are harmless.
static int ReadLineSkippingBlank(FILE *fp, char *line, size_t size)
{
    int result;
    do {
        result = ReadLine(fp, line, size);
    } while (result == READLINE_OK && line[0] == '\0');
    return result;
}

// An AMBIENT section's kind, by name.
static int ParseAmbient(const char *line, AmbientKind *out)
{
    if (strcmp(line, "butterflies") == 0) *out = AMBIENT_BUTTERFLIES;
    else if (strcmp(line, "fireflies") == 0) *out = AMBIENT_FIREFLIES;
    else if (strcmp(line, "dust") == 0) *out = AMBIENT_DUST;
    else return 0;
    return 1;
}

// Read a section's entry-count line as a whole int in [0, max].
static int ReadCount(FILE *fp, char *line, size_t size, int max, int *out)
{
    int count = 0;
    if (ReadLine(fp, line, size) != READLINE_OK) return 0;
    if (!ParseWholeInt(line, &count) || count < 0 || count > max) return 0;
    *out = count;
    return 1;
}

int LoadTileMap(TileMap *map, const char *path)
{
    if (!map) return 0;
    ClearMap(map);
    if (!path) return 0;

    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    char line[TILEMAP_LINE_BUFFER];
    int width = 0;
    int height = 0;

    if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
        !ParseKeyedInt(line, "WIDTH", &width) ||
        width <= 0 || width > TILEMAP_MAX_WIDTH) {
        fclose(fp);
        return 0;
    }

    if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
        !ParseKeyedInt(line, "HEIGHT", &height) ||
        height <= 0 || height > TILEMAP_MAX_HEIGHT) {
        fclose(fp);
        return 0;
    }

    if (!ReadMarker(fp, line, sizeof(line), "TILES")) {
        fclose(fp);
        return 0;
    }
    for (int row = 0; row < height; ++row) {
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
            !ParseRow(line, width, map->tiles[row], TILEMAP_MAX_TILE_ID)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
    }

    if (!ReadMarker(fp, line, sizeof(line), "COLLISION")) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int row = 0; row < height; ++row) {
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
            !ParseRowBytes(line, width, map->collision[row], 1)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
    }

    // Optional OVERLAY grid, then the WARPS marker either way.
    if (ReadLine(fp, line, sizeof(line)) != READLINE_OK) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    if (strcmp(line, "OVERLAY") == 0) {
        for (int row = 0; row < height; ++row) {
            if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
                !ParseRow(line, width, map->overlay[row], TILEMAP_MAX_TILE_ID)) {
                fclose(fp);
                ClearMap(map);
                return 0;
            }
        }
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
    }
    if (strcmp(line, "WARPS") != 0) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    int warpCount = 0;
    if (!ReadCount(fp, line, sizeof(line), TILEMAP_MAX_WARPS, &warpCount)) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < warpCount; ++i) {
        Warp warp;
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK || !ParseWarpLine(line, &warp)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        // ParseWarpLine already rejected negative coordinates; only the
        // upper bound against this map's grid needs checking here.
        if (warp.triggerX >= width || warp.triggerY >= height) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        map->warps[i] = warp;
    }

    if (!ReadMarker(fp, line, sizeof(line), "NPCS")) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    int npcCount = 0;
    if (!ReadCount(fp, line, sizeof(line), TILEMAP_MAX_NPCS, &npcCount)) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < npcCount; ++i) {
        Npc npc;
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK || !ParseNpcLine(line, &npc)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        // ParseNpcLine already rejected negative coordinates; only the
        // upper bound against this map's grid needs checking here.
        if (npc.tileX >= width || npc.tileY >= height) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        map->npcs[i] = npc;
    }

    if (!ReadMarker(fp, line, sizeof(line), "ITEMS")) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    int itemCount = 0;
    if (!ReadCount(fp, line, sizeof(line), TILEMAP_MAX_ITEMS, &itemCount)) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < itemCount; ++i) {
        Item item;
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK || !ParseItemLine(line, &item)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        // ParseItemLine already rejected negative coordinates; only the
        // upper bound against this map's grid needs checking here.
        if (item.tileX >= width || item.tileY >= height) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        map->items[i] = item;
    }

    // Optional ENEMIES section: maps written before combat existed simply
    // end after ITEMS.
    int enemyCount = 0;
    int result = ReadLineSkippingBlank(fp, line, sizeof(line));
    if (result == READLINE_OK && strcmp(line, "ENEMIES") == 0) {
        if (!ReadCount(fp, line, sizeof(line), TILEMAP_MAX_ENEMIES, &enemyCount)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        for (int i = 0; i < enemyCount; ++i) {
            EnemySpawn enemy;
            if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
                !ParseEnemyLine(line, &enemy) ||
                enemy.tileX >= width || enemy.tileY >= height) {
                fclose(fp);
                ClearMap(map);
                return 0;
            }
            map->enemies[i] = enemy;
        }
        result = ReadLineSkippingBlank(fp, line, sizeof(line));
    }
    // Optional AMBIENT section, after ENEMIES (if any).
    AmbientKind ambient = AMBIENT_NONE;
    if (result == READLINE_OK && strcmp(line, "AMBIENT") == 0) {
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK || !ParseAmbient(line, &ambient)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
        result = ReadLineSkippingBlank(fp, line, sizeof(line));
    }
    // Optional OUTDOORS marker, last of all.
    int outdoors = 0;
    if (result == READLINE_OK && strcmp(line, "OUTDOORS") == 0) {
        outdoors = 1;
        result = ReadLineSkippingBlank(fp, line, sizeof(line));
    }
    // Nothing but blank lines may follow the last section.
    if (result != READLINE_EOF) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }

    fclose(fp);
    map->width = width;
    map->height = height;
    map->warpCount = warpCount;
    map->npcCount = npcCount;
    map->itemCount = itemCount;
    map->enemyCount = enemyCount;
    map->ambient = ambient;
    map->outdoors = outdoors;
    return 1;
}

int IsTileSolid(const TileMap *map, int tx, int ty)
{
    if (!map) return 1;
    if (tx < 0 || ty < 0 || tx >= map->width || ty >= map->height) return 1;
    return map->collision[ty][tx] != 0;
}

// Index of the last tile a [start, end) span overlaps. The span's far edge is
// exclusive, so an edge landing exactly on a tile boundary does not count as
// overlapping the next tile (a box flush against a wall isn't inside it).
// A zero-width span covers only its first tile. Computed exactly rather than
// by nudging `end` by a small epsilon, which float rounding swallows at
// ordinary world coordinates (e.g. 256.0f - 0.000001f == 256.0f).
static int LastCoveredTile(float start, float end, float tileSize, int firstTile)
{
    if (end <= start) return firstTile;
    int last = (int)floorf(end / tileSize);
    if ((float)last * tileSize >= end) last--;
    return (last < firstTile) ? firstTile : last;
}

int BoxCollidesTileMap(const TileMap *map, Rectangle box, float tileSize)
{
    if (!map) return 1;
    if (!isfinite(box.x) || !isfinite(box.y) || !isfinite(box.width) ||
        !isfinite(box.height) || !isfinite(tileSize)) {
        return 1;
    }
    if (tileSize <= 0.0f) return 1;
    if (box.width < 0.0f || box.height < 0.0f) return 1;

    float mapRight = (float)map->width * tileSize;
    float mapBottom = (float)map->height * tileSize;
    if (!isfinite(mapRight) || !isfinite(mapBottom)) return 1;

    float right = box.x + box.width;
    float bottom = box.y + box.height;
    if (!isfinite(right) || !isfinite(bottom)) return 1;

    // A box that touches outside the map is treated as colliding: every
    // out-of-bounds tile is solid per IsTileSolid, so this is just the fast
    // path for it (and it keeps the tile-range loop below bounded).
    if (box.x < 0.0f || box.y < 0.0f || right > mapRight || bottom > mapBottom) {
        return 1;
    }

    int txMin = (int)(box.x / tileSize);
    int tyMin = (int)(box.y / tileSize);
    int txMax = LastCoveredTile(box.x, right, tileSize, txMin);
    int tyMax = LastCoveredTile(box.y, bottom, tileSize, tyMin);

    for (int ty = tyMin; ty <= tyMax; ++ty) {
        for (int tx = txMin; tx <= txMax; ++tx) {
            if (IsTileSolid(map, tx, ty)) return 1;
        }
    }
    return 0;
}

const Warp* FindWarpAt(const TileMap *map, int tx, int ty)
{
    if (!map) return NULL;
    for (int i = 0; i < map->warpCount; ++i) {
        if (map->warps[i].triggerX == tx && map->warps[i].triggerY == ty) {
            return &map->warps[i];
        }
    }
    return NULL;
}

const Npc* FindNpcAt(const TileMap *map, int tx, int ty)
{
    if (!map) return NULL;
    for (int i = 0; i < map->npcCount; ++i) {
        if (map->npcs[i].tileX == tx && map->npcs[i].tileY == ty) {
            return &map->npcs[i];
        }
    }
    return NULL;
}

const Item* FindItemAt(const TileMap *map, int tx, int ty)
{
    if (!map) return NULL;
    for (int i = 0; i < map->itemCount; ++i) {
        if (map->items[i].tileX == tx && map->items[i].tileY == ty) {
            return &map->items[i];
        }
    }
    return NULL;
}
