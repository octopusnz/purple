/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: particles.h
    Description: Window-independent particle effects: footstep dust, slime
                 splats, coin sparkles, and each map's ambient butterflies,
                 fireflies or dust motes (main.c draws them)
========================================================================= */

#ifndef PARTICLES_H
#define PARTICLES_H

#include <raylib/raylib.h>
#include "actor.h"
#include "tilemap.h"

#define MAX_PARTICLES 256
#define FOOT_DUST_INTERVAL 0.14f   // seconds between puffs while walking
#define AMBIENT_MARGIN 32.0f       // ambient particles this far off view are dropped
#define RAIN_SPLASH_RATE 70.0f     // splashes per second in the heaviest rain
#define RAIN_SPLASH_LIFE 0.3f

typedef enum {
    PARTICLE_DUST,       // a puff kicked up by a footstep
    PARTICLE_SPLAT,      // a droplet from a defeated slime
    PARTICLE_SPARKLE,    // a glint from picked-up gold
    PARTICLE_BUTTERFLY,  // ambient: fluttering about outdoors
    PARTICLE_FIREFLY,    // ambient: drifting and glowing in the woods
    PARTICLE_MOTE,       // ambient: a speck of dust in indoor light
    PARTICLE_SPLASH      // a raindrop landing: a ring that spreads and fades
} ParticleKind;

typedef struct {
    ParticleKind kind;
    Vector2 position;    // world pixels
    Vector2 velocity;    // px/s
    float age;           // seconds since it appeared
    float life;          // seconds it lasts in all (> 0)
    float phase;         // 0..2pi: desynchronises flutter, pulse and colour
} Particle;

typedef struct {
    int count;
    Particle particles[MAX_PARTICLES];
    unsigned int rng;    // xorshift32 state (never 0)
    float dustTimer;     // seconds until the next footstep puff
    float splashCarry;   // splashes owed but not yet made (a fraction of one)
} ParticleSystem;

// Empty, seeded (0 is allowed).
void InitParticles(ParticleSystem *ps, unsigned int seed);

// Remove every particle (on leaving a room); keeps the random state.
void ClearParticles(ParticleSystem *ps);

// Add one particle. A non-finite position or velocity, life <= 0, or a full
// system drops it. Returns 1 if added.
int EmitParticle(ParticleSystem *ps, ParticleKind kind, Vector2 position, Vector2 velocity,
                 float life);

// count particles flying out from centre in random directions at up to
// speed px/s (bursts: a slime splat, a coin sparkle). Returns how many fit.
int EmitBurst(ParticleSystem *ps, ParticleKind kind, Vector2 centre, int count, float speed,
              float life);

// While moving, a puff of dust at the actor's feet every FOOT_DUST_INTERVAL
// seconds (the first right away). Standing still resets the rhythm.
void EmitFootDust(ParticleSystem *ps, const Actor *actor, int moving, float deltaTime);

// Raindrops landing at random spots in view (a world-space rectangle):
// RAIN_SPLASH_RATE a second at rain 1, fewer as rain (0..1) eases. Rain
// <= 0 (or not finite) makes none.
void EmitRainSplashes(ParticleSystem *ps, Rectangle view, float rain, float deltaTime);

// The number of ambient particles a map of this kind keeps on screen.
int AmbientTarget(AmbientKind kind);

// Top up the ambient particles of kind so about AmbientTarget(kind) are in
// view (a world-space rectangle), spawning new ones inside it. Ambient
// particles further than AMBIENT_MARGIN outside view are dropped (the
// player walked away from them).
void UpdateAmbient(ParticleSystem *ps, AmbientKind kind, Rectangle view);

// Age and move every particle by deltaTime seconds (non-finite or negative
// counts as zero) and drop the expired.
void UpdateParticles(ParticleSystem *ps, float deltaTime);

// How visible a particle is, 0..1: fading in at birth and out at death.
float ParticleAlpha(const Particle *p);

#endif // PARTICLES_H
