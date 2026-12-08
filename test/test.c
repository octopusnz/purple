/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: test.c
    Description: Unit tests for actor, combat, dialogue, leaderboard, resource, savegame, and
                 tilemap modules
========================================================================= */

#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include "unity/unity.h"
#include <raylib/raylib.h>
#include "../actor.h"
#include "../combat.h"
#include "../dialogue.h"
#include "../fileio.h"
#include "../game.h"
#include "../leaderboard.h"
#include "../resource.h"
#include "../savegame.h"
#include "../tilemap.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ftw.h>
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

// ---- Per-test environment isolation ----
// setUp snapshots HOME and the working directory into owned buffers (never
// holding a getenv() pointer across setenv(), which POSIX doesn't guarantee
// stays valid -- CERT ENV34-C), and tearDown restores both. Because Unity
// runs tearDown even after a failed assertion longjmps out of a test, a
// failing test can no longer leak its temp HOME/cwd into every later test.
// Temp directories made via MakeTempDir are removed in tearDown too, so test
// runs no longer accumulate /tmp/purple* directories.
#define MAX_TRACKED_TEMP_DIRS 16
static char g_savedHome[512];
static int  g_hadHome;
static char g_savedCwd[1024];
static int  g_hadCwd;
static char g_tempDirs[MAX_TRACKED_TEMP_DIRS][64];
static int  g_tempDirCount;

// mkdtemp() wrapper that records the directory for removal in tearDown.
static char* MakeTempDir(char *tmpl) {
    char *dir = mkdtemp(tmpl);
    if (dir && g_tempDirCount < MAX_TRACKED_TEMP_DIRS) {
        snprintf(g_tempDirs[g_tempDirCount++], sizeof(g_tempDirs[0]), "%s", dir);
    }
    return dir;
}

static int RemoveTreeEntry(const char *path, const struct stat *sb, int flag, struct FTW *ftwbuf) {
    (void)sb; (void)flag; (void)ftwbuf;
    // Best-effort: a test may leave a directory read-only (permission-failure
    // tests restore it themselves, but only if they reach that line).
    chmod(path, 0700);
    remove(path);
    return 0;
}

void setUp(void) {
    const char *home = getenv("HOME");
    g_hadHome = (home != NULL);
    if (g_hadHome) snprintf(g_savedHome, sizeof(g_savedHome), "%s", home);
    g_hadCwd = (getcwd(g_savedCwd, sizeof(g_savedCwd)) != NULL);
    g_tempDirCount = 0;
}

void tearDown(void) {
    if (g_hadHome) setenv("HOME", g_savedHome, 1);
    else unsetenv("HOME");
    if (g_hadCwd) (void)chdir(g_savedCwd);
    for (int i = 0; i < g_tempDirCount; ++i) {
        nftw(g_tempDirs[i], RemoveTreeEntry, 8, FTW_DEPTH | FTW_PHYS);
    }
    g_tempDirCount = 0;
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
    if (!MakeTempDir(tempDir)) {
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
    if (!MakeTempDir(tempDir)) return NULL;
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
    if (!MakeTempDir(tempDir)) return NULL;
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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);

}

void test_SaveAndLoadSaveGame_RoundTrips(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadSaveGame_MalformedFirstLineMeansNoSave(void) {
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

    Leaderboard lb = {0};
    lb.count = 99;  // Set to non-zero
    LoadLeaderboard(&lb);
    
    TEST_ASSERT_EQUAL_UINT32(0, lb.count);  // Should reset to 0
    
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
    if (!MakeTempDir(tempHome)) {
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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

    Leaderboard lb = {0};
    SaveLeaderboard(&lb);
    
    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);
    TEST_ASSERT_EQUAL_UINT32(0, loaded.count);
    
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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadLeaderboard_RejectsNaNSeconds(void) {
    // sscanf's %f parses the literal string "nan" as a valid NaN float on
    // POSIX. A NaN in the comparator makes qsort non-transitive (undefined
    // behaviour), so LoadLeaderboard must reject the line outright rather
    // than store it.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadLeaderboard_RejectsNegativeSeconds(void) {
    // sscanf's %f also parses a leading '-' as valid; a negative game time
    // is not a valid result and must be filtered at load time.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadLeaderboard_RejectsUnknownWinner(void) {
    // The winner field must be exactly "P" or "A". Like the other strict
    // loaders (tilemap, dialogue, savegame), anything else means the line
    // wasn't written by SaveLeaderboard, so it's skipped rather than guessed.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

    char purpleDir[128];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    mkdir(purpleDir, 0700);

    char lbPath[160];
    snprintf(lbPath, sizeof(lbPath), "%s/leaderboard.txt", purpleDir);
    FILE *fp = fopen(lbPath, "w");
    TEST_ASSERT_NOT_NULL(fp);
    fprintf(fp, "5.000;X;ABC\n");
    fprintf(fp, "6.000;;ABC\n");
    fprintf(fp, "7.000;PA;ABC\n");
    fprintf(fp, "8.000;A;OKY\n");
    fclose(fp);

    Leaderboard lb = {0};
    LoadLeaderboard(&lb);

    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(8.000f, lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_CHAR('A', lb.entries[0].winner);

}

void test_LoadLeaderboard_SkipsMalformedLine(void) {
    // A line missing the initials field has only 2 of the 3 ';'-separated
    // fields. LoadLeaderboard requires exactly 3 and must skip the line
    // rather than store a partial entry.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadLeaderboard_SkipsOversizedLine(void) {
    // A line longer than LoadLeaderboard's 256-byte line buffer is reported
    // by ReadLine and discarded whole, so its remainder can't be misread as
    // a separate line, and the valid entry that follows still loads.
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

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

}

void test_LoadLeaderboard_ShortInitialsPadded(void) {
    // Loaded entries go through AddLeaderboardEntry, so short initials in a
    // hand-edited file are space-padded to 3 characters exactly like newly
    // added ones (the old sscanf loader padded with '\0' instead).
    char tempHome[64];
    snprintf(tempHome, sizeof(tempHome), "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) {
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
    TEST_ASSERT_EQUAL_STRING("X  ", lb.entries[0].initials);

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
    if (!MakeTempDir(tempDir)) {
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
    if (!MakeTempDir(tempHome)) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    setenv("HOME", tempHome, 1);  // restored by tearDown

    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "XYZ", 'P', 42.5f);
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);

    TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
    TEST_ASSERT_EQUAL_CHAR('P', loaded.entries[0].winner);
    TEST_ASSERT_EQUAL_STRING_LEN("XYZ", loaded.entries[0].initials, 3);
    TEST_ASSERT_FLOAT_WITHIN(0.001f, 42.5f, loaded.entries[0].seconds);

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

// ==================== Coverage additions ====================

// ---- BoxCollidesTileMap: tile-boundary edges and guard paths ----

void test_BoxCollidesTileMap_FlushRightOfWallAtLargeCoordsDoesNotCollide(void) {
    // Regression: the far edge used to be nudged by 0.000001f, which float
    // rounding swallows at ordinary world coordinates (256.0f - 1e-6f ==
    // 256.0f), so a box merely touching a wall counted as inside it.
    // Row 2: col 7 walkable, col 8 solid. Box spans x 232..256 exactly.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle box = { 232.0f, 68.0f, 24.0f, 24.0f };
    TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_FlushAboveWallAtLargeCoordsDoesNotCollide(void) {
    // Column 1: rows 3-4 walkable, row 5 solid. Box spans y 136..160 exactly.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle box = { 36.0f, 136.0f, 24.0f, 24.0f };
    TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_OnePixelIntoWallCollides(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle right = { 233.0f, 68.0f, 24.0f, 24.0f };   // x 233..257, into col 8
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, right, 32.0f));
    Rectangle down = { 36.0f, 137.0f, 24.0f, 24.0f };    // y 137..161, into row 5
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, down, 32.0f));
}

void test_BoxCollidesTileMap_FlushWithMapEdgeIsInBounds(void) {
    // Col 9 / row 7 are walkable; a box ending exactly at the map's right or
    // bottom edge is still inside the map.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle box = { 296.0f, 232.0f, 24.0f, 24.0f };    // ends at 320, 256
    TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_OutsideMapIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle left = { -1.0f, 0.0f, 8.0f, 8.0f };
    Rectangle top = { 0.0f, -1.0f, 8.0f, 8.0f };
    Rectangle right = { 313.0f, 0.0f, 8.0f, 8.0f };      // ends at 321 > 320
    Rectangle bottom = { 0.0f, 249.0f, 8.0f, 8.0f };     // ends at 257 > 256
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, left, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, top, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, right, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, bottom, 32.0f));
}

void test_BoxCollidesTileMap_ZeroSizeBoxChecksItsTile(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle walkable = { 4.0f * 32.0f + 5.0f, 3.0f * 32.0f + 5.0f, 0.0f, 0.0f };
    Rectangle solid = { 1.0f * 32.0f + 5.0f, 1.0f * 32.0f + 5.0f, 0.0f, 0.0f };
    TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, walkable, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, solid, 32.0f));
}

void test_BoxCollidesTileMap_NegativeSizeIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle negW = { 8.0f, 8.0f, -4.0f, 8.0f };
    Rectangle negH = { 8.0f, 8.0f, 8.0f, -4.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, negW, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, negH, 32.0f));
}

void test_BoxCollidesTileMap_InvalidTileSizeIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle box = { 8.0f, 8.0f, 8.0f, 8.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, 0.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, -32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, NAN));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, INFINITY));
}

void test_BoxCollidesTileMap_NonFiniteSizeIsSolid(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle nanW = { 8.0f, 8.0f, NAN, 8.0f };
    Rectangle infH = { 8.0f, 8.0f, 8.0f, INFINITY };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, nanW, 32.0f));
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, infH, 32.0f));
}

void test_BoxCollidesTileMap_OverflowingEdgeIsSolid(void) {
    // Finite x and width whose sum overflows to +Inf.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle box = { FLT_MAX, 0.0f, FLT_MAX, 8.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(&map, box, 32.0f));
}

void test_BoxCollidesTileMap_NullMapIsSolid(void) {
    Rectangle box = { 0.0f, 0.0f, 8.0f, 8.0f };
    TEST_ASSERT_TRUE(BoxCollidesTileMap(NULL, box, 32.0f));
}

// ---- LoadTileMap: previously untaken rejection/acceptance branches ----

// Minimal valid 2x1 map body after the header; tests splice sections in.
#define MAP_2X1_GRID "TILES\n0,0\nCOLLISION\n0,0\n"

void test_LoadTileMap_AcceptsCrlfLineEndings(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\r\nHEIGHT 1\r\nTILES\r\n0,3\r\nCOLLISION\r\n0,1\r\n"
        "WARPS\r\n0\r\nNPCS\r\n0\r\nITEMS\r\n0\r\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.width);
    TEST_ASSERT_EQUAL_UINT8(3, map.tiles[0][1]);
    TEST_ASSERT_EQUAL_UINT8(1, map.collision[0][1]);
}

void test_LoadTileMap_AcceptsWhitespaceAroundCells(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 1\nTILES\n 1 ,\t2 , 3\t\nCOLLISION\n0,0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_UINT8(1, map.tiles[0][0]);
    TEST_ASSERT_EQUAL_UINT8(3, map.tiles[0][2]);
}

