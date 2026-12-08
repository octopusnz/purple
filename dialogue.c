/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: dialogue.c
    Description: Dialogue script parsing
========================================================================= */

#include "dialogue.h"
#include "fileio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

// Larger than DIALOGUE_MAX_LINE_LEN so a too-long text line is captured and
// rejected by its length below; anything longer still is reported by
// ReadLine as READLINE_TOO_LONG and rejected there.
#define DIALOGUE_LINE_BUFFER 512

static void ClearDialogue(Dialogue *dialogue)
{
    memset(dialogue, 0, sizeof(*dialogue));
}

int LoadDialogue(Dialogue *dialogue, const char *path)
{
    if (!dialogue) return 0;
    ClearDialogue(dialogue);
    if (!path) return 0;

    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    char line[DIALOGUE_LINE_BUFFER];

    if (!ReadMarker(fp, line, sizeof(line), "LINES")) {
        fclose(fp);
        return 0;
    }

    int lineCount = 0;
    if (ReadLine(fp, line, sizeof(line)) != READLINE_OK ||
        !ParseWholeInt(line, &lineCount) ||
        lineCount < 0 || lineCount > DIALOGUE_MAX_LINES) {
        fclose(fp);
        return 0;
    }

    for (int i = 0; i < lineCount; ++i) {
        if (ReadLine(fp, line, sizeof(line)) != READLINE_OK) {
            fclose(fp);
            ClearDialogue(dialogue);
            return 0;
        }
        // Reject rather than truncate: an oversized line invalidates the
        // whole script, matching tilemap.c's all-or-nothing parsing.
        if (strlen(line) >= DIALOGUE_MAX_LINE_LEN) {
            fclose(fp);
            ClearDialogue(dialogue);
            return 0;
        }
        // Precision (not just the destination size) caps the copy so the
        // compiler can verify it can never truncate, even though `line`'s
        // buffer is larger than dialogue->lines[i] -- the length check
        // above already guarantees this is a same-content, no-op cap.
        snprintf(dialogue->lines[i], sizeof(dialogue->lines[i]), "%.*s",
                 (int)sizeof(dialogue->lines[i]) - 1, line);
    }

    fclose(fp);
    dialogue->lineCount = lineCount;
    return 1;
}
