/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: main.c
    Description: Main game loop and rendering
========================================================================= */

#include <raylib/raylib.h>
#include <raylib/rlgl.h>
#include <math.h>
#include <stdio.h>
#include <time.h>
#include "actor.h"
#include "combat.h"
#include "dialogue.h"
#include "economy.h"
#include "game.h"
#include "npc.h"
#include "particles.h"
#include "weather.h"
#include "daynight.h"
#include "savegame.h"
#include "tilemap.h"
#include "resource.h"

#define SCREEN_WIDTH 1200
#define SCREEN_HEIGHT 600
// World pixels are drawn at 2x: a whole number keeps every pixel-art pixel
// the same size. The camera therefore sees VIEW_WIDTH x VIEW_HEIGHT world
// pixels (about 19 x 9 tiles).
#define CAMERA_ZOOM 2.0f
#define VIEW_WIDTH ((int)((float)SCREEN_WIDTH / CAMERA_ZOOM))
#define VIEW_HEIGHT ((int)((float)SCREEN_HEIGHT / CAMERA_ZOOM))
#define FADE_DURATION 0.25f
#define KEY_INTERACT KEY_SPACE
#define KEY_CANCEL KEY_ESCAPE
#define KEY_ATTACK KEY_ONE
#define KEY_POTION KEY_TWO
#define FLASH_PERIOD 0.1f
// A hit shows the sprite solid white this long (see the flash shader).
#define HIT_FLASH_TIME 0.1f
// Taking a hit shakes the screen this long, by up to this many pixels.
#define SHAKE_TIME 0.2f
#define SHAKE_PIXELS 4.0f
// Every bit of text uses KenPixel, a 12-pixel font, at 24: twice its
// size, so each font pixel is 2x2 screen pixels like the 2x art. Other
// sizes would blur or distort it.
#define UI_FONT_SIZE 24.0f
#define UI_FONT_SPACING 0.0f
#define DEFAULT_MAP_PATH "maps/town.map"
#define ITEM_MARKER_RADIUS 6.0f

// Art: Kenney's Tiny Dungeon and Tiny Town sheets (CC0, see
// resources/KENNEY-LICENSE.txt): 12 columns of 16x16 tiles, no spacing,
// drawn at 2x so one sheet tile fills one TILE_SIZE map tile. Indices are
// row * 12 + column.
#define SHEET_TILE 16.0f
#define SHEET_COLUMNS 12
#define ACTOR_SPRITE_SIZE 32.0f
// Maps name their own art (see DecodeTileArt); these are only for cells
// whose id names no art, and for things maps don't place.
#define ART_FALLBACK_FLOOR 48  // tiny-dungeon: plain sand floor
#define ART_FALLBACK_WALL 40   // tiny-dungeon: grey brick
#define ART_PLAYER 96          // tiny-dungeon: knight
#define ART_NPC 84             // tiny-dungeon: wizard (NPCs without a sprite)
#define ART_SLIME 108          // tiny-dungeon: green slime
#define ART_SWORD 104          // tiny-dungeon: sword, blade pointing up
#define ART_KEY 117            // tiny-town: key
#define ART_COIN 93            // tiny-town: gold coin
#define ART_POTION 115         // tiny-dungeon: red potion
#define SHOP_ROW_HEIGHT 30.0f
// Soft shadow under each character's feet.
#define SHADOW_COLOR ((Color){0, 0, 0, 70})
#define SHADOW_RADIUS_Y 3.5f
// Slimes squash and stretch: by this much (fraction of their size) and
// this fast (radians per second), more while moving than at rest.
#define SLIME_WOBBLE_MOVING 0.14f
#define SLIME_WOBBLE_RESTING 0.05f
#define SLIME_WOBBLE_SPEED_MOVING 12.0f
#define SLIME_WOBBLE_SPEED_RESTING 4.0f
// The sword sweeps through this many degrees, centred on the facing.
#define SWORD_ARC_DEGREES 120.0f
// Woods with fireflies lie in the canopy's shade: everything under it is
// multiplied by this (darker and a little blue-green), and the fireflies
// glow over it.
#define CANOPY_SHADE ((Color){175, 195, 200, 255})
// Weather, drawn on outdoor maps only. Clouds dim the day toward
// GLOOM_COLOR (multiplied in, at full gloom); the heaviest rain has
// RAIN_DROPS drops in view, falling RAIN_FALL_SPEED px/s.
#define GLOOM_COLOR ((Color){105, 115, 150, 255})
#define RAIN_DROPS 260
#define RAIN_FALL_SPEED 320.0f
#define FOG_BANKS 10
#define KEY_DEBUG_WEATHER KEY_F1
#define KEY_DEBUG_CLOCK KEY_F2
// At night, house windows glow (these Tiny Town wall pieces are windows)
// and the player carries a little light, added over the darkness.
#define ART_WINDOW_WOOD 1084
#define ART_WINDOW_STONE 1088
#define WINDOW_GLOW ((Color){255, 185, 90, 150})
#define LANTERN_GLOW ((Color){255, 215, 160, 45})
#define LANTERN_RADIUS 80.0f
// Standing people shift their weight: a one-pixel bob, this often.
#define NPC_IDLE_PERIOD 1.6f

typedef struct {
    Texture2D dungeon;  // id 0 if it failed to load: draw shapes instead
    Texture2D town;
} Art;

typedef enum {
    STATE_EXPLORING,
    STATE_TRANSITIONING,
    STATE_DIALOGUE,
    STATE_SHOP,
    STATE_CONFIRM_QUIT
} GameState;

// Draw sheet tile `index` into dest (top-left and size, world space),
// optionally mirrored horizontally and rotated (degrees, clockwise) about
// dest's center.
static void DrawSheetTile(Texture2D sheet, int index, Rectangle dest, float rotation,
                          int flipX, Color tint)
{
    int column = index % SHEET_COLUMNS;
    int row = index / SHEET_COLUMNS;
    Rectangle src = {
        (float)column * SHEET_TILE,
        (float)row * SHEET_TILE,
        flipX ? -SHEET_TILE : SHEET_TILE,
        SHEET_TILE
    };
    Vector2 origin = { dest.width / 2.0f, dest.height / 2.0f };
    Rectangle centered = { dest.x + origin.x, dest.y + origin.y, dest.width, dest.height };
    DrawTexturePro(sheet, src, centered, origin, rotation, tint);
}

// The sheet texture an ArtSheet names (id 0 for ART_SHEET_NONE).
static Texture2D SheetTexture(const Art *art, ArtSheet sheet)
{
    if (sheet == ART_SHEET_TOWN) return art->town;
    if (sheet == ART_SHEET_DUNGEON) return art->dungeon;
    return (Texture2D){ 0 };
}

// Draw art id `id` into dest. Returns 0 (nothing drawn) for an id that
// names no art or whose sheet failed to load.
static int DrawArtId(const Art *art, int id, Rectangle dest)
{
    int index = 0;
    Texture2D sheet = SheetTexture(art, DecodeTileArt(id, &index));
    if (sheet.id == 0) return 0;
    DrawSheetTile(sheet, index, dest, 0.0f, 0, WHITE);
    return 1;
}

// Draws only the tiles the camera can see: a big map is mostly off screen.
// Each cell is its ground art with its overlay art (fences, trees, roofs,
// furniture) on top. Ground that names no art (or whose sheet is missing)
// falls back to brick for solid cells and sand for walkable ones, or to
// plain colours without the dungeon sheet.
static void DrawTileMap(const TileMap *map, float tileSize, Vector2 cameraTarget, const Art *art)
{
    int x0, y0, x1, y1;
    if (!VisibleTileRange(map, cameraTarget, VIEW_WIDTH, VIEW_HEIGHT, &x0, &y0, &x1, &y1)) return;
    for (int y = y0; y <= y1; ++y) {
        for (int x = x0; x <= x1; ++x) {
            Rectangle dest = { (float)x * tileSize, (float)y * tileSize, tileSize, tileSize };
            int isSolid = map->collision[y][x] != 0;
            if (!DrawArtId(art, map->tiles[y][x], dest)) {
                if (art->dungeon.id != 0) {
                    DrawSheetTile(art->dungeon, isSolid ? ART_FALLBACK_WALL : ART_FALLBACK_FLOOR,
                                  dest, 0.0f, 0, WHITE);
                } else {
                    DrawRectangleRec(dest, isSolid ? (Color){60, 60, 80, 255}
                                                   : (Color){20, 20, 35, 255});
                }
            }
            DrawArtId(art, map->overlay[y][x], dest);
        }
    }
}

