/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: weather.c
    Description: Window-independent weather: clear skies, rain, storms and
                 fog, changing at random every few minutes with a gradual
                 fade between them (main.c draws it on outdoor maps)
========================================================================= */

#include "weather.h"
#include <math.h>
#include <stddef.h>

static unsigned int NextWeatherRandom(unsigned int *state)
{
    if (*state == 0u) *state = 1u;
    unsigned int x = *state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

static float RandomBetween(Weather *weather, float lo, float hi)
{
    float unit = (float)(NextWeatherRandom(&weather->rng) % 10001u) / 10000.0f;
    return lo + (hi - lo) * unit;
}

// A weighted random kind: clear half the time, then rain, fog, storms.
static WeatherKind RandomKind(Weather *weather)
{
    unsigned int roll = NextWeatherRandom(&weather->rng) % 20u;
    if (roll < 10u) return WEATHER_CLEAR;
    if (roll < 15u) return WEATHER_RAIN;
    if (roll < 18u) return WEATHER_FOG;
    return WEATHER_STORM;
}

static float SpellLength(Weather *weather, WeatherKind kind)
{
    return (kind == WEATHER_CLEAR) ? RandomBetween(weather, WEATHER_CLEAR_MIN, WEATHER_CLEAR_MAX)
                                   : RandomBetween(weather, WEATHER_SPELL_MIN, WEATHER_SPELL_MAX);
}

void SetWeather(Weather *weather, WeatherKind kind)
{
    if (!weather || (int)kind < 0 || kind >= WEATHER_KIND_COUNT) return;
    weather->kind = kind;
    weather->next = kind;
    weather->strength = 1.0f;
    weather->fadingOut = 0;
    weather->spellTimer = SpellLength(weather, kind);
    weather->lightningTimer = RandomBetween(weather, LIGHTNING_MIN_GAP, LIGHTNING_MAX_GAP);
    weather->flash = 0.0f;
}

void InitWeather(Weather *weather, unsigned int seed)
{
    if (!weather) return;
    weather->rng = seed | 1u;
    SetWeather(weather, RandomKind(weather));
}

void UpdateWeather(Weather *weather, float deltaTime)
{
    if (!weather) return;
    if ((int)weather->kind < 0 || weather->kind >= WEATHER_KIND_COUNT) weather->kind = WEATHER_CLEAR;
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    float fade = dt / WEATHER_FADE_TIME;

    if (weather->fadingOut) {
        weather->strength -= fade;
        if (weather->strength <= 0.0f) {
            // Faded out: the next weather begins to set in.
            weather->kind = weather->next;
            weather->strength = 0.0f;
            weather->fadingOut = 0;
            weather->spellTimer = SpellLength(weather, weather->kind);
            weather->lightningTimer = RandomBetween(weather, LIGHTNING_MIN_GAP, LIGHTNING_MAX_GAP);
        }
    } else {
        weather->strength = fminf(1.0f, weather->strength + fade);
        weather->spellTimer -= dt;
        if (weather->spellTimer <= 0.0f) {
            // The spell's over: pick something different to follow.
            WeatherKind next = RandomKind(weather);
            if (next == weather->kind) {
                next = (WeatherKind)((weather->kind + 1 + NextWeatherRandom(&weather->rng) %
                                      (WEATHER_KIND_COUNT - 1)) % WEATHER_KIND_COUNT);
            }
            weather->next = next;
            weather->fadingOut = 1;
            weather->spellTimer = 0.0f;
        }
    }

    // A strike's light fades; a storm well under way strikes again.
    weather->flash = fmaxf(0.0f, weather->flash - dt / LIGHTNING_FLASH_TIME);
    if (weather->kind == WEATHER_STORM && weather->strength > 0.6f) {
        weather->lightningTimer -= dt;
        if (weather->lightningTimer <= 0.0f) {
            weather->flash = 1.0f;
            weather->lightningTimer = RandomBetween(weather, LIGHTNING_MIN_GAP, LIGHTNING_MAX_GAP);
        }
    }
}

static float Strength(const Weather *weather)
{
    float s = weather->strength;
    if (!isfinite(s) || s < 0.0f) return 0.0f;
    return s > 1.0f ? 1.0f : s;
}

float WeatherRain(const Weather *weather)
{
    if (!weather) return 0.0f;
    if (weather->kind == WEATHER_STORM) return Strength(weather);
    if (weather->kind == WEATHER_RAIN) return 0.6f * Strength(weather);
    return 0.0f;
}

float WeatherFog(const Weather *weather)
{
    if (!weather || weather->kind != WEATHER_FOG) return 0.0f;
    return Strength(weather);
}

float WeatherGloom(const Weather *weather)
{
    if (!weather) return 0.0f;
    switch (weather->kind) {
        case WEATHER_RAIN: return 0.45f * Strength(weather);
        case WEATHER_STORM: return 0.8f * Strength(weather);
        case WEATHER_FOG: return 0.2f * Strength(weather);
        default: return 0.0f;
    }
}

const char *WeatherName(WeatherKind kind)
{
    switch (kind) {
        case WEATHER_CLEAR: return "clear";
        case WEATHER_RAIN: return "rain";
        case WEATHER_STORM: return "storm";
        case WEATHER_FOG: return "fog";
        default: return "unknown";
    }
}
