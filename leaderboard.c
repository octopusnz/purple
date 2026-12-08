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

#define LEADERBOARD_LINE_BUFFER 256

static int CompareEntries(const void *a, const void *b)
{
    const LeaderboardEntry *ea = (const LeaderboardEntry *)a;
    const LeaderboardEntry *eb = (const LeaderboardEntry *)b;
    if (ea->seconds < eb->seconds) return -1;
    if (ea->seconds > eb->seconds) return 1;
    return 0;
}

// An entry is storable if LoadLeaderboard would read it back unchanged:
// initials NUL-terminated within their buffer and free of the ';' field
// delimiter and line breaks (either would corrupt the line-based format), a
// 'P'/'A' winner, and a finite time with the sign bit clear (-0.0 passes
// ">= 0" but prints as "-0.000", which the loader rejects). AddLeaderboardEntry and
// SaveLeaderboard share this one rule, so whatever can be added can be
// saved and loaded back.
static int IsStorableEntry(const LeaderboardEntry *e)
{
    if (!memchr(e->initials, '\0', sizeof(e->initials))) return 0;
    if (strpbrk(e->initials, ";\r\n")) return 0;
    if (e->winner != 'P' && e->winner != 'A') return 0;
    return isfinite(e->seconds) && !signbit(e->seconds);
}

void LoadLeaderboard(Leaderboard *lb)
{
    if (!lb) return;
    lb->count = 0;
    char path[512];
    GetDataFilePath(path, sizeof(path), "leaderboard.txt");
    FILE *fp = fopen(path, "r");
    if (!fp) return;

    // Format: seconds;winner;initials (as SaveLeaderboard writes it).
    // Malformed or overlong lines are skipped rather than aborting the whole
    // load. Each valid line goes through AddLeaderboardEntry, so loaded
    // entries get the same normalization (uppercase, space-padded initials)
    // and the same "keep only the fastest" rule as newly added ones.
    char line[LEADERBOARD_LINE_BUFFER];
    char *f[3];
    int result;
    while ((result = ReadLine(fp, line, sizeof(line))) != READLINE_EOF) {
        if (result != READLINE_OK || !SplitFields(line, ';', f, 3)) continue;

        float seconds;
        if (!ParseNonNegativeFloat(f[0], &seconds)) continue;
        if (strcmp(f[1], "P") != 0 && strcmp(f[1], "A") != 0) continue;
        char initials[4];
        if (!CopyBoundedString(initials, sizeof(initials), f[2])) continue;
        AddLeaderboardEntry(lb, initials, f[1][0], seconds);
    }
    fclose(fp);
}

void SaveLeaderboard(const Leaderboard *lb)
{
    if (!lb) return;
    if (lb->count > LEADERBOARD_MAX_ENTRIES) return;
    EnsureDataDirExists();
    char path[512];
    char tmpPath[520];
    GetDataFilePath(path, sizeof(path), "leaderboard.txt");
    // Atomic replace: a crash mid-write keeps the previous leaderboard.
    FILE *fp = BeginAtomicWrite(path, tmpPath, sizeof(tmpPath));
    if (!fp) return;

    for (size_t i = 0; i < lb->count; ++i) {
        const LeaderboardEntry *e = &lb->entries[i];
        // AddLeaderboardEntry never stores an unstorable entry, but a caller
        // can still fill entries[] directly; skip rather than corrupt the file.
        if (!IsStorableEntry(e)) continue;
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
    LeaderboardEntry e;
    UppercaseInitials(e.initials, initials ? initials : "   ");
    e.winner = (winner == 'A') ? 'A' : 'P';
    // -0.0 is a valid zero time; store it as +0.0 so it saves as "0.000".
    e.seconds = (seconds == 0.0f) ? 0.0f : seconds;
    // Rejects NaN/Inf/negative times and initials containing ';' or a line
    // break.
    if (!IsStorableEntry(&e)) return;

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
