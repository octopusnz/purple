/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: savegame.c
    Description: Save-game persistence (current room, spawn tile, gold,
                 potions, collected items)
========================================================================= */

#include "savegame.h"
#include "fileio.h"
#include <stdio.h>
#include <string.h>

#define SAVEGAME_LINE_BUFFER 256

static void ClearSaveGame(SaveGame *save)
{
    memset(save, 0, sizeof(*save));
}

// A string field is storable if it fits its buffer (no silent truncation),
// is non-empty, and contains neither the ';' field delimiter nor a line
// break -- any of those would corrupt the line-based save format.
static int IsStorableField(const char *s, size_t bufferSize)
{
    if (!s) return 0;
    size_t len = strlen(s);
    if (len == 0 || len >= bufferSize) return 0;
    return strpbrk(s, ";\r\n") == NULL;
}

static int IsInRange(int value, int max)
{
    return value >= 0 && value <= max;
}

static int CountFields(const char *line, char delim)
{
    int fields = 1;
    for (const char *p = line; *p; ++p) fields += (*p == delim);
    return fields;
}

void LoadSaveGameFromStream(SaveGame *save, FILE *fp)
{
    if (!save) return;
    ClearSaveGame(save);
    if (!fp) return;

    char line[SAVEGAME_LINE_BUFFER];
    char *f[5];

    // First line: mapPath;spawnTileX;spawnTileY[;gold;potions]. Any failure
    // here means "no save" -- *save stays zeroed rather than partially
    // populated.
    SaveGame loaded;
    ClearSaveGame(&loaded);
    int ok = ReadLine(fp, line, sizeof(line)) == READLINE_OK;
    int fieldCount = ok ? CountFields(line, ';') : 0;
    ok = ok && (fieldCount == 3 || fieldCount == 5) &&
         SplitFields(line, ';', f, fieldCount) &&
         IsStorableField(f[0], sizeof(loaded.mapPath)) &&
         CopyBoundedString(loaded.mapPath, sizeof(loaded.mapPath), f[0]) &&
         ParseWholeInt(f[1], &loaded.spawnTileX) && loaded.spawnTileX >= 0 &&
         ParseWholeInt(f[2], &loaded.spawnTileY) && loaded.spawnTileY >= 0;
    if (ok && fieldCount == 5) {
        ok = ParseWholeInt(f[3], &loaded.gold) && IsInRange(loaded.gold, SAVEGAME_MAX_GOLD) &&
             ParseWholeInt(f[4], &loaded.potions) &&
             IsInRange(loaded.potions, SAVEGAME_MAX_POTIONS);
    }
    if (!ok) return;

    // Remaining lines: itemId;name, one per collected item. Malformed (or
    // overlong) lines are skipped rather than aborting the whole load.
    int result;
    while ((result = ReadLine(fp, line, sizeof(line))) != READLINE_EOF &&
           loaded.itemCount < SAVEGAME_MAX_ITEMS) {
        if (result != READLINE_OK || !SplitFields(line, ';', f, 2)) continue;

        SavedItem item = {0};
        if (!ParseWholeInt(f[0], &item.itemId) || item.itemId < 0) continue;
        // Same rule SaveSaveGame applies, so whatever loads can be saved
        // back unchanged (e.g. no stray mid-line '\r').
        if (!IsStorableField(f[1], sizeof(item.name))) continue;
        if (!CopyBoundedString(item.name, sizeof(item.name), f[1])) continue;
        loaded.items[loaded.itemCount++] = item;
    }

    *save = loaded;
}

void LoadSaveGame(SaveGame *save)
{
    if (!save) return;
    ClearSaveGame(save);

    char path[512];
    GetDataFilePath(path, sizeof(path), "save.txt");
    FILE *fp = fopen(path, "r");
    if (!fp) return;
    LoadSaveGameFromStream(save, fp);
    fclose(fp);
}

void SaveSaveGame(const SaveGame *save)
{
    if (!save) return;
    // Refuse to write a save that couldn't be read back correctly, rather
    // than replacing a good save file with a corrupt one.
    if (!IsStorableField(save->mapPath, sizeof(save->mapPath))) return;
    if (save->itemCount < 0 || save->itemCount > SAVEGAME_MAX_ITEMS) return;
    if (!IsInRange(save->gold, SAVEGAME_MAX_GOLD)) return;
    if (!IsInRange(save->potions, SAVEGAME_MAX_POTIONS)) return;

    EnsureDataDirExists();
    char path[512];
    char tmpPath[520];
    GetDataFilePath(path, sizeof(path), "save.txt");
    FILE *fp = BeginAtomicWrite(path, tmpPath, sizeof(tmpPath));
    if (!fp) return;

    fprintf(fp, "%s;%d;%d;%d;%d\n", save->mapPath, save->spawnTileX, save->spawnTileY,
            save->gold, save->potions);
    for (int i = 0; i < save->itemCount; ++i) {
        const SavedItem *item = &save->items[i];
        // AddSaveGameItem never stores an unstorable name, but a caller can
        // still fill items[] directly; skip rather than corrupt the file.
        if (!IsStorableField(item->name, sizeof(item->name))) continue;
        fprintf(fp, "%d;%s\n", item->itemId, item->name);
    }
    (void)CommitAtomicWrite(fp, tmpPath, path);
}

int SaveGameHasItem(const SaveGame *save, int itemId)
{
    if (!save) return 0;
    for (int i = 0; i < save->itemCount; ++i) {
        if (save->items[i].itemId == itemId) return 1;
    }
    return 0;
}

int AddSaveGameItem(SaveGame *save, int itemId, const char *name)
{
    if (!save || !name) return 0;
    if (itemId < 0) return 0;
    if (!IsStorableField(name, sizeof(save->items[0].name))) return 0;
    if (SaveGameHasItem(save, itemId)) return 0;
    if (save->itemCount >= SAVEGAME_MAX_ITEMS) return 0;

    SavedItem *item = &save->items[save->itemCount++];
    item->itemId = itemId;
    memcpy(item->name, name, strlen(name) + 1);
    return 1;
}
