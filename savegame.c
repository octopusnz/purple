/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: savegame.c
    Description: Save-game persistence (current room, spawn tile, collected
                 items)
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

void LoadSaveGame(SaveGame *save)
{
    if (!save) return;
    ClearSaveGame(save);

    char path[512];
    GetDataFilePath(path, sizeof(path), "save.txt");
    FILE *fp = fopen(path, "r");
    if (!fp) return;

    char line[SAVEGAME_LINE_BUFFER];
    char *f[3];

    // First line: mapPath;spawnTileX;spawnTileY. Any failure here means
    // "no save" -- *save stays zeroed rather than partially populated.
    SaveGame loaded;
    ClearSaveGame(&loaded);
    if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
        !SplitFields(line, ';', f, 3) ||
        !IsStorableField(f[0], sizeof(loaded.mapPath)) ||
        !CopyBoundedString(loaded.mapPath, sizeof(loaded.mapPath), f[0]) ||
        !ParseWholeInt(f[1], &loaded.spawnTileX) || loaded.spawnTileX < 0 ||
        !ParseWholeInt(f[2], &loaded.spawnTileY) || loaded.spawnTileY < 0) {
        fclose(fp);
        return;
    }

    // Remaining lines: itemId;name, one per collected item. Malformed (or
    // overlong) lines are skipped rather than aborting the whole load,
    // matching LoadLeaderboard's tolerance for a bad entry.
    int result;
    while ((result = ReadLine(fp, line, sizeof(line))) != READLINE_EOF &&
           loaded.itemCount < SAVEGAME_MAX_ITEMS) {
        if (result != READLINE_OK || !SplitFields(line, ';', f, 2)) continue;

        SavedItem item;
        if (!ParseWholeInt(f[0], &item.itemId) || item.itemId < 0) continue;
        // Same rule SaveSaveGame applies, so whatever loads can be saved
        // back unchanged (e.g. no stray mid-line '\r').
        if (!IsStorableField(f[1], sizeof(item.name))) continue;
        if (!CopyBoundedString(item.name, sizeof(item.name), f[1])) continue;
        loaded.items[loaded.itemCount++] = item;
    }

    fclose(fp);
    *save = loaded;
}

void SaveSaveGame(const SaveGame *save)
{
    if (!save) return;
    // Refuse to write a save that couldn't be read back correctly, rather
    // than replacing a good save file with a corrupt one.
    if (!IsStorableField(save->mapPath, sizeof(save->mapPath))) return;
    if (save->itemCount < 0 || save->itemCount > SAVEGAME_MAX_ITEMS) return;

    EnsureDataDirExists();
    char path[512];
    char tmpPath[520];
    GetDataFilePath(path, sizeof(path), "save.txt");
    FILE *fp = BeginAtomicWrite(path, tmpPath, sizeof(tmpPath));
    if (!fp) return;

    fprintf(fp, "%s;%d;%d\n", save->mapPath, save->spawnTileX, save->spawnTileY);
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
