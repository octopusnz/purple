/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: savegame.h
    Description: Save-game persistence (current room, spawn tile, collected
                 items)
========================================================================= */

#ifndef SAVEGAME_H
#define SAVEGAME_H

#define SAVEGAME_MAX_ITEMS 32
#define SAVEGAME_MAP_PATH_LEN 64
#define SAVEGAME_ITEM_NAME_LEN 32

typedef struct {
    int itemId;
    char name[SAVEGAME_ITEM_NAME_LEN];
} SavedItem;

typedef struct {
    char mapPath[SAVEGAME_MAP_PATH_LEN];  // empty string ("") if no save exists yet
    int spawnTileX;
    int spawnTileY;
    int itemCount;
    SavedItem items[SAVEGAME_MAX_ITEMS];
} SaveGame;

// Load the save from persistent storage. A missing file, or a malformed
// first line, leaves *save zeroed (mapPath[0] == '\0'), meaning "no save
// yet" -- callers fall back to default startup state. Malformed item lines
// after a valid first line are skipped, not fatal, the same tolerance
// LoadLeaderboard uses.
void LoadSaveGame(SaveGame *save);

// Save to persistent storage. Best-effort: ignores write errors, same as
// SaveLeaderboard.
void SaveSaveGame(const SaveGame *save);

// True if itemId is already recorded in *save.
int SaveGameHasItem(const SaveGame *save, int itemId);

// Record itemId/name as collected. No-op if itemId is already present or
// the save is already at SAVEGAME_MAX_ITEMS.
void AddSaveGameItem(SaveGame *save, int itemId, const char *name);

#endif // SAVEGAME_H
