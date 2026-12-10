/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: combat.h
    Description: Window-independent combat rules: player health, sword
                 attacks, knockback, invulnerability, and enemy behaviour
========================================================================= */

#ifndef COMBAT_H
#define COMBAT_H

#include <raylib/raylib.h>
#include "actor.h"
#include "tilemap.h"

// Speeds are pixels per second and durations are seconds, so play runs at
// the same pace whatever the frame rate. A frame counts for at most
// MAX_FRAME_TIME: after a hitch (a dragged window, a slow frame) the game
// slows down rather than jumping, so no step is long enough to skip
// through a wall. (The movement functions clamp it themselves; timers
// don't need to.) (the fastest, knockback, moves 18 px a frame at most --
// under a tile and under an actor's size).
#define MAX_FRAME_TIME 0.05f
#define PLAYER_SPEED 180.0f
#define PLAYER_MAX_HEALTH 6
#define SWORD_DAMAGE 1
#define SWORD_REACH 20.0f          // how far the blade extends past the player
#define SWORD_WIDTH 28.0f          // blade's extent across the facing axis
#define ATTACK_DURATION 0.20f      // the blade is out (and hits) this long
#define ATTACK_COOLDOWN 0.15f      // pause after a swing before the next one
#define PLAYER_INVULN_TIME 1.0f    // immunity (and flashing) after being hit
#define KNOCKBACK_TIME 0.15f
#define KNOCKBACK_SPEED 360.0f

#define SLIME_HEALTH 2
#define SLIME_CONTACT_DAMAGE 1
#define SLIME_WANDER_SPEED 45.0f
#define SLIME_CHASE_SPEED 90.0f
#define SLIME_CHASE_RANGE 160.0f   // 5 tiles: start chasing within this distance
#define ENEMY_HURT_TIME 0.30f      // immunity after a hit; longer than a swing,
                                   // so one swing hits an enemy at most once

typedef struct {
    int health;
    float attackTimer;     // > 0 while the sword is out
    float cooldownTimer;   // > 0 until the next swing may start
    float invulnTimer;     // > 0 while immune to damage
    float knockbackTimer;  // > 0 while being pushed by knockbackDir
    Vector2 knockbackDir;  // axis-aligned unit vector, or (0,0)
    int swordDamage;       // damage per sword hit; <= 0 means SWORD_DAMAGE
} PlayerCombat;

typedef struct {
    Actor actor;
    EnemyType type;
    int health;            // <= 0: defeated (not updated, drawn, or hit)
    float hurtTimer;       // > 0 while immune after a hit (knocked back
                           // for the first KNOCKBACK_TIME of it)
    Vector2 knockbackDir;
    float wanderTimer;     // seconds until the next wander decision
    int wanderMoving;      // 0 = pausing, 1 = walking in actor.facing
    unsigned int rng;      // per-enemy xorshift32 state (never 0)
    int looted;            // set once its gold has dropped (see economy.h)
} Enemy;

// deltaTime as one frame's worth of time: 0 for non-finite or negative
// values, at most MAX_FRAME_TIME.
float ClampFrameTime(float deltaTime);

// Full health, no timers running, a SWORD_DAMAGE sword.
void InitPlayerCombat(PlayerCombat *pc);

// Advance the player's combat timers by deltaTime seconds (non-finite or
// negative values count as zero). A NULL pc is a no-op.
void UpdatePlayerCombat(PlayerCombat *pc, float deltaTime);

// Start a sword swing if neither a swing nor its cooldown is in progress
// and the player is alive. Returns 1 if a swing started.
int TryStartAttack(PlayerCombat *pc);

// True while the sword is out (and can hit).
int IsAttacking(const PlayerCombat *pc);

// The sword's hitbox: SWORD_REACH long in front of the player's collision
// box along its facing, SWORD_WIDTH wide and centered across it.
Rectangle SwordHitbox(const Actor *player);

// Axis-aligned unit vector pointing from the center of `from` toward the
// center of `to`, along whichever axis separates them more (x on a tie),
// or (0,0) if the centers coincide. Used as a knockback direction.
Vector2 KnockbackDirection(Rectangle from, Rectangle to);

// The player's movement in pixels this frame, given the input velocity
// (pixels per second) and the frame time (clamped by ClampFrameTime):
// knockback overrides input, and the player stands still while swinging.
void PlayerCombatMovement(const PlayerCombat *pc, float inputVx, float inputVy,
                          float deltaTime, float *dx, float *dy);

// Deal `amount` damage unless the player is invulnerable or already
// defeated, then start invulnerability and knockback along knockbackDir.
// Health never drops below 0. Returns 1 if the damage landed.
int DamagePlayer(PlayerCombat *pc, int amount, Vector2 knockbackDir);

// True once health reaches 0.
int IsPlayerDefeated(const PlayerCombat *pc);

// Build the live enemy list from the map's ENEMIES section, at most
// maxEnemies. Spawns on a tile a PLAYER_SIZE actor can't stand on (solid
// or out of bounds) are skipped. seed varies wandering between runs (0 is
// allowed). Returns the number of enemies written.
int SpawnEnemies(const TileMap *map, Enemy *enemies, int maxEnemies, unsigned int seed);

// True if the enemy hasn't been defeated.
int IsEnemyAlive(const Enemy *enemy);

// Deal `amount` damage to a live enemy that isn't already hurt, and knock
// it back along knockbackDir. Returns 1 if the hit landed.
int HitEnemy(Enemy *enemy, int amount, Vector2 knockbackDir);

// Advance one live enemy by one frame: knockback if recently hit, else
// chase a player within SLIME_CHASE_RANGE along the axis that separates
// them more (sliding along the other axis toward them if that's blocked),
// else wander. Movement respects the tile map and the given
// solid blockers (e.g. NPCs). player may be NULL (no chasing).
void UpdateEnemy(Enemy *enemy, const Actor *player, const TileMap *map,
                 const Rectangle *blockers, int blockerCount, float deltaTime);

// UpdateEnemy for every enemy in turn, with each live enemy also blocking
// the others, so enemies don't pile into one another. (Ones that already
// overlap can still move apart; see MoveActorWithBlockers.) At most
// TILEMAP_MAX_NPCS blockers and TILEMAP_MAX_ENEMIES enemies are used.
void UpdateEnemies(Enemy *enemies, int count, const Actor *player, const TileMap *map,
                   const Rectangle *blockers, int blockerCount, float deltaTime);

// Hit every live enemy the player's sword overlaps (only while attacking)
// for pc->swordDamage, knocking each away along the player's facing.
// Returns the number hit. The blade needs no wall check: SWORD_REACH is
// shorter than a tile, and enemies never stand in solid tiles, so it can
// never reach one on the far side of a wall.
int ResolveSwordHits(const PlayerCombat *pc, const Actor *player, Enemy *enemies, int count);

// Damage the player if any live enemy that isn't being knocked back
// touches them, knocking the player away from that enemy. Returns 1 if the
// player took damage.
int ResolveContactDamage(PlayerCombat *pc, const Actor *player, const Enemy *enemies, int count);

#endif // COMBAT_H
