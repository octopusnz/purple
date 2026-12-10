/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: weather.h
    Description: Window-independent weather: clear skies, rain, storms and
                 fog, changing at random every few minutes with a gradual
                 fade between them (main.c draws it on outdoor maps)
========================================================================= */

#ifndef WEATHER_H
#define WEATHER_H

typedef enum {
    WEATHER_CLEAR,
    WEATHER_RAIN,
    WEATHER_STORM,   // heavy rain and lightning
    WEATHER_FOG,
    WEATHER_KIND_COUNT
} WeatherKind;

#define WEATHER_FADE_TIME 8.0f       // seconds to fade a weather in, or out
#define WEATHER_CLEAR_MIN 120.0f     // clear skies last this long...
#define WEATHER_CLEAR_MAX 300.0f     // ...to this long
#define WEATHER_SPELL_MIN 60.0f      // rain, storms and fog last this long...
#define WEATHER_SPELL_MAX 150.0f     // ...to this long
#define LIGHTNING_MIN_GAP 4.0f       // seconds between strikes in a storm...
#define LIGHTNING_MAX_GAP 12.0f      // ...at most
#define LIGHTNING_FLASH_TIME 0.35f   // a strike's flash fades over this long

typedef struct {
    WeatherKind kind;      // the weather now (fading in, holding or fading out)
    WeatherKind next;      // what follows once kind has faded out
    float strength;        // 0..1: how far kind has set in
    int fadingOut;         // 1 once kind's spell is over
    float spellTimer;      // seconds left of kind's spell
    float lightningTimer;  // seconds to the next strike (storms only)
    float flash;           // 0..1: the latest strike's light, fading
    unsigned int rng;      // xorshift32 state (never 0)
} Weather;

// Start a session's weather: a random kind, already fully set in (clear
// more often than not). seed varies it; 0 is allowed.
void InitWeather(Weather *weather, unsigned int seed);

// Jump straight to kind, fully set in, with a fresh spell (for testing and
// the debug weather key). An out-of-range kind is ignored.
void SetWeather(Weather *weather, WeatherKind kind);

// Advance by deltaTime seconds (non-finite or negative counts as zero):
// the spell runs down, then the weather fades out and a different random
// kind fades in. Storms strike lightning.
void UpdateWeather(Weather *weather, float deltaTime);

// How hard it's raining, 0..1 (a storm pours harder than rain).
float WeatherRain(const Weather *weather);

// How thick the fog is, 0..1.
float WeatherFog(const Weather *weather);

// How much the clouds dim the day, 0..1.
float WeatherGloom(const Weather *weather);

// The weather's name, for the debug readout ("clear", "rain", ...).
const char *WeatherName(WeatherKind kind);

#endif // WEATHER_H
