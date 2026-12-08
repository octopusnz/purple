/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: main.c
    Description: Main game loop and rendering
========================================================================= */

#include <raylib/raylib.h>
#include <stdio.h>
#include "actor.h"
#include "dialogue.h"
#include "game.h"
#include "savegame.h"
#include "tilemap.h"
#include "resource.h"

#define SCREEN_WIDTH 1200
#define SCREEN_HEIGHT 600
#define PLAYER_SPEED 3.0f
#define SPRITE_FRAME_SIZE 32.0f
#define FADE_DURATION 0.25f
#define TILE_ID_DOOR 2
#define KEY_INTERACT KEY_ENTER
#define DIALOGUE_FONT_SIZE 22
#define DEFAULT_MAP_PATH "maps/room1.map"
#define ITEM_MARKER_RADIUS 6.0f
#define HUD_FONT_SIZE 18

typedef enum {
    STATE_EXPLORING,
    STATE_TRANSITIONING,
    STATE_DIALOGUE
} GameState;

static void DrawTileMap(const TileMap *map, float tileSize)
{
    for (int y = 0; y < map->height; ++y) {
        for (int x = 0; x < map->width; ++x) {
            Color colour;
            if (map->collision[y][x]) {
                colour = (Color){60, 60, 80, 255};
            } else if (map->tiles[y][x] == TILE_ID_DOOR) {
                colour = (Color){150, 110, 60, 255};
            } else {
                colour = (Color){20, 20, 35, 255};
            }
            DrawRectangle((int)((float)x * tileSize), (int)((float)y * tileSize),
                          (int)tileSize, (int)tileSize, colour);
        }
    }
}

// Draws a small gold marker at the center of every item tile not yet
// recorded in *save -- an overlay independent of the tile grid, like NPCs,
// not a tile-recoloring convention like doors (items disappear on pickup;
// doors don't).
static void DrawItems(const TileMap *map, float tileSize, const SaveGame *save)
{
    for (int i = 0; i < map->itemCount; ++i) {
        const Item *item = &map->items[i];
        if (SaveGameHasItem(save, item->itemId)) continue;

        Vector2 center = {
            ((float)item->tileX + 0.5f) * tileSize,
            ((float)item->tileY + 0.5f) * tileSize
        };
        DrawCircleV(center, ITEM_MARKER_RADIUS, (Color){230, 190, 60, 255});
    }
}

// Sprite sheet: SPRITE_FRAME_SIZE square cells, columns = animFrame
// (0 = idle, 1/2 = walk cycle), rows = facing (matches the Direction enum
// order exactly, so no translation table is needed). tint distinguishes
// the player (WHITE) from NPCs (a warm tint) while reusing the same sheet.
static void DrawActorSprite(const Actor *actor, Texture2D texture, Color tint)
{
    if (texture.id == 0) {
        // Asset failed to load: fall back to a placeholder box rather than
        // drawing nothing or crashing.
        Rectangle rec = { actor->position.x, actor->position.y, actor->width, actor->height };
        DrawRectangleRounded(rec, 0.3f, 6, tint);
        return;
    }

    Rectangle src = {
        (float)actor->animFrame * SPRITE_FRAME_SIZE,
        (float)actor->facing * SPRITE_FRAME_SIZE,
        SPRITE_FRAME_SIZE,
        SPRITE_FRAME_SIZE
    };
    // Center the sprite horizontally on the (narrower) collision box, and
    // bottom-align it with the collision box (feet on the ground), since the
    // visual sprite is bigger than the collision box.
    Vector2 dest = {
        actor->position.x + actor->width / 2.0f - SPRITE_FRAME_SIZE / 2.0f,
        actor->position.y + actor->height - SPRITE_FRAME_SIZE
    };
    DrawTextureRec(texture, src, dest, tint);
}

