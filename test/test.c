/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: test.c
    Description: Unit tests for actor, dialogue, leaderboard, resource, savegame, and
                 tilemap modules
========================================================================= */

#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include "unity/unity.h"
#include <raylib/raylib.h>
#include "../actor.h"
#include "../dialogue.h"
#include "../leaderboard.h"
#include "../resource.h"
#include "../savegame.h"
#include "../tilemap.h"
#include <float.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

/* Fail the build immediately if the raylib header version is below 6.
 * This catches a header/library mismatch (e.g. old libraylib.a installed)
 * at compile time rather than producing mysterious runtime behaviour.
 */
#if RAYLIB_VERSION_MAJOR < 6
#error "raylib >= 6.0 required. Update libraylib.a and the raylib headers."
#endif

// Forward declarations
const char* find_resource_directory(void);

void setUp(void) {
    // Setup code runs before each test
}

void tearDown(void) {
    // Cleanup code runs after each test
}

// Font file tests
static inline int file_exists(const char *filename) {
    struct stat buffer;
    return (stat(filename, &buffer) == 0);
}

static inline int directory_exists(const char *dirname) {
    struct stat buffer;
    return (stat(dirname, &buffer) == 0 && S_ISDIR(buffer.st_mode));
}

// Cached resource directory to avoid repeated lookups
static const char *cached_resource_dir = NULL;

// Find resources directory by searching parent directories
const char* find_resource_directory(void) {
    if (cached_resource_dir) return cached_resource_dir;
    
    static char resourcePath[512];
    const char *basePaths[] = {
        "./resources",
        "resources",
        "../resources",
        "../../resources",
        "../../../resources",
    };

    for (size_t i = 0; i < sizeof(basePaths) / sizeof(basePaths[0]); i++) {
        if (directory_exists(basePaths[i])) {
            snprintf(resourcePath, sizeof(resourcePath), "%s", basePaths[i]);
            cached_resource_dir = resourcePath;
            return resourcePath;
        }
    }

    // Default fallback
    cached_resource_dir = "./resources";
    return cached_resource_dir;
}

// ==================== Resource Function Tests ====================

void test_FindResourceDirectory_FallsBackWhenNoneFound(void) {
    /* FindResourceDirectory() caches its result after the first call, so the
     * "no resources directory found anywhere" fallback (the last few lines
     * of the function) is unreachable once anything has found the real
     * resources/ directory -- confirmed unreachable by gcov in the normal
     * run. ResetResourceDirectoryCacheForTesting() forces a cold-cache scan
     * from an isolated directory nested 3 levels deep, so none of the 5
     * candidate paths ("./resources" through "../../../resources") resolve
     * to a real directory, and confirms the function falls back to
     * "./resources" instead of crashing or returning something unexpected.
     * The cache is reset again afterward so this fake result doesn't leak
     * into any other test -- this test has no dependency on RUN_TEST order.
     */
    char origCwd[512];
    TEST_ASSERT_NOT_NULL(getcwd(origCwd, sizeof(origCwd)));

    char tempDir[64];
    snprintf(tempDir, sizeof(tempDir), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempDir)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }

    char level1[80], level2[96], level3[112];
    snprintf(level1, sizeof(level1), "%s/a", tempDir);
    snprintf(level2, sizeof(level2), "%s/a/b", tempDir);
    snprintf(level3, sizeof(level3), "%s/a/b/c", tempDir);
    if (mkdir(level1, 0700) != 0 || mkdir(level2, 0700) != 0 || mkdir(level3, 0700) != 0) {
        TEST_IGNORE_MESSAGE("Failed to create nested temp directories");
    }

    TEST_ASSERT_EQUAL_INT(0, chdir(level3));
    ResetResourceDirectoryCacheForTesting();
    const char *dir = FindResourceDirectory();
    int fallbackCorrect = (dir != NULL && strcmp(dir, "./resources") == 0);

    // Reset again and return to the real cwd so the next real call re-scans
    // for the genuine resources/ directory instead of reusing this fake one.
    ResetResourceDirectoryCacheForTesting();
    TEST_ASSERT_EQUAL_INT(0, chdir(origCwd));

    TEST_ASSERT_TRUE(fallbackCorrect);
}

void test_FindResourceDirectory_IsValid(void) {
    const char *dir = FindResourceDirectory();
    TEST_ASSERT_TRUE(directory_exists(dir));
}

void test_FindResourceFile_ReturnsNonNull(void) {
    const char *path = FindResourceFile("orbitron/Orbitron-VariableFont_wght.ttf");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_TRUE(strstr(path, "orbitron") != NULL);
}

void test_FindResourceFile_NullSubpathDoesNotCrash(void) {
    /* Before the fix, FindResourceFile(NULL) passed NULL to snprintf's %s,
     * which is undefined behaviour in C99.  The fix adds an early-return guard.
     * This test verifies the function returns non-NULL without crashing.
     */
    const char *path = FindResourceFile(NULL);
    TEST_ASSERT_NOT_NULL(path);
}

void test_FindFontPath_ReturnsNonNull(void) {
    const char *path = FindFontPath();
    TEST_ASSERT_NOT_NULL(path);
    if (file_exists(path)) {
        TEST_ASSERT_TRUE(file_exists(path));
    } else {
        TEST_IGNORE_MESSAGE("Font file not found");
    }
}

void test_FindResourceDirectory_IsConsistent(void) {
    const char *dir1 = FindResourceDirectory();
    const char *dir2 = FindResourceDirectory();
    // Should return same pointer (cached)
    TEST_ASSERT_EQUAL_PTR(dir1, dir2);
}

// ==================== Font File Tests ====================

void test_RaylibVersion_AtLeastSix(void) {
    /* Documents the minimum raylib version assumption.
     * TEXTURE_FILTER_BILINEAR (value 1) was confirmed present in v5 but the
     * SetTextureFilter API and its correct interaction with font textures is
     * relied upon from v6 onwards.  If the header changes incompatibly this
     * test will catch it at the constant level without needing a GPU context.
     */
    TEST_ASSERT_GREATER_OR_EQUAL(6, RAYLIB_VERSION_MAJOR);
    TEST_ASSERT_EQUAL_INT(1, TEXTURE_FILTER_BILINEAR);
    TEST_ASSERT_EQUAL_INT(0, LOG_WARNING > LOG_INFO ? 0 : 0);  /* LOG_WARNING > LOG_INFO */
    TEST_ASSERT_TRUE(LOG_WARNING > LOG_INFO);
}

