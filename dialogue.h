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

#include <stdio.h>

#define DIALOGUE_MAX_LINES 16
#define DIALOGUE_MAX_LINE_LEN 128
#define DIALOGUE_MAX_CONVERSATIONS 8
// Chatter: short remarks an NPC makes to no one in particular, shown in a
// speech bubble over their head as the player passes. Lines are short so
// a bubble stays small.
#define CHATTER_MAX_LINES 4
#define CHATTER_MAX_LINE_LEN 36  // so at most 35 characters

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

// When a chatter line suits: any time, at night, or in the rain.
typedef enum {
    CHATTER_ANY,
    CHATTER_NIGHT,
    CHATTER_RAIN,
    CHATTER_MOOD_COUNT
} ChatterMood;

// Someone's chatter, by mood. lineCount[m] is 0 when they have none for m.
typedef struct {
    int lineCount[CHATTER_MOOD_COUNT];
    char lines[CHATTER_MOOD_COUNT][CHATTER_MAX_LINES][CHATTER_MAX_LINE_LEN];
} Chatter;

// Parse every conversation in a script: one or more blocks, each "LINES",
// a count in [0, DIALOGUE_MAX_LINES], then that many lines, each shorter
// than DIALOGUE_MAX_LINE_LEN (a longer line rejects the whole file rather
// than being truncated). After them may come chatter blocks: "CHATTER"
// (any time), "CHATTER NIGHT" or "CHATTER RAIN", each at most once, with a
// count in [1, CHATTER_MAX_LINES] and lines shorter than
// CHATTER_MAX_LINE_LEN. Blank lines may separate blocks and end the file.
// Returns 1 on success. On any failure (a missing file, a bad marker or
// count, a missing or oversized line, any other text between or after
// blocks, more than DIALOGUE_MAX_CONVERSATIONS blocks, an empty block after
// the first, which would make talking to someone do nothing at random, a
// LINES block after chatter, or a bad chatter block) returns 0 and zeroes
// *set.
int LoadDialogueSet(DialogueSet *set, const char *path);

// LoadDialogueSet's parse, read from an already-open stream from its
// current position to end of file. The stream is left open (the caller
// closes it). A NULL fp fails and zeroes *set.
int LoadDialogueSetFromStream(DialogueSet *set, FILE *fp);

// The chatter in a script, read under exactly LoadDialogueSet's rules (a
// script it rejects yields no chatter). Returns 1 on success, even for a
// script with no chatter; on failure returns 0 and zeroes *chatter.
int LoadChatter(Chatter *chatter, const char *path);

// LoadChatter's parse, read from an already-open stream (left open, as
// with LoadDialogueSetFromStream). A NULL fp fails and zeroes *chatter.
int LoadChatterFromStream(Chatter *chatter, FILE *fp);

// Which of someone's chatter suits the moment: their rain lines when it's
// raining, else their night lines at night, else their any-time lines --
// whichever they have. Returns the mood, or -1 if they have nothing to
// say (or chatter is NULL).
int PickChatterMood(const Chatter *chatter, int night, int raining);

#endif // DIALOGUE_H