void test_LoadTileMap_RejectsBadHeightLine(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nNOTHEIGHT 1\n" MAP_2X1_GRID);
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsZeroAndOversizedHeight(void) {
    TileMap map;
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 0\n" MAP_2X1_GRID);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile("WIDTH 2\nHEIGHT 65\n" MAP_2X1_GRID);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMissingHeightLine(void) {
    const char *path = WriteTempMapFile("WIDTH 2\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMissingCollisionMarker(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\nTILES\n0,0\nNOTCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_RejectsTruncatedCollisionSection(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 2\nTILES\n0,0\n0,0\nCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNegativeCellValue(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\nTILES\n0,-1\nCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsTileValueOver255(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\nTILES\n0,256\nCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsTrailingGarbageAfterRow(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\nTILES\n0,0x\nCOLLISION\n0,0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMissingSectionCounts(void) {
    TileMap map;
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n0\nITEMS\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNonNumericSectionCount(void) {
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\nmany\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsMissingEntryLines(void) {
    TileMap map;
    const char *path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n1\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n1\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile("WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n0\nITEMS\n1\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNegativeWarpFields(void) {
    static const char *const warps[] = {
        "-1,0,maps/a.map,0,0", "0,-1,maps/a.map,0,0",
        "0,0,maps/a.map,-1,0", "0,0,maps/a.map,0,-1",
    };
    for (size_t i = 0; i < sizeof(warps) / sizeof(warps[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content),
                 "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n1\n%s\nNPCS\n0\nITEMS\n0\n", warps[i]);
        const char *path = WriteTempMapFile(content);
        TEST_ASSERT_NOT_NULL(path);
        TileMap map;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, LoadTileMap(&map, path), warps[i]);
    }
}

void test_LoadTileMap_RejectsWarpTriggerYOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n1\n0,1,maps/a.map,0,0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNegativeNpcCoordinates(void) {
    TileMap map;
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n1\n-1,0,d.txt\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
    path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n1\n0,-1,d.txt\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNpcTileYOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n1\n0,1,d.txt\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

void test_LoadTileMap_RejectsNegativeItemFields(void) {
    static const char *const items[] = { "-1,0,1,Key", "0,-1,1,Key", "0,0,-1,Key" };
    for (size_t i = 0; i < sizeof(items) / sizeof(items[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content),
                 "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n0\nITEMS\n1\n%s\n", items[i]);
        const char *path = WriteTempMapFile(content);
        TEST_ASSERT_NOT_NULL(path);
        TileMap map;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, LoadTileMap(&map, path), items[i]);
    }
}

void test_LoadTileMap_RejectsItemTileYOutOfBounds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\n" MAP_2X1_GRID "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,1,1,Key\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMap(&map, path));
}

// ---- Find*At with several entries ----

static int LoadMultiEntryMap(TileMap *map) {
    const char *path = WriteTempMapFile(
        "WIDTH 4\nHEIGHT 4\nTILES\n0,0,0,0\n0,0,0,0\n0,0,0,0\n0,0,0,0\n"
        "COLLISION\n0,0,0,0\n0,0,0,0\n0,0,0,0\n0,0,0,0\n"
        "WARPS\n2\n1,1,maps/a.map,0,0\n1,2,maps/b.map,3,3\n"
        "NPCS\n2\n2,1,dialogue/a.txt\n2,3,dialogue/b.txt\n"
        "ITEMS\n2\n3,0,1,First\n3,2,2,Second\n");
    return path && LoadTileMap(map, path);
}

void test_FindWarpAt_FindsLaterEntryAndMissesSameColumn(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadMultiEntryMap(&map));
    const Warp *warp = FindWarpAt(&map, 1, 2);
    TEST_ASSERT_NOT_NULL(warp);
    TEST_ASSERT_EQUAL_STRING("maps/b.map", warp->destMap);
    TEST_ASSERT_NULL(FindWarpAt(&map, 1, 3));  // x matches both, y matches neither
}

void test_FindNpcAt_FindsLaterEntryAndMissesSameColumn(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadMultiEntryMap(&map));
    const Npc *npc = FindNpcAt(&map, 2, 3);
    TEST_ASSERT_NOT_NULL(npc);
    TEST_ASSERT_EQUAL_STRING("dialogue/b.txt", npc->dialogueFile);
    TEST_ASSERT_NULL(FindNpcAt(&map, 2, 2));
}

void test_FindItemAt_FindsLaterEntryAndMissesSameColumn(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadMultiEntryMap(&map));
    const Item *item = FindItemAt(&map, 3, 2);
    TEST_ASSERT_NOT_NULL(item);
    TEST_ASSERT_EQUAL_INT(2, item->itemId);
    TEST_ASSERT_NULL(FindItemAt(&map, 3, 1));
}

// ---- Dialogue ----

void test_LoadDialogue_AcceptsCrlfLineEndings(void) {
    const char *path = WriteTempDialogueFile("LINES\r\n2\r\nHello\r\nBye\r\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_STRING("Hello", dialogue.lines[0]);
    TEST_ASSERT_EQUAL_STRING("Bye", dialogue.lines[1]);
}

void test_LoadDialogue_RejectsMissingCountLine(void) {
    const char *path = WriteTempDialogueFile("LINES\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_RejectsNonNumericCount(void) {
    const char *path = WriteTempDialogueFile("LINES\nthree\nA\nB\nC\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_AcceptsLineOneBelowMaxLength(void) {
    char content[DIALOGUE_MAX_LINE_LEN + 16] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'B', DIALOGUE_MAX_LINE_LEN - 1);
    content[prefixLen + DIALOGUE_MAX_LINE_LEN - 1] = '\n';
    content[prefixLen + DIALOGUE_MAX_LINE_LEN] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_size_t(DIALOGUE_MAX_LINE_LEN - 1, strlen(dialogue.lines[0]));
}

void test_LoadDialogue_RejectsLineExactlyAtMaxLength(void) {
    char content[DIALOGUE_MAX_LINE_LEN + 16] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'B', DIALOGUE_MAX_LINE_LEN);
    content[prefixLen + DIALOGUE_MAX_LINE_LEN] = '\n';
    content[prefixLen + DIALOGUE_MAX_LINE_LEN + 1] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

// ---- Actor ----

void test_UpdateActorAnimation_PreExistingNonFiniteTimerSelfHeals(void) {
    Actor actor = { .animFrame = 1, .animTimer = NAN };
    UpdateActorAnimation(&actor, 1, 0.05f);
    TEST_ASSERT_TRUE(isfinite(actor.animTimer));
    TEST_ASSERT_FLOAT_WITHIN(0.0001f, 0.05f, actor.animTimer);
    TEST_ASSERT_EQUAL_INT(1, actor.animFrame);
}

// ---- Leaderboard (strict parsing) ----

// Point HOME at a fresh temp dir (restored by tearDown) and, if content is
// non-NULL, write it as that HOME's leaderboard file. Returns 0 on setup
// failure.
static int SetUpLeaderboardHome(char *tempHome, size_t size, const char *content) {
    snprintf(tempHome, size, "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) return 0;
    setenv("HOME", tempHome, 1);
    if (!content) return 1;
    char path[160];
    snprintf(path, sizeof(path), "%s/.purple", tempHome);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/.purple/leaderboard.txt", tempHome);
    FILE *fp = fopen(path, "w");
    if (!fp) return 0;
    fputs(content, fp);
    fclose(fp);
    return 1;
}

void test_LoadLeaderboard_RejectsMalformedSeconds(void) {
    // strtof/sscanf("%f") accept all of these bar the last; a strict loader
    // must not (trailing garbage, exponent, sign, hex, inf, empty,
    // out-of-range).
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home),
        "5.000x;P;AAA\n"
        "1e2;P;BBB\n"
        "+5.000;P;CCC\n"
        "0x10;P;DDD\n"
        "inf;P;EEE\n"
        ";P;FFF\n"
        "999999999999999999999999999999999999999999.0;P;GGG\n"
        "7.250;P;OKY\n"));
    Leaderboard lb = {0};
    LoadLeaderboard(&lb);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(7.25f, lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_STRING("OKY", lb.entries[0].initials);
}

void test_LoadLeaderboard_RejectsBadFieldCountsAndInitials(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home),
        "5.000;P;ABCD\n"     // initials longer than 3
        "5.000;P;\n"         // empty initials
        "5.000;P;ABC;\n"     // extra field
        "5.000;P;A\rB\n"     // mid-line '\r'
        "6.000;P;OKY\n"));
    Leaderboard lb = {0};
    LoadLeaderboard(&lb);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(6.000f, lb.entries[0].seconds);
}

void test_LoadLeaderboard_KeepsFastestWhenFileExceedsMax(void) {
    // The old loader kept the first LEADERBOARD_MAX_ENTRIES valid lines in
    // file order; now every valid line competes, so the fastest win.
    char home[64];
    char content[512] = {0};
    for (int i = LEADERBOARD_MAX_ENTRIES + 2; i >= 1; --i) {
        char line[32];
        snprintf(line, sizeof(line), "%d.000;P;T%02d\n", i, i);
        strncat(content, line, sizeof(content) - strlen(content) - 1);
    }
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home), content));
    Leaderboard lb = {0};
    LoadLeaderboard(&lb);
    TEST_ASSERT_EQUAL_UINT32(LEADERBOARD_MAX_ENTRIES, lb.count);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, lb.entries[0].seconds);
    TEST_ASSERT_EQUAL_FLOAT((float)LEADERBOARD_MAX_ENTRIES,
                            lb.entries[LEADERBOARD_MAX_ENTRIES - 1].seconds);
}

void test_LoadLeaderboard_NormalizesInitialsLikeAdd(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home),
        "5.000;P;abc\n"));
    Leaderboard lb = {0};
    LoadLeaderboard(&lb);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_EQUAL_STRING("ABC", lb.entries[0].initials);
}

void test_AddLeaderboardEntry_RejectsUnstorableInitials(void) {
    // ';' or a line break in initials would corrupt the saved file, so
    // AddLeaderboardEntry refuses them (the same rule SaveLeaderboard and
    // LoadLeaderboard apply).
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "A;B", 'P', 1.0f);
    AddLeaderboardEntry(&lb, "A\nB", 'P', 2.0f);
    AddLeaderboardEntry(&lb, "\rAB", 'P', 3.0f);
    TEST_ASSERT_EQUAL_UINT32(0, lb.count);
}

void test_SaveLeaderboard_SkipsUnstorableEntries(void) {
    // A caller can fill entries[] directly, bypassing AddLeaderboardEntry.
    // SaveLeaderboard must skip anything that couldn't be loaded back
    // rather than write a corrupt line.
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home), NULL));
    Leaderboard lb = {0};
    lb.count = 5;
    lb.entries[0] = (LeaderboardEntry){ .initials = "A;B", .winner = 'P', .seconds = 1.0f };
    lb.entries[1] = (LeaderboardEntry){ .initials = "WIN", .winner = 'X', .seconds = 2.0f };
    lb.entries[2] = (LeaderboardEntry){ .initials = "NEG", .winner = 'P', .seconds = -3.0f };
    lb.entries[3] = (LeaderboardEntry){ .initials = "NUL", .winner = 'P', .seconds = 4.0f };
    memcpy(lb.entries[3].initials, "NULX", 4);  // not NUL-terminated
    lb.entries[4] = (LeaderboardEntry){ .initials = "OKY", .winner = 'A', .seconds = 5.0f };
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);
    TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
    TEST_ASSERT_EQUAL_STRING("OKY", loaded.entries[0].initials);
    TEST_ASSERT_EQUAL_CHAR('A', loaded.entries[0].winner);
}