// Rebuild the stationary NPC actor list from a freshly loaded map's static
// NPC data. NPCs don't move or animate this phase, so this only needs to
// run once per map load (initial load and every completed transition).
static int BuildNpcActors(const TileMap *map, Actor *npcActors)
{
    for (int i = 0; i < map->npcCount; ++i) {
        npcActors[i] = (Actor){
            .position = TileSpawnPosition(map->npcs[i].tileX, map->npcs[i].tileY),
            .width = PLAYER_SIZE,
            .height = PLAYER_SIZE,
            .facing = DIR_DOWN
        };
    }
    return map->npcCount;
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
                   (float)DIALOGUE_FONT_SIZE, 1, WHITE);
    }
    DrawTextEx(font, "PRESS ENTER", (Vector2){box.x + 20.0f, box.y + box.height - 32.0f},
               (float)(DIALOGUE_FONT_SIZE - 6), 1, (Color){180, 180, 200, 255});
}

int main(void)
{
    SetTraceLogLevel(LOG_WARNING);    // Suppress INFO messages from raylib init
    InitWindow(SCREEN_WIDTH, SCREEN_HEIGHT, "Purple");
    SetTargetFPS(60);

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

    // DrawActorSprite falls back to a placeholder box if this fails to load
    // (texture.id == 0), so a missing/bad asset doesn't crash the game.
    Texture2D playerTexture = LoadTexture(FindResourceFile("sprites/player.png"));

    // Dialogue text needs real glyph rendering; the font was dropped in
    // phase 1 (nothing to show) and returns here now that there is.
    static const int kDialogueCodepoints[] = {
        ' ', '!', '\'', ',', '.', ':', ';', '?', '-',
        '0', '1', '2', '3', '4', '5', '6', '7', '8', '9',
        'A', 'B', 'C', 'D', 'E', 'F', 'G', 'H', 'I', 'J', 'K', 'L', 'M',
        'N', 'O', 'P', 'Q', 'R', 'S', 'T', 'U', 'V', 'W', 'X', 'Y', 'Z',
        'a', 'b', 'c', 'd', 'e', 'f', 'g', 'h', 'i', 'j', 'k', 'l', 'm',
        'n', 'o', 'p', 'q', 'r', 's', 't', 'u', 'v', 'w', 'x', 'y', 'z'
    };
    Font dialogueFont = LoadFontEx(FindFontPath(), 32, kDialogueCodepoints,
                                   (int)(sizeof(kDialogueCodepoints) / sizeof(kDialogueCodepoints[0])));
    SetTextureFilter(dialogueFont.texture, TEXTURE_FILTER_BILINEAR);

    float mapWidthPx = (float)map.width * TILE_SIZE;
    float mapHeightPx = (float)map.height * TILE_SIZE;

    Actor player = {
        .position = TileSpawnPosition(spawnTileX, spawnTileY),
        .width = PLAYER_SIZE,
        .height = PLAYER_SIZE,
        .facing = DIR_DOWN
    };

    Actor npcActors[TILEMAP_MAX_NPCS];
    int npcActorCount = BuildNpcActors(&map, npcActors);

    // .target is set every frame below before it's ever drawn, so its
    // initial value here doesn't matter.
    Camera2D camera = {
        .offset = { (float)SCREEN_WIDTH / 2.0f, (float)SCREEN_HEIGHT / 2.0f },
        .target = { 0.0f, 0.0f },
        .rotation = 0.0f,
        .zoom = 1.0f
    };

    GameState gameState = STATE_EXPLORING;
    float fadeTimer = 0.0f;
    int fadingOut = 1;
    char pendingMapPath[TILEMAP_MAX_PATH_LEN];
    int pendingSpawnTileX = 0;
    int pendingSpawnTileY = 0;

    Dialogue activeDialogue;
    int dialogueLine = 0;

    // The tile the player occupied last exploring frame. Warps fire only on
    // entering a trigger tile (see WarpTriggeredOnEnter), so starting here
    // means spawning on a warp tile doesn't immediately warp.
    int lastTileX = spawnTileX;
    int lastTileY = spawnTileY;

    // Main game loop
    while (!WindowShouldClose())
    {
        if (gameState == STATE_EXPLORING) {
            // Single-axis input, classic no-diagonal movement
            float dx = 0.0f;
            float dy = 0.0f;
            if (IsKeyDown(KEY_LEFT)) {
                dx = -PLAYER_SPEED;
                player.facing = DIR_LEFT;
            } else if (IsKeyDown(KEY_RIGHT)) {
                dx = PLAYER_SPEED;
                player.facing = DIR_RIGHT;
            } else if (IsKeyDown(KEY_UP)) {
                dy = -PLAYER_SPEED;
                player.facing = DIR_UP;
            } else if (IsKeyDown(KEY_DOWN)) {
                dy = PLAYER_SPEED;
                player.facing = DIR_DOWN;
            }

            // NPCs are solid: the player walks around them, not through.
            Rectangle npcBoxes[TILEMAP_MAX_NPCS];
            for (int i = 0; i < npcActorCount; ++i) {
                npcBoxes[i] = (Rectangle){ npcActors[i].position.x, npcActors[i].position.y,
                                           npcActors[i].width, npcActors[i].height };
            }
            MoveActorWithBlockers(&player, dx, dy, &map, TILE_SIZE, npcBoxes, npcActorCount);
            UpdateActorAnimation(&player, dx != 0.0f || dy != 0.0f, GetFrameTime());

            int playerTileX = 0;
            int playerTileY = 0;
            ActorCenterTile(&player, &playerTileX, &playerTileY);

            if (IsKeyPressed(KEY_INTERACT)) {
                int fdx, fdy;
                FacingTileOffset(player.facing, &fdx, &fdy);
                const Npc *npc = FindNpcAt(&map, playerTileX + fdx, playerTileY + fdy);
                if (npc) {
                    const char *dialoguePath = FindResourceFile(npc->dialogueFile);
                    if (LoadDialogue(&activeDialogue, dialoguePath)) {
                        // A valid but empty (0-line) script has nothing to
                        // show, so don't open an empty dialogue box.
                        if (activeDialogue.lineCount > 0) {
                            dialogueLine = 0;
                            gameState = STATE_DIALOGUE;
                        }
                    } else {
                        fprintf(stderr, "Failed to load dialogue: %s\n", npc->dialogueFile);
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
                    npcActorCount = BuildNpcActors(&map, npcActors);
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
        } else {
            // STATE_DIALOGUE: input/movement are frozen; advance or close on interact.
            if (IsKeyPressed(KEY_INTERACT)) {
                dialogueLine++;
                if (dialogueLine >= activeDialogue.lineCount) {
                    gameState = STATE_EXPLORING;
                }
            }
        }

        Vector2 playerCenter = {
            player.position.x + player.width / 2.0f,
            player.position.y + player.height / 2.0f
        };
        camera.target = ClampCameraTarget(playerCenter, mapWidthPx, mapHeightPx,
                                           SCREEN_WIDTH, SCREEN_HEIGHT);

        // Draw
        BeginDrawing();
        ClearBackground((Color){10, 10, 25, 255});

        BeginMode2D(camera);
        DrawTileMap(&map, TILE_SIZE);
        DrawItems(&map, TILE_SIZE, &save);
        for (int i = 0; i < npcActorCount; ++i) {
            DrawActorSprite(&npcActors[i], playerTexture, (Color){255, 170, 80, 255});
        }
        DrawActorSprite(&player, playerTexture, WHITE);
        EndMode2D();

        DrawFPS(SCREEN_WIDTH - 90, 10);
        DrawTextEx(dialogueFont, TextFormat("ITEMS: %d", save.itemCount),
                   (Vector2){10.0f, 10.0f}, (float)HUD_FONT_SIZE, 1, (Color){220, 220, 230, 220});

        if (gameState == STATE_TRANSITIONING) {
            float progress = fadeTimer / FADE_DURATION;
            if (progress > 1.0f) progress = 1.0f;
            float alpha = fadingOut ? progress : (1.0f - progress);
            DrawRectangle(0, 0, SCREEN_WIDTH, SCREEN_HEIGHT,
                          (Color){0, 0, 0, (unsigned char)(alpha * 255.0f)});
        } else if (gameState == STATE_DIALOGUE) {
            DrawDialogueBox(dialogueFont, &activeDialogue, dialogueLine);
        }

        EndDrawing();
    }

    // Final safety-net save, in case the window closed between transitions
    // (the save is otherwise kept current on every completed transition and
    // item pickup).
    SaveSaveGame(&save);

    // De-Initialization
    UnloadFont(dialogueFont);
    UnloadTexture(playerTexture);
    CloseWindow();
    return 0;
}