// Draws every item not yet recorded in *save as a key on its tile (there's
// only the Rusty Key so far; items don't name their own art yet).
static void DrawItems(const TileMap *map, float tileSize, const SaveGame *save, const Art *art)
{
    for (int i = 0; i < map->itemCount; ++i) {
        const Item *item = &map->items[i];
        if (SaveGameHasItem(save, item->itemId)) continue;

        Rectangle dest = { (float)item->tileX * tileSize, (float)item->tileY * tileSize,
                           tileSize, tileSize };
        if (art->town.id != 0) {
            DrawSheetTile(art->town, ART_KEY, dest, 0.0f, 0, WHITE);
        } else {
            Vector2 center = { dest.x + tileSize / 2.0f, dest.y + tileSize / 2.0f };
            DrawCircleV(center, ITEM_MARKER_RADIUS, (Color){230, 190, 60, 255});
        }
    }
}

// Draws an actor as one sheet tile, centered on its (narrower) collision
// box and bottom-aligned with it (feet on the ground), scaled by
// scaleX/scaleY about its feet and raised lift pixels off them. The art has a single front-facing frame
// per character, so walking is shown as a small bob on the first walk
// frame and the sprite mirrors when facing left.
static void DrawActorSpriteScaled(const Actor *actor, Texture2D sheet, int index, Color fallback,
                                  float scaleX, float scaleY, float lift)
{
    if (sheet.id == 0) {
        Rectangle rec = { actor->position.x, actor->position.y, actor->width, actor->height };
        DrawRectangleRounded(rec, 0.3f, 6, fallback);
        return;
    }
    float bob = (actor->animFrame == 1) ? -2.0f : 0.0f;
    float width = ACTOR_SPRITE_SIZE * scaleX;
    float height = ACTOR_SPRITE_SIZE * scaleY;
    Rectangle dest = {
        actor->position.x + actor->width / 2.0f - width / 2.0f,
        actor->position.y + actor->height - height + bob - lift,
        width,
        height
    };
    DrawSheetTile(sheet, index, dest, 0.0f, actor->facing == DIR_LEFT, WHITE);
}

static void DrawActorSprite(const Actor *actor, Texture2D sheet, int index, Color fallback)
{
    DrawActorSpriteScaled(actor, sheet, index, fallback, 1.0f, 1.0f, 0.0f);
}

// A soft oval on the ground under an actor's feet, widthScale times its
// usual width (a squashed slime casts a wider one).
static void DrawActorShadow(const Actor *actor, float widthScale)
{
    Vector2 feet = { actor->position.x + actor->width / 2.0f, actor->position.y + actor->height - 1.0f };
    DrawEllipse((int)feet.x, (int)feet.y, actor->width * 0.45f * widthScale, SHADOW_RADIUS_Y,
                SHADOW_COLOR);
}

// The swung sword, sweeping clockwise through SWORD_ARC_DEGREES centred on
// the player's facing as the swing goes from start (progress 0) to end
// (1), pointing outward from the player (the sheet's blade points up). It
// moves fast at first and slows at the end. Only the look: what it hits
// is SwordHitbox, the whole time.
static void DrawSword(const Actor *player, const Art *art, float progress)
{
    if (art->dungeon.id == 0) {
        DrawRectangleRec(SwordHitbox(player), (Color){220, 225, 240, 255});
        return;
    }
    float facingAngle = (player->facing == DIR_RIGHT) ? 90.0f
                      : (player->facing == DIR_DOWN)  ? 180.0f
                      : (player->facing == DIR_LEFT)  ? 270.0f
                                                      : 0.0f;
    if (progress < 0.0f) progress = 0.0f;
    if (progress > 1.0f) progress = 1.0f;
    float eased = 1.0f - (1.0f - progress) * (1.0f - progress);
    float angle = facingAngle - SWORD_ARC_DEGREES / 2.0f + SWORD_ARC_DEGREES * eased;
    float radians = angle * DEG2RAD;
    float radius = player->width / 2.0f + SWORD_REACH / 2.0f;
    Vector2 centre = {
        player->position.x + player->width / 2.0f + radius * sinf(radians),
        player->position.y + player->height / 2.0f - radius * cosf(radians)
    };
    Rectangle dest = { centre.x - ACTOR_SPRITE_SIZE / 2.0f, centre.y - ACTOR_SPRITE_SIZE / 2.0f,
                       ACTOR_SPRITE_SIZE, ACTOR_SPRITE_SIZE };
    DrawSheetTile(art->dungeon, ART_SWORD, dest, angle, 0, WHITE);
}

// An NPC as its map-chosen sprite, or the default wizard when it has none
// (or names art that isn't loaded). A person standing still bobs a pixel
// now and then (each to their own rhythm); signposts don't.
static void DrawNpc(const NpcActor *who, int index, const Npc *npc, const Art *art, double time)
{
    const Actor *actor = &who->actor;
    float lift = 0.0f;
    if (who->person && actor->animFrame == 0) {
        float cycle = fmodf((float)time / NPC_IDLE_PERIOD + (float)index * 0.37f, 1.0f);
        lift = (cycle < 0.25f) ? 1.0f : 0.0f;
    }
    int sprite = ART_NPC;
    Texture2D sheet = art->dungeon;
    if (npc->sprite != 0) {
        int spriteIndex = 0;
        Texture2D chosen = SheetTexture(art, DecodeTileArt(npc->sprite, &spriteIndex));
        if (chosen.id != 0) {
            sheet = chosen;
            sprite = spriteIndex;
        }
    }
    DrawActorSpriteScaled(actor, sheet, sprite, (Color){255, 170, 80, 255}, 1.0f, 1.0f, lift);
}

// True during the "off" half of each FLASH_PERIOD while timer runs, so a
// hurt or invulnerable actor blinks.
static int FlashHidden(float timer)
{
    return timer > 0.0f && fmodf(timer, FLASH_PERIOD * 2.0f) < FLASH_PERIOD;
}

// Draws with every opaque pixel solid white: the "just got hit" flash. Its
// id is 0 if the shader couldn't be built, and callers then fall back to
// blinking.
typedef struct {
    Shader shader;
    int ok;
} FlashShader;

static FlashShader LoadFlashShader(void)
{
    // The same fragment shader in each GLSL dialect raylib may run on.
    static const char *glsl330 =
        "#version 330\n"
        "in vec2 fragTexCoord;\n"
        "in vec4 fragColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform vec4 colDiffuse;\n"
        "out vec4 finalColor;\n"
        "void main() {\n"
        "    float a = texture(texture0, fragTexCoord).a * fragColor.a * colDiffuse.a;\n"
        "    finalColor = vec4(1.0, 1.0, 1.0, a);\n"
        "}\n";
    static const char *glsl100 =
        "#version 100\n"
        "precision mediump float;\n"
        "varying vec2 fragTexCoord;\n"
        "varying vec4 fragColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform vec4 colDiffuse;\n"
        "void main() {\n"
        "    float a = texture2D(texture0, fragTexCoord).a * fragColor.a * colDiffuse.a;\n"
        "    gl_FragColor = vec4(1.0, 1.0, 1.0, a);\n"
        "}\n";
    static const char *glsl120 =
        "#version 120\n"
        "varying vec2 fragTexCoord;\n"
        "varying vec4 fragColor;\n"
        "uniform sampler2D texture0;\n"
        "uniform vec4 colDiffuse;\n"
        "void main() {\n"
        "    float a = texture2D(texture0, fragTexCoord).a * fragColor.a * colDiffuse.a;\n"
        "    gl_FragColor = vec4(1.0, 1.0, 1.0, a);\n"
        "}\n";
    int version = rlGetVersion();
    const char *source = (version == RL_OPENGL_33 || version == RL_OPENGL_43) ? glsl330
                       : (version == RL_OPENGL_21) ? glsl120
                                                   : glsl100;
    FlashShader flash = { LoadShaderFromMemory(NULL, source), 0 };
    // On failure raylib hands back its default shader, which draws
    // normally rather than white.
    flash.ok = flash.shader.id != 0 && flash.shader.id != rlGetShaderIdDefault();
    return flash;
}

// How much a slime is squashed (> 1 is wider and flatter) this frame: a
// steady wobble, faster and bigger while it moves, and flattened while
// it's knocked back. Each slime has its own phase so a group doesn't
// pulse in step.
static float SlimeSquash(const Enemy *enemy, int index, double time)
{
    if (enemy->hurtTimer > ENEMY_HURT_TIME - KNOCKBACK_TIME) return 1.25f;
    int moving = enemy->actor.animFrame != 0;
    float amount = moving ? SLIME_WOBBLE_MOVING : SLIME_WOBBLE_RESTING;
    float speed = moving ? SLIME_WOBBLE_SPEED_MOVING : SLIME_WOBBLE_SPEED_RESTING;
    return 1.0f + amount * sinf((float)time * speed + (float)index * 1.7f);
}

