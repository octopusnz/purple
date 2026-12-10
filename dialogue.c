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

// Read one chatter block's count and lines into *out at mood (the marker
// already consumed). Returns 1 on success.
static int ReadChatter(FILE *fp, char *line, size_t size, Chatter *out, ChatterMood mood)
{
    int lineCount = 0;
    if (ReadLine(fp, line, size) != READLINE_OK || !ParseWholeInt(line, &lineCount) ||
        lineCount < 1 || lineCount > CHATTER_MAX_LINES) {
        return 0;
    }
    for (int i = 0; i < lineCount; ++i) {
        if (ReadLine(fp, line, size) != READLINE_OK) return 0;
        if (line[0] == '\0' || strlen(line) >= CHATTER_MAX_LINE_LEN) return 0;
        snprintf(out->lines[mood][i], sizeof(out->lines[mood][i]), "%.*s",
                 (int)sizeof(out->lines[mood][i]) - 1, line);
    }
    out->lineCount[mood] = lineCount;
    return 1;
}

// The chatter mood a marker line names, or -1 if it isn't one.
static int ChatterMarker(const char *line)
{
    if (strcmp(line, "CHATTER") == 0) return CHATTER_ANY;
    if (strcmp(line, "CHATTER NIGHT") == 0) return CHATTER_NIGHT;
    if (strcmp(line, "CHATTER RAIN") == 0) return CHATTER_RAIN;
    return -1;
}

// Parse a whole script from fp (left open): conversations into *set (or,
// with set NULL, only checked), then chatter into *chatter. Both are zeroed
// first. Returns 1 if the script is valid.
static int ParseScript(FILE *fp, DialogueSet *set, Chatter *chatter)
{
    if (set) memset(set, 0, sizeof(*set));
    memset(chatter, 0, sizeof(*chatter));
    if (!fp) return 0;

    char line[DIALOGUE_LINE_BUFFER];
    Dialogue scratch;  // where conversations go when they're only checked
    int count = 0;
    int ok = ReadMarker(fp, line, sizeof(line), "LINES") &&
             ReadConversation(fp, line, sizeof(line), set ? &set->conversations[0] : &scratch);
    count++;
    int seenChatter[CHATTER_MOOD_COUNT] = { 0 };
    int inChatter = 0;
    while (ok) {
        int result;
        do {
            result = ReadLine(fp, line, sizeof(line));
        } while (result == READLINE_OK && line[0] == '\0');
        if (result == READLINE_EOF) break;
        if (result != READLINE_OK) {
            ok = 0;
            break;
        }
        int mood = ChatterMarker(line);
        if (mood >= 0) {
            ok = !seenChatter[mood] && ReadChatter(fp, line, sizeof(line), chatter, (ChatterMood)mood);
            seenChatter[mood] = 1;
            inChatter = 1;
            continue;
        }
        Dialogue *into = set ? &set->conversations[count < DIALOGUE_MAX_CONVERSATIONS ? count : 0]
                             : &scratch;
        ok = !inChatter && strcmp(line, "LINES") == 0 && count < DIALOGUE_MAX_CONVERSATIONS &&
             ReadConversation(fp, line, sizeof(line), into) && into->lineCount > 0;
        count++;
    }
    if (!ok) {
        if (set) memset(set, 0, sizeof(*set));
        memset(chatter, 0, sizeof(*chatter));
        return 0;
    }
    if (set) set->conversationCount = count;
    return 1;
}

// Parse the script at path: open it, parse, close it. A NULL path or a
// file that won't open still zeroes both outputs.
static int ParseScriptFile(const char *path, DialogueSet *set, Chatter *chatter)
{
    FILE *fp = path ? fopen(path, "r") : NULL;
    int ok = ParseScript(fp, set, chatter);
    if (fp) fclose(fp);
    return ok;
}

int LoadDialogueSetFromStream(DialogueSet *set, FILE *fp)
{
    if (!set) return 0;
    Chatter ignored;
    return ParseScript(fp, set, &ignored);
}

int LoadDialogueSet(DialogueSet *set, const char *path)
{
    if (!set) return 0;
    Chatter ignored;
    return ParseScriptFile(path, set, &ignored);
}

int LoadChatterFromStream(Chatter *chatter, FILE *fp)
{
    if (!chatter) return 0;
    return ParseScript(fp, NULL, chatter);
}

int LoadChatter(Chatter *chatter, const char *path)
{
    if (!chatter) return 0;
    return ParseScriptFile(path, NULL, chatter);
}

int PickChatterMood(const Chatter *chatter, int night, int raining)
{
    if (!chatter) return -1;
    if (raining && chatter->lineCount[CHATTER_RAIN] > 0) return CHATTER_RAIN;
    if (night && chatter->lineCount[CHATTER_NIGHT] > 0) return CHATTER_NIGHT;
    if (chatter->lineCount[CHATTER_ANY] > 0) return CHATTER_ANY;
    return -1;
}
