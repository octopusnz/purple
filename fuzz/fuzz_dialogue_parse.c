/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_dialogue_parse.c
    Description: Coverage-guided fuzz testing for dialogue script parsing
                 (LoadDialogueSet's and LoadChatter's), and NextConversation

    Exercises the line-based dialogue script parser in dialogue.c with
    arbitrary byte sequences, read straight from memory (fuzz_memstream.h):
      - Missing/misspelled LINES marker
      - Malformed/out-of-range line count
      - Missing lines (EOF before `count` lines are read)
      - Lines at or beyond DIALOGUE_MAX_LINE_LEN (must reject, not truncate)
      - Malformed CHATTER / CHATTER NIGHT / CHATTER RAIN blocks
      - Binary content and embedded null bytes

    Invariants asserted after each LoadDialogueSet call:
      1. conversationCount is within [0, DIALOGUE_MAX_CONVERSATIONS]
      2. On failure (return 0), the whole set is zeroed: conversationCount
         is 0 and so is the first conversation's lineCount
      3. Every conversation's lineCount is within [0, DIALOGUE_MAX_LINES]
         and every line within it is a null-terminated string strictly
         shorter than DIALOGUE_MAX_LINE_LEN
      4. Only the first conversation may be empty
      5. Calls with a NULL set, stream or path fail without crashing
      6. Talking repeatedly (NextConversation) always picks a conversation
         that exists, the first talk picks the first, and no talk repeats
         the one before it (when there's more than one)

    And after LoadChatter on the same bytes:
      7. It succeeds exactly when LoadDialogueSet does; every mood's count
         is within [0, CHATTER_MAX_LINES] (all 0 on failure), and every
         line is a non-empty, null-terminated string shorter than
         CHATTER_MAX_LINE_LEN
      8. PickChatterMood names a mood with lines, or -1 only when none
         suits
========================================================================= */

/* Required for fmemopen (POSIX.1-2008) */
#define _POSIX_C_SOURCE 200809L

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include "../dialogue.h"
#include "../game.h"
#include "fuzz_memstream.h"

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    FILE *fp = OpenBytes(data, size);
    if (!fp) return 0;
    static DialogueSet set;
    int setOk = LoadDialogueSetFromStream(&set, fp);
    fclose(fp);

    /* ----- Invariant 1: the count is within the fixed capacity ----- */
    if (set.conversationCount < 0 || set.conversationCount > DIALOGUE_MAX_CONVERSATIONS) {
        __builtin_trap();
    }

    /* ----- Invariant 2: failure zeroes the set ----- */
    if (!setOk && (set.conversationCount != 0 || set.conversations[0].lineCount != 0)) {
        __builtin_trap();
    }

    if (setOk) {
        /* ----- Invariants 3-4: every conversation is bounded ----- */
        for (int c = 0; c < set.conversationCount; ++c) {
            const Dialogue *conv = &set.conversations[c];
            if (conv->lineCount < 0 || conv->lineCount > DIALOGUE_MAX_LINES) __builtin_trap();
            if (c > 0 && conv->lineCount == 0) __builtin_trap();
            for (int i = 0; i < conv->lineCount; ++i) {
                if (strlen(conv->lines[i]) >= DIALOGUE_MAX_LINE_LEN) __builtin_trap();
            }
        }

        /* ----- Invariant 6: choosing what to say ----- */
        static TalkMemory memory;
        InitTalkMemory(&memory, size > 0 ? data[0] : 0u);
        int last = -1;
        for (int talk = 0; talk < 20; ++talk) {
            int next = NextConversation(&memory, "dialogue/fuzz.txt", set.conversationCount);
            if (next < 0 || next >= set.conversationCount) __builtin_trap();
            if (talk == 0 && next != 0) __builtin_trap();
            if (set.conversationCount > 1 && next == last) __builtin_trap();
            last = next;
        }
    }

    /* ----- Invariants 7-8: chatter ----- */
    static Chatter chatter;
    fp = OpenBytes(data, size);
    if (!fp) return 0;
    int chatterOk = LoadChatterFromStream(&chatter, fp);
    if (chatterOk != setOk) __builtin_trap();
    for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) {
        int n = chatter.lineCount[mood];
        if (n < 0 || n > CHATTER_MAX_LINES || (!chatterOk && n != 0)) __builtin_trap();
        for (int i = 0; i < n; ++i) {
            size_t len = strlen(chatter.lines[mood][i]);
            if (len == 0 || len >= CHATTER_MAX_LINE_LEN) __builtin_trap();
        }
    }
    for (int night = 0; night <= 1; ++night) {
        for (int raining = 0; raining <= 1; ++raining) {
            int mood = PickChatterMood(&chatter, night, raining);
            if (mood == -1) {
                if (chatter.lineCount[CHATTER_ANY] > 0 ||
                    (night && chatter.lineCount[CHATTER_NIGHT] > 0) ||
                    (raining && chatter.lineCount[CHATTER_RAIN] > 0)) {
                    __builtin_trap();
                }
            } else if (mood < 0 || mood >= CHATTER_MOOD_COUNT || chatter.lineCount[mood] == 0) {
                __builtin_trap();
            }
        }
    }

    /* ----- Invariant 5: NULL safety, mirroring LoadTileMap's contract ----- */
    if (LoadChatterFromStream(NULL, fp) != 0) __builtin_trap();
    if (LoadDialogueSetFromStream(NULL, fp) != 0) __builtin_trap();
    fclose(fp);
    if (LoadChatterFromStream(&chatter, NULL) != 0) __builtin_trap();
    if (LoadChatter(&chatter, NULL) != 0) __builtin_trap();
    if (LoadDialogueSetFromStream(&set, NULL) != 0 || set.conversationCount != 0) __builtin_trap();
    if (LoadDialogueSet(&set, NULL) != 0 || set.conversationCount != 0) __builtin_trap();

    return 0;
}
