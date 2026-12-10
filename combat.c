/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: combat.c
    Description: Window-independent combat rules: player health, sword
                 attacks, knockback, invulnerability, and enemy behaviour
========================================================================= */

#include "combat.h"
#include "game.h"
#include <math.h>
#include <stddef.h>

// Enemies can't hurt the player while being knocked back.
#define ENEMY_KNOCKBACK_END (ENEMY_HURT_TIME - KNOCKBACK_TIME)

// Timers take any finite, non-negative time as it comes; only movement is
// clamped (see ClampFrameTime), since only a long step can skip a wall.
static float SanitizeDelta(float deltaTime)
{
    return (isfinite(deltaTime) && deltaTime > 0.0f) ? deltaTime : 0.0f;
}

float ClampFrameTime(float deltaTime)
{
    if (!isfinite(deltaTime) || deltaTime <= 0.0f) return 0.0f;
    return (deltaTime > MAX_FRAME_TIME) ? MAX_FRAME_TIME : deltaTime;
}

static float Tick(float timer, float deltaTime)
{
    timer -= deltaTime;
    return timer > 0.0f ? timer : 0.0f;
}

static Rectangle ActorRect(const Actor *actor)
{
    return (Rectangle){ actor->position.x, actor->position.y, actor->width, actor->height };
}

void InitPlayerCombat(PlayerCombat *pc)
{
    if (!pc) return;
    *pc = (PlayerCombat){ .health = PLAYER_MAX_HEALTH, .swordDamage = SWORD_DAMAGE };
}

void UpdatePlayerCombat(PlayerCombat *pc, float deltaTime)
{
    if (!pc) return;
    float dt = SanitizeDelta(deltaTime);
    // The cooldown only starts counting once the swing has finished.
    if (pc->attackTimer > 0.0f) {
        pc->attackTimer = Tick(pc->attackTimer, dt);
    } else {
        pc->cooldownTimer = Tick(pc->cooldownTimer, dt);
    }
    pc->invulnTimer = Tick(pc->invulnTimer, dt);
    pc->knockbackTimer = Tick(pc->knockbackTimer, dt);
}

int TryStartAttack(PlayerCombat *pc)
{
    if (!pc || IsPlayerDefeated(pc)) return 0;
    if (pc->attackTimer > 0.0f || pc->cooldownTimer > 0.0f) return 0;
    pc->attackTimer = ATTACK_DURATION;
    pc->cooldownTimer = ATTACK_COOLDOWN;
    return 1;
}

int IsAttacking(const PlayerCombat *pc)
{
    return pc && pc->attackTimer > 0.0f;
}

Rectangle SwordHitbox(const Actor *player)
{
    if (!player) return (Rectangle){ 0.0f, 0.0f, 0.0f, 0.0f };
    float cx = player->position.x + player->width / 2.0f;
    float cy = player->position.y + player->height / 2.0f;
    switch (player->facing) {
        case DIR_UP:
            return (Rectangle){ cx - SWORD_WIDTH / 2.0f, player->position.y - SWORD_REACH,
                                SWORD_WIDTH, SWORD_REACH };
        case DIR_LEFT:
            return (Rectangle){ player->position.x - SWORD_REACH, cy - SWORD_WIDTH / 2.0f,
                                SWORD_REACH, SWORD_WIDTH };
        case DIR_RIGHT:
            return (Rectangle){ player->position.x + player->width, cy - SWORD_WIDTH / 2.0f,
                                SWORD_REACH, SWORD_WIDTH };
        case DIR_DOWN:
        default:
            return (Rectangle){ cx - SWORD_WIDTH / 2.0f, player->position.y + player->height,
                                SWORD_WIDTH, SWORD_REACH };
    }
}

Vector2 KnockbackDirection(Rectangle from, Rectangle to)
{
    float dx = (to.x + to.width / 2.0f) - (from.x + from.width / 2.0f);
    float dy = (to.y + to.height / 2.0f) - (from.y + from.height / 2.0f);
    if (!isfinite(dx) || !isfinite(dy)) return (Vector2){ 0.0f, 0.0f };
    if (dx == 0.0f && dy == 0.0f) return (Vector2){ 0.0f, 0.0f };
    if (fabsf(dx) >= fabsf(dy)) return (Vector2){ dx > 0.0f ? 1.0f : -1.0f, 0.0f };
    return (Vector2){ 0.0f, dy > 0.0f ? 1.0f : -1.0f };
}

void PlayerCombatMovement(const PlayerCombat *pc, float inputVx, float inputVy,
                          float deltaTime, float *dx, float *dy)
{
    if (!dx || !dy) return;
    float dt = ClampFrameTime(deltaTime);
    *dx = inputVx * dt;
    *dy = inputVy * dt;
    if (!pc) return;
    if (pc->knockbackTimer > 0.0f) {
        *dx = pc->knockbackDir.x * KNOCKBACK_SPEED * dt;
        *dy = pc->knockbackDir.y * KNOCKBACK_SPEED * dt;
    } else if (IsAttacking(pc)) {
        *dx = 0.0f;
        *dy = 0.0f;
    }
}

