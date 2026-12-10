/* =========================================================================
    Purple - Fuzz Testing
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    See LICENSE.txt for 3rd party library and other resource licenses.
    File: fuzz_combat.c
    Description: Coverage-guided fuzz testing for the combat and gold
                 rules, strolling NPCs, and particles

    Runs fuzzer-chosen frames of play through the same per-frame steps as
    main.c's exploring state (combat timers, facing, attack, movement with
    knockback, NPC strolling, enemy AI, sword hits, gold drops and pickup,
    potions, contact damage, footstep dust, splats, sparkles and ambient
    particles) on a small fixed map with walls, one fixed blocker and two
    strolling NPCs. Enemy spawn tiles, the wander seed (which also picks the
    ambience), each frame's input, and each frame's delta time (including
    NaN/Inf/negative) come from the input.

    Input layout:
      [0]       bits 0-6: enemy count (mod TILEMAP_MAX_ENEMIES + 1);
                bit 7: the upgraded sword
      [1..4]    wander seed
      then 2 bytes per enemy: spawn tileX, tileY (mod map size; spawns on
                walls are skipped by SpawnEnemies)
      then 2 bytes per frame: input (bits 0-2: direction, 0 = none,
                1-4 = down/up/left/right; bit 3: attack; bit 4: drink
                a potion; bit 5: jump to the next weather), delta time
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
     11. NPCs stay finite, out of solid tiles and within NPC_LEASH of home,
         with a nonzero RNG and a sane wander timer, and their strolling
         never walks one into the player, a live enemy, the fixed blocker
         or another NPC it wasn't already touching
     12. Particles stay within MAX_PARTICLES, finite, younger than their
         life, with an alpha in [0, 1]
     13. The weather stays a known kind with its strength, rain, fog,
         gloom and lightning flash in [0, 1], its timers finite, and its
         RNG nonzero; rain never jumps by more than one frame's fade
     14. The day clock stays in [0, 24) with NightAmount in [0, 1] and a
         daylight tint fully opaque; at most CHATTER_MAX_BUBBLES NPCs talk
         at once, each remark naming a line that exists, and its timers
         stay within their lengths
========================================================================= */

