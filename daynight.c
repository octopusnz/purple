/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: daynight.c
    Description: Window-independent time of day: a clock that runs through
                 a whole day every few minutes, and the light it gives
                 (main.c tints outdoor maps with it and lights windows)
========================================================================= */

#include "daynight.h"
#include <math.h>
#include <stddef.h>

// hour wrapped into [0, 24); non-finite hours are noon.
static float WrapHour(float hour)
{
    if (!isfinite(hour)) return 12.0f;
    float h = fmodf(hour, 24.0f);
    if (h < 0.0f) h += 24.0f;
    return (h >= 24.0f) ? 0.0f : h;
}

void InitDayClock(DayClock *clock, float hour)
{
    if (!clock) return;
    clock->hour = isfinite(hour) ? WrapHour(hour) : DAY_START_HOUR;
    clock->day = 0;
}

void AdvanceDayClock(DayClock *clock, float deltaTime)
{
    if (!clock) return;
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    // At most a day per call, so a huge step can't loop the day counter.
    float hours = fminf(dt * 24.0f / DAY_LENGTH, 24.0f);
    float next = WrapHour(clock->hour) + hours;
    if (next >= 24.0f) {
        next -= 24.0f;
        if (clock->day < 1000000) clock->day++;
    }
    clock->hour = WrapHour(next);
}

// 0 at a, 1 at b, eased (smoothstep) between.
static float Ease(float x, float a, float b)
{
    float t = (x - a) / (b - a);
    if (t < 0.0f) t = 0.0f;
    if (t > 1.0f) t = 1.0f;
    return t * t * (3.0f - 2.0f * t);
}

float NightAmount(float hour)
{
    float h = WrapHour(hour);
    if (h < 12.0f) return 1.0f - Ease(h, 5.0f, 7.0f);  // dawn
    return Ease(h, 18.0f, 21.0f);                       // dusk
}

// The tint through the day: keyframes, interpolated linearly. The first
// and last match, so midnight joins up.
typedef struct {
    float hour;
    unsigned char r, g, b;
} TintKey;

static const TintKey TINT_KEYS[] = {
    {  0.0f,  80,  92, 150 },  // night
    {  4.5f,  80,  92, 150 },
    {  6.0f, 225, 165, 160 },  // dawn: rosy
    {  7.5f, 255, 255, 255 },  // day
    { 17.0f, 255, 255, 255 },
    { 19.0f, 245, 175, 125 },  // dusk: amber
    { 21.0f,  80,  92, 150 },  // night again
    { 24.0f,  80,  92, 150 },
};
#define TINT_KEY_COUNT (sizeof(TINT_KEYS) / sizeof(TINT_KEYS[0]))

Color DaylightTint(float hour)
{
    float h = WrapHour(hour);
    for (size_t i = 0; i + 1 < TINT_KEY_COUNT; ++i) {
        const TintKey *a = &TINT_KEYS[i];
        const TintKey *b = &TINT_KEYS[i + 1];
        if (h < a->hour || h > b->hour) continue;
        float t = (b->hour > a->hour) ? (h - a->hour) / (b->hour - a->hour) : 0.0f;
        return (Color){
            (unsigned char)lroundf((float)a->r + ((float)b->r - (float)a->r) * t),
            (unsigned char)lroundf((float)a->g + ((float)b->g - (float)a->g) * t),
            (unsigned char)lroundf((float)a->b + ((float)b->b - (float)a->b) * t),
            255
        };
    }
    return (Color){ 255, 255, 255, 255 };  // not reached: the keys cover [0, 24]
}

char *FormatClock(float hour, char *out, int size)
{
    if (!out || size <= 0) return out;
    if (size < 6) {
        out[0] = '\0';
        return out;
    }
    int minutes = (int)(WrapHour(hour) * 60.0f);
    if (minutes < 0) minutes = 0;
    if (minutes >= 24 * 60) minutes = 24 * 60 - 1;
    // Digit by digit: hours are 0-23 and minutes 0-59, so each is exactly
    // two digits (which snprintf's truncation check can't see).
    int h = minutes / 60;
    int m = minutes % 60;
    out[0] = (char)('0' + h / 10);
    out[1] = (char)('0' + h % 10);
    out[2] = ':';
    out[3] = (char)('0' + m / 10);
    out[4] = (char)('0' + m % 10);
    out[5] = '\0';
    return out;
}