int DamagePlayer(PlayerCombat *pc, int amount, Vector2 knockbackDir)
{
    if (!pc || amount <= 0) return 0;
    if (pc->invulnTimer > 0.0f || IsPlayerDefeated(pc)) return 0;
    pc->health = (amount >= pc->health) ? 0 : pc->health - amount;
    pc->invulnTimer = PLAYER_INVULN_TIME;
    pc->knockbackTimer = KNOCKBACK_TIME;
    pc->knockbackDir = knockbackDir;
    return 1;
}

int IsPlayerDefeated(const PlayerCombat *pc)
{
    return pc && pc->health <= 0;
}

// xorshift32: tiny, deterministic per enemy, and never yields 0 from a
// nonzero state.
static unsigned int NextRandom(unsigned int *state)
{
    unsigned int x = *state;
    x ^= x << 13u;
    x ^= x >> 17u;
    x ^= x << 5u;
    *state = x;
    return x;
}

int SpawnEnemies(const TileMap *map, Enemy *enemies, int maxEnemies, unsigned int seed)
{
    if (!map || !enemies || maxEnemies <= 0) return 0;
    int count = 0;
    for (int i = 0; i < map->enemyCount && count < maxEnemies; ++i) {
        const EnemySpawn *spawn = &map->enemies[i];
        if (!IsValidSpawnTile(map, spawn->tileX, spawn->tileY)) continue;

        // Mix the index in so enemies sharing a seed don't wander in step;
        // "| 1" keeps the xorshift state nonzero.
        unsigned int rng = (seed ^ ((unsigned int)i * 2654435761u)) | 1u;
        enemies[count++] = (Enemy){
            .actor = {
                .position = TileSpawnPosition(spawn->tileX, spawn->tileY),
                .width = PLAYER_SIZE,
                .height = PLAYER_SIZE,
                .facing = DIR_DOWN
            },
            .type = spawn->type,
            .health = SLIME_HEALTH,
            .rng = rng
        };
    }
    return count;
}

int IsEnemyAlive(const Enemy *enemy)
{
    return enemy && enemy->health > 0;
}

int HitEnemy(Enemy *enemy, int amount, Vector2 knockbackDir)
{
    if (!IsEnemyAlive(enemy) || amount <= 0 || enemy->hurtTimer > 0.0f) return 0;
    enemy->health = (amount >= enemy->health) ? 0 : enemy->health - amount;
    enemy->hurtTimer = ENEMY_HURT_TIME;
    enemy->knockbackDir = knockbackDir;
    return 1;
}

static Direction DirectionOf(Vector2 axisDir, Direction fallback)
{
    if (axisDir.x > 0.0f) return DIR_RIGHT;
    if (axisDir.x < 0.0f) return DIR_LEFT;
    if (axisDir.y > 0.0f) return DIR_DOWN;
    if (axisDir.y < 0.0f) return DIR_UP;
    return fallback;
}

// Pick the next wander step: pause or walk in a random direction, for
// 0.5-1.5 seconds.
static void ChooseWander(Enemy *enemy)
{
    unsigned int r = NextRandom(&enemy->rng);
    enemy->wanderMoving = (r % 4u) != 0u;  // walk 3/4 of the time
    enemy->actor.facing = (Direction)((r >> 2u) % 4u);
    enemy->wanderTimer = 0.5f + (float)((r >> 4u) % 1001u) / 1000.0f;
}

