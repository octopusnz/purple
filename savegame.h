/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: savegame.h
    Description: Save-game persistence (current room, spawn tile, gold,
                 potions, collected items)
========================================================================= */

#ifndef SAVEGAME_H
#define SAVEGAME_H

#include <stdio.h>

#define SAVEGAME_MAX_ITEMS 32
#define SAVEGAME_MAP_PATH_LEN 64
#define SAVEGAME_ITEM_NAME_LEN 32
#define SAVEGAME_MAX_GOLD 9999
#define SAVEGAME_MAX_POTIONS 5

typedef struct {
    int itemId;
    char name[SAVEGAME_ITEM_NAME_LEN];
} SavedItem;

typedef struct {
    char mapPath[SAVEGAME_MAP_PATH_LEN];  // empty string ("") if no save exists yet
    int spawnTileX;
    int spawnTileY;
    int gold;     // in [0, SAVEGAME_MAX_GOLD]
    int potions;  // in [0, SAVEGAME_MAX_POTIONS]
    int itemCount;
    SavedItem items[SAVEGAME_MAX_ITEMS];
} SaveGame;

// Load the save from persistent storage. The first line is
// "mapPath;spawnTileX;spawnTileY;gold;potions" (saves written before gold
// existed end after spawnTileY, and load with no gold or potions). A
// missing file, or a malformed first line (including gold or potions out
// of range), leaves *save zeroed (mapPath[0] == '\0'), meaning "no save
// yet" -- callers fall back to default startup state. Malformed item lines
// after a valid first line are skipped, not fatal.
void LoadSaveGame(SaveGame *save);

// LoadSaveGame's parse, read from an already-open stream from its current
// position to end of file. The stream is left open (the caller closes it).
// A NULL fp leaves *save zeroed, like a missing file.
void LoadSaveGameFromStream(SaveGame *save, FILE *fp);

// Save to persistent storage. The file is replaced atomically (written to a
// temp file, then renamed), so a crash or full disk mid-save leaves the
// previous save intact. Best-effort: write errors are otherwise ignored. A
// save whose mapPath is empty, oversized, or contains ';' or a line break,
// or whose gold or potions are out of range, isn't written at all (it
// couldn't be loaded back); unstorable item names are skipped.
void SaveSaveGame(const SaveGame *save);

// True if itemId is already recorded in *save.
int SaveGameHasItem(const SaveGame *save, int itemId);

// Record itemId/name as collected. Returns 1 if added; 0 (no-op) if itemId
// is negative or already present, the save is already at
// SAVEGAME_MAX_ITEMS, or name is empty, too long for SavedItem.name (never
// silently truncated), or contains ';' or a line break.
int AddSaveGameItem(SaveGame *save, int itemId, const char *name);

#endif // SAVEGAME_H
