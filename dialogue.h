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
#define DIALOGUE_MAX_CONVERSATIONS 8

// One conversation: the lines shown one after another.
typedef struct {
    int lineCount;  // 0 when unloaded/invalid
    char lines[DIALOGUE_MAX_LINES][DIALOGUE_MAX_LINE_LEN];
} Dialogue;

// Every conversation in a script. conversations[0] comes first in the
// file (the game plays it on a first talk, see NextConversation).
typedef struct {
    int conversationCount;  // 0 when unloaded/invalid
    Dialogue conversations[DIALOGUE_MAX_CONVERSATIONS];
} DialogueSet;

// Parse a dialogue script from a text file at path into *dialogue. Returns 1
// on success. On any failure (missing file, bad header/count, a missing
// line, or a line at or beyond DIALOGUE_MAX_LINE_LEN chars) returns 0 and
// zeroes *dialogue (lineCount = 0) rather than leaving a partially-populated
// script -- an oversized line rejects the whole file rather than truncating
// it.
// A script may hold more conversations after the first (see
// LoadDialogueSet); this reads only the first and ignores the rest.
int LoadDialogue(Dialogue *dialogue, const char *path);

// Parse every conversation in a script: one or more blocks, each
// "LINES", a count, then that many lines, exactly as LoadDialogue reads
// one. Blank lines may separate blocks and end the file. Returns 1 on
// success. On any failure (anything LoadDialogue rejects, any other text
// between or after blocks, more than DIALOGUE_MAX_CONVERSATIONS blocks,
// or an empty block after the first, which would make talking to someone
// do nothing at random) returns 0 and zeroes *set.
int LoadDialogueSet(DialogueSet *set, const char *path);

#endif // DIALOGUE_H
