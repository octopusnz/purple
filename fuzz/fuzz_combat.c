/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_combat.c
    Description: Coverage-guided fuzz testing for the combat and gold rules

    Runs fuzzer-chosen frames of play through the same per-frame steps as
    main.c's exploring state (combat timers, facing, attack, movement with
    knockback, enemy AI, sword hits, gold drops and pickup, potions, contact
    damage) on a small fixed map
    with walls and one NPC blocker. Enemy spawn tiles, the wander seed, each
    frame's input, and each frame's delta time (including NaN/Inf/negative)
    come from the input.

    Input layout:
      [0]       bits 0-6: enemy count (mod TILEMAP_MAX_ENEMIES + 1);
                bit 7: the upgraded sword
      [1..4]    wander seed
      then 2 bytes per enemy: spawn tileX, tileY (mod map size; spawns on
                walls are skipped by SpawnEnemies)
      then 2 bytes per frame: input (bits 0-2: direction, 0 = none,
                1-4 = down/up/left/right; bit 3: attack; bit 4: drink
                a potion), delta time
                (255 = NaN, 254 = +Inf, 253 = -1, else byte/1000 seconds)

    Invariants asserted after every frame:
      1. Player health stays in [0, PLAYER_MAX_HEALTH] and only increases
         by drinking a potion (at most POTION_HEAL, using one up)
      2. Every timer is finite, >= 0, and no longer than its full duration
      3. Player and live enemies stay finite and out of solid tiles
      4. Enemy health stays in [0, SLIME_HEALTH] and never increases;
         defeated enemies never move
      5. Knockback directions are axis-aligned unit vectors or (0,0)
      6. Enemy RNG state is never 0 (xorshift would get stuck)
      7. An enemy outside the NPC blocker never moves into it
      8. A defeated player can't start a swing
      9. Gold never decreases or passes SAVEGAME_MAX_GOLD; every pile holds
         [SLIME_GOLD_MIN, SLIME_GOLD_MAX]; piles stay within MAX_GOLD_DROPS;
         every defeated enemy is looted unless the piles are full, and a
         live one never is
     10. Two live enemies that didn't overlap at the start of a frame
         don't overlap at its end (they block each other)
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../combat.h"
#include "../economy.h"
#include "../game.h"

#define MAP_W 10
#define MAP_H 10

static TileMap s_map;
static Rectangle s_blocker;

int LLVMFuzzerInitialize(int *argc, char ***argv)
{
    (void)argc;
    (void)argv;
    memset(&s_map, 0, sizeof(s_map));
    s_map.width = MAP_W;
    s_map.height = MAP_H;
    for (int y = 0; y < MAP_H; ++y) {
        for (int x = 0; x < MAP_W; ++x) {
            int solid = (x == 0 || y == 0 || x == MAP_W - 1 || y == MAP_H - 1);
            s_map.collision[y][x] = (unsigned char)solid;
        }
    }
    // A short interior wall to slide along and get stuck behind.
    s_map.collision[5][2] = 1;
    s_map.collision[5][3] = 1;
    Vector2 npc = TileSpawnPosition(6, 6);
    s_blocker = (Rectangle){ npc.x, npc.y, PLAYER_SIZE, PLAYER_SIZE };
    return 0;
}

static Rectangle Box(const Actor *a)
{
    return (Rectangle){ a->position.x, a->position.y, a->width, a->height };
}

static void CheckTimer(float t, float max)
{
    if (!isfinite(t) || t < 0.0f || t > max) __builtin_trap();
}

static void CheckDir(Vector2 d)
{
    int ax = (d.x == 0.0f) ? 0 : (d.x == 1.0f || d.x == -1.0f) ? 1 : -1;
    int ay = (d.y == 0.0f) ? 0 : (d.y == 1.0f || d.y == -1.0f) ? 1 : -1;
    if (ax < 0 || ay < 0 || ax + ay > 1) __builtin_trap();
}