void test_SaveAndLoadLeaderboard_NegativeZeroTimeRoundTrips(void) {
    // Found by fuzz_leaderboard_save: -0.0f passes "seconds >= 0" but was
    // saved as "-0.000", which the strict loader rejects, so the entry was
    // silently lost. AddLeaderboardEntry now stores it as +0.0.
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home), NULL));
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ZER", 'P', -0.0f);
    TEST_ASSERT_EQUAL_UINT32(1, lb.count);
    TEST_ASSERT_FALSE(signbit(lb.entries[0].seconds));
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);
    TEST_ASSERT_EQUAL_UINT32(1, loaded.count);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, loaded.entries[0].seconds);
}

void test_SaveAndLoadLeaderboard_RoundTripsPaddedInitials(void) {
    // Initials padded with spaces (and all-space initials from a NULL
    // source) must survive a save/load unchanged.
    char home[64];
    TEST_ASSERT_TRUE(SetUpLeaderboardHome(home, sizeof(home), NULL));
    Leaderboard lb = {0};
    AddLeaderboardEntry(&lb, "ab", 'P', 1.5f);
    AddLeaderboardEntry(&lb, NULL, 'A', 2.5f);
    SaveLeaderboard(&lb);

    Leaderboard loaded = {0};
    LoadLeaderboard(&loaded);
    TEST_ASSERT_EQUAL_UINT32(2, loaded.count);
    TEST_ASSERT_EQUAL_STRING("AB ", loaded.entries[0].initials);
    TEST_ASSERT_EQUAL_STRING("   ", loaded.entries[1].initials);
    TEST_ASSERT_EQUAL_CHAR('A', loaded.entries[1].winner);
}

// ---- SaveGame ----

// Point HOME at a fresh temp dir (restored by tearDown) and, if content is
// non-NULL, write it as that HOME's save file. Returns 0 on setup failure.
static int SetUpSaveHome(char *tempHome, size_t size, const char *content) {
    snprintf(tempHome, size, "/tmp/purpletestXXXXXX");
    if (!MakeTempDir(tempHome)) return 0;
    setenv("HOME", tempHome, 1);
    if (!content) return 1;
    char path[160];
    snprintf(path, sizeof(path), "%s/.purple", tempHome);
    mkdir(path, 0700);
    snprintf(path, sizeof(path), "%s/.purple/save.txt", tempHome);
    FILE *fp = fopen(path, "w");
    if (!fp) return 0;
    fputs(content, fp);
    fclose(fp);
    return 1;
}

void test_LoadSaveGame_EmptyFileMeansNoSave(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), ""));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
}

void test_LoadSaveGame_RejectsNegativeSpawn(void) {
    char home[64];
    SaveGame save;
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/room1.map;-1;5\n"));
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/room1.map;5;-1\n"));
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.spawnTileX);
}

void test_LoadSaveGame_RejectsEmptyMapPath(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), ";3;4\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
}

void test_LoadSaveGame_AcceptsCrlfLineEndings(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/room2.map;3;4\r\n5;Gem\r\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/room2.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(4, save.spawnTileY);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_STRING("Gem", save.items[0].name);
}

void test_LoadSaveGame_SkipsNegativeItemIdAndEmptyName(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home),
                                   "maps/room1.map;1;1\n-3;Bad\n4;\n6;Good\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_INT(6, save.items[0].itemId);
}

void test_LoadSaveGame_CapsItemsAtMax(void) {
    char content[2048] = "maps/room1.map;1;1\n";
    for (int i = 0; i < SAVEGAME_MAX_ITEMS + 5; ++i) {
        char line[32];
        snprintf(line, sizeof(line), "%d;Item%d\n", i, i);
        strncat(content, line, sizeof(content) - strlen(content) - 1);
    }
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS, save.itemCount);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS - 1, save.items[SAVEGAME_MAX_ITEMS - 1].itemId);
}

void test_SaveSaveGame_OverwritesExistingSave(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/old.map;1;1\n9;Old\n"));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/new.map");
    save.spawnTileX = 2;
    save.spawnTileY = 3;
    SaveSaveGame(&save);  // .purple already exists: EnsureDirExists' early return

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/new.map", loaded.mapPath);
    TEST_ASSERT_EQUAL_INT(0, loaded.itemCount);
}

void test_SaveSaveGame_FailsGracefullyWhenDirUnwritable(void) {
    if (geteuid() == 0) {
        TEST_IGNORE_MESSAGE("Cannot test permission failure as root");
    }
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), NULL));
    TEST_ASSERT_EQUAL_INT(0, chmod(home, 0500));

    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/room1.map");
    SaveSaveGame(&save);  // must not crash

    char savePath[160];
    snprintf(savePath, sizeof(savePath), "%s/.purple/save.txt", home);
    int written = file_exists(savePath);
    chmod(home, 0700);
    TEST_ASSERT_FALSE(written);
}

void test_SaveAndLoadSaveGame_FallsBackToCwdWhenHomeUnset(void) {
    char dir[64];
    snprintf(dir, sizeof(dir), "/tmp/purpletestXXXXXX");
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir));
    TEST_ASSERT_EQUAL_INT(0, chdir(dir));  // restored by tearDown
    unsetenv("HOME");                      // restored by tearDown

    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/room2.map");
    save.spawnTileX = 7;
    SaveSaveGame(&save);

    char cwdSave[128];
    snprintf(cwdSave, sizeof(cwdSave), "%s/save.txt", dir);
    TEST_ASSERT_TRUE(file_exists(cwdSave));

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/room2.map", loaded.mapPath);
    TEST_ASSERT_EQUAL_INT(7, loaded.spawnTileX);
}

// ==================== Game Rule Tests ====================

void test_TileSpawnPosition_CentersPlayerInTile(void) {
    Vector2 pos = TileSpawnPosition(3, 2);
    TEST_ASSERT_EQUAL_FLOAT(3.0f * TILE_SIZE + (TILE_SIZE - PLAYER_SIZE) / 2.0f, pos.x);
    TEST_ASSERT_EQUAL_FLOAT(2.0f * TILE_SIZE + (TILE_SIZE - PLAYER_SIZE) / 2.0f, pos.y);
}

void test_FacingTileOffset_AllDirections(void) {
    int dx = 99, dy = 99;
    FacingTileOffset(DIR_UP, &dx, &dy);
    TEST_ASSERT_EQUAL_INT(0, dx); TEST_ASSERT_EQUAL_INT(-1, dy);
    FacingTileOffset(DIR_DOWN, &dx, &dy);
    TEST_ASSERT_EQUAL_INT(0, dx); TEST_ASSERT_EQUAL_INT(1, dy);
    FacingTileOffset(DIR_LEFT, &dx, &dy);
    TEST_ASSERT_EQUAL_INT(-1, dx); TEST_ASSERT_EQUAL_INT(0, dy);
    FacingTileOffset(DIR_RIGHT, &dx, &dy);
    TEST_ASSERT_EQUAL_INT(1, dx); TEST_ASSERT_EQUAL_INT(0, dy);
}

void test_FacingTileOffset_InvalidDirectionAndNullPointers(void) {
    int dx = 99, dy = 99;
    FacingTileOffset((Direction)42, &dx, &dy);
    TEST_ASSERT_EQUAL_INT(0, dx);
    TEST_ASSERT_EQUAL_INT(0, dy);
    FacingTileOffset(DIR_UP, NULL, &dy);   // must not crash
    FacingTileOffset(DIR_UP, &dx, NULL);
    TEST_ASSERT_EQUAL_INT(0, dx);
}

void test_ActorCenterTile_UsesBoxCenter(void) {
    // Box x 60..84 -> center 72 -> tile 2; y 28..52 -> center 40 -> tile 1.
    Actor actor = { .position = { 60.0f, 28.0f }, .width = 24.0f, .height = 24.0f };
    int tx = -1, ty = -1;
    ActorCenterTile(&actor, &tx, &ty);
    TEST_ASSERT_EQUAL_INT(2, tx);
    TEST_ASSERT_EQUAL_INT(1, ty);
}

void test_ActorCenterTile_NullArgumentsAreNoOps(void) {
    Actor actor = { .position = { 0.0f, 0.0f }, .width = 24.0f, .height = 24.0f };
    int tx = -1, ty = -1;
    ActorCenterTile(NULL, &tx, &ty);
    ActorCenterTile(&actor, NULL, &ty);
    ActorCenterTile(&actor, &tx, NULL);
    TEST_ASSERT_EQUAL_INT(-1, tx);
    TEST_ASSERT_EQUAL_INT(-1, ty);
}

void test_ClampCameraTarget_ClampsToMapEdges(void) {
    // 2000x1000 map, 1200x600 screen.
    Vector2 lo = ClampCameraTarget((Vector2){ 10.0f, 10.0f }, 2000.0f, 1000.0f, 1200, 600);
    TEST_ASSERT_EQUAL_FLOAT(600.0f, lo.x);
    TEST_ASSERT_EQUAL_FLOAT(300.0f, lo.y);
    Vector2 hi = ClampCameraTarget((Vector2){ 1990.0f, 990.0f }, 2000.0f, 1000.0f, 1200, 600);
    TEST_ASSERT_EQUAL_FLOAT(1400.0f, hi.x);
    TEST_ASSERT_EQUAL_FLOAT(700.0f, hi.y);
    Vector2 mid = ClampCameraTarget((Vector2){ 1000.0f, 500.0f }, 2000.0f, 1000.0f, 1200, 600);
    TEST_ASSERT_EQUAL_FLOAT(1000.0f, mid.x);
    TEST_ASSERT_EQUAL_FLOAT(500.0f, mid.y);
}

void test_ClampCameraTarget_CentersMapSmallerThanScreen(void) {
    Vector2 t = ClampCameraTarget((Vector2){ 5.0f, 5.0f }, 320.0f, 256.0f, 1200, 600);
    TEST_ASSERT_EQUAL_FLOAT(160.0f, t.x);
    TEST_ASSERT_EQUAL_FLOAT(128.0f, t.y);
}

void test_IsValidSpawnTile_WalkableSolidAndOutOfBounds(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    TEST_ASSERT_TRUE(IsValidSpawnTile(&map, 0, 0));
    TEST_ASSERT_TRUE(IsValidSpawnTile(&map, 9, 7));     // last tile, map corner
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, 1, 1));    // solid
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, -1, 0));
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, 0, -1));
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, 10, 0));
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, 0, 8));
    TEST_ASSERT_FALSE(IsValidSpawnTile(&map, 1000000, 1000000));
    TEST_ASSERT_FALSE(IsValidSpawnTile(NULL, 0, 0));
}

void test_ResolveSpawnTile_KeepsValidRequest(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    int tx = 3, ty = 3;
    TEST_ASSERT_TRUE(ResolveSpawnTile(&map, &tx, &ty));
    TEST_ASSERT_EQUAL_INT(3, tx);
    TEST_ASSERT_EQUAL_INT(3, ty);
}

void test_ResolveSpawnTile_SolidOrOutOfBoundsFallsBackToCenter(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    int tx = 1, ty = 1;  // solid
    TEST_ASSERT_TRUE(ResolveSpawnTile(&map, &tx, &ty));
    TEST_ASSERT_EQUAL_INT(5, tx);
    TEST_ASSERT_EQUAL_INT(4, ty);
    tx = 500; ty = -7;   // e.g. a stale save from a bigger room
    TEST_ASSERT_TRUE(ResolveSpawnTile(&map, &tx, &ty));
    TEST_ASSERT_EQUAL_INT(5, tx);
    TEST_ASSERT_EQUAL_INT(4, ty);
}

