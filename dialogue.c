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

// Read one conversation's count and lines into *out (the "LINES" marker
// already consumed). Returns 1 on success; on failure *out may be
// partly written, and the caller clears it.
static int ReadConversation(FILE *fp, char *line, size_t size, Dialogue *out)
{
    int lineCount = 0;
    if (ReadLine(fp, line, size) != READLINE_OK ||
        !ParseWholeInt(line, &lineCount) ||
        lineCount < 0 || lineCount > DIALOGUE_MAX_LINES) {
        return 0;
    }
    for (int i = 0; i < lineCount; ++i) {
        if (ReadLine(fp, line, size) != READLINE_OK) return 0;
        // Reject rather than truncate: an oversized line invalidates the
        // whole script, matching tilemap.c's all-or-nothing parsing.
        if (strlen(line) >= DIALOGUE_MAX_LINE_LEN) return 0;
        // Precision (not just the destination size) caps the copy so the
        // compiler can verify it can never truncate, even though `line`'s
        // buffer is larger than out->lines[i] -- the length check above
        // already guarantees this is a same-content, no-op cap.
        snprintf(out->lines[i], sizeof(out->lines[i]), "%.*s",
                 (int)sizeof(out->lines[i]) - 1, line);
    }
    out->lineCount = lineCount;
    return 1;
}

int LoadDialogue(Dialogue *dialogue, const char *path)
{
    if (!dialogue) return 0;
    ClearDialogue(dialogue);
    if (!path) return 0;

    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    char line[DIALOGUE_LINE_BUFFER];
    int ok = ReadMarker(fp, line, sizeof(line), "LINES") &&
             ReadConversation(fp, line, sizeof(line), dialogue);
    fclose(fp);
    if (!ok) ClearDialogue(dialogue);
    return ok;
}

int LoadDialogueSet(DialogueSet *set, const char *path)
{
    if (!set) return 0;
    memset(set, 0, sizeof(*set));
    if (!path) return 0;

    FILE *fp = fopen(path, "r");
    if (!fp) return 0;

    char line[DIALOGUE_LINE_BUFFER];
    int count = 0;
    int ok = ReadMarker(fp, line, sizeof(line), "LINES") &&
             ReadConversation(fp, line, sizeof(line), &set->conversations[count++]);
    while (ok) {
        int result;
        do {
            result = ReadLine(fp, line, sizeof(line));
        } while (result == READLINE_OK && line[0] == '\0');
        if (result == READLINE_EOF) break;
        ok = result == READLINE_OK && strcmp(line, "LINES") == 0 &&
             count < DIALOGUE_MAX_CONVERSATIONS &&
             ReadConversation(fp, line, sizeof(line), &set->conversations[count]) &&
             set->conversations[count].lineCount > 0;
        count++;
    }
    fclose(fp);
    if (!ok) {
        memset(set, 0, sizeof(*set));
        return 0;
    }
    set->conversationCount = count;
    return 1;
}