void test_FontFile_ExistsAndValid(void) {
    const char *resourceDir = find_resource_directory();
    char fontPath[512];
    snprintf(fontPath, sizeof(fontPath), "%s/orbitron/Orbitron-VariableFont_wght.ttf", resourceDir);
    
    if (!file_exists(fontPath)) {
        TEST_IGNORE_MESSAGE("Font file not found in resources directory");
    }
    
    struct stat st;
    TEST_ASSERT_EQUAL(0, stat(fontPath, &st));
    TEST_ASSERT_GREATER_THAN(0, st.st_size);
    
    // Check if it's a valid TTF file
    FILE *fp = fopen(fontPath, "rb");
    TEST_ASSERT_NOT_NULL(fp);
    
    unsigned char header[4];
    TEST_ASSERT_EQUAL(4, fread(header, 1, 4, fp));
    
    int isValidTTF = (header[0] == 0x00 && header[1] == 0x01 &&
                      header[2] == 0x00 && header[3] == 0x00) ||
                     (header[0] == 'O' && header[1] == 'T' &&
                      header[2] == 'T' && header[3] == 'O') ||
                     (header[0] == 't' && header[1] == 'r' &&
                      header[2] == 'u' && header[3] == 'e');
    fclose(fp);
    
    TEST_ASSERT_TRUE(isValidTTF);
}

// ==================== TileMap Tests ====================

// Write content to a fresh temp file and return its path (static buffer,
// valid until the next call). Used to feed LoadTileMap arbitrary/malformed
// input without touching the real resources/maps directory.
static const char* WriteTempMapFile(const char *content) {
    static char path[160];
    char tempDir[64];
    snprintf(tempDir, sizeof(tempDir), "/tmp/purpletilemapXXXXXX");
    if (!mkdtemp(tempDir)) return NULL;
    snprintf(path, sizeof(path), "%s/test.map", tempDir);
    FILE *fp = fopen(path, "w");
    if (!fp) return NULL;
    fputs(content, fp);
    fclose(fp);
    return path;
}

static const char* TestRoomMapPath(void) {
    static char path[512];
    snprintf(path, sizeof(path), "%s/maps/test_room.map", find_resource_directory());
    return path;
}

void test_LoadTileMap_NullMapDoesNotCrash(void) {
    int result = LoadTileMap(NULL, TestRoomMapPath());
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_LoadTileMap_NullPathReturnsEmptyMap(void) {
    TileMap map;
    int result = LoadTileMap(&map, NULL);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, map.width);
    TEST_ASSERT_EQUAL_INT(0, map.height);
}

void test_LoadTileMap_NonexistentFile(void) {
    TileMap map;
    int result = LoadTileMap(&map, "/nonexistent/path/does_not_exist.map");
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, map.width);
    TEST_ASSERT_EQUAL_INT(0, map.height);
}

void test_LoadTileMap_ValidFixture(void) {
    TileMap map;
    int result = LoadTileMap(&map, TestRoomMapPath());
    TEST_ASSERT_EQUAL_INT(1, result);
    TEST_ASSERT_EQUAL_INT(10, map.width);
    TEST_ASSERT_EQUAL_INT(8, map.height);
    TEST_ASSERT_EQUAL_UINT8(0, map.tiles[0][0]);
    TEST_ASSERT_EQUAL_UINT8(2, map.tiles[3][4]);
    TEST_ASSERT_EQUAL_UINT8(0, map.collision[0][0]);
    TEST_ASSERT_EQUAL_UINT8(1, map.collision[1][1]);
}

void test_LoadTileMap_RejectsBadHeader(void) {
    const char *path = WriteTempMapFile("NOTWIDTH 10\nHEIGHT 8\nTILES\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsOutOfRangeDimensions(void) {
    const char *path = WriteTempMapFile("WIDTH 9999\nHEIGHT 8\nTILES\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_LoadTileMap_RejectsMissingTilesMarker(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\nNOTATAG\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_LoadTileMap_RejectsWrongColumnCount(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsNonNumericCell(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\nA,0\nCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_LoadTileMap_RejectsOutOfRangeCollisionValue(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,2\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsTruncatedFile(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 2\nTILES\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    int result = LoadTileMap(&map, path);
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_IsTileSolid_InBoundsWalkable(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    TEST_ASSERT_FALSE(IsTileSolid(&map, 0, 0));
}

void test_IsTileSolid_InBoundsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    TEST_ASSERT_TRUE(IsTileSolid(&map, 1, 1));
}

void test_IsTileSolid_OutOfBoundsIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    TEST_ASSERT_TRUE(IsTileSolid(&map, -1, 0));
    TEST_ASSERT_TRUE(IsTileSolid(&map, 0, -1));
    TEST_ASSERT_TRUE(IsTileSolid(&map, map.width, 0));
    TEST_ASSERT_TRUE(IsTileSolid(&map, 0, map.height));
}

void test_IsTileSolid_NullMapIsSolid(void) {
    TEST_ASSERT_TRUE(IsTileSolid(NULL, 0, 0));
}

void test_BoxCollidesTileMap_InsideWalkableRegion(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    // Tile (4,3) is part of the walkable id-2 patch (collision 0).
    Rectangle box = { 4.0f * 32.0f, 3.0f * 32.0f, 16.0f, 16.0f };
    TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_OverlapsSolidTile(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    // Tile (1,1) is solid.
    Rectangle box = { 1.0f * 32.0f, 1.0f * 32.0f, 16.0f, 16.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_NonFiniteRectangleIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle nanBox = { NAN, 0.0f, 32.0f, 32.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, nanBox, 32.0f));
    Rectangle infBox = { 0.0f, INFINITY, 32.0f, 32.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, infBox, 32.0f));
}

void test_LoadTileMap_ParsesValidWarps(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n2\n1,1,maps/room2.map,3,3\n4,0,maps/room1.map,0,0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.warpCount);
    TEST_ASSERT_EQUAL_INT(1, map.warps[0].triggerX);
    TEST_ASSERT_EQUAL_INT(1, map.warps[0].triggerY);
    TEST_ASSERT_EQUAL_STRING("maps/room2.map", map.warps[0].destMap);
    TEST_ASSERT_EQUAL_INT(3, map.warps[0].destTileX);
    TEST_ASSERT_EQUAL_INT(3, map.warps[0].destTileY);
    TEST_ASSERT_EQUAL_INT(4, map.warps[1].triggerX);
    TEST_ASSERT_EQUAL_INT(0, map.warps[1].triggerY);
}

void test_LoadTileMap_RejectsMissingWarpsMarker(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nNOTWARPS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsNegativeWarpCount(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n-1\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsWarpCountOverMax(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n17\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMalformedWarpLine(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n1\n1,0,maps/x.map\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsWarpTriggerOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n1\n5,0,maps/x.map,0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsEmptyDestMap(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n1\n1,0,,0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_FindWarpAt_FindsExactMatch(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n1\n2,3,maps/room2.map,1,1\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));

    const Warp *warp = FindWarpAt(&map, 2, 3);
    TEST_ASSERT_NOT_NULL(warp);
    TEST_ASSERT_EQUAL_STRING("maps/room2.map", warp->destMap);
    TEST_ASSERT_EQUAL_INT(1, warp->destTileX);
    TEST_ASSERT_EQUAL_INT(1, warp->destTileY);
}

void test_FindWarpAt_ReturnsNullForNoMatch(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));  // 0 warps
    TEST_ASSERT_NULL(FindWarpAt(&map, 0, 0));
}

void test_FindWarpAt_NullMapReturnsNull(void) {
    TEST_ASSERT_NULL(FindWarpAt(NULL, 0, 0));
}

void test_LoadTileMap_ParsesValidNpcs(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n0\nNPCS\n2\n2,2,dialogue/npc1.txt\n4,4,dialogue/npc2.txt\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.npcCount);
    TEST_ASSERT_EQUAL_INT(2, map.npcs[0].tileX);
    TEST_ASSERT_EQUAL_INT(2, map.npcs[0].tileY);
    TEST_ASSERT_EQUAL_STRING("dialogue/npc1.txt", map.npcs[0].dialogueFile);
    TEST_ASSERT_EQUAL_INT(4, map.npcs[1].tileX);
    TEST_ASSERT_EQUAL_INT(4, map.npcs[1].tileY);
}

