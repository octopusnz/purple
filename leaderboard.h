/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: leaderboard.h
    Description: Leaderboard management (load, save, add entries)
========================================================================= */

#ifndef LEADERBOARD_H
#define LEADERBOARD_H

#include <stddef.h>

#define LEADERBOARD_MAX_ENTRIES 10

typedef struct {
    char initials[4];
    char winner;   // 'P' for player, 'A' for AI
    float seconds; // time to win
} LeaderboardEntry;

typedef struct {
    LeaderboardEntry entries[LEADERBOARD_MAX_ENTRIES];
    size_t count;
} Leaderboard;

// Load leaderboard from persistent storage ($HOME/.purple/leaderboard.txt,
// one "seconds;winner;initials" line per entry). Parsing is strict:
// malformed, overlong, or out-of-range lines are skipped. Valid lines are
// added via AddLeaderboardEntry, so the fastest LEADERBOARD_MAX_ENTRIES are
// kept whatever order the file lists them in.
void LoadLeaderboard(Leaderboard *lb);

// Save leaderboard to persistent storage, atomically. Entries that couldn't
// be loaded back (see AddLeaderboardEntry) are skipped.
void SaveLeaderboard(const Leaderboard *lb);

// Add an entry (keeps only fastest LEADERBOARD_MAX_ENTRIES, sorted ascending
// by time). Initials are uppercased and space-padded to 3 characters. An
// entry is ignored if its time is NaN, infinite or negative, or its initials
// contain ';', '\r' or '\n' (which would corrupt the file format).
void AddLeaderboardEntry(Leaderboard *lb, const char *initials, char winner, float seconds);

#endif // LEADERBOARD_H