#include <stdint.h>
#include <string.h>
#include <math.h>
#include "../combat.h"
#include "../economy.h"
#include "../game.h"
#include "../npc.h"
#include "../particles.h"
#include "../weather.h"
#include "../daynight.h"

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
    // Two strolling townsfolk (tiny-dungeon people, keeping no shop).
    const int npcTiles[2][2] = { {2, 7}, {7, 2} };
    for (int i = 0; i < 2; ++i) {
        Npc *n = &s_map.npcs[s_map.npcCount++];
        n->tileX = npcTiles[i][0];
        n->tileY = npcTiles[i][1];
        n->sprite = 2100;
        strcpy(n->dialogueFile, "dialogue/fuzz.txt");
    }
    // A warp beside one of them, which it must never step onto.
    s_map.warps[s_map.warpCount++] = (Warp){ .triggerX = 3, .triggerY = 7, .destMap = "maps/x.map" };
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
    NpcActor npcs[TILEMAP_MAX_NPCS];
    int npcCount = SpawnNpcActors(&map, npcs, TILEMAP_MAX_NPCS, seed ^ 0x9e3779b9u);
    if (npcCount != map.npcCount) __builtin_trap();
    static ParticleSystem ps;
    InitParticles(&ps, seed);
    AmbientKind ambient = (AmbientKind)(seed % 4u);
    Weather weather;
    InitWeather(&weather, seed);
    DayClock clock;
    InitDayClock(&clock, (float)(seed % 24u));
    // Every NPC has a little to say in each mood.
    static Chatter chatter[TILEMAP_MAX_NPCS];
    for (int i = 0; i < npcCount; ++i) {
        memset(&chatter[i], 0, sizeof(chatter[i]));
        for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) {
            chatter[i].lineCount[mood] = 1 + (int)((seed >> (mood * 2)) % CHATTER_MAX_LINES);
            for (int l = 0; l < chatter[i].lineCount[mood]; ++l) strcpy(chatter[i].lines[mood][l], "Hm.");
        }
    }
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
        // The fixed blocker, then the NPCs where they stand.
        Rectangle solids[1 + TILEMAP_MAX_NPCS];
        solids[0] = s_blocker;
        for (int i = 0; i < npcCount; ++i) solids[1 + i] = Box(&npcs[i].actor);
        Vector2 playerBefore = player.position;
        MoveActorWithBlockers(&player, dx, dy, &map, TILE_SIZE, solids, 1 + npcCount);
        EmitFootDust(&ps, &player, player.position.x != playerBefore.x ||
                                   player.position.y != playerBefore.y, dt);

        // NPCs stroll, blocked by the player, live enemies, the fixed
        // blocker and each other.
        Rectangle npcBlockers[TILEMAP_MAX_ENEMIES + 1];
        int npcBlockerCount = 0;
        npcBlockers[npcBlockerCount++] = Box(&player);
        for (int i = 0; i < enemyCount && npcBlockerCount < TILEMAP_MAX_ENEMIES; ++i) {
            if (IsEnemyAlive(&enemies[i])) npcBlockers[npcBlockerCount++] = Box(&enemies[i].actor);
        }
        npcBlockers[npcBlockerCount++] = s_blocker;
        NpcActor npcsBefore[TILEMAP_MAX_NPCS];
        memcpy(npcsBefore, npcs, sizeof(NpcActor) * (size_t)npcCount);
        UpdateNpcActors(npcs, npcCount, &player, &map, npcBlockers, npcBlockerCount, dt);
        for (int i = 0; i < npcCount; ++i) {
            const NpcActor *n = &npcs[i];
            /* ----- Invariant 11 ----- */
            CheckInWalkableSpace(&n->actor);
            if (fabsf(n->actor.position.x - n->home.x) > NPC_LEASH + 0.001f ||
                fabsf(n->actor.position.y - n->home.y) > NPC_LEASH + 0.001f) {
                __builtin_trap();
            }
            if (n->rng == 0u || !isfinite(n->wanderTimer) || n->wanderTimer > 3.0f) __builtin_trap();
            Rectangle was = Box(&npcsBefore[i].actor);
            Rectangle now = Box(&n->actor);
            for (int b = 0; b < npcBlockerCount; ++b) {
                if (!BoxesOverlap(was, npcBlockers[b]) && BoxesOverlap(now, npcBlockers[b])) {
                    __builtin_trap();
                }
            }
            for (int j = 0; j < npcCount; ++j) {
                if (j == i) continue;
                if (!BoxesOverlap(was, Box(&npcsBefore[j].actor)) &&
                    BoxesOverlap(now, Box(&npcs[j].actor))) {
                    __builtin_trap();
                }
            }
            for (int w = 0; w < map.warpCount; ++w) {
                Rectangle door = { (float)map.warps[w].triggerX * TILE_SIZE,
                                   (float)map.warps[w].triggerY * TILE_SIZE, TILE_SIZE, TILE_SIZE };
                if (!BoxesOverlap(was, door) && BoxesOverlap(now, door)) __builtin_trap();
            }
        }
        for (int i = 0; i < npcCount; ++i) solids[1 + i] = Box(&npcs[i].actor);

        AdvanceDayClock(&clock, dt);
        float night = NightAmount(clock.hour);
        UpdateChatter(npcs, chatter, npcCount, &player, night > 0.5f, WeatherRain(&weather) > 0.15f, dt);
        /* ----- Invariant 14 ----- */
        if (!(clock.hour >= 0.0f && clock.hour < 24.0f) || !(night >= 0.0f && night <= 1.0f)) {
            __builtin_trap();
        }
        if (DaylightTint(clock.hour).a != 255) __builtin_trap();
        int talking = 0;
        for (int i = 0; i < npcCount; ++i) {
            const NpcActor *n = &npcs[i];
            if (!(n->bubbleTimer >= 0.0f && n->bubbleTimer <= CHATTER_BUBBLE_TIME)) __builtin_trap();
            if (!(n->chatterGap >= 0.0f &&
                  n->chatterGap <= CHATTER_BUBBLE_TIME + CHATTER_GAP_MAX + CHATTER_FIRST_MAX)) {
                __builtin_trap();
            }
            if (n->bubbleTimer > 0.0f) {
                talking++;
                if (n->bubbleMood < 0 || n->bubbleMood >= CHATTER_MOOD_COUNT ||
                    n->bubbleLine < 0 || n->bubbleLine >= chatter[i].lineCount[n->bubbleMood]) {
                    __builtin_trap();
                }
            }
        }
        if (talking > CHATTER_MAX_BUBBLES) __builtin_trap();

        UpdateEnemies(enemies, enemyCount, &player, &map, solids, 1 + npcCount, dt);
        int wasAlive[TILEMAP_MAX_ENEMIES];
        for (int i = 0; i < enemyCount; ++i) wasAlive[i] = IsEnemyAlive(&enemies[i]);
        ResolveSwordHits(&pc, &player, enemies, enemyCount);
        for (int i = 0; i < enemyCount; ++i) {
            if (wasAlive[i] && !IsEnemyAlive(&enemies[i])) {
                Vector2 c = { enemies[i].actor.position.x + 12.0f, enemies[i].actor.position.y + 12.0f };
                EmitBurst(&ps, PARTICLE_SPLAT, c, 14, 90.0f, 0.45f);
            }
        }
        DropGoldFromDefeated(enemies, enemyCount, drops, &dropCount, MAX_GOLD_DROPS);
        if (CollectGoldDrops(drops, &dropCount, Box(&player), &save) > 0) {
            Vector2 c = { player.position.x + 12.0f, player.position.y + 12.0f };
            EmitBurst(&ps, PARTICLE_SPARKLE, c, 8, 40.0f, 0.5f);
        }
        float rainBefore = WeatherRain(&weather);
        int jumped = (input & 32u) != 0;
        if (jumped) SetWeather(&weather, (WeatherKind)((weather.kind + 1) % WEATHER_KIND_COUNT));
        UpdateWeather(&weather, dt);
        /* ----- Invariant 13 ----- */
        if ((int)weather.kind < 0 || weather.kind >= WEATHER_KIND_COUNT) __builtin_trap();
        if (!(weather.strength >= 0.0f && weather.strength <= 1.0f)) __builtin_trap();
        if (!(weather.flash >= 0.0f && weather.flash <= 1.0f)) __builtin_trap();
        if (!isfinite(weather.spellTimer) || !isfinite(weather.lightningTimer)) __builtin_trap();
        if (weather.rng == 0u) __builtin_trap();
        float rainNow = WeatherRain(&weather);
        float fogNow = WeatherFog(&weather);
        float gloomNow = WeatherGloom(&weather);
        if (!(rainNow >= 0.0f && rainNow <= 1.0f) || !(fogNow >= 0.0f && fogNow <= 1.0f) ||
            !(gloomNow >= 0.0f && gloomNow <= 1.0f)) {
            __builtin_trap();
        }
        float step = (isfinite(dt) && dt > 0.0f) ? dt / WEATHER_FADE_TIME : 0.0f;
        if (!jumped && fabsf(rainNow - rainBefore) > step + 0.0001f) __builtin_trap();
        Rectangle view = { player.position.x - 300.0f, player.position.y - 150.0f, 600.0f, 300.0f };
        EmitRainSplashes(&ps, view, rainNow, dt);
        UpdateParticles(&ps, dt);
        UpdateAmbient(&ps, rainNow > 0.15f ? AMBIENT_NONE : ambient, view);
        /* ----- Invariant 12 ----- */
        if (ps.count < 0 || ps.count > MAX_PARTICLES) __builtin_trap();
        for (int i = 0; i < ps.count; ++i) {
            const Particle *p = &ps.particles[i];
            if (!isfinite(p->position.x) || !isfinite(p->position.y) ||
                !isfinite(p->velocity.x) || !isfinite(p->velocity.y)) {
                __builtin_trap();
            }
            if (!(p->age >= 0.0f && p->age < p->life)) __builtin_trap();
            float alpha = ParticleAlpha(p);
            if (!(alpha >= 0.0f && alpha <= 1.0f)) __builtin_trap();
        }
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