void test_LoadTileMap_RejectsMissingNpcsMarker(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNOTNPCS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsNegativeNpcCount(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n-1\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNpcCountOverMax(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n9\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMalformedNpcLine(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n1\n1,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNpcTileOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n1\n5,0,dialogue/x.txt\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_FindNpcAt_FindsExactMatch(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n0\nNPCS\n1\n3,1,dialogue/npc1.txt\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));

    const Npc *npc = FindNpcAt(&map, 3, 1);
    TEST_ASSERT_NOT_NULL(npc);
    TEST_ASSERT_EQUAL_STRING("dialogue/npc1.txt", npc->dialogueFile);
}

void test_FindNpcAt_ReturnsNullForNoMatch(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));  // 0 NPCs
    TEST_ASSERT_NULL(FindNpcAt(&map, 0, 0));
}

void test_FindNpcAt_NullMapReturnsNull(void) {
    TEST_ASSERT_NULL(FindNpcAt(NULL, 0, 0));
}

void test_LoadTileMap_ParsesValidItems(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n2\n1,1,5,Rusty Key\n3,4,7,Old Coin\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.itemCount);
    TEST_ASSERT_EQUAL_INT(1, map.items[0].tileX);
    TEST_ASSERT_EQUAL_INT(1, map.items[0].tileY);
    TEST_ASSERT_EQUAL_INT(5, map.items[0].itemId);
    TEST_ASSERT_EQUAL_STRING("Rusty Key", map.items[0].name);
    TEST_ASSERT_EQUAL_INT(7, map.items[1].itemId);
    TEST_ASSERT_EQUAL_STRING("Old Coin", map.items[1].name);
}