void test_ResolveSpawnTile_SolidCenterFallsBackToFirstWalkable(void) {
    // 3x3, everything solid except (2,0); center (1,1) is solid.
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 3\nTILES\n0,0,0\n0,0,0\n0,0,0\n"
        "COLLISION\n1,1,0\n1,1,1\n1,1,1\nWARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    int tx = 0, ty = 2;
    TEST_ASSERT_TRUE(ResolveSpawnTile(&map, &tx, &ty));
    TEST_ASSERT_EQUAL_INT(2, tx);
    TEST_ASSERT_EQUAL_INT(0, ty);
}

void test_ResolveSpawnTile_AllSolidMapFailsAndLeavesInputs(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n1,1\nWARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    int tx = 7, ty = 8;
    TEST_ASSERT_FALSE(ResolveSpawnTile(&map, &tx, &ty));
    TEST_ASSERT_EQUAL_INT(7, tx);
    TEST_ASSERT_EQUAL_INT(8, ty);
}

void test_ResolveSpawnTile_NullArgumentsFail(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    int tx = 0, ty = 0;
    TEST_ASSERT_FALSE(ResolveSpawnTile(NULL, &tx, &ty));
    TEST_ASSERT_FALSE(ResolveSpawnTile(&map, NULL, &ty));
    TEST_ASSERT_FALSE(ResolveSpawnTile(&map, &tx, NULL));
}

void test_WarpTriggeredOnEnter_FiresOnlyWhenEnteringTile(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadMultiEntryMap(&map));  // warp at (1,1)
    TEST_ASSERT_NOT_NULL(WarpTriggeredOnEnter(&map, 0, 1, 1, 1));  // stepped on
    TEST_ASSERT_NULL(WarpTriggeredOnEnter(&map, 1, 1, 1, 1));      // standing on it
    TEST_ASSERT_NULL(WarpTriggeredOnEnter(&map, 1, 1, 0, 1));      // stepped off
    TEST_ASSERT_NULL(WarpTriggeredOnEnter(&map, 0, 0, 0, 1));      // no warp there
    TEST_ASSERT_NULL(WarpTriggeredOnEnter(NULL, 0, 1, 1, 1));
}

void test_SpawnPositionPlayerCanMoveFromAnyResolvedSpawn(void) {
    // End-to-end guard for the "stuck forever" bug: from a resolved spawn
    // the player can always take a step in some direction on test_room.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    int tx = 1, ty = 1;  // solid request
    TEST_ASSERT_TRUE(ResolveSpawnTile(&map, &tx, &ty));
    Actor player = { .position = TileSpawnPosition(tx, ty),
                     .width = PLAYER_SIZE, .height = PLAYER_SIZE };
    Vector2 start = player.position;
    MoveActor(&player, 3.0f, 0.0f, &map, TILE_SIZE);
    MoveActor(&player, 0.0f, 3.0f, &map, TILE_SIZE);
    TEST_ASSERT_TRUE(player.position.x != start.x || player.position.y != start.y);
}

// ==================== FileIO Tests ====================

void test_ParseNonNegativeFloat_AcceptsDecimals(void) {
    float v = -1.0f;
    TEST_ASSERT_TRUE(ParseNonNegativeFloat("12", &v));
    TEST_ASSERT_EQUAL_FLOAT(12.0f, v);
    TEST_ASSERT_TRUE(ParseNonNegativeFloat(" \t0.250\t ", &v));
    TEST_ASSERT_EQUAL_FLOAT(0.25f, v);
    TEST_ASSERT_TRUE(ParseNonNegativeFloat("3.", &v));
    TEST_ASSERT_EQUAL_FLOAT(3.0f, v);
    TEST_ASSERT_TRUE(ParseNonNegativeFloat("0", &v));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, v);
}

void test_ParseNonNegativeFloat_RejectsEverythingElse(void) {
    const char *bad[] = {
        "", "   ", ".5", "-1", "+1", "1e3", "1E3", "0x1p3", "nan", "inf",
        "1.2.3", "1 2", "5x", "\n5", "5\n",
        "999999999999999999999999999999999999999999.0",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        float v = 42.0f;
        TEST_ASSERT_FALSE_MESSAGE(ParseNonNegativeFloat(bad[i], &v), bad[i]);
        TEST_ASSERT_EQUAL_FLOAT(42.0f, v);  // untouched on failure
    }
    float v = 0.0f;
    TEST_ASSERT_FALSE(ParseNonNegativeFloat(NULL, &v));
    TEST_ASSERT_FALSE(ParseNonNegativeFloat("1", NULL));
}

void test_ParseWholeInt_AcceptsPlainAndPaddedValues(void) {
    int v = 0;
    TEST_ASSERT_TRUE(ParseWholeInt("42", &v));
    TEST_ASSERT_EQUAL_INT(42, v);
    TEST_ASSERT_TRUE(ParseWholeInt(" \t-7\t ", &v));
    TEST_ASSERT_EQUAL_INT(-7, v);
    TEST_ASSERT_TRUE(ParseWholeInt("2147483647", &v));
    TEST_ASSERT_EQUAL_INT(INT_MAX, v);
    TEST_ASSERT_TRUE(ParseWholeInt("-2147483648", &v));
    TEST_ASSERT_EQUAL_INT(INT_MIN, v);
}