// Shadows under every live enemy (drawn before any sprite, so no shadow
// lands on top of another character).
static void DrawEnemyShadows(const Enemy *enemies, int count, double time)
{
    for (int i = 0; i < count; ++i) {
        if (!IsEnemyAlive(&enemies[i])) continue;
        DrawActorShadow(&enemies[i].actor, SlimeSquash(&enemies[i], i, time));
    }
}

// Live enemies, squashing and stretching, and flashing white just after a
// hit (or, without the flash shader, blinking while hurt).
static void DrawEnemies(const Enemy *enemies, int count, const Art *art, const FlashShader *flash,
                        double time)
{
    for (int i = 0; i < count; ++i) {
        const Enemy *enemy = &enemies[i];
        if (!IsEnemyAlive(enemy)) continue;
        if (!flash->ok && FlashHidden(enemy->hurtTimer)) continue;
        float squash = SlimeSquash(enemy, i, time);
        int white = flash->ok && enemy->hurtTimer > ENEMY_HURT_TIME - HIT_FLASH_TIME;
        if (white) BeginShaderMode(flash->shader);
        DrawActorSpriteScaled(&enemy->actor, art->dungeon, ART_SLIME, (Color){90, 200, 110, 255},
                              squash, 2.0f - squash, 0.0f);
        if (white) EndShaderMode();
    }
}

// Health as a row of pips under the item count: filled for each point
// left, outlined for each point lost.
static void DrawHealth(const PlayerCombat *pc)
{
    for (int i = 0; i < PLAYER_MAX_HEALTH; ++i) {
        Rectangle pip = { 10.0f + (float)i * 18.0f, 38.0f, 14.0f, 14.0f };
        if (i < pc->health) {
            DrawRectangleRounded(pip, 0.3f, 4, (Color){220, 60, 70, 255});
        } else {
            DrawRectangleRoundedLines(pip, 0.3f, 4, (Color){120, 50, 60, 255});
        }
    }
}

// Gold left by defeated enemies, as a coin on the ground.
static void DrawGoldDrops(const GoldDrop *drops, int count, const Art *art)
{
    for (int i = 0; i < count; ++i) {
        Rectangle box = drops[i].box;
        if (art->town.id != 0) {
            Rectangle dest = { box.x + box.width / 2.0f - SHEET_TILE, box.y + box.height / 2.0f - SHEET_TILE,
                               SHEET_TILE * 2.0f, SHEET_TILE * 2.0f };
            DrawSheetTile(art->town, ART_COIN, dest, 0.0f, 0, WHITE);
        } else {
            Vector2 center = { box.x + box.width / 2.0f, box.y + box.height / 2.0f };
            DrawCircleV(center, ITEM_MARKER_RADIUS, (Color){240, 200, 50, 255});
        }
    }
}

// A colour at a fraction (0..1) of its opacity.
static Color Faded(Color color, float alpha)
{
    if (alpha < 0.0f) alpha = 0.0f;
    if (alpha > 1.0f) alpha = 1.0f;
    color.a = (unsigned char)((float)color.a * alpha);
    return color;
}

// Particles in one of two layers: on the ground (footstep dust, under
// everyone's feet) or in the air (everything else, over everyone).
// Positions snap to whole world pixels so the specks stay crisp.
static void DrawParticles(const ParticleSystem *ps, int ground)
{
    // Butterfly wings, by each one's phase: white, yellow, pink.
    static const Color wings[3] = { {245, 245, 235, 255}, {250, 220, 90, 255}, {240, 150, 200, 255} };
    for (int i = 0; i < ps->count; ++i) {
        const Particle *p = &ps->particles[i];
        int onGround = p->kind == PARTICLE_DUST || p->kind == PARTICLE_SPLASH;
        if (onGround != (ground != 0)) continue;
        float alpha = ParticleAlpha(p);
        float x = floorf(p->position.x);
        float y = floorf(p->position.y);
        switch (p->kind) {
            case PARTICLE_DUST: {
                float grown = 1.5f + 2.5f * (p->age / p->life);
                DrawCircleV((Vector2){ x, y }, grown, Faded((Color){215, 200, 170, 150}, alpha));
                break;
            }
            case PARTICLE_SPLAT: {
                // Big drops at first, shrinking as they fly.
                float size = (p->age < p->life / 2.0f) ? 3.0f : 2.0f;
                DrawRectangleV((Vector2){ x, y }, (Vector2){ size, size },
                               Faded((Color){40, 120, 90, 255}, alpha));
                DrawRectangleV((Vector2){ x, y }, (Vector2){ size - 1.0f, size - 1.0f },
                               Faded((Color){150, 250, 210, 255}, alpha));
                break;
            }
            case PARTICLE_SPARKLE: {
                Color glint = Faded((Color){255, 230, 120, 255}, alpha);
                DrawRectangleV((Vector2){ x - 1.0f, y }, (Vector2){ 3.0f, 1.0f }, glint);
                DrawRectangleV((Vector2){ x, y - 1.0f }, (Vector2){ 1.0f, 3.0f }, glint);
                break;
            }
            case PARTICLE_BUTTERFLY: {
                // Wings open and shut; it bobs as it flies, over a
                // small shadow on the ground.
                float open = fabsf(sinf(p->age * 14.0f + p->phase));
                float wing = roundf(1.0f + 2.0f * open);
                float bob = roundf(2.0f * sinf(p->age * 5.0f + p->phase));
                Color colour = Faded(wings[(int)(p->phase * 10.0f) % 3], alpha);
                DrawRectangleV((Vector2){ x - 1.0f, y + 8.0f }, (Vector2){ 3.0f, 1.0f },
                               Faded(SHADOW_COLOR, alpha));
                DrawRectangleV((Vector2){ x - wing, y + bob - 1.0f }, (Vector2){ wing, 3.0f }, colour);
                DrawRectangleV((Vector2){ x + 1.0f, y + bob - 1.0f }, (Vector2){ wing, 3.0f }, colour);
                DrawRectangleV((Vector2){ x, y + bob - 1.0f }, (Vector2){ 1.0f, 3.0f },
                               Faded((Color){60, 45, 40, 255}, alpha));
                break;
            }
            case PARTICLE_FIREFLY: {
                float pulse = 0.5f + 0.5f * sinf(p->age * 3.0f + p->phase);
                BeginBlendMode(BLEND_ADDITIVE);
                DrawCircleV((Vector2){ x + 1.0f, y + 1.0f }, 4.0f,
                            Faded((Color){255, 210, 80, 70}, alpha * pulse));
                EndBlendMode();
                DrawRectangleV((Vector2){ x, y }, (Vector2){ 2.0f, 2.0f },
                               Faded((Color){255, 250, 170, 255}, alpha * (0.5f + 0.5f * pulse)));
                break;
            }
            case PARTICLE_SPLASH: {
                // A flat ring spreading out from where the drop landed.
                float spread = 1.0f + 3.0f * (p->age / p->life);
                DrawEllipseLines((int)x, (int)y, spread, spread * 0.5f,
                                 Faded((Color){200, 215, 240, 170}, alpha));
                break;
            }
            case PARTICLE_MOTE:
                DrawRectangleV((Vector2){ x, y }, (Vector2){ 1.0f, 1.0f },
                               Faded((Color){255, 250, 235, 190}, alpha));
                break;
        }
    }
}

// v wrapped into [lo, lo + span): world-anchored rain and fog repeat across
// the view, so each drop stays put in the world as the camera moves.
static float WrapInto(float v, float lo, float span)
{
    float r = fmodf(v - lo, span);
    if (r < 0.0f) r += span;
    return lo + r;
}

// A cheap per-index hash in [0, 1), so every drop and fog bank keeps its
// own place and pace without storing any state.
static float Hash01(unsigned int i, unsigned int salt)
{
    unsigned int h = (i + 1u) * 2654435761u ^ salt * 2246822519u;
    h ^= h >> 15u;
    h *= 2246822519u;
    h ^= h >> 13u;
    return (float)(h & 0xFFFFu) / 65536.0f;
}

// The weather over view (world space, inside BeginMode2D): clouds dimming
// the day, fog banks drifting by, slanting rain, and a storm's lightning.
// The air-layer particles are drawn between the gloom and the rain, so
// fireflies still glow and rain falls in front of everything.
static void DrawWeatherSky(const Weather *weather, Rectangle view)
{
    float gloom = WeatherGloom(weather);
    if (gloom > 0.0f) {
        Color tint = {
            (unsigned char)(255.0f - (255.0f - GLOOM_COLOR.r) * gloom),
            (unsigned char)(255.0f - (255.0f - GLOOM_COLOR.g) * gloom),
            (unsigned char)(255.0f - (255.0f - GLOOM_COLOR.b) * gloom),
            255
        };
        BeginBlendMode(BLEND_MULTIPLIED);
        DrawRectangleRec(view, tint);
        EndBlendMode();
    }
}