void test_LoadTileMap_RejectsMissingItemsMarker(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nNOTITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsNegativeItemCount(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n-1\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsItemCountOverMax(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n9\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMalformedItemLine(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n1\n1,0,5\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsItemTileOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n1\n5,0,5,Key\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_FindItemAt_FindsExactMatch(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 5\nHEIGHT 5\nTILES\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "COLLISION\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n0,0,0,0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n1\n2,1,9,Gem\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));

    const Item *item = FindItemAt(&map, 2, 1);
    TEST_ASSERT_NOT_NULL(item);
    TEST_ASSERT_EQUAL_INT(9, item->itemId);
    TEST_ASSERT_EQUAL_STRING("Gem", item->name);
}

void test_FindItemAt_ReturnsNullForNoMatch(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));  // 0 items
    TEST_ASSERT_NULL(FindItemAt(&map, 0, 0));
}

void test_FindItemAt_NullMapReturnsNull(void) {
    TEST_ASSERT_NULL(FindItemAt(NULL, 0, 0));
}

// ==================== Dialogue Tests ====================

static const char* WriteTempDialogueFile(const char *content) {
    static char path[160];
    char tempDir[64];
    snprintf(tempDir, sizeof(tempDir), "/tmp/purpledialogueXXXXXX");
    if (!mkdtemp(tempDir)) return NULL;
    snprintf(path, sizeof(path), "%s/test.txt", tempDir);
    FILE *fp = fopen(path, "w");
    if (!fp) return NULL;
    fputs(content, fp);
    fclose(fp);
    return path;
}

void test_LoadDialogue_NullDialogueDoesNotCrash(void) {
    int result = LoadDialogue(NULL, "resources/dialogue/npc1.txt");
    TEST_ASSERT_EQUAL_INT(0, result);
}

void test_LoadDialogue_NullPathReturnsEmpty(void) {
    Dialogue dialogue;
    int result = LoadDialogue(&dialogue, NULL);
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

void test_LoadDialogue_NonexistentFile(void) {
    Dialogue dialogue;
    int result = LoadDialogue(&dialogue, "/nonexistent/path/does_not_exist.txt");
    TEST_ASSERT_EQUAL_INT(0, result);
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

void test_LoadDialogue_ParsesValidScript(void) {
    const char *path = WriteTempDialogueFile("LINES\n2\nHello there!\nGoodbye now.\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(2, dialogue.lineCount);
    TEST_ASSERT_EQUAL_STRING("Hello there!", dialogue.lines[0]);
    TEST_ASSERT_EQUAL_STRING("Goodbye now.", dialogue.lines[1]);
}

void test_LoadDialogue_RejectsMissingLinesMarker(void) {
    const char *path = WriteTempDialogueFile("NOTLINES\n1\nHi\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

void test_LoadDialogue_RejectsNegativeCount(void) {
    const char *path = WriteTempDialogueFile("LINES\n-1\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_RejectsCountOverMax(void) {
    const char *path = WriteTempDialogueFile("LINES\n17\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_RejectsTruncatedFile(void) {
    const char *path = WriteTempDialogueFile("LINES\n3\nOnly one line\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_RejectsOversizedLine(void) {
    char content[400] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'A', sizeof(content) - prefixLen - 2);
    content[sizeof(content) - 2] = '\n';
    content[sizeof(content) - 1] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_ZeroLinesIsValid(void) {
    const char *path = WriteTempDialogueFile("LINES\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

// ==================== SaveGame Tests ====================

void test_LoadSaveGame_NullDoesNotCrash(void) {
    LoadSaveGame(NULL);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_SaveSaveGame_NullDoesNotCrash(void) {
    SaveSaveGame(NULL);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_SaveGameHasItem_NullSaveReturnsFalse(void) {
    TEST_ASSERT_FALSE(SaveGameHasItem(NULL, 1));
}

void test_AddSaveGameItem_NullSaveDoesNotCrash(void) {
    AddSaveGameItem(NULL, 1, "Key");
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_AddSaveGameItem_NullNameDoesNotCrash(void) {
    SaveGame save = {0};
    AddSaveGameItem(&save, 1, NULL);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
}

void test_LoadSaveGame_NoFileReturnsEmpty(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_SaveAndLoadSaveGame_RoundTrips(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/room1.map");
    save.spawnTileX = 30;
    save.spawnTileY = 20;
    AddSaveGameItem(&save, 1, "Rusty Key");
    AddSaveGameItem(&save, 7, "Old Coin");
    SaveSaveGame(&save);

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/room1.map", loaded.mapPath);
    TEST_ASSERT_EQUAL_INT(30, loaded.spawnTileX);
    TEST_ASSERT_EQUAL_INT(20, loaded.spawnTileY);
    TEST_ASSERT_EQUAL_INT(2, loaded.itemCount);
    TEST_ASSERT_TRUE(SaveGameHasItem(&loaded, 1));
    TEST_ASSERT_TRUE(SaveGameHasItem(&loaded, 7));
    TEST_ASSERT_FALSE(SaveGameHasItem(&loaded, 99));

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_AddSaveGameItem_IgnoresDuplicate(void) {
    SaveGame save = {0};
    AddSaveGameItem(&save, 1, "Rusty Key");
    AddSaveGameItem(&save, 1, "Rusty Key Again");
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_STRING("Rusty Key", save.items[0].name);
}

void test_AddSaveGameItem_IgnoresWhenFull(void) {
    SaveGame save = {0};
    char name[16];
    for (int i = 0; i < SAVEGAME_MAX_ITEMS; ++i) {
        snprintf(name, sizeof(name), "Item%d", i);
        AddSaveGameItem(&save, i, name);
    }
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS, save.itemCount);

    AddSaveGameItem(&save, 9999, "Overflow");
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS, save.itemCount);
    TEST_ASSERT_FALSE(SaveGameHasItem(&save, 9999));
}

void test_LoadSaveGame_SkipsMalformedItemLine(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);
    char savePath[160];
    snprintf(savePath, sizeof(savePath), "%s/save.txt", purpleDir);
    FILE *fp = fopen(savePath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "maps/room1.map;30;20\n");
    fprintf(fp, "not a valid item line\n");
    fprintf(fp, "7;Old Coin\n");
    fclose(fp);

    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/room1.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_TRUE(SaveGameHasItem(&save, 7));

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadSaveGame_MalformedFirstLineMeansNoSave(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);
    char savePath[160];
    snprintf(savePath, sizeof(savePath), "%s/save.txt", purpleDir);
    FILE *fp = fopen(savePath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "this is not a valid header line\n");
    fprintf(fp, "7;Old Coin\n");
    fclose(fp);

    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);

    if (oldHome) setenv("HOME", oldHome, 1);
}

// ==================== Actor Tests ====================

void test_MoveActor_NullActorDoesNotCrash(void) {
    MoveActor(NULL, 1.0f, 0.0f, NULL, 32.0f);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_MoveActor_MovesIntoWalkableDestination(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));

    // Tile (0,0) is walkable; stay within it so the move isn't blocked.
    Actor actor = { .position = { 2.0f, 2.0f }, .width = 8.0f, .height = 8.0f,
                    .facing = DIR_DOWN };
    MoveActor(&actor, 5.0f, 0.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(7.0f, actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.y);
}

void test_MoveActor_BlockedBySolidTileDestinationUnchanged(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));

    // Tile (0,1) is walkable, tile (1,1) is solid; moving a full tile width
    // to the right pushes the box entirely into the solid tile.
    Actor actor = { .position = { 2.0f, 34.0f }, .width = 8.0f, .height = 8.0f,
                    .facing = DIR_DOWN };
    MoveActor(&actor, 32.0f, 0.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.x);
}

void test_MoveActor_NonFiniteDeltaIsNoOpOnThatAxis(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));

    Actor actor = { .position = { 2.0f, 2.0f }, .width = 8.0f, .height = 8.0f,
                    .facing = DIR_DOWN };
    MoveActor(&actor, NAN, 5.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.x);   // NaN dx: unchanged
    TEST_ASSERT_EQUAL_FLOAT(7.0f, actor.position.y);   // finite dy: applied

    MoveActor(&actor, 5.0f, INFINITY, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(7.0f, actor.position.x);   // finite dx: applied (2 + 5)
    TEST_ASSERT_EQUAL_FLOAT(7.0f, actor.position.y);   // Inf dy: unchanged
}

void test_MoveActor_ResolvesAxesIndependently(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));

    // X move (into solid tile (1,1)) is blocked; Y move (within walkable
    // tile (0,1)) is allowed, in the same call.
    Actor actor = { .position = { 2.0f, 34.0f }, .width = 8.0f, .height = 8.0f,
                    .facing = DIR_DOWN };
    MoveActor(&actor, 32.0f, 5.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(39.0f, actor.position.y);
}

void test_MoveActor_NullMapIsSolidBlocksMovement(void) {
    Actor actor = { .position = { 2.0f, 2.0f }, .width = 8.0f, .height = 8.0f,
                    .facing = DIR_DOWN };
    MoveActor(&actor, 5.0f, 5.0f, NULL, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.y);
}

void test_MoveActor_PreExistingNonFinitePositionSelfHeals(void) {
    // Regression test: fuzz_actor_move found that a NaN/Inf position present
    // before the call (not caused by dx/dy) used to persist forever when the
    // delta on that axis was zero. MoveActor must self-heal it to 0.0f, the
    // same way ball.c/paddle.c reset a non-finite position.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));

    Actor actor = { .position = { NAN, INFINITY }, .width = 8.0f, .height = 8.0f,
                     .facing = DIR_DOWN };
    MoveActor(&actor, 0.0f, 0.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, actor.position.y);
}

void test_UpdateActorAnimation_NullActorDoesNotCrash(void) {
    UpdateActorAnimation(NULL, 1, 0.016f);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_UpdateActorAnimation_IdleResetsToFrameZero(void) {
    Actor actor = { .animFrame = 2, .animTimer = 0.05f };
    UpdateActorAnimation(&actor, 0, 0.016f);
    TEST_ASSERT_EQUAL_INT(0, actor.animFrame);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, actor.animTimer);
}

void test_UpdateActorAnimation_StartsMovingShowsFrameOneImmediately(void) {
    Actor actor = { .animFrame = 0, .animTimer = 0.0f };
    UpdateActorAnimation(&actor, 1, 0.016f);
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);
}

void test_UpdateActorAnimation_TogglesBetweenFramesOverTime(void) {
    Actor actor = { .animFrame = 0, .animTimer = 0.0f };
    UpdateActorAnimation(&actor, 1, 0.016f);   // -> frame 1 immediately
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);

    // Accumulate past ANIM_FRAME_DURATION (0.15s) to trigger a toggle.
    for (int i = 0; i < 10; ++i) {
        UpdateActorAnimation(&actor, 1, 0.02f);
    }
    TEST_ASSERT_EQUAL_INT(2, actor.animFrame);

    for (int i = 0; i < 10; ++i) {
        UpdateActorAnimation(&actor, 1, 0.02f);
    }
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);
}

void test_UpdateActorAnimation_NonFiniteDeltaTimeTreatedAsZero(void) {
    Actor actor = { .animFrame = 1, .animTimer = 0.1f };
    UpdateActorAnimation(&actor, 1, NAN);
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);
    TEST_ASSERT_EQUAL_FLOAT(0.1f, actor.animTimer);  // unchanged
}

void test_UpdateActorAnimation_NegativeDeltaTimeTreatedAsZero(void) {
    Actor actor = { .animFrame = 1, .animTimer = 0.1f };
    UpdateActorAnimation(&actor, 1, -5.0f);
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);
    TEST_ASSERT_EQUAL_FLOAT(0.1f, actor.animTimer);  // unchanged
}

void test_UpdateActorAnimation_HugeDeltaTimeOverflowSelfHeals(void) {
    // Regression test: fuzz_actor_animation found that two large-but-finite
    // floats (an already-substantial timer plus a huge deltaTime spike) can
    // sum to Infinity. UpdateActorAnimation must reset to 0.0f rather than
    // let a non-finite timer bypass the threshold comparison forever.
    Actor actor = { .animFrame = 1, .animTimer = FLT_MAX };
    UpdateActorAnimation(&actor, 1, FLT_MAX);
    TEST_ASSERT_TRUE(isfinite(actor.animTimer));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, actor.animTimer);
}

// ==================== Leaderboard Tests ====================

void test_AddLeaderboardEntry_WithNullLeaderboard(void) {
    AddLeaderboardEntry(NULL, "ABC", 'P', 10.0f);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_AddLeaderboardEntry_WithNullInitials(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, NULL, 'P', 10.0f);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_STRING_LEN("   ", lb.entries[0].initials, 3);
}

void test_AddLeaderboardEntry_WithEmptyInitials(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "", 'P', 10.0f);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_STRING_LEN("   ", lb.entries[0].initials, 3);
}

void test_AddLeaderboardEntry_AIWinnerUppercase(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "AI", 'A', 15.0f);
    TEST_ASSERT_EQUAL_CHAR('A', lb.entries[0].winner);
}

void test_AddLeaderboardEntry_UnknownWinnerDefaultsToPlayer(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABC", 'X', 15.0f);
    TEST_ASSERT_EQUAL_CHAR('P', lb.entries[0].winner);
}

void test_AddLeaderboardEntry_SortedAscending(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "CCC", 'P', 30.0f);
    AddLeaderboardEntry(&lb, "AAA", 'P', 10.0f);
    AddLeaderboardEntry(&lb, "BBB", 'P', 20.0f);
    
    TEST_ASSERT_EQUAL_FLOAT(10.0f, lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_FLOAT(20.0f, lb.entries[1].seconds);
    TEST_ASSERT_EQUAL_FLOAT(30.0f, lb.entries[2].seconds);
}

void test_LoadLeaderboard_WithNullPointer(void) {
    LoadLeaderboard(NULL);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_LoadLeaderboard_NonexistentFile(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    Leaderboard lb = {0};
    lb.count = 99;  // Set to non-zero
    LoadLeaderboard(&lb);
    
    TEST_ASSERT_EQUAL_UINT32(0, lb.count);  // Should reset to 0
    
    // Restore HOME
    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_SaveLeaderboard_WithNullPointer(void) {
    SaveLeaderboard(NULL);
    TEST_ASSERT_TRUE(1);  // Should not crash
}

void test_SaveLeaderboard_FailsGracefullyWhenDirUnwritable(void) {
    /* Every existing SaveLeaderboard test writes to a directory it can
     * create, so the "fopen returned NULL" branch (e.g. disk full,
     * permissions, or EnsureDirExists' mkdir being silently ignored) was
     * never exercised. Root bypasses permission bits, so this can't be
     * reproduced there -- skip rather than asserting something false.
     */
    if (geteuid() == 0) {
        TEST_IGNORE_MESSAGE("Cannot test permission failure as root");
    }

    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    // Read+execute only: EnsureDirExists' mkdir(".purple") and any fopen
    // beneath it both fail with the directory missing.
    TEST_ASSERT_EQUAL_INT(0, chmod(tempHome, 0500));

    const char *oldHome = getenv("HOME");
    char oldHomeBuf[512] = {0};
    int hadHome = (oldHome != NULL);
    if (hadHome) snprintf(oldHomeBuf, sizeof(oldHomeBuf), "%s", oldHome);
    setenv("HOME", tempHome, 1);

    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABC", 'P', 1.0f);
    SaveLeaderboard(&lb);  // Must not crash even though the write fails

    // Confirm the write genuinely failed rather than just "didn't crash": if
    // chmod somehow didn't block it (a permissive mount, an ACL, etc. not
    // caught by the geteuid()==0 guard above), this catches that instead of
    // passing regardless of whether the intended branch actually ran.
    char lbPath[576];
    snprintf(lbPath, sizeof(lbPath), "%s/.purple/leaderboard.txt", tempHome);
    int fileWasWritten = file_exists(lbPath);

    if (hadHome) setenv("HOME", oldHomeBuf, 1);
    else unsetenv("HOME");
    chmod(tempHome, 0700);  // Restore so the directory can be cleaned up

    TEST_ASSERT_FALSE(fileWasWritten);
}

void test_SaveLeaderboard_EmptyLeaderboard(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    Leaderboard lb = {0};
    SaveLeaderboard(&lb);
    
    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);
    TEST_ASSERT_EQUAL_UINT32(0, loaded.count);
    
    // Restore HOME
    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_AddLeaderboardEntry_UppercasesAndStores(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "abc", 'p', 12.5f);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_CHAR('P', lb.entries[0].winner);
    TEST_ASSERT_EQUAL_STRING_LEN("ABC", lb.entries[0].initials, 3);
    TEST_ASSERT_EQUAL_FLOAT(12.5f, lb.entries[0].seconds);
}

void test_AddLeaderboardEntry_ReplacesWorstWhenFull(void) {
    Leaderboard lb = {0};
    for (int i = 0; i < (int)LEADERBOARD_MAX_ENTRIES; ++i) {
        float seconds = (float)((i + 1) * 10);  // 10,20,...,100
        AddLeaderboardEntry(&lb, "AAA", 'P', seconds);
    }

    // Add a faster time; should evict the worst (100)
    AddLeaderboardEntry(&lb, "BBB", 'A', 5.0f);

    TEST_ASSERT_EQUAL_UINT32(LEADERBOARD_MAX_ENTRIES, lb.count);
    // Fastest should be 5.0, slowest should now be 90.0
    TEST_ASSERT_EQUAL_FLOAT(5.0f, lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_FLOAT(90.0f, lb.entries[lb.count - 1].seconds);
}

void test_AddLeaderboardEntry_IgnoresSlowerThanWorst(void) {
    Leaderboard lb = {0};
    for (int i = 0; i < (int)LEADERBOARD_MAX_ENTRIES; ++i) {
        AddLeaderboardEntry(&lb, "AAA", 'P', (float)(i + 1));
    }

    AddLeaderboardEntry(&lb, "ZZZ", 'P', 50.0f);

    TEST_ASSERT_EQUAL_UINT32(LEADERBOARD_MAX_ENTRIES, lb.count);
    // Ensure 50.0 did not enter list (max existing is 10.0)
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 10.0f, lb.entries[lb.count - 1].seconds);
}

void test_SaveAndLoadLeaderboard_PersistsSorted(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "CCC", 'P', 30.0f);
    AddLeaderboardEntry(&lb, "DDD", 'A', 10.0f);
    AddLeaderboardEntry(&lb, "EEE", 'P', 20.0f);
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);

    TEST_ASSERT_EQUAL_UINT32(3, loaded.count);
    TEST_ASSERT_EQUAL_FLOAT(10.0f, loaded.entries[0].seconds);
    TEST_ASSERT_EQUAL_CHAR('A', loaded.entries[0].winner);
    TEST_ASSERT_EQUAL_STRING_LEN("DDD", loaded.entries[0].initials, 3);
    TEST_ASSERT_EQUAL_FLOAT(30.0f, loaded.entries[loaded.count - 1].seconds);
    
    // Restore HOME
    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_AddLeaderboardEntry_ZeroTime(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABC", 'P', 0.0f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, lb.entries[0].seconds);
}

void test_AddLeaderboardEntry_NegativeTime(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABC", 'P', -5.0f);
    
    /* Negative times are invalid game results and must be rejected */
    TEST_ASSERT_EQUAL_UINT32(0, lb.count);
}

void test_AddLeaderboardEntry_VeryLargeTime(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABC", 'P', 9999.99f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(9999.99f, lb.entries[0].seconds);
}

void test_AddLeaderboardEntry_DuplicateTimes(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "AAA", 'P', 10.0f);
    AddLeaderboardEntry(&lb, "BBB", 'P', 10.0f);
    AddLeaderboardEntry(&lb, "CCC", 'A', 10.0f);

    TEST_ASSERT_EQUAL_UINT32(3, lb.count);
    // All should have same time
    float times[3] = { lb.entries[0].seconds, lb.entries[1].seconds, lb.entries[2].seconds };
    TEST_ASSERT_EACH_EQUAL_FLOAT(10.0f, times, 3);
}

