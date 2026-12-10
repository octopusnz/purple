/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_savegame_load.c
    Description: Coverage-guided fuzz testing for save-game parsing
                 (LoadSaveGame's)

    Exercises the line-based save-game parser in savegame.c with arbitrary
    byte sequences, read straight from memory (fuzz_memstream.h; where the
    save file lives is the unit tests' job, not the parser's):
      - Malformed first line (missing/extra fields, no semicolons, negative
        spawn coordinates)
      - Malformed item lines (missing fields, negative itemId) -- these must
        be skipped, not fatal, once the first line is valid
      - Lines longer than the parser's 256-byte fgets buffer (truncation path)
      - Binary content and embedded null bytes
      - More than SAVEGAME_MAX_ITEMS item lines (overflow guard)

    Invariants asserted after each parse:
      1. save.itemCount is within [0, SAVEGAME_MAX_ITEMS]
      2. If save.mapPath[0] == '\0' (no save / failed first line), itemCount
         is also 0 -- a save is never "itemsonly" with no map/spawn
      3. Every stored item name is a null-terminated string within its
         buffer
      4. save.mapPath is a null-terminated string within its buffer
      5. Everything loaded can be saved back unchanged, including gold in
         [0, SAVEGAME_MAX_GOLD] and potions in [0, SAVEGAME_MAX_POTIONS]
         (both 0 when there's no save)
========================================================================= */

/* Required for fmemopen (POSIX.1-2008) */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "../savegame.h"
#include "fuzz_memstream.h"

static void CheckInvariants(const SaveGame *save)
{
    /* ----- Invariant 1: itemCount must not exceed the maximum ----- */
    if (save->itemCount < 0 || save->itemCount > SAVEGAME_MAX_ITEMS) __builtin_trap();

    /* ----- Invariant 2: no map means no items ----- */
    if (save->mapPath[0] == '\0' && save->itemCount != 0) __builtin_trap();

    /* ----- Invariant 3: every item name is bounded and null-terminated ----- */
    for (int i = 0; i < save->itemCount; ++i) {
        if (strlen(save->items[i].name) >= SAVEGAME_ITEM_NAME_LEN) __builtin_trap();
    }

    /* ----- Invariant 4: mapPath is bounded and null-terminated ----- */
    if (strlen(save->mapPath) >= SAVEGAME_MAP_PATH_LEN) __builtin_trap();

    /* ----- Invariant 5: everything loaded can be saved back unchanged:
     * non-empty, no ';' delimiter or line breaks, no negative values ----- */
    if (strpbrk(save->mapPath, ";\r\n")) __builtin_trap();
    if (save->spawnTileX < 0 || save->spawnTileY < 0) __builtin_trap();
    if (save->gold < 0 || save->gold > SAVEGAME_MAX_GOLD) __builtin_trap();
    if (save->potions < 0 || save->potions > SAVEGAME_MAX_POTIONS) __builtin_trap();
    if (save->mapPath[0] == '\0' && (save->gold != 0 || save->potions != 0)) __builtin_trap();
    for (int i = 0; i < save->itemCount; ++i) {
        const char *name = save->items[i].name;
        if (name[0] == '\0' || strpbrk(name, ";\r\n")) __builtin_trap();
        if (save->items[i].itemId < 0) __builtin_trap();
    }
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    FILE *fp = OpenBytes(data, size);
    if (!fp) return 0;
    SaveGame save = {0};
    LoadSaveGameFromStream(&save, fp);
    fclose(fp);
    CheckInvariants(&save);

    /* ----- NULL safety: no crash, and no stream means no save ----- */
    LoadSaveGameFromStream(NULL, NULL);
    LoadSaveGameFromStream(&save, NULL);
    if (save.mapPath[0] != '\0' || save.itemCount != 0) __builtin_trap();

    return 0;
}