static void DrawWeatherFront(const Weather *weather, Rectangle view, double time)
{
    float t = (float)fmod(time, 3600.0);
    float fog = WeatherFog(weather);
    if (fog > 0.0f) {
        DrawRectangleRec(view, Faded((Color){215, 220, 228, 90}, fog));
        for (unsigned int i = 0; i < FOG_BANKS; ++i) {
            float radius = 90.0f + 60.0f * Hash01(i, 3u);
            float x = WrapInto(4000.0f * Hash01(i, 1u) + (5.0f + 4.0f * Hash01(i, 4u)) * t,
                               view.x - radius, view.width + 2.0f * radius);
            float y = WrapInto(4000.0f * Hash01(i, 2u) + 1.5f * t,
                               view.y - radius, view.height + 2.0f * radius);
            DrawCircleGradient((Vector2){ x, y }, radius, Faded((Color){225, 228, 235, 120}, fog),
                               (Color){225, 228, 235, 0});
        }
    }
    float rain = WeatherRain(weather);
    if (rain > 0.0f) {
        // Storms blow the rain sideways harder.
        float wind = (weather->kind == WEATHER_STORM) ? -90.0f : -35.0f;
        float length = 6.0f + 5.0f * rain;
        int drops = (int)((float)RAIN_DROPS * rain);
        Color colour = Faded((Color){185, 205, 235, 150}, 0.5f + 0.5f * rain);
        for (int i = 0; i < drops; ++i) {
            float speed = RAIN_FALL_SPEED * (0.85f + 0.3f * Hash01((unsigned int)i, 7u));
            float x = WrapInto(4000.0f * Hash01((unsigned int)i, 5u) + wind * t, view.x, view.width);
            float y = WrapInto(4000.0f * Hash01((unsigned int)i, 6u) + speed * t, view.y, view.height);
            Vector2 head = { floorf(x), floorf(y) };
            Vector2 tail = { head.x - wind * length / speed, head.y - length };
            DrawLineV(head, tail, colour);
        }
    }
    if (weather->flash > 0.0f) {
        DrawRectangleRec(view, Faded((Color){235, 240, 255, 210}, weather->flash));
    }
}

// Daylight over view (world space): the time of day's tint, multiplied in.
static void DrawDaylight(float hour, Rectangle view)
{
    Color tint = DaylightTint(hour);
    if (tint.r == 255 && tint.g == 255 && tint.b == 255) return;
    BeginBlendMode(BLEND_MULTIPLIED);
    DrawRectangleRec(view, tint);
    EndBlendMode();
}

// Lights in the dark, added over the tint (night 0..1): a warm glow at
// every window in view, with a pool of light on the ground below it, and
// a soft light around the player.
static void DrawNightLights(const TileMap *map, Vector2 cameraTarget, float night, Vector2 player)
{
    if (night <= 0.0f) return;
    BeginBlendMode(BLEND_ADDITIVE);
    int x0, y0, x1, y1;
    if (VisibleTileRange(map, cameraTarget, VIEW_WIDTH, VIEW_HEIGHT, &x0, &y0, &x1, &y1)) {
        // One row above the view too: a window just off the top still
        // lights the ground below it.
        if (y0 > 0) y0--;
        for (int y = y0; y <= y1; ++y) {
            for (int x = x0; x <= x1; ++x) {
                int art = map->tiles[y][x];
                if (art != ART_WINDOW_WOOD && art != ART_WINDOW_STONE) continue;
                Vector2 pane = { ((float)x + 0.5f) * TILE_SIZE, ((float)y + 0.45f) * TILE_SIZE };
                Vector2 pool = { pane.x, ((float)y + 1.3f) * TILE_SIZE };
                DrawCircleGradient(pane, 22.0f, Faded(WINDOW_GLOW, night), Faded(WINDOW_GLOW, 0.0f));
                DrawCircleGradient(pool, 26.0f, Faded(WINDOW_GLOW, night * 0.45f), Faded(WINDOW_GLOW, 0.0f));
            }
        }
    }
    DrawCircleGradient(player, LANTERN_RADIUS, Faded(LANTERN_GLOW, night), Faded(LANTERN_GLOW, 0.0f));
    EndBlendMode();
}

// Each NPC's chatter, read from their dialogue script (none for a script
// that won't load).
static void LoadRoomChatter(const TileMap *map, Chatter *chatter, int count)
{
    for (int i = 0; i < count; ++i) {
        LoadChatter(&chatter[i], FindResourceFile(map->npcs[i].dialogueFile));
    }
}

// Speech bubbles over everyone making a remark: screen-space, above their
// head, kept on screen, fading in and out.
static void DrawChatterBubbles(Font font, const NpcActor *npcs, const Chatter *chatter, int count,
                               Camera2D camera)
{
    const Color paper = { 248, 244, 230, 240 };
    const Color edge = { 40, 32, 48, 255 };
    for (int i = 0; i < count; ++i) {
        const NpcActor *npc = &npcs[i];
        if (npc->bubbleTimer <= 0.0f) continue;
        int mood = npc->bubbleMood;
        int line = npc->bubbleLine;
        if (mood < 0 || mood >= CHATTER_MOOD_COUNT || line < 0 || line >= chatter[i].lineCount[mood]) continue;
        const char *text = chatter[i].lines[mood][line];
        float shown = CHATTER_BUBBLE_TIME - npc->bubbleTimer;
        float alpha = fminf(1.0f, fminf(shown / 0.15f, npc->bubbleTimer / 0.3f));

        const Actor *a = &npc->actor;
        Vector2 head = GetWorldToScreen2D(
            (Vector2){ a->position.x + a->width / 2.0f, a->position.y + a->height - ACTOR_SPRITE_SIZE },
            camera);
        Vector2 size = MeasureTextEx(font, text, UI_FONT_SIZE, UI_FONT_SPACING);
        Rectangle box = { head.x - size.x / 2.0f - 10.0f, head.y - size.y - 26.0f, size.x + 20.0f, size.y + 12.0f };
        box.x = fmaxf(8.0f, fminf(box.x, (float)SCREEN_WIDTH - box.width - 8.0f));
        box.y = fmaxf(8.0f, box.y);
        float bottom = box.y + box.height;
        float tipX = fmaxf(box.x + 12.0f, fminf(head.x, box.x + box.width - 12.0f));

        DrawRectangleRounded(box, 0.4f, 6, Faded(paper, alpha));
        DrawRectangleRoundedLinesEx(box, 0.4f, 6, 2.0f, Faded(edge, alpha));
        // The tail, pointing down at the speaker (counter-clockwise on screen).
        DrawTriangle((Vector2){ tipX - 7.0f, bottom - 1.0f }, (Vector2){ tipX, bottom + 9.0f },
                     (Vector2){ tipX + 7.0f, bottom - 1.0f }, Faded(edge, alpha));
        DrawTriangle((Vector2){ tipX - 4.0f, bottom - 2.0f }, (Vector2){ tipX, bottom + 5.0f },
                     (Vector2){ tipX + 4.0f, bottom - 2.0f }, Faded(paper, alpha));
        DrawTextEx(font, text, (Vector2){ box.x + 10.0f, box.y + 6.0f }, UI_FONT_SIZE, UI_FONT_SPACING,
                   Faded(edge, alpha));
    }
}

// HUD text, with a dark drop shadow so it reads over light ground.
static void DrawHudText(Font font, const char *text, Vector2 position, Color color)
{
    DrawTextEx(font, text, (Vector2){ position.x + 2.0f, position.y + 2.0f }, UI_FONT_SIZE,
               UI_FONT_SPACING, (Color){ 10, 10, 25, 200 });
    DrawTextEx(font, text, position, UI_FONT_SIZE, UI_FONT_SPACING, color);
}

// Gold and potions, each as an icon and a count, under the health pips.
static void DrawPurse(Font font, const SaveGame *save, const Art *art)
{
    const Color text = { 220, 220, 230, 255 };
    Rectangle coin = { 6.0f, 58.0f, 24.0f, 24.0f };
    Rectangle potion = { 96.0f, 58.0f, 24.0f, 24.0f };
    if (art->town.id != 0) DrawSheetTile(art->town, ART_COIN, coin, 0.0f, 0, WHITE);
    if (art->dungeon.id != 0) DrawSheetTile(art->dungeon, ART_POTION, potion, 0.0f, 0, WHITE);
    DrawHudText(font, TextFormat("%d", save->gold), (Vector2){34.0f, 58.0f}, text);
    DrawHudText(font, TextFormat("%d", save->potions), (Vector2){124.0f, 58.0f}, text);
}