void test_AddLeaderboardEntry_LongInitials(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ABCDEFGH", 'P', 10.0f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    // Should only take first 3 chars
    TEST_ASSERT_EQUAL_STRING_LEN("ABC", lb.entries[0].initials, 3);
}

void test_AddLeaderboardEntry_SingleChar(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "A", 'P', 10.0f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_CHAR('A', lb.entries[0].initials[0]);
    TEST_ASSERT_EQUAL_CHAR(' ', lb.entries[0].initials[1]);
    TEST_ASSERT_EQUAL_CHAR(' ', lb.entries[0].initials[2]);
}

void test_AddLeaderboardEntry_MixedCase(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "aBc", 'p', 10.0f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_STRING_LEN("ABC", lb.entries[0].initials, 3);
    TEST_ASSERT_EQUAL_CHAR('P', lb.entries[0].winner);
}

void test_AddLeaderboardEntry_SpecialCharacters(void) {
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "@#$", 'P', 10.0f);
    
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    // Should accept any characters
    TEST_ASSERT_EQUAL_CHAR('@', lb.entries[0].initials[0]);
}

void test_LoadLeaderboard_IgnoresEntriesBeyondMax(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    for (int i = 1; i <= (int)LEADERBOARD_MAX_ENTRIES + 5; ++i) {
        fprintf(fp, "%d.000;P;TST\n", i * 10);
    }
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    // Must never exceed the max even though the file has more lines
    TEST_ASSERT_EQUAL_UINT32(LEADERBOARD_MAX_ENTRIES, lb.count);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_RejectsNaNSeconds(void) {
    // sscanf's %f parses the literal string "nan" as a valid NaN float on
    // POSIX. A NaN in the comparator makes qsort non-transitive (undefined
    // behaviour), so LoadLeaderboard must reject the line outright rather
    // than store it.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "nan;P;BAD\n");
    fprintf(fp, "5.000;P;OKY\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_FLOAT_IS_NOT_NAN(lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_FLOAT(5.000f, lb.entries[0].seconds);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_RejectsNegativeSeconds(void) {
    // sscanf's %f also parses a leading '-' as valid; a negative game time
    // is not a valid result and must be filtered at load time.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "-5.000;P;BAD\n");
    fprintf(fp, "5.000;P;OKY\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(5.000f, lb.entries[0].seconds);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_DefaultsUnknownWinnerToPlayer(void) {
    // Any winner byte other than 'A' must default to 'P', matching
    // AddLeaderboardEntry's behaviour, rather than storing a stray value
    // that later code (which only branches on 'P' vs not) could misrender.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "5.000;X;ABC\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_CHAR('P', lb.entries[0].winner);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_SkipsMalformedLine(void) {
    // A line missing the initials field only satisfies 2 of the 3 sscanf
    // conversions ("%f;%c;%7s" needs a literal ';' after %c, which a
    // trailing newline doesn't provide). LoadLeaderboard requires exactly
    // 3 conversions and must skip the line rather than store a partial entry.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "5.000;P\n");
    fprintf(fp, "6.000;P;OKY\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(6.000f, lb.entries[0].seconds);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_TruncatesOversizedLine(void) {
    // A line far longer than the 256-byte fgets buffer in LoadLeaderboard
    // spills its remainder into what looks like a separate "line" on the
    // next fgets call. Neither chunk should parse as a valid entry, and
    // the parser must not desync or crash for the valid entry that follows.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    for (int i = 0; i < 300; ++i) fputc('A', fp);
    fputc('\n', fp);
    fprintf(fp, "5.000;P;OKY\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(5.000f, lb.entries[0].seconds);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_LoadLeaderboard_ShortInitialsPadded(void) {
    // Every existing LoadLeaderboard fixture uses 3-character initials, so
    // the "%7s" copy loop's early-terminator branch (initials shorter than
    // 3 chars) was never taken (confirmed via gcov branch coverage). Unlike
    // AddLeaderboardEntry/UppercaseInitials (which pads with ' '), this loop
    // pads remaining slots with '\0' -- a real but harmless inconsistency
    // between the two entry points (only reachable via a hand-edited or
    // short-initials save file; %s rendering is unaffected either way since
    // initials is always the last field printed).
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    // Snapshot HOME into a local buffer rather than holding the getenv()
    // pointer across the setenv() below: POSIX doesn't guarantee that
    // pointer stays valid once the variable is overwritten (CERT ENV34-C).
    const char *oldHome = getenv("HOME");
    char oldHomeBuf[512] = {0};
    int hadHome = (oldHome != NULL);
    if (hadHome) snprintf(oldHomeBuf, sizeof(oldHomeBuf), "%s", oldHome);
    setenv("HOME", tempHome, 1);

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "5.000;P;X\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_CHAR('X', lb.entries[0].initials[0]);
    TEST_ASSERT_EQUAL_CHAR('\0', lb.entries[0].initials[1]);
    TEST_ASSERT_EQUAL_CHAR('\0', lb.entries[0].initials[2]);

    if (hadHome) setenv("HOME", oldHomeBuf, 1);
    else unsetenv("HOME");
}

void test_SaveAndLoadLeaderboard_FallsBackToCwdWhenHomeUnset(void) {
    // GetLeaderboardDir() falls back to "." when HOME is unset or empty, and
    // GetLeaderboardPath() then targets "leaderboard.txt" directly instead of
    // "<dir>/.purple/leaderboard.txt". Every other leaderboard test sets HOME,
    // so this fallback (and the EnsureDirExists "directory already exists"
    // branch, since cwd always exists) was never taken.
    char origCwd[512];
    TEST_ASSERT_NOT_NULL(getcwd(origCwd, sizeof(origCwd)));

    char tempDir[64];
    snprintf(tempDir, sizeof(tempDir), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempDir)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    TEST_ASSERT_EQUAL_INT(0, chdir(tempDir));

    const char *oldHome = getenv("HOME");
    char oldHomeBuf[512] = {0};
    int hadHome = (oldHome != NULL);
    if (hadHome) snprintf(oldHomeBuf, sizeof(oldHomeBuf), "%s", oldHome);
    unsetenv("HOME");

    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "CWD", 'P', 7.5f);
    SaveLeaderboard(&lb);

    char lbAbsPath[576];
    snprintf(lbAbsPath, sizeof(lbAbsPath), "%s/leaderboard.txt", tempDir);
    int fileWasCreated = file_exists(lbAbsPath);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);

    // Restore HOME/cwd before any assertion below can longjmp out -- otherwise
    // a genuine regression here (the exact thing this test exists to catch)
    // would also skip cleanup and corrupt every later test's HOME/cwd.
    if (hadHome) setenv("HOME", oldHomeBuf, 1);
    else unsetenv("HOME");
    TEST_ASSERT_EQUAL_INT(0, chdir(origCwd));

    TEST_ASSERT_TRUE(fileWasCreated);
    TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
    TEST_ASSERT_EQUAL_STRING_LEN("CWD", loaded.entries[0].initials, 3);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 7.5f, loaded.entries[0].seconds);
}

void test_SaveAndLoadLeaderboard_PreservesPlayerWinner(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!mkdtemp(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    const char *oldHome = getenv("HOME");
    setenv("HOME", tempHome, 1);

    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "XYZ", 'P', 42.5f);
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);

    TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
    TEST_ASSERT_EQUAL_CHAR('P', loaded.entries[0].winner);
    TEST_ASSERT_EQUAL_STRING_LEN("XYZ", loaded.entries[0].initials, 3);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 42.5f, loaded.entries[0].seconds);

    if (oldHome) setenv("HOME", oldHome, 1);
}

