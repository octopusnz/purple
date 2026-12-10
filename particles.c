/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: particles.c
    Description: Window-independent particle effects: footstep dust, slime
                 splats, coin sparkles, and each map's ambient butterflies,
                 fireflies or dust motes (main.c draws them)
========================================================================= */

#include "particles.h"
#include <math.h>
#include <stddef.h>

#define TWO_PI 6.28318531f
// Seconds a particle takes to fade in, and to fade out (at most half its
// life each).
#define PARTICLE_FADE_IN 0.6f
#define PARTICLE_FADE_OUT 0.8f

static unsigned int NextParticleRandom(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

// A random float in [lo, hi].
static float RandomRange(ParticleSystem *ps, float lo, float hi)
{
    float unit = (float)(NextParticleRandom(&ps->rng) % 10001u) / 10000.0f;
    return lo + (hi - lo) * unit;
}

static Vector2 RandomDirection(ParticleSystem *ps, float speed)
{
    float angle = RandomRange(ps, 0.0f, TWO_PI);
    return (Vector2){ cosf(angle) * speed, sinf(angle) * speed };
}

static int IsAmbient(ParticleKind kind)
{
    return kind == PARTICLE_BUTTERFLY || kind == PARTICLE_FIREFLY || kind == PARTICLE_MOTE;
}

void InitParticles(ParticleSystem *ps, unsigned int seed)
{
    if (!ps) return;
    ps->count = 0;
    ps->rng = seed | 1u;
    ps->dustTimer = 0.0f;
    ps->splashCarry = 0.0f;
}

void ClearParticles(ParticleSystem *ps)
{
    if (!ps) return;
    ps->count = 0;
    ps->dustTimer = 0.0f;
    ps->splashCarry = 0.0f;
}

int EmitParticle(ParticleSystem *ps, ParticleKind kind, Vector2 position, Vector2 velocity,
                 float life)
{
    if (!ps || ps->count < 0 || ps->count >= MAX_PARTICLES) return 0;
    if (!isfinite(position.x) || !isfinite(position.y) ||
        !isfinite(velocity.x) || !isfinite(velocity.y) || !isfinite(life) || life <= 0.0f) {
        return 0;
    }
    if (ps->rng == 0u) ps->rng = 1u;
    ps->particles[ps->count++] = (Particle){
        .kind = kind,
        .position = position,
        .velocity = velocity,
        .age = 0.0f,
        .life = life,
        .phase = RandomRange(ps, 0.0f, TWO_PI)
    };
    return 1;
}

int EmitBurst(ParticleSystem *ps, ParticleKind kind, Vector2 centre, int count, float speed,
              float life)
{
    if (!ps || count <= 0 || !isfinite(speed)) return 0;
    if (ps->rng == 0u) ps->rng = 1u;
    int added = 0;
    for (int i = 0; i < count; ++i) {
        Vector2 velocity = RandomDirection(ps, RandomRange(ps, 0.4f, 1.0f) * speed);
        float jitter = RandomRange(ps, 0.7f, 1.0f);
        added += EmitParticle(ps, kind, centre, velocity, life * jitter);
    }
    return added;
}

void EmitFootDust(ParticleSystem *ps, const Actor *actor, int moving, float deltaTime)
{
    if (!ps || !actor) return;
    if (!moving) {
        ps->dustTimer = 0.0f;
        return;
    }
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    ps->dustTimer -= dt;
    if (ps->dustTimer > 0.0f) return;
    ps->dustTimer = FOOT_DUST_INTERVAL;
    if (ps->rng == 0u) ps->rng = 1u;
    Vector2 feet = { actor->position.x + actor->width / 2.0f + RandomRange(ps, -4.0f, 4.0f),
                     actor->position.y + actor->height - 2.0f };
    Vector2 drift = { RandomRange(ps, -6.0f, 6.0f), RandomRange(ps, -10.0f, -4.0f) };
    EmitParticle(ps, PARTICLE_DUST, feet, drift, 0.45f);
}

void EmitRainSplashes(ParticleSystem *ps, Rectangle view, float rain, float deltaTime)
{
    if (!ps) return;
    if (!isfinite(rain) || rain <= 0.0f || !isfinite(view.x) || !isfinite(view.y) ||
        !isfinite(view.width) || !isfinite(view.height) || view.width <= 0.0f || view.height <= 0.0f) {
        ps->splashCarry = 0.0f;
        return;
    }
    if (rain > 1.0f) rain = 1.0f;
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    // A frame owes rate * dt splashes; the fraction left over carries to
    // the next frame, so light rain still splashes now and then. At most a
    // second's worth, so one long frame can't flood the system.
    float owed = ps->splashCarry + RAIN_SPLASH_RATE * rain * dt;
    if (owed > RAIN_SPLASH_RATE) owed = RAIN_SPLASH_RATE;
    if (ps->rng == 0u) ps->rng = 1u;
    while (owed >= 1.0f) {
        owed -= 1.0f;
        Vector2 at = { RandomRange(ps, view.x, view.x + view.width),
                       RandomRange(ps, view.y, view.y + view.height) };
        EmitParticle(ps, PARTICLE_SPLASH, at, (Vector2){ 0.0f, 0.0f }, RAIN_SPLASH_LIFE);
    }
    ps->splashCarry = owed;
}

int AmbientTarget(AmbientKind kind)
{
    switch (kind) {
        case AMBIENT_BUTTERFLIES: return 6;
        case AMBIENT_FIREFLIES: return 16;
        case AMBIENT_DUST: return 14;
        default: return 0;
    }
}

static void SpawnAmbient(ParticleSystem *ps, AmbientKind kind, Rectangle view)
{
    Vector2 at = { RandomRange(ps, view.x, view.x + view.width),
                   RandomRange(ps, view.y, view.y + view.height) };
    switch (kind) {
        case AMBIENT_BUTTERFLIES:
            EmitParticle(ps, PARTICLE_BUTTERFLY, at, RandomDirection(ps, RandomRange(ps, 14.0f, 24.0f)),
                         RandomRange(ps, 7.0f, 13.0f));
            break;
        case AMBIENT_FIREFLIES:
            EmitParticle(ps, PARTICLE_FIREFLY, at, RandomDirection(ps, RandomRange(ps, 3.0f, 8.0f)),
                         RandomRange(ps, 3.0f, 6.0f));
            break;
        case AMBIENT_DUST:
            // Settling slowly, swaying a little (see UpdateParticles).
            EmitParticle(ps, PARTICLE_MOTE, at,
                         (Vector2){ RandomRange(ps, -2.0f, 2.0f), RandomRange(ps, 1.0f, 3.0f) },
                         RandomRange(ps, 5.0f, 10.0f));
            break;
        default: break;
    }
}

static int PointInside(Vector2 point, Rectangle rect)
{
    return point.x >= rect.x && point.x <= rect.x + rect.width &&
           point.y >= rect.y && point.y <= rect.y + rect.height;
}

static void RemoveAt(ParticleSystem *ps, int i)
{
    ps->particles[i] = ps->particles[--ps->count];
}

void UpdateAmbient(ParticleSystem *ps, AmbientKind kind, Rectangle view)
{
    if (!ps || ps->count < 0 || ps->count > MAX_PARTICLES) return;
    if (!isfinite(view.x) || !isfinite(view.y) || !isfinite(view.width) || !isfinite(view.height) ||
        view.width <= 0.0f || view.height <= 0.0f) {
        return;
    }
    if (ps->rng == 0u) ps->rng = 1u;
    Rectangle keep = { view.x - AMBIENT_MARGIN, view.y - AMBIENT_MARGIN,
                       view.width + 2.0f * AMBIENT_MARGIN, view.height + 2.0f * AMBIENT_MARGIN };
    int ambient = 0;
    for (int i = ps->count - 1; i >= 0; --i) {
        const Particle *p = &ps->particles[i];
        if (!IsAmbient(p->kind)) continue;
        if (!PointInside(p->position, keep)) {
            RemoveAt(ps, i);
            continue;
        }
        ambient++;
    }
    for (int target = AmbientTarget(kind); ambient < target && ps->count < MAX_PARTICLES; ++ambient) {
        SpawnAmbient(ps, kind, view);
    }
}

// Turn a velocity by angle radians.
static Vector2 Rotate(Vector2 v, float angle)
{
    float c = cosf(angle);
    float s = sinf(angle);
    return (Vector2){ v.x * c - v.y * s, v.x * s + v.y * c };
}

void UpdateParticles(ParticleSystem *ps, float deltaTime)
{
    if (!ps || ps->count < 0 || ps->count > MAX_PARTICLES) return;
    float dt = (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
    for (int i = ps->count - 1; i >= 0; --i) {
        Particle *p = &ps->particles[i];
        p->age += dt;
        if (!(p->age < p->life)) {
            RemoveAt(ps, i);
            continue;
        }
        switch (p->kind) {
            case PARTICLE_DUST:
            case PARTICLE_SPLAT:
            case PARTICLE_SPARKLE: {
                // Thrown out, then slowing to a stop.
                float drag = expf(-4.0f * dt);
                p->velocity.x *= drag;
                p->velocity.y *= drag;
                break;
            }
            case PARTICLE_BUTTERFLY:
                // Wheeling this way and that.
                p->velocity = Rotate(p->velocity, 2.5f * sinf(p->age * 1.1f + p->phase) * dt);
                break;
            case PARTICLE_FIREFLY:
                p->velocity = Rotate(p->velocity, 1.5f * sinf(p->age * 0.7f + p->phase) * dt);
                break;
            case PARTICLE_MOTE:
                p->velocity.x = 2.0f * sinf(p->age * 0.8f + p->phase);
                break;
            case PARTICLE_SPLASH:
                break;  // stays where it landed
        }
        p->position.x += p->velocity.x * dt;
        p->position.y += p->velocity.y * dt;
    }
}

float ParticleAlpha(const Particle *p)
{
    if (!p || !(p->life > 0.0f)) return 0.0f;
    // Bursts and dust are brief: they start solid and only fade out.
    float fadeIn = IsAmbient(p->kind) ? fminf(PARTICLE_FADE_IN, p->life / 2.0f) : 0.0f;
    float fadeOut = IsAmbient(p->kind) ? fminf(PARTICLE_FADE_OUT, p->life / 2.0f) : p->life;
    float alpha = 1.0f;
    if (fadeIn > 0.0f && p->age < fadeIn) alpha = p->age / fadeIn;
    float left = p->life - p->age;
    if (left < fadeOut) alpha = fminf(alpha, left / fadeOut);
    if (!isfinite(alpha) || alpha < 0.0f) return 0.0f;
    return alpha > 1.0f ? 1.0f : alpha;
}