// What a shop row says beside the ware's name.
static const char *WareStatus(const SaveGame *save, const Ware *ware)
{
    switch (CheckPurchase(save, ware)) {
        case PURCHASE_ALREADY_OWNED: return "OWNED";
        case PURCHASE_FULL: return ware->kind == WARE_POTION ? "FULL" : "NO ROOM";
        default: return TextFormat("%d GOLD", ware->price);
    }
}

// The shop menu: its wares (and a last "Leave" row), the highlighted
// choice, the player's gold, and the result of the last purchase.
// Screen-space, like the dialogue box.
static void DrawShopMenu(Font font, const Shop *shop, int selection, const SaveGame *save,
                         const char *message)
{
    const float fontSize = UI_FONT_SIZE;
    const float spacing = UI_FONT_SPACING;
    const Color dim = { 180, 180, 200, 255 };
    const Color gold = { 240, 200, 60, 255 };
    float rows = (float)shop->wareCount + 1.0f;
    Rectangle box = { 300.0f, 120.0f, (float)SCREEN_WIDTH - 600.0f, 150.0f + rows * SHOP_ROW_HEIGHT };
    DrawRectangleRounded(box, 0.08f, 8, (Color){10, 10, 25, 235});

    DrawTextEx(font, shop->title, (Vector2){box.x + 24.0f, box.y + 20.0f}, fontSize, spacing, WHITE);
    const char *purse = TextFormat("GOLD: %d", save->gold);
    Vector2 purseSize = MeasureTextEx(font, purse, fontSize, spacing);
    DrawTextEx(font, purse, (Vector2){box.x + box.width - 24.0f - purseSize.x, box.y + 24.0f},
               fontSize, spacing, gold);

    for (int i = 0; i <= shop->wareCount; ++i) {
        float y = box.y + 70.0f + (float)i * SHOP_ROW_HEIGHT;
        int selected = (i == selection);
        Color color = selected ? WHITE : dim;
        if (selected) DrawTextEx(font, ">", (Vector2){box.x + 24.0f, y}, fontSize, spacing, gold);
        if (i == shop->wareCount) {
            DrawTextEx(font, "Leave", (Vector2){box.x + 48.0f, y}, fontSize, spacing, color);
            continue;
        }
        const Ware *ware = &shop->wares[i];
        DrawTextEx(font, ware->name, (Vector2){box.x + 48.0f, y}, fontSize, spacing, color);
        const char *status = WareStatus(save, ware);
        Vector2 size = MeasureTextEx(font, status, fontSize, spacing);
        int affordable = CheckPurchase(save, ware) != PURCHASE_NOT_ENOUGH_GOLD;
        DrawTextEx(font, status, (Vector2){box.x + box.width - 24.0f - size.x, y}, fontSize, spacing,
                   affordable ? color : (Color){220, 90, 90, 255});
    }

    float footerY = box.y + box.height - 60.0f;
    if (message[0]) DrawTextEx(font, message, (Vector2){box.x + 24.0f, footerY}, fontSize, spacing, gold);
    DrawTextEx(font, "UP/DOWN CHOOSE   SPACE BUY   ESC LEAVE", (Vector2){box.x + 24.0f, footerY + 30.0f},
               fontSize, spacing, dim);
}

// The line shown after trying to buy *ware.
static void DescribePurchase(PurchaseResult result, const Ware *ware, char *out, size_t size)
{
    switch (result) {
        case PURCHASE_OK: snprintf(out, size, "Bought: %s!", ware->name); break;
        case PURCHASE_NOT_ENOUGH_GOLD: snprintf(out, size, "Not enough gold."); break;
        case PURCHASE_ALREADY_OWNED: snprintf(out, size, "You already have that."); break;
        case PURCHASE_FULL:
            snprintf(out, size, ware->kind == WARE_POTION ? "You can't carry any more potions."
                                                          : "You can't carry any more.");
            break;
        default: snprintf(out, size, "That's not for sale."); break;
    }
}

// Full health and the sword the save says the player owns.
static void ResetPlayerCombat(PlayerCombat *pc, const SaveGame *save)
{
    InitPlayerCombat(pc);
    pc->swordDamage = SwordDamageFor(save);
}

// Semi-transparent text box across the bottom of the screen showing the
// current dialogue line and an advance hint. Screen-space, drawn outside
// BeginMode2D like the fade overlay.
static void DrawDialogueBox(Font font, const Dialogue *dialogue, int currentLine)
{
    Rectangle box = { 40.0f, 440.0f, (float)SCREEN_WIDTH - 80.0f, 130.0f };
    DrawRectangleRounded(box, 0.1f, 8, (Color){10, 10, 25, 230});

    if (currentLine >= 0 && currentLine < dialogue->lineCount) {
        DrawTextEx(font, dialogue->lines[currentLine], (Vector2){box.x + 20.0f, box.y + 24.0f},
                   UI_FONT_SIZE, UI_FONT_SPACING, WHITE);
    }
    DrawTextEx(font, "PRESS SPACE", (Vector2){box.x + 20.0f, box.y + box.height - 36.0f},
               UI_FONT_SIZE, UI_FONT_SPACING, (Color){180, 180, 200, 255});
}

// The "quit?" prompt Esc opens while exploring. Screen-space, like the
// dialogue box.
static void DrawQuitPrompt(Font font)
{
    Rectangle box = { 380.0f, 230.0f, (float)SCREEN_WIDTH - 760.0f, 120.0f };
    DrawRectangleRounded(box, 0.1f, 8, (Color){10, 10, 25, 235});
    DrawTextEx(font, "Quit the game?", (Vector2){box.x + 24.0f, box.y + 24.0f},
               UI_FONT_SIZE, UI_FONT_SPACING, WHITE);
    DrawTextEx(font, "Y QUIT   N KEEP PLAYING", (Vector2){box.x + 24.0f, box.y + 72.0f},
               UI_FONT_SIZE, UI_FONT_SPACING, (Color){180, 180, 200, 255});
}

