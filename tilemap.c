/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: tilemap.c
    Description: Tile map parsing, tile/box collision queries, warp (room
                 transition) triggers, NPC placement, and item placement
========================================================================= */

#include "tilemap.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <math.h>

#define TILEMAP_LINE_BUFFER 512

static void ClearMap(TileMap *map)
{
    memset(map, 0, sizeof(*map));
}

// Strip a trailing \n and/or \r. Returns the trimmed length.
static size_t TrimLine(char *line)
{
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
    return len;
}

// Parse exactly `width` comma-separated integers in [0, maxValue] from line
// into out[0..width-1]. Rejects missing fields, non-numeric fields,
// out-of-range values, and any trailing garbage after the last field
// (which also rejects extra columns).
static int ParseRow(const char *line, int width, unsigned char *out, long maxValue)
{
    const char *p = line;
    for (int i = 0; i < width; ++i) {
        char *endptr = NULL;
        long value = strtol(p, &endptr, 10);
        if (endptr == p) return 0;
        if (value < 0 || value > maxValue) return 0;
        out[i] = (unsigned char)value;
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

// Parse "triggerX,triggerY,destMap,destTileX,destTileY" into *warp. Rejects
// missing/malformed fields, negative coordinates, and an empty destMap.
// Does not know about map dimensions -- LoadTileMap checks the trigger tile
// against width/height, the same layering ParseRow uses (value range here,
// grid bounds in the caller).
static int ParseWarpLine(const char *line, Warp *warp)
{
    int tx, ty, dx, dy;
    char destMap[TILEMAP_MAX_PATH_LEN];
    // 63 = TILEMAP_MAX_PATH_LEN - 1, leaving room for the null terminator.
    int n = sscanf(line, "%d,%d,%63[^,],%d,%d", &tx, &ty, destMap, &dx, &dy);
    if (n != 5) return 0;
    if (tx < 0 || ty < 0 || dx < 0 || dy < 0) return 0;
    if (destMap[0] == '\0') return 0;

    warp->triggerX = tx;
    warp->triggerY = ty;
    warp->destTileX = dx;
    warp->destTileY = dy;
    snprintf(warp->destMap, sizeof(warp->destMap), "%s", destMap);
    return 1;
}

// Parse "tileX,tileY,dialogueFile" into *npc. Rejects missing/malformed
// fields, negative coordinates, and an empty dialogueFile. Does not know
// about map dimensions -- LoadTileMap checks the tile against width/height,
// the same layering ParseWarpLine uses for its trigger tile.
static int ParseNpcLine(const char *line, Npc *npc)
{
    int tx, ty;
    char dialogueFile[TILEMAP_MAX_PATH_LEN];
    // 63 = TILEMAP_MAX_PATH_LEN - 1, leaving room for the null terminator.
    int n = sscanf(line, "%d,%d,%63[^,]", &tx, &ty, dialogueFile);
    if (n != 3) return 0;
    if (tx < 0 || ty < 0) return 0;
    if (dialogueFile[0] == '\0') return 0;

    npc->tileX = tx;
    npc->tileY = ty;
    snprintf(npc->dialogueFile, sizeof(npc->dialogueFile), "%s", dialogueFile);
    return 1;
}

// Parse "tileX,tileY,itemId,itemName" into *item. Rejects missing/malformed
// fields, negative coordinates/itemId, and an empty itemName. Does not know
// about map dimensions -- LoadTileMap checks the tile against width/height,
// the same layering ParseWarpLine/ParseNpcLine use for their own tiles.
static int ParseItemLine(const char *line, Item *item)
{
    int tx, ty, id;
    char name[TILEMAP_MAX_ITEM_NAME_LEN];
    // 31 = TILEMAP_MAX_ITEM_NAME_LEN - 1, leaving room for the null terminator.
    int n = sscanf(line, "%d,%d,%d,%31[^,]", &tx, &ty, &id, name);
    if (n != 4) return 0;
    if (tx < 0 || ty < 0 || id < 0) return 0;
    if (name[0] == '\0') return 0;

    item->tileX = tx;
    item->tileY = ty;
    item->itemId = id;
    snprintf(item->name, sizeof(item->name), "%s", name);
    return 1;
}

static int ReadLine(FILE *fp, char *line, size_t size)
{
    if (!fgets(line, (int)size, fp)) return 0;
    TrimLine(line);
    return 1;
}

static int ReadMarker(FILE *fp, char *line, size_t size, const char *marker)
{
    if (!ReadLine(fp, line, size)) return 0;
    return strcmp(line, marker) == 0;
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

    if (!ReadLine(fp, line, sizeof(line)) || sscanf(line, "WIDTH %d", &width) != 1 ||
        width <= 0 || width > TILEMAP_MAX_WIDTH) {
        fclose(fp);
        return 0;
    }

    if (!ReadLine(fp, line, sizeof(line)) || sscanf(line, "HEIGHT %d", &height) != 1 ||
        height <= 0 || height > TILEMAP_MAX_HEIGHT) {
        fclose(fp);
        return 0;
    }

    if (!ReadMarker(fp, line, sizeof(line), "TILES")) {
        fclose(fp);
        return 0;
    }
    for (int row = 0; row < height; ++row) {
        if (!ReadLine(fp, line, sizeof(line)) ||
            !ParseRow(line, width, map->tiles[row], 255)) {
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
        if (!ReadLine(fp, line, sizeof(line)) ||
            !ParseRow(line, width, map->collision[row], 1)) {
            fclose(fp);
            ClearMap(map);
            return 0;
        }
    }

    if (!ReadMarker(fp, line, sizeof(line), "WARPS")) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    int warpCount = 0;
    if (!ReadLine(fp, line, sizeof(line)) || sscanf(line, "%d", &warpCount) != 1 ||
        warpCount < 0 || warpCount > TILEMAP_MAX_WARPS) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < warpCount; ++i) {
        Warp warp;
        if (!ReadLine(fp, line, sizeof(line)) || !ParseWarpLine(line, &warp)) {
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
    if (!ReadLine(fp, line, sizeof(line)) || sscanf(line, "%d", &npcCount) != 1 ||
        npcCount < 0 || npcCount > TILEMAP_MAX_NPCS) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < npcCount; ++i) {
        Npc npc;
        if (!ReadLine(fp, line, sizeof(line)) || !ParseNpcLine(line, &npc)) {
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
    if (!ReadLine(fp, line, sizeof(line)) || sscanf(line, "%d", &itemCount) != 1 ||
        itemCount < 0 || itemCount > TILEMAP_MAX_ITEMS) {
        fclose(fp);
        ClearMap(map);
        return 0;
    }
    for (int i = 0; i < itemCount; ++i) {
        Item item;
        if (!ReadLine(fp, line, sizeof(line)) || !ParseItemLine(line, &item)) {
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

    fclose(fp);
    map->width = width;
    map->height = height;
    map->warpCount = warpCount;
    map->npcCount = npcCount;
    map->itemCount = itemCount;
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