void test_AddLeaderboardEntry_MaintainsSortAfterMultipleAdds(void) {
    Leaderboard lb = {0};
    // Add in random order
    float times[] = {50.0f, 10.0f, 80.0f, 20.0f, 60.0f, 30.0f, 90.0f, 40.0f, 70.0f, 15.0f};
    for (int i = 0; i < 10; ++i) {
        AddLeaderboardEntry(&lb, "TST", 'P', times[i]);
    }
    
    // Verify sorted
    for (size_t i = 1; i < lb.count; ++i) {
        TEST_ASSERT_LESS_OR_EQUAL(lb.entries[i].seconds, lb.entries[i-1].seconds);
    }
    TEST_ASSERT_EQUAL_FLOAT(10.0f, lb.entries[0].seconds);
}

int main(void) {
    UNITY_BEGIN();

    // Critical null pointer tests first (fail fast)
    RUN_TEST(test_MoveActor_NullActorDoesNotCrash);
    RUN_TEST(test_AddLeaderboardEntry_WithNullLeaderboard);
    RUN_TEST(test_LoadLeaderboard_WithNullPointer);
    RUN_TEST(test_SaveLeaderboard_WithNullPointer);
    RUN_TEST(test_FindWarpAt_NullMapReturnsNull);
    RUN_TEST(test_FindNpcAt_NullMapReturnsNull);
    RUN_TEST(test_FindItemAt_NullMapReturnsNull);
    RUN_TEST(test_LoadDialogue_NullDialogueDoesNotCrash);
    RUN_TEST(test_LoadSaveGame_NullDoesNotCrash);
    RUN_TEST(test_SaveSaveGame_NullDoesNotCrash);
    RUN_TEST(test_SaveGameHasItem_NullSaveReturnsFalse);
    RUN_TEST(test_AddSaveGameItem_NullSaveDoesNotCrash);

    // Actor tests
    RUN_TEST(test_MoveActor_MovesIntoWalkableDestination);
    RUN_TEST(test_MoveActor_BlockedBySolidTileDestinationUnchanged);
    RUN_TEST(test_MoveActor_NonFiniteDeltaIsNoOpOnThatAxis);
    RUN_TEST(test_MoveActor_ResolvesAxesIndependently);
    RUN_TEST(test_MoveActor_NullMapIsSolidBlocksMovement);
    RUN_TEST(test_MoveActor_PreExistingNonFinitePositionSelfHeals);
    RUN_TEST(test_UpdateActorAnimation_NullActorDoesNotCrash);
    RUN_TEST(test_UpdateActorAnimation_IdleResetsToFrameZero);
    RUN_TEST(test_UpdateActorAnimation_StartsMovingShowsFrameOneImmediately);
    RUN_TEST(test_UpdateActorAnimation_TogglesBetweenFramesOverTime);
    RUN_TEST(test_UpdateActorAnimation_NonFiniteDeltaTimeTreatedAsZero);
    RUN_TEST(test_UpdateActorAnimation_NegativeDeltaTimeTreatedAsZero);
    RUN_TEST(test_UpdateActorAnimation_HugeDeltaTimeOverflowSelfHeals);

    // Resource function tests
    RUN_TEST(test_FindResourceDirectory_IsValid);
    RUN_TEST(test_FindResourceFile_ReturnsNonNull);
    RUN_TEST(test_FindResourceFile_NullSubpathDoesNotCrash);
    RUN_TEST(test_FindFontPath_ReturnsNonNull);
    RUN_TEST(test_FindResourceDirectory_IsConsistent);
    RUN_TEST(test_FindResourceDirectory_FallsBackWhenNoneFound);
    
    // Font file tests
    RUN_TEST(test_RaylibVersion_AtLeastSix);
    RUN_TEST(test_FontFile_ExistsAndValid);

    // TileMap tests
    RUN_TEST(test_LoadTileMap_NullMapDoesNotCrash);
    RUN_TEST(test_LoadTileMap_NullPathReturnsEmptyMap);
    RUN_TEST(test_LoadTileMap_NonexistentFile);
    RUN_TEST(test_LoadTileMap_ValidFixture);
    RUN_TEST(test_LoadTileMap_RejectsBadHeader);
    RUN_TEST(test_LoadTileMap_RejectsOutOfRangeDimensions);
    RUN_TEST(test_LoadTileMap_RejectsMissingTilesMarker);
    RUN_TEST(test_LoadTileMap_RejectsWrongColumnCount);
    RUN_TEST(test_LoadTileMap_RejectsNonNumericCell);
    RUN_TEST(test_LoadTileMap_RejectsOutOfRangeCollisionValue);
    RUN_TEST(test_LoadTileMap_RejectsTruncatedFile);
    RUN_TEST(test_IsTileSolid_InBoundsWalkable);
    RUN_TEST(test_IsTileSolid_InBoundsSolid);
    RUN_TEST(test_IsTileSolid_OutOfBoundsIsSolid);
    RUN_TEST(test_IsTileSolid_NullMapIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_InsideWalkableRegion);
    RUN_TEST(test_BoxCollidesTileMap_OverlapsSolidTile);
    RUN_TEST(test_BoxCollidesTileMap_NonFiniteRectangleIsSolid);
    RUN_TEST(test_LoadTileMap_ParsesValidWarps);
    RUN_TEST(test_LoadTileMap_RejectsMissingWarpsMarker);
    RUN_TEST(test_LoadTileMap_RejectsNegativeWarpCount);
    RUN_TEST(test_LoadTileMap_RejectsWarpCountOverMax);
    RUN_TEST(test_LoadTileMap_RejectsMalformedWarpLine);
    RUN_TEST(test_LoadTileMap_RejectsWarpTriggerOutOfBounds);
    RUN_TEST(test_LoadTileMap_RejectsEmptyDestMap);
    RUN_TEST(test_FindWarpAt_FindsExactMatch);
    RUN_TEST(test_FindWarpAt_ReturnsNullForNoMatch);
    RUN_TEST(test_LoadTileMap_ParsesValidNpcs);
    RUN_TEST(test_LoadTileMap_RejectsMissingNpcsMarker);
    RUN_TEST(test_LoadTileMap_RejectsNegativeNpcCount);
    RUN_TEST(test_LoadTileMap_RejectsNpcCountOverMax);
    RUN_TEST(test_LoadTileMap_RejectsMalformedNpcLine);
    RUN_TEST(test_LoadTileMap_RejectsNpcTileOutOfBounds);
    RUN_TEST(test_FindNpcAt_FindsExactMatch);
    RUN_TEST(test_FindNpcAt_ReturnsNullForNoMatch);
    RUN_TEST(test_LoadTileMap_ParsesValidItems);
    RUN_TEST(test_LoadTileMap_RejectsMissingItemsMarker);
    RUN_TEST(test_LoadTileMap_RejectsNegativeItemCount);
    RUN_TEST(test_LoadTileMap_RejectsItemCountOverMax);
    RUN_TEST(test_LoadTileMap_RejectsMalformedItemLine);
    RUN_TEST(test_LoadTileMap_RejectsItemTileOutOfBounds);
    RUN_TEST(test_FindItemAt_FindsExactMatch);
    RUN_TEST(test_FindItemAt_ReturnsNullForNoMatch);

    // Dialogue tests
    RUN_TEST(test_LoadDialogue_NullDialogueDoesNotCrash);
    RUN_TEST(test_LoadDialogue_NullPathReturnsEmpty);
    RUN_TEST(test_LoadDialogue_NonexistentFile);
    RUN_TEST(test_LoadDialogue_ParsesValidScript);
    RUN_TEST(test_LoadDialogue_RejectsMissingLinesMarker);
    RUN_TEST(test_LoadDialogue_RejectsNegativeCount);
    RUN_TEST(test_LoadDialogue_RejectsCountOverMax);
    RUN_TEST(test_LoadDialogue_RejectsTruncatedFile);
    RUN_TEST(test_LoadDialogue_RejectsOversizedLine);
    RUN_TEST(test_LoadDialogue_ZeroLinesIsValid);

    // SaveGame tests
    RUN_TEST(test_LoadSaveGame_NoFileReturnsEmpty);
    RUN_TEST(test_SaveAndLoadSaveGame_RoundTrips);
    RUN_TEST(test_AddSaveGameItem_IgnoresDuplicate);
    RUN_TEST(test_AddSaveGameItem_IgnoresWhenFull);
    RUN_TEST(test_AddSaveGameItem_NullNameDoesNotCrash);
    RUN_TEST(test_LoadSaveGame_SkipsMalformedItemLine);
    RUN_TEST(test_LoadSaveGame_MalformedFirstLineMeansNoSave);

    // Leaderboard tests
    RUN_TEST(test_AddLeaderboardEntry_WithNullInitials);
    RUN_TEST(test_AddLeaderboardEntry_WithEmptyInitials);
    RUN_TEST(test_AddLeaderboardEntry_UppercasesAndStores);
    RUN_TEST(test_AddLeaderboardEntry_AIWinnerUppercase);
    RUN_TEST(test_AddLeaderboardEntry_UnknownWinnerDefaultsToPlayer);
    RUN_TEST(test_AddLeaderboardEntry_SortedAscending);
    RUN_TEST(test_AddLeaderboardEntry_ReplacesWorstWhenFull);
    RUN_TEST(test_AddLeaderboardEntry_IgnoresSlowerThanWorst);
    RUN_TEST(test_AddLeaderboardEntry_ZeroTime);
    RUN_TEST(test_AddLeaderboardEntry_NegativeTime);
    RUN_TEST(test_AddLeaderboardEntry_VeryLargeTime);
    RUN_TEST(test_AddLeaderboardEntry_DuplicateTimes);
    RUN_TEST(test_AddLeaderboardEntry_LongInitials);
    RUN_TEST(test_AddLeaderboardEntry_SingleChar);
    RUN_TEST(test_AddLeaderboardEntry_MixedCase);
    RUN_TEST(test_AddLeaderboardEntry_SpecialCharacters);
    RUN_TEST(test_AddLeaderboardEntry_MaintainsSortAfterMultipleAdds);
    RUN_TEST(test_LoadLeaderboard_NonexistentFile);
    RUN_TEST(test_LoadLeaderboard_IgnoresEntriesBeyondMax);
    RUN_TEST(test_LoadLeaderboard_RejectsNaNSeconds);
    RUN_TEST(test_LoadLeaderboard_RejectsNegativeSeconds);
    RUN_TEST(test_LoadLeaderboard_DefaultsUnknownWinnerToPlayer);
    RUN_TEST(test_LoadLeaderboard_SkipsMalformedLine);
    RUN_TEST(test_LoadLeaderboard_TruncatesOversizedLine);
    RUN_TEST(test_SaveLeaderboard_EmptyLeaderboard);
    RUN_TEST(test_SaveLeaderboard_FailsGracefullyWhenDirUnwritable);
    RUN_TEST(test_SaveAndLoadLeaderboard_PersistsSorted);
    RUN_TEST(test_SaveAndLoadLeaderboard_PreservesPlayerWinner);
    RUN_TEST(test_LoadLeaderboard_ShortInitialsPadded);
    RUN_TEST(test_SaveAndLoadLeaderboard_FallsBackToCwdWhenHomeUnset);

    return UNITY_END();
}