int main(void)
{
    SetTraceLogLevel(LOG_WARNING);    // Suppress INFO messages from raylib init
    // Resources are looked up relative to the working directory, so start
    // from the executable's folder: the game then finds them however it's
    // launched (from another directory, or double-clicked in Finder).
    ChangeDirectory(GetApplicationDirectory());
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "Purple");
    SetTargetFPS(60);
    // Esc closes menus and asks before quitting (see STATE_CONFIRM_QUIT)
    // instead of raylib's default of quitting at once. Closing the window
    // still quits.
    SetExitKey(KEY_NULL);
    int quitRequested = 0;

    SaveGame save;
    LoadSaveGame(&save);

    TileMap map;
    int spawnTileX, spawnTileY;
    int resumedFromSave = save.mapPath[0] && LoadTileMap(&map, FindResourceFile(save.mapPath));
    if (resumedFromSave) {
        spawnTileX = save.spawnTileX;
        spawnTileY = save.spawnTileY;
    } else {
        const char *mapPath = FindResourceFile(DEFAULT_MAP_PATH);
        if (!LoadTileMap(&map, mapPath)) {
            fprintf(stderr, "Failed to load map: %s\n", mapPath);
            CloseWindow();
            return 1;
        }
        spawnTileX = map.width / 2;
        spawnTileY = map.height / 2;
        // Correct a save whose map reference no longer resolves, so the next
        // SaveSaveGame doesn't keep pointing at it -- collected items (if
        // any) are preserved, only the room/spawn reference is healed.
        snprintf(save.mapPath, sizeof(save.mapPath), "%s", DEFAULT_MAP_PATH);
    }

    // A spawn outside the map or overlapping a solid tile would leave the
    // player permanently stuck (every move collides), so a stale or corrupt
    // save's spawn is replaced with a walkable one rather than trusted.
    if (!ResolveSpawnTile(&map, &spawnTileX, &spawnTileY)) {
        fprintf(stderr, "Map has no walkable spawn tile: %s\n", save.mapPath);
        CloseWindow();
        return 1;
    }
    save.spawnTileX = spawnTileX;
    save.spawnTileY = spawnTileY;

    // Every Draw* function falls back to plain shapes for a sheet that fails
    // to load (texture id 0), so a missing/bad asset doesn't crash the game.
    // Pixel art: keep the default nearest-neighbour filtering so the 2x
    // scaling stays crisp.
    Art art;
    art.dungeon = LoadTexture(FindResourceFile("kenney/tiny-dungeon.png"));
    art.town = LoadTexture(FindResourceFile("kenney/tiny-town.png"));

    // NULL codepoints = all printable ASCII (32-126), so any character a
    // dialogue script or item name uses renders instead of showing as '?'.
    // Loaded at exactly the size it's drawn at, with nearest-neighbour
    // filtering, so the pixel font stays crisp.
    Font dialogueFont = LoadFontEx(FindFontPath(), (int)UI_FONT_SIZE, NULL, 0);
    SetTextureFilter(dialogueFont.texture, TEXTURE_FILTER_POINT);
    FlashShader flash = LoadFlashShader();

    float mapWidthPx = (float)map.width * TILE_SIZE;
    float mapHeightPx = (float)map.height * TILE_SIZE;

    Actor player = {
        .position = TileSpawnPosition(spawnTileX, spawnTileY),
        .width = PLAYER_SIZE,
        .height = PLAYER_SIZE,
        .facing = DIR_DOWN
    };

    // Enemies and NPCs respawn whenever their room is (re)loaded; the seed
    // only varies how they wander, so it's bumped per load for variety.
    unsigned int roomSeed = (unsigned int)time(NULL);
    NpcActor npcs[TILEMAP_MAX_NPCS];
    int npcCount = SpawnNpcActors(&map, npcs, TILEMAP_MAX_NPCS, roomSeed++);
    // What they say in passing (static: 24 NPCs' chatter is about 10 KB).
    static Chatter chatter[TILEMAP_MAX_NPCS];
    LoadRoomChatter(&map, chatter, npcCount);

    PlayerCombat playerCombat;
    ResetPlayerCombat(&playerCombat, &save);
    Enemy enemies[TILEMAP_MAX_ENEMIES];
    int enemyCount = SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, roomSeed++);
    // Static: 256 particles are about 8 KB, kept off the stack.
    static ParticleSystem particles;
    InitParticles(&particles, roomSeed);
    // The sky changes as the session goes on, indoors or out (it just
    // isn't drawn indoors); it isn't saved.
    Weather weather;
    InitWeather(&weather, roomSeed ^ 0x5bd1e995u);
    // Time of day, likewise running on everywhere and not saved.
    DayClock dayClock;
    InitDayClock(&dayClock, DAY_START_HOUR);
    // Set when the player is defeated: closing the defeat message then
    // respawns them at the room's entry point.
    int respawnPending = 0;
    // > 0 while the screen shakes from a hit on the player.
    float shakeTimer = 0.0f;
    // Gold dropped in this room; left behind (lost) when the room is left.
    GoldDrop goldDrops[MAX_GOLD_DROPS];
    int goldDropCount = 0;

    // .target is set every frame below before it's ever drawn, so its
    // initial value here doesn't matter.
    Camera2D camera = {
        .offset = { (float)SCREEN_WIDTH / 2.0f, (float)SCREEN_HEIGHT / 2.0f },
        .target = { 0.0f, 0.0f },
        .rotation = 0.0f,
        .zoom = CAMERA_ZOOM
    };

    GameState gameState = STATE_EXPLORING;
    float fadeTimer = 0.0f;
    int fadingOut = 1;
    char pendingMapPath[TILEMAP_MAX_PATH_LEN];
    int pendingSpawnTileX = 0;
    int pendingSpawnTileY = 0;

    Dialogue activeDialogue;
    int dialogueLine = 0;
    TalkMemory talkMemory;
    InitTalkMemory(&talkMemory, (unsigned int)time(NULL));

    // Talking to a shopkeeper opens their shop once their dialogue closes.
    const Shop *pendingShop = NULL;
    const Shop *activeShop = NULL;
    int shopSelection = 0;
    char shopMessage[DIALOGUE_MAX_LINE_LEN] = "";

    // The tile the player occupied last exploring frame. Warps fire only on
    // entering a trigger tile (see WarpTriggeredOnEnter), so starting here
    // means spawning on a warp tile doesn't immediately warp.
    int lastTileX = spawnTileX;
    int lastTileY = spawnTileY;

    // Main game loop
    while (!WindowShouldClose() && !quitRequested)
    {
        if (gameState == STATE_EXPLORING) {
            // Clamped so a hitch slows the game down rather than letting
            // anything jump (see MAX_FRAME_TIME).
            float frameTime = ClampFrameTime(GetFrameTime());
            UpdatePlayerCombat(&playerCombat, frameTime);

            // Single-axis input, classic no-diagonal movement
            float inputDx = 0.0f;
            float inputDy = 0.0f;
            Direction inputFacing = player.facing;
            if (IsKeyDown(KEY_LEFT)) {
                inputDx = -PLAYER_SPEED;
                inputFacing = DIR_LEFT;
            } else if (IsKeyDown(KEY_RIGHT)) {
                inputDx = PLAYER_SPEED;
                inputFacing = DIR_RIGHT;
            } else if (IsKeyDown(KEY_UP)) {
                inputDy = -PLAYER_SPEED;
                inputFacing = DIR_UP;
            } else if (IsKeyDown(KEY_DOWN)) {
                inputDy = PLAYER_SPEED;
                inputFacing = DIR_DOWN;
            }
            // No turning mid-swing or while being knocked back.
            if (!IsAttacking(&playerCombat) && playerCombat.knockbackTimer <= 0.0f) {
                player.facing = inputFacing;
            }
            if (IsKeyPressed(KEY_ATTACK)) {
                TryStartAttack(&playerCombat);
            }
            float dx = 0.0f;
            float dy = 0.0f;
            PlayerCombatMovement(&playerCombat, inputDx, inputDy, frameTime, &dx, &dy);

            // NPCs are solid: the player walks around them, not through.
            // (Zeroed so every entry is defined; only the first npcCount
            // are filled and read.)
            Rectangle npcBoxes[TILEMAP_MAX_NPCS] = { { 0 } };
            for (int i = 0; i < npcCount; ++i) {
                npcBoxes[i] = (Rectangle){ npcs[i].actor.position.x, npcs[i].actor.position.y,
                                           npcs[i].actor.width, npcs[i].actor.height };
            }
            Vector2 playerBefore = player.position;
            MoveActorWithCornerAssist(&player, dx, dy, &map, TILE_SIZE, npcBoxes, npcCount);
            UpdateActorAnimation(&player, dx != 0.0f || dy != 0.0f, frameTime);
            // Dust only when actually getting somewhere, not pushing a wall.
            EmitFootDust(&particles, &player,
                         player.position.x != playerBefore.x || player.position.y != playerBefore.y,
                         frameTime);

            // NPCs stroll (the player, enemies and each other block them).
            Rectangle npcBlockers[TILEMAP_MAX_ENEMIES + 1];
            int npcBlockerCount = 0;
            npcBlockers[npcBlockerCount++] = (Rectangle){ player.position.x, player.position.y,
                                                          player.width, player.height };
            for (int i = 0; i < enemyCount; ++i) {
                if (!IsEnemyAlive(&enemies[i])) continue;
                npcBlockers[npcBlockerCount++] = (Rectangle){
                    enemies[i].actor.position.x, enemies[i].actor.position.y,
                    enemies[i].actor.width, enemies[i].actor.height };
            }
            UpdateNpcActors(npcs, npcCount, &player, &map, npcBlockers, npcBlockerCount, frameTime);
            // They remark on the night and the rain indoors too (they can
            // see out of the windows).
            UpdateChatter(npcs, chatter, npcCount, &player, NightAmount(dayClock.hour) > 0.5f,
                          WeatherRain(&weather) > 0.15f, frameTime);
            for (int i = 0; i < npcCount; ++i) {
                npcBoxes[i] = (Rectangle){ npcs[i].actor.position.x, npcs[i].actor.position.y,
                                           npcs[i].actor.width, npcs[i].actor.height };
            }

            // Enemies move (NPCs and each other block them), then the sword
            // and contact damage resolve against their new positions.
            UpdateEnemies(enemies, enemyCount, &player, &map, npcBoxes, npcCount, frameTime);
            int wasAlive[TILEMAP_MAX_ENEMIES];
            for (int i = 0; i < enemyCount; ++i) wasAlive[i] = IsEnemyAlive(&enemies[i]);
            ResolveSwordHits(&playerCombat, &player, enemies, enemyCount);
            // A slime the sword just finished off bursts into droplets.
            for (int i = 0; i < enemyCount; ++i) {
                if (!wasAlive[i] || IsEnemyAlive(&enemies[i])) continue;
                Vector2 centre = { enemies[i].actor.position.x + enemies[i].actor.width / 2.0f,
                                   enemies[i].actor.position.y + enemies[i].actor.height / 2.0f };
                EmitBurst(&particles, PARTICLE_SPLAT, centre, 14, 90.0f, 0.45f);
            }
            DropGoldFromDefeated(enemies, enemyCount, goldDrops, &goldDropCount, MAX_GOLD_DROPS);
            Rectangle playerBox = { player.position.x, player.position.y, player.width, player.height };
            if (CollectGoldDrops(goldDrops, &goldDropCount, playerBox, &save) > 0) {
                Vector2 centre = { playerBox.x + playerBox.width / 2.0f, playerBox.y + playerBox.height / 2.0f };
                EmitBurst(&particles, PARTICLE_SPARKLE, centre, 8, 40.0f, 0.5f);
                SaveSaveGame(&save);
            }
            if (IsKeyPressed(KEY_POTION) && DrinkPotion(&save, &playerCombat)) {
                SaveSaveGame(&save);
            }
            if (ResolveContactDamage(&playerCombat, &player, enemies, enemyCount)) {
                shakeTimer = SHAKE_TIME;
            }
            if (IsPlayerDefeated(&playerCombat)) {
                activeDialogue.lineCount = 1;
                snprintf(activeDialogue.lines[0], sizeof(activeDialogue.lines[0]),
                         "You were defeated!");
                dialogueLine = 0;
                respawnPending = 1;
                gameState = STATE_DIALOGUE;
            }

            int playerTileX = 0;
            int playerTileY = 0;
            ActorCenterTile(&player, &playerTileX, &playerTileY);

            // Guarded by gameState: a defeat just above has already opened
            // its message, which an NPC conversation must not replace.
            if (gameState == STATE_EXPLORING && IsKeyPressed(KEY_INTERACT)) {
                int who = NpcInFront(npcs, npcCount, &player);
                if (who >= 0) {
                    const Npc *npc = &map.npcs[who];
                    // People turn to look at whoever talks to them;
                    // signposts stay put.
                    TurnNpcToward(&npcs[who], &player);
                    HushNpc(&npcs[who]);
                    pendingShop = FindShop(npc->shop);
                    const char *dialoguePath = FindResourceFile(npc->dialogueFile);
                    // Their first conversation this session, then a
                    // different one each time (see NextConversation).
                    // Static: a whole script is 16 KB, kept off the stack.
                    static DialogueSet script;
                    if (LoadDialogueSet(&script, dialoguePath)) {
                        int chosen = NextConversation(&talkMemory, npc->dialogueFile,
                                                      script.conversationCount);
                        activeDialogue = script.conversations[chosen];
                        // A valid but empty (0-line) script has nothing to
                        // show, so don't open an empty dialogue box.
                        if (activeDialogue.lineCount > 0) {
                            dialogueLine = 0;
                            gameState = STATE_DIALOGUE;
                        }
                    } else {
                        fprintf(stderr, "Failed to load dialogue: %s\n", npc->dialogueFile);
                    }
                    // A shopkeeper with nothing to say still opens their shop.
                    if (pendingShop && gameState == STATE_EXPLORING) {
                        activeShop = pendingShop;
                        pendingShop = NULL;
                        shopSelection = 0;
                        shopMessage[0] = '\0';
                        gameState = STATE_SHOP;
                    }
                }
            }

            // Guarded by gameState: an NPC interaction just above may have
            // already switched to STATE_DIALOGUE this same frame (e.g.
            // standing on an item while facing and talking to an NPC), and
            // a pickup here must not silently replace that dialogue.
            const Item *item = FindItemAt(&map, playerTileX, playerTileY);
            // Only announce a pickup that was actually recorded: if the save
            // is full, AddSaveGameItem refuses it, and showing "Got" anyway
            // would re-trigger the same message every frame on this tile.
            if (item && gameState == STATE_EXPLORING && !SaveGameHasItem(&save, item->itemId) &&
                AddSaveGameItem(&save, item->itemId, item->name)) {
                SaveSaveGame(&save);
                activeDialogue.lineCount = 1;
                snprintf(activeDialogue.lines[0], sizeof(activeDialogue.lines[0]),
                         "Got: %s!", item->name);
                dialogueLine = 0;
                gameState = STATE_DIALOGUE;
            }

            // Guarded by gameState rather than "else if": an item pickup this
            // frame (above) may have already switched to STATE_DIALOGUE, and
            // a warp on the same tile must not immediately clobber that.
            // lastTile is only advanced while still exploring, so a warp
            // deferred by that dialogue still fires once it closes.
            if (gameState == STATE_EXPLORING) {
                const Warp *warp = WarpTriggeredOnEnter(&map, lastTileX, lastTileY,
                                                        playerTileX, playerTileY);
                lastTileX = playerTileX;
                lastTileY = playerTileY;
                if (warp) {
                    snprintf(pendingMapPath, sizeof(pendingMapPath), "%s", warp->destMap);
                    pendingSpawnTileX = warp->destTileX;
                    pendingSpawnTileY = warp->destTileY;
                    gameState = STATE_TRANSITIONING;
                    fadingOut = 1;
                    fadeTimer = 0.0f;
                }
            }

            // Last, so anything above that opened a message or started a
            // warp this frame wins over the prompt.
            if (gameState == STATE_EXPLORING && IsKeyPressed(KEY_CANCEL)) {
                gameState = STATE_CONFIRM_QUIT;
            }
        } else if (gameState == STATE_CONFIRM_QUIT) {
            // Everything is frozen while the prompt is up.
            if (IsKeyPressed(KEY_Y)) {
                quitRequested = 1;
            } else if (IsKeyPressed(KEY_N) || IsKeyPressed(KEY_CANCEL)) {
                gameState = STATE_EXPLORING;
            }
        } else if (gameState == STATE_TRANSITIONING) {
            // Input/movement are frozen until the fade completes.
            fadeTimer += GetFrameTime();
            if (fadingOut && fadeTimer >= FADE_DURATION) {
                const char *destPath = FindResourceFile(pendingMapPath);
                TileMap newMap;
                // A warp's destination tile isn't checked against the
                // destination map at parse time, so resolve it here: an
                // out-of-bounds or solid arrival tile would otherwise leave
                // the player permanently stuck.
                if (LoadTileMap(&newMap, destPath) &&
                    ResolveSpawnTile(&newMap, &pendingSpawnTileX, &pendingSpawnTileY)) {
                    map = newMap;
                    mapWidthPx = (float)map.width * TILE_SIZE;
                    mapHeightPx = (float)map.height * TILE_SIZE;
                    player.position = TileSpawnPosition(pendingSpawnTileX, pendingSpawnTileY);
                    lastTileX = pendingSpawnTileX;
                    lastTileY = pendingSpawnTileY;
                    npcCount = SpawnNpcActors(&map, npcs, TILEMAP_MAX_NPCS, roomSeed++);
                    LoadRoomChatter(&map, chatter, npcCount);
                    enemyCount = SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, roomSeed++);
                    ClearParticles(&particles);
                    goldDropCount = 0;
                    // Don't carry a swing or knockback into the new room.
                    playerCombat.attackTimer = 0.0f;
                    playerCombat.knockbackTimer = 0.0f;
                    // Keep the save's resume point current.
                    snprintf(save.mapPath, sizeof(save.mapPath), "%s", pendingMapPath);
                    save.spawnTileX = pendingSpawnTileX;
                    save.spawnTileY = pendingSpawnTileY;
                    SaveSaveGame(&save);
                } else {
                    // Bad destMap: stay on the current (still-valid) map rather
                    // than crashing or leaving the screen permanently black.
                    // The player is still on the warp tile, but lastTile
                    // already matches it, so it won't re-fire until they
                    // step off and back on (no endless fade loop).
                    fprintf(stderr, "Failed to load map: %s\n", pendingMapPath);
                }
                fadingOut = 0;
                fadeTimer = 0.0f;
            } else if (!fadingOut && fadeTimer >= FADE_DURATION) {
                gameState = STATE_EXPLORING;
            }
        } else if (gameState == STATE_SHOP) {
            // Input/movement are frozen; choose with up/down, buy or leave
            // with interact. The last row is "Leave".
            int rows = activeShop->wareCount + 1;
            if (IsKeyPressed(KEY_UP)) shopSelection = (shopSelection + rows - 1) % rows;
            if (IsKeyPressed(KEY_DOWN)) shopSelection = (shopSelection + 1) % rows;
            if (IsKeyPressed(KEY_CANCEL)) {
                // Same as choosing "Leave".
                activeShop = NULL;
                gameState = STATE_EXPLORING;
            } else if (IsKeyPressed(KEY_INTERACT)) {
                if (shopSelection >= activeShop->wareCount) {
                    activeShop = NULL;
                    gameState = STATE_EXPLORING;
                } else {
                    const Ware *ware = &activeShop->wares[shopSelection];
                    PurchaseResult result = BuyWare(&save, ware);
                    DescribePurchase(result, ware, shopMessage, sizeof(shopMessage));
                    if (result == PURCHASE_OK) {
                        playerCombat.swordDamage = SwordDamageFor(&save);
                        SaveSaveGame(&save);
                    }
                }
            }
        } else {
            // STATE_DIALOGUE: input/movement are frozen; advance or close on
            // interact. Cancel closes it at once and doesn't open a
            // shopkeeper's shop, but a defeat still respawns.
            int cancelled = IsKeyPressed(KEY_CANCEL);
            if (cancelled) {
                dialogueLine = activeDialogue.lineCount;
                pendingShop = NULL;
            } else if (IsKeyPressed(KEY_INTERACT)) {
                dialogueLine++;
            }
            if (cancelled || IsKeyPressed(KEY_INTERACT)) {
                if (dialogueLine >= activeDialogue.lineCount) {
                    gameState = STATE_EXPLORING;
                    if (pendingShop) {
                        activeShop = pendingShop;
                        pendingShop = NULL;
                        shopSelection = 0;
                        shopMessage[0] = '\0';
                        gameState = STATE_SHOP;
                    }
                    if (respawnPending) {
                        // Back to the room's entry point at full health,
                        // reloading the room so its enemies reset too.
                        respawnPending = 0;
                        ResetPlayerCombat(&playerCombat, &save);
                        snprintf(pendingMapPath, sizeof(pendingMapPath), "%s", save.mapPath);
                        pendingSpawnTileX = save.spawnTileX;
                        pendingSpawnTileY = save.spawnTileY;
                        gameState = STATE_TRANSITIONING;
                        fadingOut = 1;
                        fadeTimer = 0.0f;
                    }
                }
            }
        }

        Vector2 playerCenter = {
            player.position.x + player.width / 2.0f,
            player.position.y + player.height / 2.0f
        };
        camera.target = ClampCameraTarget(playerCenter, mapWidthPx, mapHeightPx,
                                           VIEW_WIDTH, VIEW_HEIGHT);
        // Screen shake after a hit: a random jolt of whole pixels (so the
        // pixel art stays crisp) that dies down over SHAKE_TIME.
        camera.offset = (Vector2){ (float)SCREEN_WIDTH / 2.0f, (float)SCREEN_HEIGHT / 2.0f };
        if (shakeTimer > 0.0f) {
            int amount = (int)roundf(SHAKE_PIXELS * shakeTimer / SHAKE_TIME);
            camera.offset.x += (float)GetRandomValue(-amount, amount);
            camera.offset.y += (float)GetRandomValue(-amount, amount);
            shakeTimer -= GetFrameTime();
        }

        // Particles drift on in every state (butterflies don't freeze while
        // someone talks), topped up around the part of the map in view.
        float particleTime = ClampFrameTime(GetFrameTime());
        UpdateWeather(&weather, GetFrameTime());
        AdvanceDayClock(&dayClock, GetFrameTime());