void test_ParseWholeInt_RejectsMalformedAndOverflow(void) {
    static const char *const bad[] = {
        "", "   ", "x", "5x", "5 5", "+5", "-", "--5", "1.5", "\n5",
        "2147483648", "-2147483649", "99999999999999999999",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        int v = 123;
        TEST_ASSERT_FALSE_MESSAGE(ParseWholeInt(bad[i], &v), bad[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(123, v, bad[i]);  // untouched on failure
    }
    int v = 0;
    TEST_ASSERT_FALSE(ParseWholeInt(NULL, &v));
    TEST_ASSERT_FALSE(ParseWholeInt("1", NULL));
}

void test_ParseKeyedInt_RequiresKeywordSeparatorAndWholeValue(void) {
    int v = 0;
    TEST_ASSERT_TRUE(ParseKeyedInt("WIDTH 10", "WIDTH", &v));
    TEST_ASSERT_EQUAL_INT(10, v);
    TEST_ASSERT_TRUE(ParseKeyedInt("WIDTH\t 3", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt("WIDTH10", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt("WIDTHS 10", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt("WIDTH 10abc", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt("WIDTH", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt(" WIDTH 10", "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt(NULL, "WIDTH", &v));
    TEST_ASSERT_FALSE(ParseKeyedInt("WIDTH 1", NULL, &v));
}

void test_SplitFields_ExactCountOnly(void) {
    char *f[3];
    char ok[] = "a,,c";
    TEST_ASSERT_TRUE(SplitFields(ok, ',', f, 3));
    TEST_ASSERT_EQUAL_STRING("a", f[0]);
    TEST_ASSERT_EQUAL_STRING("", f[1]);
    TEST_ASSERT_EQUAL_STRING("c", f[2]);

    char tooFew[] = "a,b";
    TEST_ASSERT_FALSE(SplitFields(tooFew, ',', f, 3));
    char tooMany[] = "a,b,c,d";
    TEST_ASSERT_FALSE(SplitFields(tooMany, ',', f, 3));
    char single[] = "only";
    TEST_ASSERT_TRUE(SplitFields(single, ',', f, 1));
    TEST_ASSERT_EQUAL_STRING("only", f[0]);
    TEST_ASSERT_FALSE(SplitFields(NULL, ',', f, 1));
    TEST_ASSERT_FALSE(SplitFields(single, ',', NULL, 1));
    TEST_ASSERT_FALSE(SplitFields(single, ',', f, 0));
}

void test_CopyBoundedString_RejectsEmptyAndOversized(void) {
    char dst[4] = "zzz";
    TEST_ASSERT_TRUE(CopyBoundedString(dst, sizeof(dst), "abc"));  // len 3 fits in 4
    TEST_ASSERT_EQUAL_STRING("abc", dst);
    TEST_ASSERT_FALSE(CopyBoundedString(dst, sizeof(dst), "abcd"));
    TEST_ASSERT_FALSE(CopyBoundedString(dst, sizeof(dst), ""));
    TEST_ASSERT_EQUAL_STRING("abc", dst);  // untouched on failure
    TEST_ASSERT_FALSE(CopyBoundedString(NULL, 4, "a"));
    TEST_ASSERT_FALSE(CopyBoundedString(dst, 0, "a"));
    TEST_ASSERT_FALSE(CopyBoundedString(dst, sizeof(dst), NULL));
}

// Write content to a temp file and reopen it for reading.
static FILE* OpenTempText(const char *content) {
    const char *path = WriteTempDialogueFile(content);
    return path ? fopen(path, "r") : NULL;
}

void test_ReadLine_OverlongLineIsReportedAndSkippedWhole(void) {
    FILE *fp = OpenTempText("abcdefghij\nnext\n");
    TEST_ASSERT_NOT_NULL(fp);
    char buf[6];
    TEST_ASSERT_EQUAL_INT(READLINE_TOO_LONG, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("next", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(fp, buf, sizeof(buf)));
    fclose(fp);
}

void test_ReadLine_LineExactlyFillingBufferFits(void) {
    FILE *fp = OpenTempText("abcde\nxy\r\nabcde");
    TEST_ASSERT_NOT_NULL(fp);
    char buf[6];  // holds 5 chars + NUL
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("abcde", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("xy", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));  // at EOF, no newline
    TEST_ASSERT_EQUAL_STRING("abcde", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(fp, buf, sizeof(buf)));
    fclose(fp);
}

void test_ReadLine_InvalidArgumentsReturnEof(void) {
    char buf[8];
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(NULL, buf, sizeof(buf)));
    FILE *fp = OpenTempText("x\n");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(fp, NULL, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(fp, buf, 1));
    fclose(fp);
}

void test_GetDataFilePath_UsesHomeOrCwd(void) {
    char out[256];
    setenv("HOME", "/some/home", 1);  // restored by tearDown
    TEST_ASSERT_EQUAL_STRING("/some/home/.purple/x.txt", GetDataFilePath(out, sizeof(out), "x.txt"));
    setenv("HOME", "", 1);
    TEST_ASSERT_EQUAL_STRING("x.txt", GetDataFilePath(out, sizeof(out), "x.txt"));
    unsetenv("HOME");
    TEST_ASSERT_EQUAL_STRING(".", GetDataDir());
}

void test_AtomicWrite_ReplacesFileAndRemovesTemp(void) {
    char dir[64];
    snprintf(dir, sizeof(dir), "/tmp/purpletestXXXXXX");
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir));
    char path[128], tmp[160];
    snprintf(path, sizeof(path), "%s/data.txt", dir);
    FILE *old = fopen(path, "w");
    TEST_ASSERT_NOT_NULL(old);
    fputs("old\n", old);
    fclose(old);

    FILE *fp = BeginAtomicWrite(path, tmp, sizeof(tmp));
    TEST_ASSERT_NOT_NULL(fp);
    fputs("new\n", fp);
    // Until commit, the original is untouched.
    FILE *check = fopen(path, "r");
    char line[16] = {0};
    TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), check));
    fclose(check);
    TEST_ASSERT_EQUAL_STRING("old\n", line);

    TEST_ASSERT_TRUE(CommitAtomicWrite(fp, tmp, path));
    check = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fgets(line, sizeof(line), check));
    fclose(check);
    TEST_ASSERT_EQUAL_STRING("new\n", line);
    TEST_ASSERT_FALSE(file_exists(tmp));
}

void test_AtomicWrite_FailedCommitRemovesTempAndKeepsTarget(void) {
    // Renaming a file over a non-empty directory fails on every POSIX
    // system, which stands in for any commit-time failure.
    char dir[64];
    snprintf(dir, sizeof(dir), "/tmp/purpletestXXXXXX");
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir));
    char target[128], inner[160], tmp[200];
    snprintf(target, sizeof(target), "%s/target", dir);
    TEST_ASSERT_EQUAL_INT(0, mkdir(target, 0700));
    snprintf(inner, sizeof(inner), "%s/keep", target);
    FILE *k = fopen(inner, "w");
    TEST_ASSERT_NOT_NULL(k);
    fclose(k);

    FILE *fp = BeginAtomicWrite(target, tmp, sizeof(tmp));
    TEST_ASSERT_NOT_NULL(fp);
    fputs("data", fp);
    TEST_ASSERT_FALSE(CommitAtomicWrite(fp, tmp, target));
    TEST_ASSERT_FALSE(file_exists(tmp));
    TEST_ASSERT_TRUE(directory_exists(target));
    TEST_ASSERT_TRUE(file_exists(inner));
}

void test_AtomicWrite_InvalidArguments(void) {
    char tiny[4];
    TEST_ASSERT_NULL(BeginAtomicWrite("/tmp/some/long/path", tiny, sizeof(tiny)));
    TEST_ASSERT_NULL(BeginAtomicWrite(NULL, tiny, sizeof(tiny)));
    TEST_ASSERT_NULL(BeginAtomicWrite("/tmp/x", NULL, 8));
    TEST_ASSERT_FALSE(CommitAtomicWrite(NULL, "a", "b"));
}

// ==================== Strict parsing: tilemap / dialogue ====================

#define MAP_PREFIX "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\n"

static int LoadMapText(const char *content) {
    const char *path = WriteTempMapFile(content);
    TileMap map;
    return path && LoadTileMap(&map, path);
}

void test_LoadTileMap_RejectsHeaderTrailingGarbageAndMissingSpace(void) {
    TEST_ASSERT_FALSE(LoadMapText("WIDTH 2abc\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\n"
                                  "WARPS\n0\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText("WIDTH2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\n"
                                  "WARPS\n0\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText("WIDTH 99999999999\nHEIGHT 1\n"));
}

void test_LoadTileMap_RejectsCountTrailingGarbage(void) {
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0x\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n0 0\nITEMS\n0\n"));
    TEST_ASSERT_TRUE(LoadMapText(MAP_PREFIX "WARPS\n 0 \nNPCS\n0\nITEMS\n0\n"));
}

void test_LoadTileMap_RejectsPlusSignedCell(void) {
    TEST_ASSERT_FALSE(LoadMapText("WIDTH 2\nHEIGHT 1\nTILES\n+1,0\nCOLLISION\n0,0\n"
                                  "WARPS\n0\nNPCS\n0\nITEMS\n0\n"));
}

void test_LoadTileMap_RejectsOverlongRowWithoutMisreadingRemainder(void) {
    // A row longer than the line buffer must fail outright, not be split
    // into a (valid-looking) prefix and a remainder read as the next line.
    char content[1200];
    char pad[700];
    memset(pad, ' ', sizeof(pad) - 1);
    pad[sizeof(pad) - 1] = '\0';
    snprintf(content, sizeof(content),
             "WIDTH 2\nHEIGHT 1\nTILES\n0,%s0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n0\n", pad);
    TEST_ASSERT_FALSE(LoadMapText(content));
}

void test_LoadTileMap_RejectsIntegerOverflowInEntries(void) {
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n1\n0,0,m.map,99999999999,0\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,0,99999999999,Key\n"));
}

void test_LoadTileMap_RejectsExtraOrMissingFields(void) {
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n1\n0,0,m.map,0,0,extra\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n1\n0,0,m.map,0,0junk\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n1\n0,0,d.txt,extra\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n1\n0,0,\nITEMS\n0\n"));
    // Previously "Rusty, Key" silently loaded as "Rusty".
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,0,1,Rusty, Key\n"));
}

void test_LoadTileMap_ItemNameLengthLimitIsExact(void) {
    char name[TILEMAP_MAX_ITEM_NAME_LEN + 1];
    char content[512];
    TileMap map;

    memset(name, 'N', TILEMAP_MAX_ITEM_NAME_LEN - 1);
    name[TILEMAP_MAX_ITEM_NAME_LEN - 1] = '\0';
    snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,0,1,%s\n", name);
    const char *path = WriteTempMapFile(content);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_STRING(name, map.items[0].name);

    // One more char used to be silently truncated; now it's rejected.
    memset(name, 'N', TILEMAP_MAX_ITEM_NAME_LEN);
    name[TILEMAP_MAX_ITEM_NAME_LEN] = '\0';
    snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,0,1,%s\n", name);
    TEST_ASSERT_FALSE(LoadMapText(content));
}

void test_LoadTileMap_RejectsOversizedPaths(void) {
    char longPath[TILEMAP_MAX_PATH_LEN + 1];
    memset(longPath, 'p', TILEMAP_MAX_PATH_LEN);
    longPath[TILEMAP_MAX_PATH_LEN] = '\0';
    char content[512];
    snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n1\n0,0,%s,0,0\nNPCS\n0\nITEMS\n0\n", longPath);
    TEST_ASSERT_FALSE(LoadMapText(content));
    snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n1\n0,0,%s\nITEMS\n0\n", longPath);
    TEST_ASSERT_FALSE(LoadMapText(content));
}

void test_LoadTileMap_RejectsSemicolonInSavedStrings(void) {
    // destMap becomes the save's mapPath and item names are saved as-is, so
    // ';' (the save delimiter) would corrupt the save on the next load.
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n1\n0,0,maps/a;b.map,0,0\nNPCS\n0\nITEMS\n0\n"));
    TEST_ASSERT_FALSE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n1\n0,0,1,Key;2\n"));
}

void test_LoadDialogue_RejectsCountTrailingGarbage(void) {
    const char *path = WriteTempDialogueFile("LINES\n2x\nA\nB\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
}

void test_LoadDialogue_RejectsLineLongerThanReadBuffer(void) {
    char content[1200] = "LINES\n2\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'C', 700);
    strcpy(content + prefixLen + 700, "\nShort\n");
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogue(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

// ==================== Strict parsing: savegame ====================

void test_LoadSaveGame_RejectsMalformedFirstLineFields(void) {
    static const char *const bad[] = {
        "maps/a.map;99999999999;1\n", "maps/a.map;1;2;3\n", "maps/a.map;1x;2\n",
        "maps/a.map;1\n",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        char home[64];
        TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), bad[i]));
        SaveGame save;
        LoadSaveGame(&save);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", save.mapPath, bad[i]);
    }
}

void test_LoadSaveGame_RejectsOversizedMapPath(void) {
    char content[200];
    char path[SAVEGAME_MAP_PATH_LEN + 1];
    memset(path, 'm', SAVEGAME_MAP_PATH_LEN);
    path[SAVEGAME_MAP_PATH_LEN] = '\0';
    snprintf(content, sizeof(content), "%s;1;1\n", path);
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
}

void test_LoadSaveGame_SkipsOversizedOrExtraFieldItems(void) {
    char longName[SAVEGAME_ITEM_NAME_LEN + 1];
    memset(longName, 'L', SAVEGAME_ITEM_NAME_LEN);
    longName[SAVEGAME_ITEM_NAME_LEN] = '\0';
    char content[256];
    snprintf(content, sizeof(content), "maps/a.map;1;1\n1;%s\n2;Gem;extra\n3;Ok\n", longName);
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_INT(3, save.items[0].itemId);
}

void test_LoadSaveGame_OverlongItemLineIsNotSplitIntoAnItem(void) {
    // The old fgets loop would split this line at the buffer boundary and
    // then load its tail ("7;Evil") as a separate, bogus item.
    char content[600] = "maps/a.map;1;1\n1;";
    size_t len = strlen(content);
    memset(content + len, 'A', 253);
    strcpy(content + len + 253, "7;Evil\n");
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/a.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
}

void test_LoadSaveGame_RejectsEmbeddedCarriageReturns(void) {
    // Found by fuzz_savegame_load: a mid-line '\r' survived loading but made
    // the save unwritable. Loading now applies SaveSaveGame's own rule.
    char home[64];
    SaveGame save;
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/a\r.map;1;1\n"));
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/a.map;1;1\n4;Bad\rName\n5;Ok\n"));
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_INT(5, save.items[0].itemId);
}

void test_AddSaveGameItem_RejectsUnstorableNamesAndIds(void) {
    SaveGame save = {0};
    char longName[SAVEGAME_ITEM_NAME_LEN + 1];
    memset(longName, 'L', SAVEGAME_ITEM_NAME_LEN);
    longName[SAVEGAME_ITEM_NAME_LEN] = '\0';
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, "a;b"));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, "a\nb"));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, "a\rb"));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, ""));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, longName));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, -1, "Key"));
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
    TEST_ASSERT_TRUE(AddSaveGameItem(&save, 1, "Key"));
    TEST_ASSERT_FALSE(AddSaveGameItem(&save, 1, "Key"));  // duplicate
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
}

void test_SaveSaveGame_RefusesUnstorableMapPathKeepingOldSave(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/good.map;1;1\n"));
    SaveGame bad = {0};
    snprintf(bad.mapPath, sizeof(bad.mapPath), "maps/a;b.map");
    SaveSaveGame(&bad);
    SaveGame empty = {0};
    SaveSaveGame(&empty);  // empty mapPath

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/good.map", loaded.mapPath);
}

void test_SaveSaveGame_SkipsUnstorableItemsAndLeavesNoTempFile(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), NULL));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/a.map");
    save.itemCount = 2;
    save.items[0].itemId = 1;
    snprintf(save.items[0].name, sizeof(save.items[0].name), "Bad;Name");  // filled directly
    save.items[1].itemId = 2;
    snprintf(save.items[1].name, sizeof(save.items[1].name), "Good");
    SaveSaveGame(&save);

    char tmpPath[160];
    snprintf(tmpPath, sizeof(tmpPath), "%s/.purple/save.txt.tmp", home);
    TEST_ASSERT_FALSE(file_exists(tmpPath));

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_INT(1, loaded.itemCount);
    TEST_ASSERT_EQUAL_INT(2, loaded.items[0].itemId);
}

void test_SaveSaveGame_RefusesCorruptItemCount(void) {
    char home[64];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/good.map;1;1\n"));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/other.map");
    save.itemCount = SAVEGAME_MAX_ITEMS + 1;
    SaveSaveGame(&save);
    save.itemCount = -1;
    SaveSaveGame(&save);
    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/good.map", loaded.mapPath);
}

// ==================== NPC blocking ====================

void test_BoxesOverlap_InteriorOnly(void) {
    Rectangle a = { 0.0f, 0.0f, 10.0f, 10.0f };
    TEST_ASSERT_TRUE(BoxesOverlap(a, (Rectangle){ 5.0f, 5.0f, 10.0f, 10.0f }));
    TEST_ASSERT_FALSE(BoxesOverlap(a, (Rectangle){ 10.0f, 0.0f, 10.0f, 10.0f }));  // touching
    TEST_ASSERT_FALSE(BoxesOverlap(a, (Rectangle){ 0.0f, 10.0f, 10.0f, 10.0f }));
    TEST_ASSERT_FALSE(BoxesOverlap(a, (Rectangle){ 20.0f, 20.0f, 5.0f, 5.0f }));
    TEST_ASSERT_TRUE(BoxesOverlap(a, (Rectangle){ 2.0f, 2.0f, 2.0f, 2.0f }));       // contained
}

