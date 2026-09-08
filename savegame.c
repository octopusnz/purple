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
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <sys/types.h>

static const char *GetSaveGameDir(void)
{
    static char dir[512];
    const char *home = getenv("HOME");
    if (home && home[0] != '\0') {
        snprintf(dir, sizeof(dir), "%s/.purple", home);
    } else {
        // Fallback to current directory
        snprintf(dir, sizeof(dir), ".");
    }
    return dir;
}

static const char *GetSaveGamePath(void)
{
    static char path[512];
    const char *dir = GetSaveGameDir();
    if (strcmp(dir, ".") == 0) {
        snprintf(path, sizeof(path), "save.txt");
    } else {
        snprintf(path, sizeof(path), "%s/save.txt", dir);
    }
    return path;
}

static void EnsureDirExists(void)
{
    const char *dir = GetSaveGameDir();
    struct stat st;
    if (stat(dir, &st) == 0 && S_ISDIR(st.st_mode)) return;
    // Try to create; ignore errors
    (void)mkdir(dir, 0700);
}

static void ClearSaveGame(SaveGame *save)
{
    memset(save, 0, sizeof(*save));
}

// Strip a trailing \n and/or \r.
static void TrimLine(char *line)
{
    size_t len = strlen(line);
    while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
        line[--len] = '\0';
    }
}

void LoadSaveGame(SaveGame *save)
{
    if (!save) return;
    ClearSaveGame(save);

    const char *path = GetSaveGamePath();
    FILE *fp = fopen(path, "r");
    if (!fp) return;

    char line[256];

    // First line: mapPath;spawnTileX;spawnTileY. Any failure here means
    // "no save" -- *save stays zeroed rather than partially populated.
    if (!fgets(line, sizeof(line), fp)) {
        fclose(fp);
        return;
    }
    TrimLine(line);

    char mapPath[SAVEGAME_MAP_PATH_LEN];
    int spawnX = 0;
    int spawnY = 0;
    // 63 = SAVEGAME_MAP_PATH_LEN - 1, leaving room for the null terminator.
    if (sscanf(line, "%63[^;];%d;%d", mapPath, &spawnX, &spawnY) != 3 ||
        mapPath[0] == '\0' || spawnX < 0 || spawnY < 0) {
        fclose(fp);
        return;
    }
    snprintf(save->mapPath, sizeof(save->mapPath), "%s", mapPath);
    save->spawnTileX = spawnX;
    save->spawnTileY = spawnY;

    // Remaining lines: itemId;name, one per collected item. Malformed lines
    // are skipped rather than aborting the whole load, matching
    // LoadLeaderboard's tolerance for a bad entry.
    while (fgets(line, sizeof(line), fp) && save->itemCount < SAVEGAME_MAX_ITEMS) {
        TrimLine(line);

        int itemId = 0;
        char name[SAVEGAME_ITEM_NAME_LEN];
        // 31 = SAVEGAME_ITEM_NAME_LEN - 1, leaving room for the null terminator.
        if (sscanf(line, "%d;%31[^;]", &itemId, name) != 2) continue;
        if (itemId < 0 || name[0] == '\0') continue;

        SavedItem *item = &save->items[save->itemCount++];
        item->itemId = itemId;
        snprintf(item->name, sizeof(item->name), "%s", name);
    }

    fclose(fp);
}

void SaveSaveGame(const SaveGame *save)
{
    if (!save) return;
    EnsureDirExists();
    const char *path = GetSaveGamePath();
    FILE *fp = fopen(path, "w");
    if (!fp) return;

    fprintf(fp, "%s;%d;%d\n", save->mapPath, save->spawnTileX, save->spawnTileY);
    for (int i = 0; i < save->itemCount; ++i) {
        fprintf(fp, "%d;%s\n", save->items[i].itemId, save->items[i].name);
    }
    fclose(fp);
}

int SaveGameHasItem(const SaveGame *save, int itemId)
{
    if (!save) return 0;
    for (int i = 0; i < save->itemCount; ++i) {
        if (save->items[i].itemId == itemId) return 1;
    }
    return 0;
}

void AddSaveGameItem(SaveGame *save, int itemId, const char *name)
{
    if (!save || !name) return;
    if (SaveGameHasItem(save, itemId)) return;
    if (save->itemCount >= SAVEGAME_MAX_ITEMS) return;

    SavedItem *item = &save->items[save->itemCount++];
    item->itemId = itemId;
    snprintf(item->name, sizeof(item->name), "%s", name);
}