#ifndef NDEBUG
        // Debug builds only: step through the weathers to see each one,
        // and jump the clock on two hours.
        if (IsKeyPressed(KEY_DEBUG_WEATHER)) {
            SetWeather(&weather, (WeatherKind)((weather.kind + 1) % WEATHER_KIND_COUNT));
        }
        if (IsKeyPressed(KEY_DEBUG_CLOCK)) AdvanceDayClock(&dayClock, DAY_LENGTH / 12.0f);
#endif
        UpdateParticles(&particles, particleTime);
        // Only over the map: a small room doesn't fill the screen.
        Rectangle view = GetCollisionRec(
            (Rectangle){ camera.target.x - (float)VIEW_WIDTH / 2.0f,
                         camera.target.y - (float)VIEW_HEIGHT / 2.0f,
                         (float)VIEW_WIDTH, (float)VIEW_HEIGHT },
            (Rectangle){ 0.0f, 0.0f, mapWidthPx, mapHeightPx });
        float rain = map.outdoors ? WeatherRain(&weather) : 0.0f;
        float night = map.outdoors ? NightAmount(dayClock.hour) : 0.0f;
        // Butterflies and fireflies take shelter from the rain (the ones
        // out already finish their flight), and at night fireflies come out
        // where butterflies flew by day.
        AmbientKind ambientNow = map.ambient;
        if (ambientNow == AMBIENT_BUTTERFLIES && night > 0.6f) ambientNow = AMBIENT_FIREFLIES;
        if (rain > 0.15f) ambientNow = AMBIENT_NONE;
        UpdateAmbient(&particles, ambientNow, view);
        EmitRainSplashes(&particles, view, rain, particleTime);

        // Draw
        BeginDrawing();
        ClearBackground((Color){10, 10, 25, 255});

        BeginMode2D(camera);
        DrawTileMap(&map, TILE_SIZE, camera.target, &art);
        DrawItems(&map, TILE_SIZE, &save, &art);
        DrawGoldDrops(goldDrops, goldDropCount, &art);

        // Shadows first, so none lands on top of another character.
        double now = GetTime();
        for (int i = 0; i < npcCount; ++i) DrawActorShadow(&npcs[i].actor, 1.0f);
        DrawEnemyShadows(enemies, enemyCount, now);
        DrawActorShadow(&player, 1.0f);

        DrawParticles(&particles, 1);
        for (int i = 0; i < npcCount; ++i) {
            DrawNpc(&npcs[i], i, &map.npcs[i], &art, now);
        }
        DrawEnemies(enemies, enemyCount, &art, &flash, now);

        // Just after a hit the player flashes white, then blinks for the
        // rest of their invulnerability (only blinks without the shader).
        int playerWhite = flash.ok && playerCombat.invulnTimer > PLAYER_INVULN_TIME - HIT_FLASH_TIME;
        int playerHidden = !playerWhite && FlashHidden(playerCombat.invulnTimer);
        int swinging = IsAttacking(&playerCombat);
        float swingProgress = 1.0f - playerCombat.attackTimer / ATTACK_DURATION;
        // Swinging upward, the sword is behind the player; otherwise in front.
        if (swinging && player.facing == DIR_UP) DrawSword(&player, &art, swingProgress);
        if (!playerHidden) {
            if (playerWhite) BeginShaderMode(flash.shader);
            DrawActorSprite(&player, art.dungeon, ART_PLAYER, WHITE);
            if (playerWhite) EndShaderMode();
        }
        if (swinging && player.facing != DIR_UP) DrawSword(&player, &art, swingProgress);
        if (map.ambient == AMBIENT_FIREFLIES) {
            BeginBlendMode(BLEND_MULTIPLIED);
            DrawRectangleRec(view, CANOPY_SHADE);
            EndBlendMode();
        }
        if (map.outdoors) {
            DrawDaylight(dayClock.hour, view);
            DrawWeatherSky(&weather, view);
            DrawNightLights(&map, camera.target, night, playerCenter);
        }
        DrawParticles(&particles, 0);
        if (map.outdoors) DrawWeatherFront(&weather, view, now);
        EndMode2D();