void test_MoveActorWithBlockers_BlockedAxisOnlyAndSlides(void) {
    // Row 0 of test_room is all walkable. Blocker sits to the right.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle npc = { 40.0f, 0.0f, 24.0f, 24.0f };
    Actor actor = { .position = { 14.0f, 4.0f }, .width = 24.0f, .height = 24.0f };
    MoveActorWithBlockers(&actor, 3.0f, 0.0f, &map, 32.0f, &npc, 1);  // would reach 41 > 40
    TEST_ASSERT_EQUAL_FLOAT(14.0f, actor.position.x);
    MoveActorWithBlockers(&actor, 2.0f, 0.0f, &map, 32.0f, &npc, 1);  // flush at 40: allowed
    TEST_ASSERT_EQUAL_FLOAT(16.0f, actor.position.x);
    // Diagonal input: x blocked, y still applies (slide along the NPC).
    MoveActorWithBlockers(&actor, 3.0f, -2.0f, &map, 32.0f, &npc, 1);
    TEST_ASSERT_EQUAL_FLOAT(16.0f, actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, actor.position.y);
}

void test_MoveActorWithBlockers_BlocksVerticalMove(void) {
    // Row 0 of test_room is walkable; the NPC sits directly below in row 0.
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle npc = { 100.0f, 30.0f, 24.0f, 24.0f };
    Actor actor = { .position = { 100.0f, 4.0f }, .width = 24.0f, .height = 24.0f };
    MoveActorWithBlockers(&actor, 0.0f, 3.0f, &map, 32.0f, &npc, 1);  // bottom 31 > 30
    TEST_ASSERT_EQUAL_FLOAT(4.0f, actor.position.y);
    MoveActorWithBlockers(&actor, 0.0f, 2.0f, &map, 32.0f, &npc, 1);  // flush at 30
    TEST_ASSERT_EQUAL_FLOAT(6.0f, actor.position.y);
}

void test_MoveActorWithBlockers_CanWalkOutOfOverlappedBlocker(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle npc = { 100.0f, 4.0f, 24.0f, 24.0f };
    Actor actor = { .position = { 100.0f, 4.0f }, .width = 24.0f, .height = 24.0f };  // on top of it
    MoveActorWithBlockers(&actor, 3.0f, 0.0f, &map, 32.0f, &npc, 1);
    TEST_ASSERT_EQUAL_FLOAT(103.0f, actor.position.x);
}

void test_MoveActorWithBlockers_NoBlockersMatchesMoveActor(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Actor a = { .position = { 14.0f, 4.0f }, .width = 24.0f, .height = 24.0f };
    Actor b = a;
    MoveActorWithBlockers(&a, 3.0f, 2.0f, &map, 32.0f, NULL, 0);
    MoveActor(&b, 3.0f, 2.0f, &map, 32.0f);
    TEST_ASSERT_EQUAL_FLOAT(b.position.x, a.position.x);
    TEST_ASSERT_EQUAL_FLOAT(b.position.y, a.position.y);
    MoveActorWithBlockers(NULL, 1.0f, 1.0f, &map, 32.0f, NULL, 0);  // must not crash
}

void test_MoveActorWithBlockers_NonFinitePositionHealsNotRestored(void) {
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, TestRoomMapPath()));
    Rectangle npc = { 200.0f, 200.0f, 24.0f, 24.0f };
    Actor actor = { .position = { NAN, 4.0f }, .width = 24.0f, .height = 24.0f };
    MoveActorWithBlockers(&actor, 0.0f, 0.0f, &map, 32.0f, &npc, 1);
    TEST_ASSERT_TRUE(isfinite(actor.position.x));
}

// ==================== Map ENEMIES section ====================

void test_LoadTileMap_ParsesEnemiesSection(void) {
    const char *path = WriteTempMapFile(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n"
                                        "ENEMIES\n2\n0,0,slime\n1,0,slime\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.enemyCount);
    TEST_ASSERT_EQUAL_INT(1, map.enemies[1].tileX);
    TEST_ASSERT_EQUAL_INT(0, map.enemies[1].tileY);
    TEST_ASSERT_EQUAL_INT(ENEMY_SLIME, map.enemies[1].type);
}

void test_LoadTileMap_EnemiesSectionIsOptional(void) {
    const char *path = WriteTempMapFile(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n\n\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));  // trailing blank lines are fine
    TEST_ASSERT_EQUAL_INT(0, map.enemyCount);
    TEST_ASSERT_TRUE(LoadMapText(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\nENEMIES\n0\n\n"));
}

void test_LoadTileMap_RejectsMalformedEnemies(void) {
    const char *bad[] = {
        "ENEMYS\n0\n",                        // misspelled marker
        "junk\n",                             // anything else after ITEMS
        "ENEMIES\n",                          // missing count
        "ENEMIES\n-1\n",                      // negative count
        "ENEMIES\n17\n",                      // over TILEMAP_MAX_ENEMIES
        "ENEMIES\n2\n0,0,slime\n",            // fewer lines than the count
        "ENEMIES\n1\n0,0,dragon\n",           // unknown type
        "ENEMIES\n1\n0,0,Slime\n",            // type names are case-sensitive
        "ENEMIES\n1\n0,0\n",                  // missing type
        "ENEMIES\n1\n0,0,slime,extra\n",      // extra field
        "ENEMIES\n1\n2,0,slime\n",            // x out of bounds (width 2)
        "ENEMIES\n1\n0,1,slime\n",            // y out of bounds (height 1)
        "ENEMIES\n1\n-1,0,slime\n",           // negative coordinate
        "ENEMIES\n0\nmore\n",                 // trailing text after ENEMIES
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n%s", bad[i]);
        TEST_ASSERT_FALSE_MESSAGE(LoadMapText(content), bad[i]);
    }
}

void test_LoadTileMap_FailedEnemiesClearsMap(void) {
    const char *path = WriteTempMapFile(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n"
                                        "ENEMIES\n1\n9,9,slime\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_FALSE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
    TEST_ASSERT_EQUAL_INT(0, map.enemyCount);
}

void test_ShippedMaps_LoadAndSpawnEveryEnemy(void) {
    // Every slime placed in the real rooms must be on a tile it can stand
    // on; SpawnEnemies silently skips any that aren't.
    const char *maps[] = { "maps/room1.map", "maps/room2.map" };
    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), maps[i]);
        TileMap map;
        TEST_ASSERT_TRUE_MESSAGE(LoadTileMap(&map, path), maps[i]);
        TEST_ASSERT_TRUE_MESSAGE(map.enemyCount > 0, maps[i]);
        Enemy enemies[TILEMAP_MAX_ENEMIES];
        TEST_ASSERT_EQUAL_INT_MESSAGE(map.enemyCount,
            SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, 1u), maps[i]);
    }
}

// ==================== Combat ====================

// An open w x h room (all walkable), built in memory.
static void MakeOpenMap(TileMap *map, int w, int h) {
    memset(map, 0, sizeof(*map));
    map->width = w;
    map->height = h;
}

static Actor ActorAtTile(int tx, int ty, Direction facing) {
    return (Actor){ .position = TileSpawnPosition(tx, ty), .width = PLAYER_SIZE,
                    .height = PLAYER_SIZE, .facing = facing };
}

static Enemy SlimeAtTile(int tx, int ty) {
    TileMap map;
    MakeOpenMap(&map, tx + 2, ty + 2);
    map.enemyCount = 1;
    map.enemies[0] = (EnemySpawn){ .tileX = tx, .tileY = ty, .type = ENEMY_SLIME };
    Enemy e;
    TEST_ASSERT_EQUAL_INT(1, SpawnEnemies(&map, &e, 1, 7u));
    return e;
}

void test_InitPlayerCombat_FullHealthNoTimers(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH, pc.health);
    TEST_ASSERT_FALSE(IsAttacking(&pc));
    TEST_ASSERT_FALSE(IsPlayerDefeated(&pc));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pc.invulnTimer);
    InitPlayerCombat(NULL);  // must not crash
}

void test_TryStartAttack_RespectsSwingAndCooldown(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    TEST_ASSERT_TRUE(TryStartAttack(&pc));
    TEST_ASSERT_TRUE(IsAttacking(&pc));
    TEST_ASSERT_FALSE(TryStartAttack(&pc));          // mid-swing

    // The cooldown doesn't start until the swing ends.
    UpdatePlayerCombat(&pc, ATTACK_DURATION + 0.01f);
    TEST_ASSERT_FALSE(IsAttacking(&pc));
    TEST_ASSERT_EQUAL_FLOAT(ATTACK_COOLDOWN, pc.cooldownTimer);
    TEST_ASSERT_FALSE(TryStartAttack(&pc));          // cooling down

    UpdatePlayerCombat(&pc, ATTACK_COOLDOWN + 0.01f);
    TEST_ASSERT_TRUE(TryStartAttack(&pc));
}

void test_TryStartAttack_NotWhenDefeatedOrNull(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    pc.health = 0;
    TEST_ASSERT_FALSE(TryStartAttack(&pc));
    TEST_ASSERT_FALSE(TryStartAttack(NULL));
}

void test_UpdatePlayerCombat_IgnoresBadDeltaTime(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    TryStartAttack(&pc);
    UpdatePlayerCombat(&pc, NAN);
    UpdatePlayerCombat(&pc, INFINITY);
    UpdatePlayerCombat(&pc, -1.0f);
    TEST_ASSERT_EQUAL_FLOAT(ATTACK_DURATION, pc.attackTimer);
    UpdatePlayerCombat(&pc, 1000.0f);  // timers stop at zero, never negative
    UpdatePlayerCombat(&pc, 1000.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pc.attackTimer);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, pc.cooldownTimer);
    UpdatePlayerCombat(NULL, 1.0f);    // must not crash
}

void test_SwordHitbox_ExtendsInFrontOfEachFacing(void) {
    Actor a = { .position = {100.0f, 200.0f}, .width = 24.0f, .height = 24.0f };
    a.facing = DIR_RIGHT;
    Rectangle r = SwordHitbox(&a);
    TEST_ASSERT_EQUAL_FLOAT(124.0f, r.x);
    TEST_ASSERT_EQUAL_FLOAT(SWORD_REACH, r.width);
    TEST_ASSERT_EQUAL_FLOAT(212.0f - SWORD_WIDTH / 2.0f, r.y);
    a.facing = DIR_LEFT;
    r = SwordHitbox(&a);
    TEST_ASSERT_EQUAL_FLOAT(100.0f - SWORD_REACH, r.x);
    a.facing = DIR_UP;
    r = SwordHitbox(&a);
    TEST_ASSERT_EQUAL_FLOAT(200.0f - SWORD_REACH, r.y);
    TEST_ASSERT_EQUAL_FLOAT(SWORD_WIDTH, r.width);
    a.facing = DIR_DOWN;
    r = SwordHitbox(&a);
    TEST_ASSERT_EQUAL_FLOAT(224.0f, r.y);
    TEST_ASSERT_EQUAL_FLOAT(SWORD_REACH, r.height);
    r = SwordHitbox(NULL);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, r.width);
}

void test_KnockbackDirection_SnapsToDominantAxis(void) {
    Rectangle a = {0.0f, 0.0f, 10.0f, 10.0f};
    Rectangle right = {20.0f, 5.0f, 10.0f, 10.0f};
    Rectangle up = {3.0f, -30.0f, 10.0f, 10.0f};
    Rectangle diag = {10.0f, 10.0f, 10.0f, 10.0f};
    Vector2 d = KnockbackDirection(a, right);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, d.x);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.y);
    d = KnockbackDirection(a, up);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.x);
    TEST_ASSERT_EQUAL_FLOAT(-1.0f, d.y);
    d = KnockbackDirection(a, diag);   // tie goes to x
    TEST_ASSERT_EQUAL_FLOAT(1.0f, d.x);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.y);
    d = KnockbackDirection(a, a);      // same center: no push
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.x);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.y);
    Rectangle bad = {NAN, 0.0f, 10.0f, 10.0f};
    d = KnockbackDirection(a, bad);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.x);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, d.y);
}