void UpdateEnemy(Enemy *enemy, const Actor *player, const TileMap *map,
                 const Rectangle *blockers, int blockerCount, float deltaTime)
{
    if (!IsEnemyAlive(enemy)) return;
    float dt = SanitizeDelta(deltaTime);
    float moveDt = ClampFrameTime(deltaTime);  // movement only; see MAX_FRAME_TIME
    float dx = 0.0f;
    float dy = 0.0f;
    // While chasing: the other axis toward the player, tried if the direct
    // route is blocked so the enemy slides around a wall instead of pushing
    // into it.
    Vector2 slideDir = { 0.0f, 0.0f };

    if (enemy->hurtTimer > 0.0f) {
        if (enemy->hurtTimer > ENEMY_KNOCKBACK_END) {
            dx = enemy->knockbackDir.x * KNOCKBACK_SPEED * moveDt;
            dy = enemy->knockbackDir.y * KNOCKBACK_SPEED * moveDt;
        }
        enemy->hurtTimer = Tick(enemy->hurtTimer, dt);
    } else {
        Rectangle self = ActorRect(&enemy->actor);
        int chasing = 0;
        if (player) {
            Rectangle target = ActorRect(player);
            float ox = (target.x + target.width / 2.0f) - (self.x + self.width / 2.0f);
            float oy = (target.y + target.height / 2.0f) - (self.y + self.height / 2.0f);
            float distSq = ox * ox + oy * oy;
            if (isfinite(distSq) && distSq <= SLIME_CHASE_RANGE * SLIME_CHASE_RANGE) {
                Vector2 dir = KnockbackDirection(self, target);
                dx = dir.x * SLIME_CHASE_SPEED * moveDt;
                dy = dir.y * SLIME_CHASE_SPEED * moveDt;
                enemy->actor.facing = DirectionOf(dir, enemy->actor.facing);
                if (dir.x != 0.0f && oy != 0.0f) {
                    slideDir.y = (oy > 0.0f) ? 1.0f : -1.0f;
                } else if (dir.y != 0.0f && ox != 0.0f) {
                    slideDir.x = (ox > 0.0f) ? 1.0f : -1.0f;
                }
                chasing = 1;
            }
        }
        if (!chasing) {
            enemy->wanderTimer = Tick(enemy->wanderTimer, dt);
            if (enemy->wanderTimer <= 0.0f) ChooseWander(enemy);
            if (enemy->wanderMoving) {
                int tx, ty;
                FacingTileOffset(enemy->actor.facing, &tx, &ty);
                dx = (float)tx * SLIME_WANDER_SPEED * moveDt;
                dy = (float)ty * SLIME_WANDER_SPEED * moveDt;
            }
        }
    }

    Vector2 before = enemy->actor.position;
    MoveActorWithBlockers(&enemy->actor, dx, dy, map, TILE_SIZE, blockers, blockerCount);
    if ((slideDir.x != 0.0f || slideDir.y != 0.0f) &&
        enemy->actor.position.x == before.x && enemy->actor.position.y == before.y) {
        MoveActorWithBlockers(&enemy->actor, slideDir.x * SLIME_CHASE_SPEED * moveDt,
                              slideDir.y * SLIME_CHASE_SPEED * moveDt, map, TILE_SIZE,
                              blockers, blockerCount);
    }
    UpdateActorAnimation(&enemy->actor, dx != 0.0f || dy != 0.0f, dt);
}

void UpdateEnemies(Enemy *enemies, int count, const Actor *player, const TileMap *map,
                   const Rectangle *blockers, int blockerCount, float deltaTime)
{
    if (!enemies || count <= 0) return;
    if (count > TILEMAP_MAX_ENEMIES) count = TILEMAP_MAX_ENEMIES;
    if (!blockers || blockerCount < 0) blockerCount = 0;
    if (blockerCount > TILEMAP_MAX_NPCS) blockerCount = TILEMAP_MAX_NPCS;

    // The fixed blockers, then (rebuilt per enemy) every other live enemy
    // where it stands now -- so each sees the ones already moved this frame.
    Rectangle all[TILEMAP_MAX_NPCS + TILEMAP_MAX_ENEMIES];
    for (int b = 0; b < blockerCount; ++b) all[b] = blockers[b];
    for (int i = 0; i < count; ++i) {
        int n = blockerCount;
        for (int j = 0; j < count; ++j) {
            if (j != i && IsEnemyAlive(&enemies[j])) all[n++] = ActorRect(&enemies[j].actor);
        }
        UpdateEnemy(&enemies[i], player, map, all, n, deltaTime);
    }
}

int ResolveSwordHits(const PlayerCombat *pc, const Actor *player, Enemy *enemies, int count)
{
    if (!IsAttacking(pc) || !player || !enemies) return 0;
    Rectangle blade = SwordHitbox(player);
    int fx, fy;
    FacingTileOffset(player->facing, &fx, &fy);
    Vector2 away = { (float)fx, (float)fy };

    int damage = (pc->swordDamage > 0) ? pc->swordDamage : SWORD_DAMAGE;
    int hits = 0;
    for (int i = 0; i < count; ++i) {
        if (!IsEnemyAlive(&enemies[i])) continue;
        if (!BoxesOverlap(blade, ActorRect(&enemies[i].actor))) continue;
        hits += HitEnemy(&enemies[i], damage, away);
    }
    return hits;
}

int ResolveContactDamage(PlayerCombat *pc, const Actor *player, const Enemy *enemies, int count)
{
    if (!pc || !player || !enemies) return 0;
    Rectangle self = ActorRect(player);
    for (int i = 0; i < count; ++i) {
        const Enemy *enemy = &enemies[i];
        if (!IsEnemyAlive(enemy) || enemy->hurtTimer > ENEMY_KNOCKBACK_END) continue;
        Rectangle box = ActorRect(&enemy->actor);
        if (!BoxesOverlap(self, box)) continue;
        if (DamagePlayer(pc, SLIME_CONTACT_DAMAGE, KnockbackDirection(box, self))) return 1;
        return 0;  // invulnerable: no other enemy can land a hit this frame either
    }
    return 0;
}