#ifndef NDEBUG
        // Debug builds only; the production build defines NDEBUG.
        DrawFPS(SCREEN_WIDTH - 90, 10);
        DrawText(TextFormat("F1 WEATHER: %s", WeatherName(weather.kind)), SCREEN_WIDTH - 200, 34, 16, LIME);
        char clockText[8];
        DrawText(TextFormat("F2 TIME: %s", FormatClock(dayClock.hour, clockText, (int)sizeof(clockText))),
                 SCREEN_WIDTH - 200, 54, 16, LIME);
#endif
        DrawHudText(dialogueFont, TextFormat("ITEMS: %d", save.itemCount), (Vector2){10.0f, 8.0f},
                    (Color){220, 220, 230, 255});
        DrawHealth(&playerCombat);
        DrawPurse(dialogueFont, &save, &art);
        if (gameState == STATE_EXPLORING) {
            DrawChatterBubbles(dialogueFont, npcs, chatter, npcCount, camera);
        }

        if (gameState == STATE_TRANSITIONING) {
            float progress = fadeTimer / FADE_DURATION;
            if (progress > 1.0f) progress = 1.0f;
            float alpha = fadingOut ? progress : (1.0f - progress);
            DrawRectangle(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT,
                          (Color){0, 0, 0, (unsigned char)(alpha * 255.0f)});
        } else if (gameState == STATE_DIALOGUE) {
            DrawDialogueBox(dialogueFont, &activeDialogue, dialogueLine);
        } else if (gameState == STATE_SHOP) {
            DrawShopMenu(dialogueFont, activeShop, shopSelection, &save, shopMessage);
        } else if (gameState == STATE_CONFIRM_QUIT) {
            DrawQuitPrompt(dialogueFont);
        }

        EndDrawing();
    }

    // Final safety-net save, in case the window closed between transitions
    // (the save is otherwise kept current on every completed transition,
    // item pickup, gold pickup, purchase and potion).
    SaveSaveGame(&save);

    // De-Initialization
    if (flash.ok) UnloadShader(flash.shader);
    UnloadFont(dialogueFont);
    UnloadTexture(art.dungeon);
    UnloadTexture(art.town);
    CloseWindow();
    return 0;
}