void test_PlayerCombatMovement_KnockbackThenSwingThenInput(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    float dx, dy;
    PlayerCombatMovement(&pc, 3.0f, 0.0f, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(3.0f, dx);

    TryStartAttack(&pc);
    PlayerCombatMovement(&pc, 3.0f, 0.0f, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dx);  // rooted while swinging
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dy);

    DamagePlayer(&pc, 1, (Vector2){0.0f, -1.0f});
    PlayerCombatMovement(&pc, 3.0f, 0.0f, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dx);  // knockback overrides even a swing
    TEST_ASSERT_EQUAL_FLOAT(-KNOCKBACK_SPEED, dy);

    PlayerCombatMovement(NULL, 1.0f, 2.0f, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, dx);
    TEST_ASSERT_EQUAL_FLOAT(2.0f, dy);
    PlayerCombatMovement(&pc, 1.0f, 2.0f, NULL, &dy);  // must not crash
}

void test_DamagePlayer_InvulnerabilityAndDefeat(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    Vector2 push = {1.0f, 0.0f};
    TEST_ASSERT_TRUE(DamagePlayer(&pc, 1, push));
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH - 1, pc.health);
    TEST_ASSERT_EQUAL_FLOAT(PLAYER_INVULN_TIME, pc.invulnTimer);
    TEST_ASSERT_FALSE(DamagePlayer(&pc, 1, push));   // still invulnerable
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH - 1, pc.health);

    UpdatePlayerCombat(&pc, PLAYER_INVULN_TIME + 0.01f);
    TEST_ASSERT_FALSE(DamagePlayer(&pc, 0, push));   // no zero/negative damage
    TEST_ASSERT_FALSE(DamagePlayer(&pc, -3, push));
    TEST_ASSERT_TRUE(DamagePlayer(&pc, 100, push));  // overkill clamps to 0
    TEST_ASSERT_EQUAL_INT(0, pc.health);
    TEST_ASSERT_TRUE(IsPlayerDefeated(&pc));

    UpdatePlayerCombat(&pc, PLAYER_INVULN_TIME + 0.01f);
    TEST_ASSERT_FALSE(DamagePlayer(&pc, 1, push));   // already defeated
    TEST_ASSERT_FALSE(DamagePlayer(NULL, 1, push));
}

void test_SpawnEnemies_SkipsBadTilesAndCapsCount(void) {
    TileMap map;
    MakeOpenMap(&map, 4, 4);
    map.collision[1][1] = 1;
    map.enemyCount = 3;
    map.enemies[0] = (EnemySpawn){ 0, 0, ENEMY_SLIME };
    map.enemies[1] = (EnemySpawn){ 1, 1, ENEMY_SLIME };  // solid: skipped
    map.enemies[2] = (EnemySpawn){ 3, 3, ENEMY_SLIME };
    Enemy enemies[TILEMAP_MAX_ENEMIES];
    TEST_ASSERT_EQUAL_INT(2, SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, 0u));
    TEST_ASSERT_EQUAL_INT(SLIME_HEALTH, enemies[1].health);
    TEST_ASSERT_EQUAL_FLOAT(TileSpawnPosition(3, 3).x, enemies[1].actor.position.x);
    TEST_ASSERT_NOT_EQUAL(0u, enemies[0].rng);        // seed 0 still works
    TEST_ASSERT_EQUAL_INT(1, SpawnEnemies(&map, enemies, 1, 0u));
    TEST_ASSERT_EQUAL_INT(0, SpawnEnemies(&map, enemies, 0, 0u));
    TEST_ASSERT_EQUAL_INT(0, SpawnEnemies(NULL, enemies, 4, 0u));
}

void test_HitEnemy_HurtWindowAndDefeat(void) {
    Enemy e = SlimeAtTile(1, 1);
    Vector2 push = {1.0f, 0.0f};
    TEST_ASSERT_TRUE(HitEnemy(&e, 1, push));
    TEST_ASSERT_EQUAL_INT(SLIME_HEALTH - 1, e.health);
    TEST_ASSERT_FALSE(HitEnemy(&e, 1, push));        // still hurt
    e.hurtTimer = 0.0f;
    TEST_ASSERT_FALSE(HitEnemy(&e, 0, push));
    TEST_ASSERT_TRUE(HitEnemy(&e, 5, push));
    TEST_ASSERT_EQUAL_INT(0, e.health);
    TEST_ASSERT_FALSE(IsEnemyAlive(&e));
    e.hurtTimer = 0.0f;
    TEST_ASSERT_FALSE(HitEnemy(&e, 1, push));        // already defeated
    TEST_ASSERT_FALSE(HitEnemy(NULL, 1, push));
}

void test_UpdateEnemy_ChasesNearbyPlayerAlongDominantAxis(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    Enemy e = SlimeAtTile(2, 2);
    Actor player = ActorAtTile(5, 3, DIR_DOWN);  // 3 tiles right, 1 down
    float startX = e.actor.position.x;
    float startY = e.actor.position.y;
    UpdateEnemy(&e, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(startX + SLIME_CHASE_SPEED, e.actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(startY, e.actor.position.y);
    TEST_ASSERT_EQUAL_INT(DIR_RIGHT, e.actor.facing);
}

void test_UpdateEnemy_IgnoresDistantPlayerAndStaysInBounds(void) {
    TileMap map;
    MakeOpenMap(&map, 8, 8);
    for (int i = 0; i < 8; ++i) {
        map.collision[0][i] = map.collision[7][i] = 1;
        map.collision[i][0] = map.collision[i][7] = 1;
    }
    Enemy a = SlimeAtTile(3, 3);
    Enemy b = a;
    Actor far = ActorAtTile(200, 200, DIR_DOWN);
    // Wandering is deterministic for a given rng state, and never leaves
    // walkable space however long it runs.
    for (int frame = 0; frame < 3000; ++frame) {
        UpdateEnemy(&a, &far, &map, NULL, 0, 1.0f / 60.0f);
        UpdateEnemy(&b, NULL, &map, NULL, 0, 1.0f / 60.0f);
        Rectangle box = { a.actor.position.x, a.actor.position.y, a.actor.width, a.actor.height };
        TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, box, TILE_SIZE));
    }
    TEST_ASSERT_EQUAL_FLOAT(b.actor.position.x, a.actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(b.actor.position.y, a.actor.position.y);
}

void test_UpdateEnemy_KnockbackThenRecovers(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    Enemy e = SlimeAtTile(5, 5);
    Actor far = ActorAtTile(200, 200, DIR_DOWN);
    HitEnemy(&e, 1, (Vector2){0.0f, 1.0f});
    float startY = e.actor.position.y;
    UpdateEnemy(&e, &far, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(startY + KNOCKBACK_SPEED, e.actor.position.y);
    for (int i = 0; i < 60; ++i) UpdateEnemy(&e, &far, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, e.hurtTimer);
    TEST_ASSERT_TRUE(HitEnemy(&e, 1, (Vector2){0.0f, 1.0f}));  // hittable again
}

void test_UpdateEnemy_DefeatedEnemyDoesNotMove(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    Enemy e = SlimeAtTile(2, 2);
    e.health = 0;
    Actor player = ActorAtTile(3, 2, DIR_DOWN);
    float x = e.actor.position.x;
    UpdateEnemy(&e, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(x, e.actor.position.x);
    UpdateEnemy(NULL, &player, &map, NULL, 0, 1.0f);  // must not crash
}

void test_ResolveSwordHits_OnlyInFrontAndOncePerSwing(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    Actor player = ActorAtTile(5, 5, DIR_RIGHT);
    Enemy enemies[2] = { SlimeAtTile(6, 5), SlimeAtTile(4, 5) };  // in front, behind
    TEST_ASSERT_EQUAL_INT(0, ResolveSwordHits(&pc, &player, enemies, 2));  // not swinging

    TryStartAttack(&pc);
    TEST_ASSERT_EQUAL_INT(1, ResolveSwordHits(&pc, &player, enemies, 2));
    TEST_ASSERT_EQUAL_INT(SLIME_HEALTH - 1, enemies[0].health);
    TEST_ASSERT_EQUAL_INT(SLIME_HEALTH, enemies[1].health);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, enemies[0].knockbackDir.x);  // pushed away

    // Every frame of the same swing overlaps again, but lands only once.
    for (int i = 0; i < 10; ++i) {
        UpdatePlayerCombat(&pc, ATTACK_DURATION / 20.0f);
        TEST_ASSERT_EQUAL_INT(0, ResolveSwordHits(&pc, &player, enemies, 2));
    }
    TEST_ASSERT_EQUAL_INT(0, ResolveSwordHits(NULL, &player, enemies, 2));
}

void test_ResolveContactDamage_HurtsAndPushesAway(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    Actor player = ActorAtTile(5, 5, DIR_DOWN);
    Enemy e = SlimeAtTile(5, 5);
    e.actor.position.x -= 10.0f;  // overlapping, slightly to the left
    TEST_ASSERT_TRUE(ResolveContactDamage(&pc, &player, &e, 1));
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH - SLIME_CONTACT_DAMAGE, pc.health);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, pc.knockbackDir.x);  // away from the slime
    TEST_ASSERT_FALSE(ResolveContactDamage(&pc, &player, &e, 1));  // invulnerable
}

