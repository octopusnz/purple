/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: dialogue.h
    Description: Dialogue script parsing
========================================================================= */

#ifndef DIALOGUE_H
#define DIALOGUE_H

#define DIALOGUE_MAX_LINES 16
#define DIALOGUE_MAX_LINE_LEN 128

typedef struct {
    int lineCount;  // 0 when unloaded/invalid
    char lines[DIALOGUE_MAX_LINES][DIALOGUE_MAX_LINE_LEN];
} Dialogue;

// Parse a dialogue script from a text file at path into *dialogue. Returns 1
// on success. On any failure (missing file, bad header/count, a missing
// line, or a line at or beyond DIALOGUE_MAX_LINE_LEN chars) returns 0 and
// zeroes *dialogue (lineCount = 0) rather than leaving a partially-populated
// script -- an oversized line rejects the whole file rather than truncating
// it.
int LoadDialogue(Dialogue *dialogue, const char *path);

#endif // DIALOGUE_H
