/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_dialogue_parse.c
    Description: Coverage-guided fuzz testing for LoadDialogue and
                 LoadDialogueSet file parsing, and NextConversation

    Exercises the line-based dialogue script parser in dialogue.c with
    arbitrary byte sequences:
      - Missing/misspelled LINES marker
      - Malformed/out-of-range line count
      - Missing lines (EOF before `count` lines are read)
      - Lines at or beyond DIALOGUE_MAX_LINE_LEN (must reject, not truncate)
      - Malformed CHATTER / CHATTER NIGHT / CHATTER RAIN blocks
      - Binary content and embedded null bytes

    Invariants asserted after each LoadDialogue call:
      1. dialogue.lineCount is within [0, DIALOGUE_MAX_LINES]
      2. On failure (return 0), dialogue.lineCount == 0
      3. Every line within lineCount is a null-terminated string strictly
         shorter than DIALOGUE_MAX_LINE_LEN

    And after each LoadDialogueSet call on the same bytes:
      4. conversationCount is within [0, DIALOGUE_MAX_CONVERSATIONS], and
         0 on failure
      5. On success, conversations[0] matches what LoadDialogue read, every
         later conversation has at least one line, and every line is a
         bounded, null-terminated string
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

#include <stdint.h>
#include <string.h>
#include <stdio.h>
#include <unistd.h>
#include "../dialogue.h"
#include "../game.h"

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

    /* ----- Invariants 4-5: the whole script ----- */
    static DialogueSet set;
    int setOk = LoadDialogueSet(&set, s_path);
    if (set.conversationCount < 0 || set.conversationCount > DIALOGUE_MAX_CONVERSATIONS) {
        __builtin_trap();
    }
    if (!setOk && set.conversationCount != 0) __builtin_trap();
    if (setOk) {
        /* A valid script's first block is valid on its own. */
        if (!ok || set.conversations[0].lineCount != dialogue.lineCount) __builtin_trap();
        for (int c = 0; c < set.conversationCount; ++c) {
            const Dialogue *conv = &set.conversations[c];
            if (conv->lineCount < 0 || conv->lineCount > DIALOGUE_MAX_LINES) __builtin_trap();
            if (c > 0 && conv->lineCount == 0) __builtin_trap();
            for (int i = 0; i < conv->lineCount; ++i) {
                if (strlen(conv->lines[i]) >= DIALOGUE_MAX_LINE_LEN) __builtin_trap();
                if (c == 0 && strcmp(conv->lines[i], dialogue.lines[i]) != 0) __builtin_trap();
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
    int chatterOk = LoadChatter(&chatter, s_path);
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
    (void)LoadChatter(NULL, s_path);
    (void)LoadChatter(&chatter, NULL);

    /* NULL/empty-path safety, mirroring LoadTileMap's contract. */
    Dialogue d2;
    (void)LoadDialogue(NULL, s_path);
    (void)LoadDialogue(&d2, NULL);
    (void)LoadDialogueSet(NULL, s_path);
    (void)LoadDialogueSet(&set, NULL);

    return 0;
}