void test_ResolveContactDamage_IgnoresKnockedBackDefeatedAndDistant(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    Actor player = ActorAtTile(5, 5, DIR_DOWN);
    Enemy enemies[3] = { SlimeAtTile(5, 5), SlimeAtTile(5, 5), SlimeAtTile(8, 8) };
    HitEnemy(&enemies[0], 1, (Vector2){1.0f, 0.0f});  // being knocked back
    enemies[1].health = 0;                             // defeated
    TEST_ASSERT_FALSE(ResolveContactDamage(&pc, &player, enemies, 3));
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH, pc.health);
    TEST_ASSERT_FALSE(ResolveContactDamage(NULL, &player, enemies, 3));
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
    RUN_TEST(test_LoadLeaderboard_RejectsUnknownWinner);
    RUN_TEST(test_LoadLeaderboard_SkipsMalformedLine);
    RUN_TEST(test_LoadLeaderboard_SkipsOversizedLine);
    RUN_TEST(test_SaveLeaderboard_EmptyLeaderboard);
    RUN_TEST(test_SaveLeaderboard_FailsGracefullyWhenDirUnwritable);
    RUN_TEST(test_SaveAndLoadLeaderboard_PersistsSorted);
    RUN_TEST(test_SaveAndLoadLeaderboard_PreservesPlayerWinner);
    RUN_TEST(test_LoadLeaderboard_ShortInitialsPadded);
    RUN_TEST(test_SaveAndLoadLeaderboard_FallsBackToCwdWhenHomeUnset);
    RUN_TEST(test_LoadLeaderboard_RejectsMalformedSeconds);
    RUN_TEST(test_LoadLeaderboard_RejectsBadFieldCountsAndInitials);
    RUN_TEST(test_LoadLeaderboard_KeepsFastestWhenFileExceedsMax);
    RUN_TEST(test_LoadLeaderboard_NormalizesInitialsLikeAdd);
    RUN_TEST(test_AddLeaderboardEntry_RejectsUnstorableInitials);
    RUN_TEST(test_SaveLeaderboard_SkipsUnstorableEntries);
    RUN_TEST(test_SaveAndLoadLeaderboard_RoundTripsPaddedInitials);
    RUN_TEST(test_SaveAndLoadLeaderboard_NegativeZeroTimeRoundTrips);

    // Coverage additions (tilemap, dialogue, actor, savegame) and game rules
    RUN_TEST(test_BoxCollidesTileMap_FlushRightOfWallAtLargeCoordsDoesNotCollide);
    RUN_TEST(test_BoxCollidesTileMap_FlushAboveWallAtLargeCoordsDoesNotCollide);
    RUN_TEST(test_BoxCollidesTileMap_OnePixelIntoWallCollides);
    RUN_TEST(test_BoxCollidesTileMap_FlushWithMapEdgeIsInBounds);
    RUN_TEST(test_BoxCollidesTileMap_OutsideMapIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_ZeroSizeBoxChecksItsTile);
    RUN_TEST(test_BoxCollidesTileMap_NegativeSizeIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_InvalidTileSizeIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_NonFiniteSizeIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_OverflowingEdgeIsSolid);
    RUN_TEST(test_BoxCollidesTileMap_NullMapIsSolid);
    RUN_TEST(test_LoadTileMap_AcceptsCrlfLineEndings);
    RUN_TEST(test_LoadTileMap_AcceptsWhitespaceAroundCells);
    RUN_TEST(test_LoadTileMap_RejectsBadHeightLine);
    RUN_TEST(test_LoadTileMap_RejectsZeroAndOversizedHeight);
    RUN_TEST(test_LoadTileMap_RejectsMissingHeightLine);
    RUN_TEST(test_LoadTileMap_RejectsMissingCollisionMarker);
    RUN_TEST(test_LoadTileMap_RejectsTruncatedCollisionSection);
    RUN_TEST(test_LoadTileMap_RejectsNegativeCellValue);
    RUN_TEST(test_LoadTileMap_RejectsTileValueOver255);
    RUN_TEST(test_LoadTileMap_RejectsTrailingGarbageAfterRow);
    RUN_TEST(test_LoadTileMap_RejectsMissingSectionCounts);
    RUN_TEST(test_LoadTileMap_RejectsNonNumericSectionCount);
    RUN_TEST(test_LoadTileMap_RejectsMissingEntryLines);
    RUN_TEST(test_LoadTileMap_RejectsNegativeWarpFields);
    RUN_TEST(test_LoadTileMap_RejectsWarpTriggerYOutOfBounds);
    RUN_TEST(test_LoadTileMap_RejectsNegativeNpcCoordinates);
    RUN_TEST(test_LoadTileMap_RejectsNpcTileYOutOfBounds);
    RUN_TEST(test_LoadTileMap_RejectsNegativeItemFields);
    RUN_TEST(test_LoadTileMap_RejectsItemTileYOutOfBounds);
    RUN_TEST(test_FindWarpAt_FindsLaterEntryAndMissesSameColumn);
    RUN_TEST(test_FindNpcAt_FindsLaterEntryAndMissesSameColumn);
    RUN_TEST(test_FindItemAt_FindsLaterEntryAndMissesSameColumn);
    RUN_TEST(test_LoadDialogue_AcceptsCrlfLineEndings);
    RUN_TEST(test_LoadDialogue_RejectsMissingCountLine);
    RUN_TEST(test_LoadDialogue_RejectsNonNumericCount);
    RUN_TEST(test_LoadDialogue_AcceptsLineOneBelowMaxLength);
    RUN_TEST(test_LoadDialogue_RejectsLineExactlyAtMaxLength);
    RUN_TEST(test_UpdateActorAnimation_PreExistingNonFiniteTimerSelfHeals);
    RUN_TEST(test_LoadSaveGame_EmptyFileMeansNoSave);
    RUN_TEST(test_LoadSaveGame_RejectsNegativeSpawn);
    RUN_TEST(test_LoadSaveGame_RejectsEmptyMapPath);
    RUN_TEST(test_LoadSaveGame_AcceptsCrlfLineEndings);
    RUN_TEST(test_LoadSaveGame_SkipsNegativeItemIdAndEmptyName);
    RUN_TEST(test_LoadSaveGame_CapsItemsAtMax);
    RUN_TEST(test_SaveSaveGame_OverwritesExistingSave);
    RUN_TEST(test_SaveSaveGame_FailsGracefullyWhenDirUnwritable);
    RUN_TEST(test_SaveAndLoadSaveGame_FallsBackToCwdWhenHomeUnset);
    RUN_TEST(test_TileSpawnPosition_CentersPlayerInTile);
    RUN_TEST(test_FacingTileOffset_AllDirections);
    RUN_TEST(test_FacingTileOffset_InvalidDirectionAndNullPointers);
    RUN_TEST(test_ActorCenterTile_UsesBoxCenter);
    RUN_TEST(test_ActorCenterTile_NullArgumentsAreNoOps);
    RUN_TEST(test_ClampCameraTarget_ClampsToMapEdges);
    RUN_TEST(test_ClampCameraTarget_CentersMapSmallerThanScreen);
    RUN_TEST(test_IsValidSpawnTile_WalkableSolidAndOutOfBounds);
    RUN_TEST(test_ResolveSpawnTile_KeepsValidRequest);
    RUN_TEST(test_ResolveSpawnTile_SolidOrOutOfBoundsFallsBackToCenter);
    RUN_TEST(test_ResolveSpawnTile_SolidCenterFallsBackToFirstWalkable);
    RUN_TEST(test_ResolveSpawnTile_AllSolidMapFailsAndLeavesInputs);
    RUN_TEST(test_ResolveSpawnTile_NullArgumentsFail);
    RUN_TEST(test_WarpTriggeredOnEnter_FiresOnlyWhenEnteringTile);
    RUN_TEST(test_SpawnPositionPlayerCanMoveFromAnyResolvedSpawn);

    // FileIO, strict parsing, atomic saves, NPC blocking
    RUN_TEST(test_ParseWholeInt_AcceptsPlainAndPaddedValues);
    RUN_TEST(test_ParseWholeInt_RejectsMalformedAndOverflow);
    RUN_TEST(test_ParseNonNegativeFloat_AcceptsDecimals);
    RUN_TEST(test_ParseNonNegativeFloat_RejectsEverythingElse);
    RUN_TEST(test_ParseKeyedInt_RequiresKeywordSeparatorAndWholeValue);
    RUN_TEST(test_SplitFields_ExactCountOnly);
    RUN_TEST(test_CopyBoundedString_RejectsEmptyAndOversized);
    RUN_TEST(test_ReadLine_OverlongLineIsReportedAndSkippedWhole);
    RUN_TEST(test_ReadLine_LineExactlyFillingBufferFits);
    RUN_TEST(test_ReadLine_InvalidArgumentsReturnEof);
    RUN_TEST(test_GetDataFilePath_UsesHomeOrCwd);
    RUN_TEST(test_AtomicWrite_ReplacesFileAndRemovesTemp);
    RUN_TEST(test_AtomicWrite_FailedCommitRemovesTempAndKeepsTarget);
    RUN_TEST(test_AtomicWrite_InvalidArguments);
    RUN_TEST(test_LoadTileMap_RejectsHeaderTrailingGarbageAndMissingSpace);
    RUN_TEST(test_LoadTileMap_RejectsCountTrailingGarbage);
    RUN_TEST(test_LoadTileMap_RejectsPlusSignedCell);
    RUN_TEST(test_LoadTileMap_RejectsOverlongRowWithoutMisreadingRemainder);
    RUN_TEST(test_LoadTileMap_RejectsIntegerOverflowInEntries);
    RUN_TEST(test_LoadTileMap_RejectsExtraOrMissingFields);
    RUN_TEST(test_LoadTileMap_ItemNameLengthLimitIsExact);
    RUN_TEST(test_LoadTileMap_RejectsOversizedPaths);
    RUN_TEST(test_LoadTileMap_RejectsSemicolonInSavedStrings);
    RUN_TEST(test_LoadDialogue_RejectsCountTrailingGarbage);
    RUN_TEST(test_LoadDialogue_RejectsLineLongerThanReadBuffer);
    RUN_TEST(test_LoadSaveGame_RejectsMalformedFirstLineFields);
    RUN_TEST(test_LoadSaveGame_RejectsOversizedMapPath);
    RUN_TEST(test_LoadSaveGame_SkipsOversizedOrExtraFieldItems);
    RUN_TEST(test_LoadSaveGame_OverlongItemLineIsNotSplitIntoAnItem);
    RUN_TEST(test_LoadSaveGame_RejectsEmbeddedCarriageReturns);
    RUN_TEST(test_AddSaveGameItem_RejectsUnstorableNamesAndIds);
    RUN_TEST(test_SaveSaveGame_RefusesUnstorableMapPathKeepingOldSave);
    RUN_TEST(test_SaveSaveGame_SkipsUnstorableItemsAndLeavesNoTempFile);
    RUN_TEST(test_SaveSaveGame_RefusesCorruptItemCount);
    RUN_TEST(test_BoxesOverlap_InteriorOnly);
    RUN_TEST(test_MoveActorWithBlockers_BlockedAxisOnlyAndSlides);
    RUN_TEST(test_MoveActorWithBlockers_BlocksVerticalMove);
    RUN_TEST(test_MoveActorWithBlockers_CanWalkOutOfOverlappedBlocker);
    RUN_TEST(test_MoveActorWithBlockers_NoBlockersMatchesMoveActor);
    RUN_TEST(test_MoveActorWithBlockers_NonFinitePositionHealsNotRestored);

    RUN_TEST(test_LoadTileMap_ParsesEnemiesSection);
    RUN_TEST(test_LoadTileMap_EnemiesSectionIsOptional);
    RUN_TEST(test_LoadTileMap_RejectsMalformedEnemies);
    RUN_TEST(test_LoadTileMap_FailedEnemiesClearsMap);
    RUN_TEST(test_ShippedMaps_LoadAndSpawnEveryEnemy);
    RUN_TEST(test_InitPlayerCombat_FullHealthNoTimers);
    RUN_TEST(test_TryStartAttack_RespectsSwingAndCooldown);
    RUN_TEST(test_TryStartAttack_NotWhenDefeatedOrNull);
    RUN_TEST(test_UpdatePlayerCombat_IgnoresBadDeltaTime);
    RUN_TEST(test_SwordHitbox_ExtendsInFrontOfEachFacing);
    RUN_TEST(test_KnockbackDirection_SnapsToDominantAxis);
    RUN_TEST(test_PlayerCombatMovement_KnockbackThenSwingThenInput);
    RUN_TEST(test_DamagePlayer_InvulnerabilityAndDefeat);
    RUN_TEST(test_SpawnEnemies_SkipsBadTilesAndCapsCount);
    RUN_TEST(test_HitEnemy_HurtWindowAndDefeat);
    RUN_TEST(test_UpdateEnemy_ChasesNearbyPlayerAlongDominantAxis);
    RUN_TEST(test_UpdateEnemy_IgnoresDistantPlayerAndStaysInBounds);
    RUN_TEST(test_UpdateEnemy_KnockbackThenRecovers);
    RUN_TEST(test_UpdateEnemy_DefeatedEnemyDoesNotMove);
    RUN_TEST(test_ResolveSwordHits_OnlyInFrontAndOncePerSwing);
    RUN_TEST(test_ResolveContactDamage_HurtsAndPushesAway);
    RUN_TEST(test_ResolveContactDamage_IgnoresKnockedBackDefeatedAndDistant);
    return UNITY_END();
}
