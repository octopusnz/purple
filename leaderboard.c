/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: leaderboard.c
    Description: Leaderboard management (load, save, add entries)
========================================================================= */

#include "leaderboard.h"
#include "fileio.h"
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>

static int CompareEntries(const void *a, const void *b)
{
    const LeaderboardEntry *ea = (const LeaderboardEntry *)a;
    const LeaderboardEntry *eb = (const LeaderboardEntry *)b;
    if (ea->seconds < eb->seconds) return -1;
    if (ea->seconds > eb->seconds) return 1;
    return 0;
}

void LoadLeaderboard(Leaderboard *lb)
{
    if (!lb) return;
    lb->count = 0;
    char path[512];
    GetDataFilePath(path, sizeof(path), "leaderboard.txt");
    FILE *fp = fopen(path, "r");
    if (!fp) return;

    char line[256];
    while (fgets(line, sizeof(line), fp) && lb->count < LEADERBOARD_MAX_ENTRIES) {
        // Format: seconds;winner;initials
        char initials[8] = {0};
        char winner = 'P';
        float seconds = 0.0f;
        if (sscanf(line, "%f;%c;%7s", &seconds, &winner, initials) == 3) {
            /* Reject non-finite or negative times: sscanf on POSIX parses
             * "nan", "inf", and negative values as valid floats.  A NaN in
             * the comparator makes qsort non-transitive (undefined behaviour);
             * a negative time is not a valid game result.
             */
            if (!isfinite(seconds) || seconds < 0.0f) continue;
            LeaderboardEntry *e = &lb->entries[lb->count++];
            e->seconds = seconds;
            e->winner = (winner == 'A') ? 'A' : 'P';
            // Copy up to 3 chars and ensure null termination
            size_t j = 0;
            for (; j < 3 && initials[j] != '\0'; ++j) {
                e->initials[j] = initials[j];
            }
            for (; j < 4; ++j) {
                e->initials[j] = '\0';
            }
        }
    }
    fclose(fp);

    // Ensure sorted
    if (lb->count > 1) {
        qsort(lb->entries, lb->count, sizeof(LeaderboardEntry), CompareEntries);
    }
}

void SaveLeaderboard(const Leaderboard *lb)
{
    if (!lb) return;
    EnsureDataDirExists();
    char path[512];
    char tmpPath[520];
    GetDataFilePath(path, sizeof(path), "leaderboard.txt");
    // Atomic replace: a crash mid-write keeps the previous leaderboard.
    FILE *fp = BeginAtomicWrite(path, tmpPath, sizeof(tmpPath));
    if (!fp) return;

    for (size_t i = 0; i < lb->count; ++i) {
        const LeaderboardEntry *e = &lb->entries[i];
        fprintf(fp, "%0.3f;%c;%s\n", (double)e->seconds, e->winner, e->initials);
    }
    (void)CommitAtomicWrite(fp, tmpPath, path);
}

static void UppercaseInitials(char *dst3, const char *src)
{
    size_t i = 0;
    for (; i < 3 && src && src[i]; ++i) {
        char c = src[i];
        if (c >= 'a' && c <= 'z') c = (char)(c - 'a' + 'A');
        dst3[i] = c;
    }
    for (; i < 3; ++i) dst3[i] = ' ';
    dst3[3] = '\0';
}

void AddLeaderboardEntry(Leaderboard *lb, const char *initials, char winner, float seconds)
{
    if (!lb) return;
    if (!isfinite(seconds) || seconds < 0.0f) return;
    LeaderboardEntry e;
    UppercaseInitials(e.initials, initials ? initials : "   ");
    e.winner = (winner == 'A') ? 'A' : 'P';
    e.seconds = seconds;

    // Insert into array
    if (lb->count < LEADERBOARD_MAX_ENTRIES) {
        lb->entries[lb->count++] = e;
    } else {
        // Replace worst if current is better
        size_t worst = 0;
        for (size_t i = 1; i < lb->count; ++i) {
            if (lb->entries[i].seconds > lb->entries[worst].seconds) worst = i;
        }
        if (e.seconds < lb->entries[worst].seconds) {
            lb->entries[worst] = e;
        } else {
            // Not good enough to enter top list
            return;
        }
    }
    // Resort
    if (lb->count > 1) {
        qsort(lb->entries, lb->count, sizeof(LeaderboardEntry), CompareEntries);
    }
}