static void CheckInWalkableSpace(const Actor *a)
{
    if (!isfinite(a->position.x) || !isfinite(a->position.y)) __builtin_trap();
    if (BoxCollidesTileMap(&s_map, Box(a), TILE_SIZE)) __builtin_trap();
}

int LLVMFuzzerTestOneInput(const uint8_t *data, size_t size)
{
    if (size < 5) return 0;
    size_t off = 0;

    TileMap map = s_map;
    int upgradedSword = (data[off] & 0x80u) != 0;
    map.enemyCount = (data[off++] & 0x7Fu) % (TILEMAP_MAX_ENEMIES + 1);
    unsigned int seed;
    memcpy(&seed, data + off, sizeof(seed));
    off += sizeof(seed);
    for (int i = 0; i < map.enemyCount; ++i) {
        if (off + 2 > size) {
            map.enemyCount = i;
            break;
        }
        map.enemies[i] = (EnemySpawn){
            .tileX = data[off] % MAP_W,
            .tileY = data[off + 1] % MAP_H,
            .type = ENEMY_SLIME
        };
        off += 2;
    }

    Enemy enemies[TILEMAP_MAX_ENEMIES];
    int enemyCount = SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, seed);
    if (enemyCount < 0 || enemyCount > map.enemyCount) __builtin_trap();

    Actor player = {
        .position = TileSpawnPosition(4, 3),
        .width = PLAYER_SIZE,
        .height = PLAYER_SIZE,
        .facing = DIR_DOWN
    };
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    if (upgradedSword) pc.swordDamage = UPGRADED_SWORD_DAMAGE;
    SaveGame save;
    memset(&save, 0, sizeof(save));
    save.potions = SAVEGAME_MAX_POTIONS;
    GoldDrop drops[MAX_GOLD_DROPS];
    int dropCount = 0;

    while (off + 2 <= size) {
        uint8_t input = data[off];
        uint8_t dtByte = data[off + 1];
        off += 2;
        float dt = (dtByte == 255) ? NAN
                 : (dtByte == 254) ? INFINITY
                 : (dtByte == 253) ? -1.0f
                 : (float)dtByte / 1000.0f;

        int prevHealth = pc.health;
        int prevGold = save.gold;
        int prevPotions = save.potions;
        Enemy before[TILEMAP_MAX_ENEMIES];
        memcpy(before, enemies, sizeof(Enemy) * (size_t)enemyCount);

        // --- One frame, in main.c's order ---
        UpdatePlayerCombat(&pc, dt);
        float inputDx = 0.0f, inputDy = 0.0f;
        Direction inputFacing = player.facing;
        switch (input & 7u) {
            case 1: inputDy = PLAYER_SPEED;  inputFacing = DIR_DOWN;  break;
            case 2: inputDy = -PLAYER_SPEED; inputFacing = DIR_UP;    break;
            case 3: inputDx = -PLAYER_SPEED; inputFacing = DIR_LEFT;  break;
            case 4: inputDx = PLAYER_SPEED;  inputFacing = DIR_RIGHT; break;
            default: break;
        }
        if (!IsAttacking(&pc) && pc.knockbackTimer <= 0.0f) player.facing = inputFacing;
        if (input & 8u) {
            int started = TryStartAttack(&pc);
            /* ----- Invariant 8 ----- */
            if (started && IsPlayerDefeated(&pc)) __builtin_trap();
        }
        float dx, dy;
        // Unclamped dt on purpose: the combat functions must clamp
        // movement themselves (main.c also clamps before calling them).
        PlayerCombatMovement(&pc, inputDx, inputDy, dt, &dx, &dy);
        MoveActorWithBlockers(&player, dx, dy, &map, TILE_SIZE, &s_blocker, 1);
        UpdateEnemies(enemies, enemyCount, &player, &map, &s_blocker, 1, dt);
        ResolveSwordHits(&pc, &player, enemies, enemyCount);
        DropGoldFromDefeated(enemies, enemyCount, drops, &dropCount, MAX_GOLD_DROPS);
        CollectGoldDrops(drops, &dropCount, Box(&player), &save);
        int drank = (input & 16u) ? DrinkPotion(&save, &pc) : 0;
        ResolveContactDamage(&pc, &player, enemies, enemyCount);

        /* ----- Invariant 1 ----- */
        int maxHealth = prevHealth + (drank ? POTION_HEAL : 0);
        if (pc.health < 0 || pc.health > PLAYER_MAX_HEALTH || pc.health > maxHealth) {
            __builtin_trap();
        }
        if (save.potions != prevPotions - drank) __builtin_trap();

        /* ----- Invariant 9 ----- */
        if (save.gold < prevGold || save.gold > SAVEGAME_MAX_GOLD) __builtin_trap();
        if (dropCount < 0 || dropCount > MAX_GOLD_DROPS) __builtin_trap();
        for (int i = 0; i < dropCount; ++i) {
            if (drops[i].amount < SLIME_GOLD_MIN || drops[i].amount > SLIME_GOLD_MAX) {
                __builtin_trap();
            }
        }
        for (int i = 0; i < enemyCount; ++i) {
            if (IsEnemyAlive(&enemies[i]) && enemies[i].looted) __builtin_trap();
            if (!IsEnemyAlive(&enemies[i]) && !enemies[i].looted &&
                dropCount < MAX_GOLD_DROPS) {
                __builtin_trap();
            }
        }
        /* ----- Invariant 2 (player) ----- */
        CheckTimer(pc.attackTimer, ATTACK_DURATION);
        CheckTimer(pc.cooldownTimer, ATTACK_COOLDOWN);
        CheckTimer(pc.invulnTimer, PLAYER_INVULN_TIME);
        CheckTimer(pc.knockbackTimer, KNOCKBACK_TIME);
        /* ----- Invariant 3 (player) and 5 (player) ----- */
        CheckInWalkableSpace(&player);
        CheckDir(pc.knockbackDir);

        for (int i = 0; i < enemyCount; ++i) {
            const Enemy *e = &enemies[i];
            /* ----- Invariant 4 ----- */
            if (e->health < 0 || e->health > SLIME_HEALTH || e->health > before[i].health) {
                __builtin_trap();
            }
            if (!IsEnemyAlive(&before[i]) &&
                (e->actor.position.x != before[i].actor.position.x ||
                 e->actor.position.y != before[i].actor.position.y)) {
                __builtin_trap();
            }
            /* ----- Invariants 2, 3, 5, 6 (enemies) ----- */
            CheckTimer(e->hurtTimer, ENEMY_HURT_TIME);
            if (!isfinite(e->wanderTimer) || e->wanderTimer < 0.0f || e->wanderTimer > 1.5f) {
                __builtin_trap();
            }
            CheckInWalkableSpace(&e->actor);
            CheckDir(e->knockbackDir);
            if (e->rng == 0u) __builtin_trap();
            /* ----- Invariant 7 ----- */
            if (!BoxesOverlap(Box(&before[i].actor), s_blocker) &&
                BoxesOverlap(Box(&e->actor), s_blocker)) {
                __builtin_trap();
            }
            /* ----- Invariant 10 ----- */
            for (int j = i + 1; j < enemyCount; ++j) {
                if (!IsEnemyAlive(&before[i]) || !IsEnemyAlive(&before[j])) continue;
                if (!IsEnemyAlive(e) || !IsEnemyAlive(&enemies[j])) continue;
                if (!BoxesOverlap(Box(&before[i].actor), Box(&before[j].actor)) &&
                    BoxesOverlap(Box(&e->actor), Box(&enemies[j].actor))) {
                    __builtin_trap();
                }
            }
        }
    }
    return 0;
}
