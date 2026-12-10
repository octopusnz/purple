/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: daynight.h
    Description: Window-independent time of day: a clock that runs through
                 a whole day every few minutes, and the light it gives
                 (main.c tints outdoor maps with it and lights windows)
========================================================================= */

#ifndef DAYNIGHT_H
#define DAYNIGHT_H

#include <raylib/raylib.h>

#define DAY_LENGTH 960.0f       // real seconds for a whole day (16 minutes)
#define DAY_START_HOUR 9.0f     // each session starts mid-morning

typedef struct {
    float hour;  // [0, 24): 0 is midnight, 12 is noon
    int day;     // days passed this session, from 0
} DayClock;

// Start the clock at hour (wrapped into [0, 24); a non-finite hour means
// DAY_START_HOUR), on day 0.
void InitDayClock(DayClock *clock, float hour);

// Run the clock on by deltaTime real seconds (non-finite or negative counts
// as zero), rolling over into the next day at midnight.
void AdvanceDayClock(DayClock *clock, float deltaTime);

// How dark it is, 0..1: 0 through the day (07:00-18:00), 1 through the
// night (21:00-05:00), easing between at dawn and dusk.
float NightAmount(float hour);

// The colour daylight tints the world (multiplied in): white by day, warm
// at dawn and dusk, deep blue at night. Out-of-range hours wrap.
Color DaylightTint(float hour);

// The clock as "HH:MM" (24-hour) into out (at least 6 bytes; smaller
// buffers get "" if they hold anything). Returns out.
char *FormatClock(float hour, char *out, int size);

#endif // DAYNIGHT_H
