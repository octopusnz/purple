/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_dialogue_parse.c
    Description: Coverage-guided fuzz testing for LoadDialogue file parsing

    Exercises the line-based dialogue script parser in dialogue.c with
    arbitrary byte sequences:
      - Missing/misspelled LINES marker
      - Malformed/out-of-range line count
      - Missing lines (EOF before `count` lines are read)
      - Lines at or beyond DIALOGUE_MAX_LINE_LEN (must reject, not truncate)
      - Binary content and embedded null bytes

    Invariants asserted after each LoadDialogue call:
      1. dialogue.lineCount is within [0, DIALOGUE_MAX_LINES]
      2. On failure (return 0), dialogue.lineCount == 0
      3. Every line within lineCount is a null-terminated string strictly
         shorter than DIALOGUE_MAX_LINE_LEN
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include "../dialogue.h"

static char s_path[64];

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
    snprintf(s_path, sizeof(s_path), "/tmp/fuzz_dialogue_%d.txt", (int)getpid());
    return 0;
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    FILE *fp = fopen(s_path, "wb");
    if (!fp) return 0;
    fwrite(data, 1, size, fp);
    fclose(fp);

    Dialogue dialogue;
    int ok = LoadDialogue(&dialogue, s_path);

    /* ----- Invariant 1: lineCount must be within the fixed capacity ----- */
    if (dialogue.lineCount < 0 || dialogue.lineCount > DIALOGUE_MAX_LINES) {
        __builtin_trap();
    }

    /* ----- Invariant 2: failure implies an empty, zeroed dialogue ----- */
    if (!ok && dialogue.lineCount != 0) __builtin_trap();

    /* ----- Invariant 3: every line is a bounded, null-terminated string ----- */
    for (int i = 0; i < dialogue.lineCount; ++i) {
        if (strlen(dialogue.lines[i]) >= DIALOGUE_MAX_LINE_LEN) __builtin_trap();
    }

    /* NULL/empty-path safety, mirroring LoadTileMap's contract. */
    Dialogue d2;
    (void)LoadDialogue(NULL, s_path);
    (void)LoadDialogue(&d2, NULL);

    return 0;
}
