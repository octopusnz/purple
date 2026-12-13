/* =========================================================================
    Purple
    https://github.com/octopusnz/purple
    Copyright (c) 2026 Jacob Doherty
    SPDX-License-Identifier: MIT
    File: test.c
    Description: Unit tests for actor, combat, dialogue, economy, resource,
                 savegame, and tilemap modules
========================================================================= */

#define _DEFAULT_SOURCE
#define _XOPEN_SOURCE 700
#include "unity/unity.h"
#include <raylib/raylib.h>
#include "../actor.h"
#include "../combat.h"
#include "../dialogue.h"
#include "../economy.h"
#include "../fileio.h"
#include "../game.h"
#include "../npc.h"
#include "../particles.h"
#include "../weather.h"
#include "../daynight.h"
#include "../resource.h"
#include "../savegame.h"
#include "../tilemap.h"
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>  // _mkdir, _rmdir, _chdir, _getcwd
#include <io.h>      // _findfirst, _chmod
#include <process.h> // _getpid
#else
#include <ftw.h>
#include <unistd.h>
#endif

/* MemorySanitizer (tools/msan.sh) can't see writes made by code it didn't
 * instrument, such as raylib, so it would report reading their results as
 * uninitialised. TEST_MSAN_UNPOISON marks such a result initialised; it
 * does nothing in every other build.
 */
#if defined(__has_feature)
#if __has_feature(memory_sanitizer)
#include <sanitizer/msan_interface.h>
#define TEST_MSAN_UNPOISON(p, n) __msan_unpoison((p), (n))
#endif
#endif
#ifndef TEST_MSAN_UNPOISON
#define TEST_MSAN_UNPOISON(p, n) ((void)(p), (void)(n))
#endif

/* Fail the build immediately if the raylib header version is below 6.
 * This catches a header/library mismatch (e.g. old libraylib.a installed)
 * at compile time rather than producing mysterious runtime behaviour.
 */
#if RAYLIB_VERSION_MAJOR < 6
#error "raylib >= 6.0 required. Update libraylib.a and the raylib headers."
#endif

// Forward declarations
const char* find_resource_directory(void);

// ---- Portability (POSIX / Windows) ----
// The few OS calls the tests make, behind one name each. windows.h isn't
// used: its names (Rectangle, DrawText, CloseWindow...) clash with raylib's.
// Temp directories live under %TEMP% on Windows, which is far longer than
// /tmp, so path buffers are sized for that.
#define TEST_DIR_SIZE    256   // a temp directory
#define TEST_SUBDIR_SIZE 288   // a directory inside one (+ "/.purple" etc.)
#define TEST_PATH_SIZE   384   // a file inside either

static int TestSetEnv(const char *name, const char *value) {
#ifdef _WIN32
    return _putenv_s(name, value);  // note: an empty value unsets it
#else
    return setenv(name, value, 1);
#endif
}

static int TestUnsetEnv(const char *name) {
#ifdef _WIN32
    return _putenv_s(name, "");
#else
    return unsetenv(name);
#endif
}

static int TestMkdir(const char *path) {
#ifdef _WIN32
    return _mkdir(path);
#else
    return mkdir(path, 0700);
#endif
}

static int TestChdir(const char *path) {
#ifdef _WIN32
    return _chdir(path);
#else
    return chdir(path);
#endif
}

static char *TestGetCwd(char *buf, size_t size) {
#ifdef _WIN32
    return _getcwd(buf, (int)size);
#else
    return getcwd(buf, size);
#endif
}

// Best-effort recursive delete. A test may leave a directory read-only
// (permission-failure tests restore it themselves, but only if they reach
// that line), so permissions are reset before removing.
#ifdef _WIN32
static void TestRemoveTree(const char *path) {
    char pattern[TEST_PATH_SIZE];
    snprintf(pattern, sizeof(pattern), "%s/*", path);
    struct _finddata_t entry;
    intptr_t handle = _findfirst(pattern, &entry);
    if (handle != -1) {
        do {
            if (strcmp(entry.name, ".") == 0 || strcmp(entry.name, "..") == 0) continue;
            char child[TEST_PATH_SIZE];
            snprintf(child, sizeof(child), "%s/%s", path, entry.name);
            if (entry.attrib & _A_SUBDIR) {
                TestRemoveTree(child);
            } else {
                (void)_chmod(child, _S_IREAD | _S_IWRITE);
                (void)remove(child);
            }
        } while (_findnext(handle, &entry) == 0);
        _findclose(handle);
    }
    (void)_rmdir(path);
}
#else
static int RemoveTreeEntry(const char *path, const struct stat *sb, int flag, struct FTW *ftwbuf) {
    (void)sb; (void)flag; (void)ftwbuf;
    chmod(path, 0700);
    remove(path);
    return 0;
}

static void TestRemoveTree(const char *path) {
    nftw(path, RemoveTreeEntry, 8, FTW_DEPTH | FTW_PHYS);
}
#endif

// ---- Per-test environment isolation ----
// setUp snapshots HOME and the working directory into owned buffers (never
// holding a getenv() pointer across setenv(), which POSIX doesn't guarantee
// stays valid -- CERT ENV34-C), and tearDown restores both. Because Unity
// runs tearDown even after a failed assertion longjmps out of a test, a
// failing test can no longer leak its temp HOME/cwd into every later test.
// Temp directories made via MakeTempDir are removed in tearDown too, so test
// runs no longer accumulate temp directories.
//
// On Windows the data directory prefers %APPDATA% over HOME, so setUp also
// clears APPDATA (restored in tearDown): the tests then steer the data
// directory through HOME on every platform.
#define MAX_TRACKED_TEMP_DIRS 16
static char g_savedHome[512];
static int  g_hadHome;
static char g_savedCwd[1024];
static int  g_hadCwd;
static char g_tempDirs[MAX_TRACKED_TEMP_DIRS][TEST_DIR_SIZE];
static int  g_tempDirCount;
#ifdef _WIN32
static char g_savedAppData[512];
static int  g_hadAppData;
#endif

// Creates a fresh, uniquely named directory "<temp root>/<prefix>..." in
// buf, records it for removal in tearDown, and returns buf (NULL on
// failure). The temp root is /tmp, or %TEMP% on Windows.
static char *MakeTempDir(char *buf, size_t size, const char *prefix) {
#ifdef _WIN32
    // No mkdtemp on Windows (and _mktemp allows only 26 names per
    // template), so pick names from the pid and a counter until one is new.
    static unsigned counter;
    const char *root = getenv("TEMP");
    if (!root || root[0] == '\0') root = getenv("TMP");
    if (!root || root[0] == '\0') root = ".";
    char *dir = NULL;
    for (int attempt = 0; attempt < 100 && !dir; ++attempt) {
        int n = snprintf(buf, size, "%s/%s%d_%u", root, prefix, _getpid(), counter++);
        if (n < 0 || (size_t)n >= size) return NULL;
        if (_mkdir(buf) == 0) dir = buf;
    }
#else
    int n = snprintf(buf, size, "/tmp/%sXXXXXX", prefix);
    if (n < 0 || (size_t)n >= size) return NULL;
    char *dir = mkdtemp(buf);
#endif
    if (dir && g_tempDirCount < MAX_TRACKED_TEMP_DIRS) {
        snprintf(g_tempDirs[g_tempDirCount++], sizeof(g_tempDirs[0]), "%s", dir);
    }
    return dir;
}

void setUp(void) {
    const char *home = getenv("HOME");
    g_hadHome = (home != NULL);
    if (g_hadHome) snprintf(g_savedHome, sizeof(g_savedHome), "%s", home);
    g_hadCwd = (TestGetCwd(g_savedCwd, sizeof(g_savedCwd)) != NULL);
    g_tempDirCount = 0;
#ifdef _WIN32
    const char *appData = getenv("APPDATA");
    g_hadAppData = (appData != NULL);
    if (g_hadAppData) snprintf(g_savedAppData, sizeof(g_savedAppData), "%s", appData);
    TestUnsetEnv("APPDATA");
#endif
}

void tearDown(void) {
    if (g_hadHome) TestSetEnv("HOME", g_savedHome);
    else TestUnsetEnv("HOME");
#ifdef _WIN32
    if (g_hadAppData) TestSetEnv("APPDATA", g_savedAppData);
    else TestUnsetEnv("APPDATA");
#endif
    if (g_hadCwd) (void)TestChdir(g_savedCwd);
    for (int i = 0; i < g_tempDirCount; ++i) {
        TestRemoveTree(g_tempDirs[i]);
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
    TEST_ASSERT_NOT_NULL(TestGetCwd(origCwd, sizeof(origCwd)));

    char tempDir[TEST_DIR_SIZE];
    if (!MakeTempDir(tempDir, sizeof(tempDir), "purpletest")) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }

    char level1[TEST_SUBDIR_SIZE], level2[TEST_SUBDIR_SIZE], level3[TEST_SUBDIR_SIZE];
    snprintf(level1, sizeof(level1), "%s/a", tempDir);
    snprintf(level2, sizeof(level2), "%s/a/b", tempDir);
    snprintf(level3, sizeof(level3), "%s/a/b/c", tempDir);
    if (TestMkdir(level1) != 0 || TestMkdir(level2) != 0 || TestMkdir(level3) != 0) {
        TEST_IGNORE_MESSAGE("Failed to create nested temp directories");
    }

    TEST_ASSERT_EQUAL_INT(0, TestChdir(level3));
    ResetResourceDirectoryCacheForTesting();
    const char *dir = FindResourceDirectory();
    int fallbackCorrect = (dir != NULL && strcmp(dir, "./resources") == 0);

    // Reset again and return to the real cwd so the next real call re-scans
    // for the genuine resources/ directory instead of reusing this fake one.
    ResetResourceDirectoryCacheForTesting();
    TEST_ASSERT_EQUAL_INT(0, TestChdir(origCwd));

    TEST_ASSERT_TRUE(fallbackCorrect);
}

void test_FindResourceDirectory_IsValid(void) {
    const char *dir = FindResourceDirectory();
    TEST_ASSERT_TRUE(directory_exists(dir));
}

void test_FindResourceFile_ReturnsNonNull(void) {
    const char *path = FindResourceFile("kenney/kenpixel.ttf");
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_TRUE(strstr(path, "kenpixel") != NULL);
}

void test_FindResourceFile_NullSubpathDoesNotCrash(void) {
    /* Before the fix, FindResourceFile(NULL) passed NULL to snprintf's %s,
     * which is undefined behaviour in C99.  The fix adds an early-return guard.
     * This test verifies the function returns non-NULL without crashing.
     */
    const char *path = FindResourceFile(NULL);
    TEST_ASSERT_NOT_NULL(path);
}

void test_FindResourceFile_OverlongPathIsEmptyNotTruncated(void) {
    // A subpath that can't fit the 512-byte path buffer must not come back
    // cut short (which could name a different file): it comes back "".
    char longSubpath[600];
    memset(longSubpath, 'a', sizeof(longSubpath) - 1);
    longSubpath[sizeof(longSubpath) - 1] = '\0';
    TEST_ASSERT_EQUAL_STRING("", FindResourceFile(longSubpath));

    // One that fits comes back whole.
    char expected[512];
    snprintf(expected, sizeof(expected), "%s/maps/town.map", FindResourceDirectory());
    TEST_ASSERT_EQUAL_STRING(expected, FindResourceFile("maps/town.map"));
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
    TEST_ASSERT_TRUE(LOG_WARNING > LOG_INFO);
}

void test_FontFile_ExistsAndValid(void) {
    const char *resourceDir = find_resource_directory();
    char fontPath[512];
    snprintf(fontPath, sizeof(fontPath), "%s/kenney/kenpixel.ttf", resourceDir);
    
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
    static char path[TEST_PATH_SIZE];
    char tempDir[TEST_DIR_SIZE];
    if (!MakeTempDir(tempDir, sizeof(tempDir), "purpletilemap")) return NULL;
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
    TEST_ASSERT_EQUAL_UINT16(0, map.tiles[0][0]);
    TEST_ASSERT_EQUAL_UINT16(2, map.tiles[3][4]);
    TEST_ASSERT_EQUAL_UINT8(0, map.collision[0][0]);
    TEST_ASSERT_EQUAL_UINT8(1, map.collision[1][1]);
}

void test_LoadTileMapFromStream_NullArgs(void) {
    TileMap map;
    map.width = 99;  // must be cleared even on failure
    TEST_ASSERT_EQUAL_INT(0, LoadTileMapFromStream(&map, NULL));
    TEST_ASSERT_EQUAL_INT(0, map.width);
    TEST_ASSERT_EQUAL_INT(0, map.height);

    FILE *fp = fopen(TestRoomMapPath(), "r");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, LoadTileMapFromStream(NULL, fp));
    fclose(fp);
}

// LoadTileMap is a wrapper around the stream parser, so parsing an open
// stream must give exactly the same map, byte for byte (both start from a
// zeroed map, so padding compares equal too).
void test_LoadTileMapFromStream_MatchesLoadTileMap(void) {
    const char *maps[] = { "test_room.map", "town.map", "old_wood.map" };
    for (size_t i = 0; i < sizeof(maps) / sizeof(maps[0]); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/maps/%s", find_resource_directory(), maps[i]);
        static TileMap fromPath, fromStream;
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, LoadTileMap(&fromPath, path), maps[i]);
        FILE *fp = fopen(path, "r");
        TEST_ASSERT_NOT_NULL(fp);
        int ok = LoadTileMapFromStream(&fromStream, fp);
        fclose(fp);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, ok, maps[i]);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&fromPath, &fromStream, sizeof(TileMap), maps[i]);
    }
}

// The caller owns the stream: the parser must not close it, on failure or
// on success.
void test_LoadTileMapFromStream_LeavesStreamOpen(void) {
    const char *path = WriteTempMapFile("NOTWIDTH 10\nHEIGHT 8\nTILES\n");
    TEST_ASSERT_NOT_NULL(path);
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(0, LoadTileMapFromStream(&map, fp));
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, 0, SEEK_SET));  // still usable
    TEST_ASSERT_EQUAL_INT('N', fgetc(fp));
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));

    fp = fopen(TestRoomMapPath(), "r");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(1, LoadTileMapFromStream(&map, fp));
    TEST_ASSERT_EQUAL_INT(EOF, fgetc(fp));  // read to the end, still open
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));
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
        "WIDTH 2\nHEIGHT 1\nTILES\n0,0\nCOLLISION\n0,0\nWARPS\n0\nNPCS\n25\n");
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
    static char path[TEST_PATH_SIZE];
    char tempDir[TEST_DIR_SIZE];
    if (!MakeTempDir(tempDir, sizeof(tempDir), "purpledialogue")) return NULL;
    snprintf(path, sizeof(path), "%s/test.txt", tempDir);
    FILE *fp = fopen(path, "w");
    if (!fp) return NULL;
    fputs(content, fp);
    fclose(fp);
    return path;
}

// Load a script with LoadDialogueSet and copy out its first conversation
// (zeroed when the script is rejected), for the tests of the block format.
static int LoadFirstConversation(Dialogue *out, const char *path) {
    static DialogueSet set;
    int ok = LoadDialogueSet(&set, path);
    *out = set.conversations[0];
    return ok;
}

// The stream parsers behind LoadDialogueSet and LoadChatter: NULL
// arguments fail and still zero what they were given.
void test_LoadDialogueStreams_NullArgs(void) {
    static DialogueSet set;
    static Chatter chatter;
    set.conversationCount = 5;
    chatter.lineCount[CHATTER_ANY] = 3;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSetFromStream(&set, NULL));
    TEST_ASSERT_EQUAL_INT(0, set.conversationCount);
    TEST_ASSERT_EQUAL_INT(0, LoadChatterFromStream(&chatter, NULL));
    TEST_ASSERT_EQUAL_INT(0, chatter.lineCount[CHATTER_ANY]);

    const char *path = WriteTempDialogueFile("LINES\n1\nHi.\n");
    TEST_ASSERT_NOT_NULL(path);
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSetFromStream(NULL, fp));
    TEST_ASSERT_EQUAL_INT(0, LoadChatterFromStream(NULL, fp));
    fclose(fp);
}

// LoadDialogueSet and LoadChatter wrap the stream parsers, so parsing an
// open stream must give exactly the same result, byte for byte, for the
// game's own scripts (conversations and every chatter mood).
void test_LoadDialogueStreams_MatchPathLoaders(void) {
    const char *scripts[] = { "baker.txt", "beekeeper.txt", "fern.txt",
                              "traveller.txt", "sign_welcome.txt" };
    for (size_t i = 0; i < sizeof(scripts) / sizeof(scripts[0]); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/dialogue/%s", find_resource_directory(), scripts[i]);
        static DialogueSet setFromPath, setFromStream;
        static Chatter chatterFromPath, chatterFromStream;
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, LoadDialogueSet(&setFromPath, path), scripts[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, LoadChatter(&chatterFromPath, path), scripts[i]);

        FILE *fp = fopen(path, "r");
        TEST_ASSERT_NOT_NULL(fp);
        int setOk = LoadDialogueSetFromStream(&setFromStream, fp);
        rewind(fp);
        int chatterOk = LoadChatterFromStream(&chatterFromStream, fp);
        fclose(fp);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, setOk, scripts[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, chatterOk, scripts[i]);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&setFromPath, &setFromStream, sizeof(DialogueSet), scripts[i]);
        TEST_ASSERT_EQUAL_MEMORY_MESSAGE(&chatterFromPath, &chatterFromStream, sizeof(Chatter), scripts[i]);
    }
}

// The caller owns the stream: the parsers must not close it, on failure or
// on success.
void test_LoadDialogueStreams_LeaveStreamOpen(void) {
    static DialogueSet set;
    static Chatter chatter;
    const char *path = WriteTempDialogueFile("NOTLINES\n1\nHi.\n");
    TEST_ASSERT_NOT_NULL(path);
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSetFromStream(&set, fp));
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, 0, SEEK_SET));  // still usable
    TEST_ASSERT_EQUAL_INT('N', fgetc(fp));
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));

    path = WriteTempDialogueFile("LINES\n1\nHi.\nCHATTER\n1\nLovely day.\n");
    TEST_ASSERT_NOT_NULL(path);
    fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    TEST_ASSERT_EQUAL_INT(1, LoadChatterFromStream(&chatter, fp));
    TEST_ASSERT_EQUAL_INT(1, chatter.lineCount[CHATTER_ANY]);
    TEST_ASSERT_EQUAL_INT(EOF, fgetc(fp));  // read to the end, still open
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));
}

void test_LoadDialogueSet_ParsesValidScript(void) {
    const char *path = WriteTempDialogueFile("LINES\n2\nHello there!\nGoodbye now.\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadFirstConversation(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(2, dialogue.lineCount);
    TEST_ASSERT_EQUAL_STRING("Hello there!", dialogue.lines[0]);
    TEST_ASSERT_EQUAL_STRING("Goodbye now.", dialogue.lines[1]);
}

void test_LoadDialogueSet_RejectsMissingLinesMarker(void) {
    const char *path = WriteTempDialogueFile("NOTLINES\n1\nHi\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

void test_LoadDialogueSet_RejectsNegativeCount(void) {
    const char *path = WriteTempDialogueFile("LINES\n-1\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_RejectsCountOverMax(void) {
    const char *path = WriteTempDialogueFile("LINES\n17\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_RejectsTruncatedFile(void) {
    const char *path = WriteTempDialogueFile("LINES\n3\nOnly one line\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_RejectsOversizedLine(void) {
    char content[400] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'A', sizeof(content) - prefixLen - 2);
    content[sizeof(content) - 2] = '\n';
    content[sizeof(content) - 1] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_ZeroLinesIsValid(void) {
    const char *path = WriteTempDialogueFile("LINES\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadFirstConversation(&dialogue, path));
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

// Point HOME at a fresh temp directory and write content as its save
// file. Returns the save file's path (static), or NULL on failure.
static const char *WriteTempSaveFile(const char *content) {
    static char savePath[TEST_PATH_SIZE];
    char tempHome[TEST_DIR_SIZE];
    if (!MakeTempDir(tempHome, sizeof(tempHome), "purpletest")) return NULL;
    TestSetEnv("HOME", tempHome);  // restored by tearDown
    char purpleDir[TEST_SUBDIR_SIZE];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    TestMkdir(purpleDir);
    snprintf(savePath, sizeof(savePath), "%s/save.txt", purpleDir);
    FILE *fp = fopen(savePath, "w");
    if (!fp) return NULL;
    fputs(content, fp);
    fclose(fp);
    return savePath;
}

void test_LoadSaveGameFromStream_NullArgs(void) {
    LoadSaveGameFromStream(NULL, NULL);  // must not crash
    SaveGame save;
    memset(&save, 0x5A, sizeof(save));  // must be cleared even on failure
    LoadSaveGameFromStream(&save, NULL);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
    TEST_ASSERT_EQUAL_INT(0, save.gold);
}

// LoadSaveGame wraps the stream parser, so parsing the save file from an
// open stream must give exactly the same save, byte for byte -- including
// the skipped lines and the unused tail of each item name.
void test_LoadSaveGameFromStream_MatchesLoadSaveGame(void) {
    const char *path = WriteTempSaveFile("maps/town.map;12;9;250;3\n"
                                         "1;Rusty Key\n"
                                         "not a valid item line\n"
                                         "-4;Negative\n"
                                         "7;Old Coin\n"
                                         "9;\n");
    if (!path) TEST_IGNORE_MESSAGE("Failed to write a temp save file");
    SaveGame fromPath, fromStream;
    memset(&fromPath, 0x5A, sizeof(fromPath));
    memset(&fromStream, 0xA5, sizeof(fromStream));
    LoadSaveGame(&fromPath);
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    LoadSaveGameFromStream(&fromStream, fp);
    fclose(fp);
    TEST_ASSERT_EQUAL_STRING("maps/town.map", fromStream.mapPath);
    TEST_ASSERT_EQUAL_INT(250, fromStream.gold);
    TEST_ASSERT_EQUAL_INT(2, fromStream.itemCount);
    TEST_ASSERT_EQUAL_MEMORY(&fromPath, &fromStream, sizeof(SaveGame));
}

// The caller owns the stream: the parser must not close it, on failure or
// on success.
void test_LoadSaveGameFromStream_LeavesStreamOpen(void) {
    const char *path = WriteTempSaveFile("no semicolons here\n");
    if (!path) TEST_IGNORE_MESSAGE("Failed to write a temp save file");
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    SaveGame save;
    LoadSaveGameFromStream(&save, fp);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, fseek(fp, 0, SEEK_SET));  // still usable
    TEST_ASSERT_EQUAL_INT('n', fgetc(fp));
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));

    path = WriteTempSaveFile("maps/town.map;1;2\n3;Lamp\n");
    if (!path) TEST_IGNORE_MESSAGE("Failed to write a temp save file");
    fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    LoadSaveGameFromStream(&save, fp);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_INT(EOF, fgetc(fp));  // read to the end, still open
    TEST_ASSERT_EQUAL_INT(0, fclose(fp));
}

void test_LoadSaveGame_NoFileReturnsEmpty(void) {
    char tempHome[TEST_DIR_SIZE];
    if (!MakeTempDir(tempHome, sizeof(tempHome), "purpletest")) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    TestSetEnv("HOME", tempHome);  // restored by tearDown

    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);

}

void test_SaveAndLoadSaveGame_RoundTrips(void) {
    char tempHome[TEST_DIR_SIZE];
    if (!MakeTempDir(tempHome, sizeof(tempHome), "purpletest")) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    TestSetEnv("HOME", tempHome);  // restored by tearDown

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
    char tempHome[TEST_DIR_SIZE];
    if (!MakeTempDir(tempHome, sizeof(tempHome), "purpletest")) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    TestSetEnv("HOME", tempHome);  // restored by tearDown

    char purpleDir[TEST_SUBDIR_SIZE];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    TestMkdir(purpleDir);
    char savePath[TEST_PATH_SIZE];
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
    char tempHome[TEST_DIR_SIZE];
    if (!MakeTempDir(tempHome, sizeof(tempHome), "purpletest")) {
        TEST_IGNORE_MESSAGE("Failed to create temp directory");
    }
    TestSetEnv("HOME", tempHome);  // restored by tearDown

    char purpleDir[TEST_SUBDIR_SIZE];
    snprintf(purpleDir, sizeof(purpleDir), "%s/.purple", tempHome);
    TestMkdir(purpleDir);
    char savePath[TEST_PATH_SIZE];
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
    TEST_ASSERT_EQUAL_UINT16(3, map.tiles[0][1]);
    TEST_ASSERT_EQUAL_UINT8(1, map.collision[0][1]);
}

void test_LoadTileMap_AcceptsWhitespaceAroundCells(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 1\nTILES\n 1 ,\t2 , 3\t\nCOLLISION\n0,0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_UINT16(1, map.tiles[0][0]);
    TEST_ASSERT_EQUAL_UINT16(3, map.tiles[0][2]);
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

void test_FindItemAt_FindsLaterEntryAndMissesSameColumn(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadMultiEntryMap(&map));
    const Item *item = FindItemAt(&map, 3, 2);
    TEST_ASSERT_NOT_NULL(item);
    TEST_ASSERT_EQUAL_INT(2, item->itemId);
    TEST_ASSERT_NULL(FindItemAt(&map, 3, 1));
}

// ---- Dialogue ----

void test_LoadDialogueSet_AcceptsCrlfLineEndings(void) {
    const char *path = WriteTempDialogueFile("LINES\r\n2\r\nHello\r\nBye\r\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadFirstConversation(&dialogue, path));
    TEST_ASSERT_EQUAL_STRING("Hello", dialogue.lines[0]);
    TEST_ASSERT_EQUAL_STRING("Bye", dialogue.lines[1]);
}

void test_LoadDialogueSet_RejectsMissingCountLine(void) {
    const char *path = WriteTempDialogueFile("LINES\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_RejectsNonNumericCount(void) {
    const char *path = WriteTempDialogueFile("LINES\nthree\nA\nB\nC\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_AcceptsLineOneBelowMaxLength(void) {
    char content[DIALOGUE_MAX_LINE_LEN + 16] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'B', DIALOGUE_MAX_LINE_LEN - 1);
    content[prefixLen + DIALOGUE_MAX_LINE_LEN - 1] = '\n';
    content[prefixLen + DIALOGUE_MAX_LINE_LEN] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(1, LoadFirstConversation(&dialogue, path));
    TEST_ASSERT_EQUAL_size_t(DIALOGUE_MAX_LINE_LEN - 1, strlen(dialogue.lines[0]));
}

void test_LoadDialogueSet_RejectsLineExactlyAtMaxLength(void) {
    char content[DIALOGUE_MAX_LINE_LEN + 16] = "LINES\n1\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'B', DIALOGUE_MAX_LINE_LEN);
    content[prefixLen + DIALOGUE_MAX_LINE_LEN] = '\n';
    content[prefixLen + DIALOGUE_MAX_LINE_LEN + 1] = '\0';
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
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

// ---- SaveGame ----

// Point HOME at a fresh temp dir (restored by tearDown) and, if content is
// non-NULL, write it as that HOME's save file. Returns 0 on setup failure.
static int SetUpSaveHome(char *tempHome, size_t size, const char *content) {
    if (!MakeTempDir(tempHome, size, "purpletest")) return 0;
    TestSetEnv("HOME", tempHome);
    if (!content) return 1;
    char path[TEST_PATH_SIZE];
    snprintf(path, sizeof(path), "%s/.purple", tempHome);
    TestMkdir(path);
    snprintf(path, sizeof(path), "%s/.purple/save.txt", tempHome);
    FILE *fp = fopen(path, "w");
    if (!fp) return 0;
    fputs(content, fp);
    fclose(fp);
    return 1;
}

void test_LoadSaveGame_EmptyFileMeansNoSave(void) {
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), ""));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
}

void test_LoadSaveGame_RejectsNegativeSpawn(void) {
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), ";3;4\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("", save.mapPath);
}

void test_LoadSaveGame_AcceptsCrlfLineEndings(void) {
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/room2.map;3;4\r\n5;Gem\r\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/room2.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(4, save.spawnTileY);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
    TEST_ASSERT_EQUAL_STRING("Gem", save.items[0].name);
}

void test_LoadSaveGame_SkipsNegativeItemIdAndEmptyName(void) {
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS, save.itemCount);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_ITEMS - 1, save.items[SAVEGAME_MAX_ITEMS - 1].itemId);
}

void test_SaveSaveGame_OverwritesExistingSave(void) {
    char home[TEST_DIR_SIZE];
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
#ifdef _WIN32
    // Windows ignores the read-only attribute on directories, so chmod
    // can't make one unwritable (that would take an ACL).
    TEST_IGNORE_MESSAGE("Windows can't make a directory unwritable with chmod");
#else
    if (geteuid() == 0) {
        TEST_IGNORE_MESSAGE("Cannot test permission failure as root");
    }
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), NULL));
    TEST_ASSERT_EQUAL_INT(0, chmod(home, 0500));

    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/room1.map");
    SaveSaveGame(&save);  // must not crash

    char savePath[TEST_PATH_SIZE];
    snprintf(savePath, sizeof(savePath), "%s/.purple/save.txt", home);
    int written = file_exists(savePath);
    chmod(home, 0700);
    TEST_ASSERT_FALSE(written);
#endif
}

void test_SaveAndLoadSaveGame_FallsBackToCwdWhenHomeUnset(void) {
    char dir[TEST_DIR_SIZE];
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir, sizeof(dir), "purpletest"));
    TEST_ASSERT_EQUAL_INT(0, TestChdir(dir));  // restored by tearDown
    TestUnsetEnv("HOME");                      // restored by tearDown

    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/room2.map");
    save.spawnTileX = 7;
    SaveSaveGame(&save);

    char cwdSave[TEST_PATH_SIZE];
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
    TestSetEnv("HOME", "/some/home");  // restored by tearDown
    TEST_ASSERT_EQUAL_STRING("/some/home/.purple/x.txt", GetDataFilePath(out, sizeof(out), "x.txt"));
    TestSetEnv("HOME", "");
    TEST_ASSERT_EQUAL_STRING("x.txt", GetDataFilePath(out, sizeof(out), "x.txt"));
    TestUnsetEnv("HOME");
    TEST_ASSERT_EQUAL_STRING(".", GetDataDir());
}

#ifdef _WIN32
void test_GetDataDir_PrefersAppDataOnWindows(void) {
    // setUp cleared APPDATA (and tearDown restores it), so set it here.
    TestSetEnv("HOME", "C:/home");               // restored by tearDown
    TestSetEnv("APPDATA", "C:/Users/me/AppData"); // restored by tearDown
    TEST_ASSERT_EQUAL_STRING("C:/Users/me/AppData/purple", GetDataDir());
    char out[256];
    TEST_ASSERT_EQUAL_STRING("C:/Users/me/AppData/purple/save.txt",
                             GetDataFilePath(out, sizeof(out), "save.txt"));
    // Without APPDATA, HOME is the fallback, as on other platforms.
    TestUnsetEnv("APPDATA");
    TEST_ASSERT_EQUAL_STRING("C:/home/.purple", GetDataDir());
}
#endif

void test_AtomicWrite_ReplacesFileAndRemovesTemp(void) {
    char dir[TEST_DIR_SIZE];
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir, sizeof(dir), "purpletest"));
    char path[TEST_PATH_SIZE], tmp[160];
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
    char dir[TEST_DIR_SIZE];
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir, sizeof(dir), "purpletest"));
    char target[TEST_SUBDIR_SIZE], inner[TEST_PATH_SIZE], tmp[TEST_PATH_SIZE];
    snprintf(target, sizeof(target), "%s/target", dir);
    TEST_ASSERT_EQUAL_INT(0, TestMkdir(target));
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

void test_LoadDialogueSet_RejectsCountTrailingGarbage(void) {
    const char *path = WriteTempDialogueFile("LINES\n2x\nA\nB\n");
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
}

void test_LoadDialogueSet_RejectsLineLongerThanReadBuffer(void) {
    char content[1200] = "LINES\n2\n";
    size_t prefixLen = strlen(content);
    memset(content + prefixLen, 'C', 700);
    strcpy(content + prefixLen + 700, "\nShort\n");
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    Dialogue dialogue;
    TEST_ASSERT_EQUAL_INT(0, LoadFirstConversation(&dialogue, path));
    TEST_ASSERT_EQUAL_INT(0, dialogue.lineCount);
}

// ==================== Strict parsing: savegame ====================

void test_LoadSaveGame_RejectsMalformedFirstLineFields(void) {
    static const char *const bad[] = {
        "maps/a.map;99999999999;1\n", "maps/a.map;1;2;3\n", "maps/a.map;1x;2\n",
        "maps/a.map;1\n",
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), content));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/a.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
}

void test_LoadSaveGame_RejectsEmbeddedCarriageReturns(void) {
    // Found by fuzz_savegame_load: a mid-line '\r' survived loading but made
    // the save unwritable. Loading now applies SaveSaveGame's own rule.
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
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
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), NULL));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/a.map");
    save.itemCount = 2;
    save.items[0].itemId = 1;
    snprintf(save.items[0].name, sizeof(save.items[0].name), "Bad;Name");  // filled directly
    save.items[1].itemId = 2;
    snprintf(save.items[1].name, sizeof(save.items[1].name), "Good");
    SaveSaveGame(&save);

    char tmpPath[TEST_PATH_SIZE];
    snprintf(tmpPath, sizeof(tmpPath), "%s/.purple/save.txt.tmp", home);
    TEST_ASSERT_FALSE(file_exists(tmpPath));

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_INT(1, loaded.itemCount);
    TEST_ASSERT_EQUAL_INT(2, loaded.items[0].itemId);
}

void test_SaveSaveGame_RefusesCorruptItemCount(void) {
    char home[TEST_DIR_SIZE];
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

// ==================== Map AMBIENT section ====================

static AmbientKind LoadedAmbient(const char *tail) {
    char content[256];
    snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n%s", tail);
    const char *path = WriteTempMapFile(content);
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE_MESSAGE(LoadTileMap(&map, path), tail);
    return map.ambient;
}

void test_LoadTileMap_ParsesAmbientSection(void) {
    TEST_ASSERT_EQUAL_INT(AMBIENT_NONE, LoadedAmbient(""));
    TEST_ASSERT_EQUAL_INT(AMBIENT_BUTTERFLIES, LoadedAmbient("AMBIENT\nbutterflies\n"));
    TEST_ASSERT_EQUAL_INT(AMBIENT_DUST, LoadedAmbient("\nAMBIENT\ndust\n\n"));
    // After an ENEMIES section, which still loads.
    TEST_ASSERT_EQUAL_INT(AMBIENT_FIREFLIES,
                          LoadedAmbient("ENEMIES\n1\n0,0,slime\nAMBIENT\nfireflies\n"));
}

void test_LoadTileMap_ParsesOutdoorsMarker(void) {
    const char *tails[] = { "OUTDOORS\n", "AMBIENT\nbutterflies\nOUTDOORS\n\n",
                            "ENEMIES\n0\nOUTDOORS\n" };
    for (size_t i = 0; i < sizeof(tails) / sizeof(tails[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n%s", tails[i]);
        const char *path = WriteTempMapFile(content);
        TEST_ASSERT_NOT_NULL(path);
        TileMap map;
        TEST_ASSERT_TRUE_MESSAGE(LoadTileMap(&map, path), tails[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(1, map.outdoors, tails[i]);
    }
    const char *path = WriteTempMapFile(MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.outdoors);  // indoors unless marked
}

void test_LoadTileMap_RejectsMalformedAmbient(void) {
    const char *bad[] = {
        "AMBIENT\n",                          // missing kind
        "AMBIENT\nrain\n",                    // unknown kind
        "AMBIENT\nButterflies\n",             // kind names are case-sensitive
        "AMBIENT\ndust dust\n",               // extra text
        "AMBIENT\n\ndust\n",                  // the kind goes on the next line
        "AMBIENT\ndust\nmore\n",              // trailing text after AMBIENT
        "AMBIENT\ndust\nENEMIES\n0\n",        // AMBIENT comes after ENEMIES
        "AMBIENT\ndust\nAMBIENT\ndust\n",     // only once
        "OUTDOORS\nAMBIENT\ndust\n",           // OUTDOORS comes last
        "OUTDOORS\nOUTDOORS\n",                // only once
        "OUTDOORS yes\n",                      // nothing else on its line
        "outdoors\n",                          // markers are case-sensitive
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content), MAP_PREFIX "WARPS\n0\nNPCS\n0\nITEMS\n0\n%s", bad[i]);
        TEST_ASSERT_FALSE_MESSAGE(LoadMapText(content), bad[i]);
    }
}

// ---- Shipped maps: the town and its shops ----

static const char *const SHIPPED_MAPS[] = {
    "maps/town.map", "maps/old_wood.map", "maps/shop_general.map", "maps/shop_smithy.map",
    "maps/shop_apothecary.map", "maps/house_bramble.map", "maps/house_mill.map",
    "maps/house_weaver.map", "maps/house_lookout.map", "maps/house_fern.map",
    "maps/house_baker.map", "maps/house_hollow.map"
};
#define SHIPPED_MAP_COUNT (sizeof(SHIPPED_MAPS) / sizeof(SHIPPED_MAPS[0]))

static void LoadShippedMap(TileMap *map, const char *subpath) {
    char path[512];
    snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), subpath);
    TEST_ASSERT_TRUE_MESSAGE(LoadTileMap(map, path), subpath);
}

static int IsShippedMap(const char *subpath) {
    for (size_t i = 0; i < SHIPPED_MAP_COUNT; ++i) {
        if (strcmp(SHIPPED_MAPS[i], subpath) == 0) return 1;
    }
    return 0;
}

void test_ShippedMaps_UseOnlyKnownArt(void) {
    // Every ground cell names real art; overlays and NPC sprites are real
    // art or 0 (none / default). An unknown id would draw the fallback.
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int y = 0; y < map.height; ++y) {
            for (int x = 0; x < map.width; ++x) {
                TEST_ASSERT_NOT_EQUAL_MESSAGE(ART_SHEET_NONE,
                    DecodeTileArt(map.tiles[y][x], NULL), SHIPPED_MAPS[m]);
                TEST_ASSERT_TRUE_MESSAGE(map.overlay[y][x] == 0 ||
                    DecodeTileArt(map.overlay[y][x], NULL) != ART_SHEET_NONE, SHIPPED_MAPS[m]);
            }
        }
        for (int i = 0; i < map.npcCount; ++i) {
            TEST_ASSERT_NOT_EQUAL_MESSAGE(ART_SHEET_NONE,
                DecodeTileArt(map.npcs[i].sprite, NULL), map.npcs[i].dialogueFile);
        }
    }
}

void test_ShippedMaps_EachHasItsAmbience(void) {
    // Butterflies in town, fireflies in the Old Wood, dust in every room.
    for (size_t i = 0; i < SHIPPED_MAP_COUNT; ++i) {
        static TileMap map;
        LoadShippedMap(&map, SHIPPED_MAPS[i]);
        AmbientKind want = strcmp(SHIPPED_MAPS[i], "maps/town.map") == 0 ? AMBIENT_BUTTERFLIES
                         : strcmp(SHIPPED_MAPS[i], "maps/old_wood.map") == 0 ? AMBIENT_FIREFLIES
                                                                              : AMBIENT_DUST;
        TEST_ASSERT_EQUAL_INT_MESSAGE(want, map.ambient, SHIPPED_MAPS[i]);
    }
}

void test_ShippedMaps_OnlyTownAndWoodAreOutdoors(void) {
    for (size_t i = 0; i < SHIPPED_MAP_COUNT; ++i) {
        static TileMap map;
        LoadShippedMap(&map, SHIPPED_MAPS[i]);
        int outside = strcmp(SHIPPED_MAPS[i], "maps/town.map") == 0 ||
                      strcmp(SHIPPED_MAPS[i], "maps/old_wood.map") == 0;
        TEST_ASSERT_EQUAL_INT_MESSAGE(outside, map.outdoors, SHIPPED_MAPS[i]);
    }
}

void test_ShippedMaps_OnlyTheOldWoodHasMonsters(void) {
    // Town and its buildings are safe; the Old Wood's slimes all spawn
    // (SpawnEnemies skips any on a tile they couldn't stand on).
    static TileMap map;
    static Enemy enemies[TILEMAP_MAX_ENEMIES];
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        if (strcmp(SHIPPED_MAPS[m], "maps/old_wood.map") == 0) {
            TEST_ASSERT_TRUE(map.enemyCount > 0);
            TEST_ASSERT_EQUAL_INT(map.enemyCount,
                                  SpawnEnemies(&map, enemies, TILEMAP_MAX_ENEMIES, 1u));
        } else {
            TEST_ASSERT_EQUAL_INT_MESSAGE(0, map.enemyCount, SHIPPED_MAPS[m]);
        }
    }
}

void test_ShippedMaps_OldWoodSlimesStartAwayFromTheRoad(void) {
    // Arriving from town must not land within a slime's chase range.
    static TileMap town;
    static TileMap wood;
    LoadShippedMap(&town, "maps/town.map");
    LoadShippedMap(&wood, "maps/old_wood.map");
    int warps = 0;
    for (int i = 0; i < town.warpCount; ++i) {
        const Warp *warp = &town.warps[i];
        if (strcmp(warp->destMap, "maps/old_wood.map") != 0) continue;
        warps++;
        Vector2 arrival = TileSpawnPosition(warp->destTileX, warp->destTileY);
        for (int e = 0; e < wood.enemyCount; ++e) {
            Vector2 slime = TileSpawnPosition(wood.enemies[e].tileX, wood.enemies[e].tileY);
            float dx = slime.x - arrival.x, dy = slime.y - arrival.y;
            TEST_ASSERT_TRUE(dx * dx + dy * dy > SLIME_CHASE_RANGE * SLIME_CHASE_RANGE);
        }
    }
    TEST_ASSERT_TRUE(warps > 0);
}

void test_ShippedMaps_EveryShopkeeperRunsARealShop(void) {
    // Each shop interior's NPC names a shop FindShop knows, every shop is
    // run by someone, and no one outside a shop sells anything.
    static TileMap map;
    const char *const shops[] = { "general", "smithy", "apothecary" };
    int found[3] = { 0, 0, 0 };
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        int isShop = strncmp(SHIPPED_MAPS[m], "maps/shop_", 10) == 0;
        for (int i = 0; i < map.npcCount; ++i) {
            const char *shop = map.npcs[i].shop;
            if (!isShop) {
                TEST_ASSERT_EQUAL_STRING_MESSAGE("", shop, map.npcs[i].dialogueFile);
                continue;
            }
            TEST_ASSERT_NOT_NULL_MESSAGE(FindShop(shop), map.npcs[i].dialogueFile);
            for (int k = 0; k < 3; ++k) found[k] |= strcmp(shop, shops[k]) == 0;
        }
    }
    for (int k = 0; k < 3; ++k) TEST_ASSERT_TRUE_MESSAGE(found[k], shops[k]);
}

// True if the map places an NPC at tile (tx,ty). NPCs start on their
// tile and wander from there; these checks are about where they start.
static int NpcSpawnsAt(const TileMap *map, int tx, int ty) {
    for (int i = 0; i < map->npcCount; ++i) {
        if (map->npcs[i].tileX == tx && map->npcs[i].tileY == ty) return 1;
    }
    return 0;
}

void test_ShippedMaps_EveryNpcHasDialogueAndRoomToTalk(void) {
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.npcCount; ++i) {
            const Npc *npc = &map.npcs[i];
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), npc->dialogueFile);
            static DialogueSet script;
            TEST_ASSERT_TRUE_MESSAGE(LoadDialogueSet(&script, path), npc->dialogueFile);
            TEST_ASSERT_TRUE_MESSAGE(script.conversations[0].lineCount > 0, npc->dialogueFile);
            TEST_ASSERT_FALSE_MESSAGE(IsTileSolid(&map, npc->tileX, npc->tileY), npc->dialogueFile);
            TEST_ASSERT_NULL_MESSAGE(FindWarpAt(&map, npc->tileX, npc->tileY), npc->dialogueFile);
            // Someone must be able to stand next to them to talk.
            int reachable = 0;
            const Direction dirs[] = { DIR_DOWN, DIR_UP, DIR_LEFT, DIR_RIGHT };
            for (size_t d = 0; d < sizeof(dirs) / sizeof(dirs[0]); ++d) {
                int dx, dy;
                FacingTileOffset(dirs[d], &dx, &dy);
                int tx = npc->tileX + dx, ty = npc->tileY + dy;
                if (!IsTileSolid(&map, tx, ty) && !NpcSpawnsAt(&map, tx, ty)) reachable = 1;
            }
            TEST_ASSERT_TRUE_MESSAGE(reachable, npc->dialogueFile);
        }
    }
}

void test_ShippedMaps_WarpsLandSafelyAndLeadBack(void) {
    // Every door leads to a shipped map, onto a tile the player can stand
    // on, and that map has a warp straight back to this one.
    static TileMap map;
    static TileMap dest;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.warpCount; ++i) {
            const Warp *warp = &map.warps[i];
            TEST_ASSERT_TRUE_MESSAGE(IsShippedMap(warp->destMap), warp->destMap);
            LoadShippedMap(&dest, warp->destMap);
            TEST_ASSERT_TRUE_MESSAGE(IsValidSpawnTile(&dest, warp->destTileX, warp->destTileY),
                                     warp->destMap);
            TEST_ASSERT_NULL_MESSAGE(FindWarpAt(&dest, warp->destTileX, warp->destTileY),
                                     warp->destMap);
            TEST_ASSERT_FALSE_MESSAGE(NpcSpawnsAt(&dest, warp->destTileX, warp->destTileY),
                                     warp->destMap);
            int leadsBack = 0;
            for (int j = 0; j < dest.warpCount; ++j) {
                if (strcmp(dest.warps[j].destMap, SHIPPED_MAPS[m]) == 0) leadsBack = 1;
            }
            TEST_ASSERT_TRUE_MESSAGE(leadsBack, warp->destMap);
        }
    }
}

void test_ShippedMaps_EveryInteriorIsReachableFromTown(void) {
    static TileMap town;
    LoadShippedMap(&town, "maps/town.map");
    for (size_t m = 1; m < SHIPPED_MAP_COUNT; ++m) {
        int found = 0;
        for (int i = 0; i < town.warpCount; ++i) {
            if (strcmp(town.warps[i].destMap, SHIPPED_MAPS[m]) == 0) found = 1;
        }
        TEST_ASSERT_TRUE_MESSAGE(found, SHIPPED_MAPS[m]);
    }
}

void test_ShippedMaps_TownCentreIsANewGameSpawn(void) {
    // A new game spawns at the default map's centre (main.c), so it must
    // be open ground rather than resolved to some other tile.
    static TileMap town;
    LoadShippedMap(&town, "maps/town.map");
    TEST_ASSERT_TRUE(IsValidSpawnTile(&town, town.width / 2, town.height / 2));
    TEST_ASSERT_NULL(FindWarpAt(&town, town.width / 2, town.height / 2));
}

void test_ShippedMaps_ItemsLieOnOpenGround(void) {
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.itemCount; ++i) {
            TEST_ASSERT_FALSE_MESSAGE(IsTileSolid(&map, map.items[i].tileX, map.items[i].tileY),
                                      map.items[i].name);
        }
    }
}

void test_ShippedMaps_ItemIdsAreUniqueAndClearOfShopWares(void) {
    // Item ids are unique only by convention, and the save records found
    // and bought items in one list: a map item reusing a shop ware's id
    // would count as owning that ware (e.g. the Steel Sword), and two map
    // items sharing an id would make picking up one hide the other.
    static TileMap map;
    int ids[SHIPPED_MAP_COUNT * TILEMAP_MAX_ITEMS];
    int idCount = 0;
    const char *const shops[] = { "general", "smithy", "apothecary" };
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.itemCount; ++i) {
            const Item *item = &map.items[i];
            for (int k = 0; k < idCount; ++k) {
                TEST_ASSERT_NOT_EQUAL_MESSAGE(ids[k], item->itemId, item->name);
            }
            ids[idCount++] = item->itemId;
            for (size_t s = 0; s < sizeof(shops) / sizeof(shops[0]); ++s) {
                const Shop *shop = FindShop(shops[s]);
                TEST_ASSERT_NOT_NULL(shop);
                for (int w = 0; w < shop->wareCount; ++w) {
                    if (shop->wares[w].kind == WARE_POTION) continue;  // no item id
                    TEST_ASSERT_NOT_EQUAL_MESSAGE(shop->wares[w].itemId, item->itemId,
                                                  item->name);
                }
            }
        }
    }
}

// Dialogue text isn't wrapped, and the dialogue box leaves about 1080 px
// for a line. Measured with the game's font at its dialogue size, a
// 66-character line is 674 px (about 10.2 px a character), so 72
// characters keeps ordinary text clear of the edge. (The loader itself
// accepts up to DIALOGUE_MAX_LINE_LEN - 1 = 127, which would overflow.)
#define DIALOGUE_MAX_SHOWN_CHARS 72

void test_ShippedDialogue_LinesFitTheDialogueBox(void) {
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.npcCount; ++i) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", find_resource_directory(),
                     map.npcs[i].dialogueFile);
            static DialogueSet script;
            TEST_ASSERT_TRUE_MESSAGE(LoadDialogueSet(&script, path), map.npcs[i].dialogueFile);
            for (int c = 0; c < script.conversationCount; ++c) {
                const Dialogue *dialogue = &script.conversations[c];
                for (int l = 0; l < dialogue->lineCount; ++l) {
                    TEST_ASSERT_TRUE_MESSAGE(strlen(dialogue->lines[l]) <= DIALOGUE_MAX_SHOWN_CHARS,
                                             dialogue->lines[l]);
                }
            }
        }
    }
}

void test_ShippedDialogue_PeopleVarySignsDont(void) {
    // Every townsperson has several conversations to vary between; a sign
    // always says the same thing.
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.npcCount; ++i) {
            const char *file = map.npcs[i].dialogueFile;
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), file);
            static DialogueSet script;
            TEST_ASSERT_TRUE_MESSAGE(LoadDialogueSet(&script, path), file);
            if (strncmp(file, "dialogue/sign_", 14) == 0) {
                TEST_ASSERT_EQUAL_INT_MESSAGE(1, script.conversationCount, file);
            } else {
                TEST_ASSERT_TRUE_MESSAGE(script.conversationCount >= 3, file);
            }
        }
    }
}

void test_ShippedDialogue_PeopleChatterSignsDont(void) {
    // Every townsperson has something to say in passing at any time, at
    // night and in the rain; signs never pipe up.
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.npcCount; ++i) {
            const char *file = map.npcs[i].dialogueFile;
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), file);
            static Chatter chatter;
            TEST_ASSERT_TRUE_MESSAGE(LoadChatter(&chatter, path), file);
            int sign = strncmp(file, "dialogue/sign_", 14) == 0;
            for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) {
                if (sign) {
                    TEST_ASSERT_EQUAL_INT_MESSAGE(0, chatter.lineCount[mood], file);
                } else {
                    TEST_ASSERT_TRUE_MESSAGE(chatter.lineCount[mood] >= 2, file);
                }
            }
        }
    }
}

// ---- Chatter (remarks in passing) ----

void test_LoadChatter_ReadsEachMood(void) {
    const char *path = WriteTempDialogueFile(
        "LINES\n1\nHello.\n\nLINES\n1\nAgain?\n\n"
        "CHATTER\n2\nNice day.\nHm.\n\nCHATTER RAIN\n1\nWet!\n\nCHATTER NIGHT\n3\nA\nB\nC\n");
    TEST_ASSERT_NOT_NULL(path);
    static Chatter chatter;
    TEST_ASSERT_TRUE(LoadChatter(&chatter, path));
    TEST_ASSERT_EQUAL_INT(2, chatter.lineCount[CHATTER_ANY]);
    TEST_ASSERT_EQUAL_INT(1, chatter.lineCount[CHATTER_RAIN]);
    TEST_ASSERT_EQUAL_INT(3, chatter.lineCount[CHATTER_NIGHT]);
    TEST_ASSERT_EQUAL_STRING("Hm.", chatter.lines[CHATTER_ANY][1]);
    TEST_ASSERT_EQUAL_STRING("Wet!", chatter.lines[CHATTER_RAIN][0]);
    // The conversations still load, untouched by the chatter after them.
    static DialogueSet set;
    TEST_ASSERT_TRUE(LoadDialogueSet(&set, path));
    TEST_ASSERT_EQUAL_INT(2, set.conversationCount);
    TEST_ASSERT_EQUAL_STRING("Again?", set.conversations[1].lines[0]);
    // No chatter at all is fine too.
    path = WriteTempDialogueFile("LINES\n1\nHello.\n");
    TEST_ASSERT_TRUE(LoadChatter(&chatter, path));
    for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) TEST_ASSERT_EQUAL_INT(0, chatter.lineCount[mood]);
}

void test_LoadChatter_RejectsMalformedChatter(void) {
    const char *bad[] = {
        "CHATTER\n1\nHi.\nLINES\n1\nLater.\n",           // conversations come first
        "CHATTER\n1\nHi.\nCHATTER\n1\nAgain.\n",         // each mood once
        "CHATTER\n0\n",                                   // nothing to say
        "CHATTER\n5\nA\nB\nC\nD\nE\n",                    // over CHATTER_MAX_LINES
        "CHATTER\n2\nOnly one.\n",                        // fewer lines than the count
        "CHATTER\n1\nThis remark is far too long for a bubble.\n",  // 36+ characters
        "CHATTER\n2\nFine.\n\n",                          // an empty line
        "CHATTER SNOW\n1\nBrr.\n",                        // unknown mood
        "chatter\n1\nHi.\n",                              // markers are case-sensitive
        "CHATTER\n1\nHi.\nmore\n",                        // stray text after
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        char content[256];
        snprintf(content, sizeof(content), "LINES\n1\nHello.\n%s", bad[i]);
        const char *path = WriteTempDialogueFile(content);
        TEST_ASSERT_NOT_NULL(path);
        static Chatter chatter;
        static DialogueSet set;
        TEST_ASSERT_FALSE_MESSAGE(LoadChatter(&chatter, path), bad[i]);
        TEST_ASSERT_FALSE_MESSAGE(LoadDialogueSet(&set, path), bad[i]);
        for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) TEST_ASSERT_EQUAL_INT(0, chatter.lineCount[mood]);
    }
    // Exactly 35 characters is the most that fits.
    const char *path = WriteTempDialogueFile("LINES\n1\nHi.\nCHATTER\n1\n12345678901234567890123456789012345\n");
    static Chatter chatter;
    TEST_ASSERT_TRUE(LoadChatter(&chatter, path));
    TEST_ASSERT_FALSE(LoadChatter(NULL, path));
    TEST_ASSERT_FALSE(LoadChatter(&chatter, NULL));
}

void test_PickChatterMood_RainThenNightThenAnyTime(void) {
    Chatter all = { .lineCount = { 1, 1, 1 } };
    TEST_ASSERT_EQUAL_INT(CHATTER_ANY, PickChatterMood(&all, 0, 0));
    TEST_ASSERT_EQUAL_INT(CHATTER_NIGHT, PickChatterMood(&all, 1, 0));
    TEST_ASSERT_EQUAL_INT(CHATTER_RAIN, PickChatterMood(&all, 0, 1));
    TEST_ASSERT_EQUAL_INT(CHATTER_RAIN, PickChatterMood(&all, 1, 1));  // a rainy night: rain
    Chatter plain = { .lineCount = { 2, 0, 0 } };
    TEST_ASSERT_EQUAL_INT(CHATTER_ANY, PickChatterMood(&plain, 1, 1));  // falls back
    Chatter nightOnly = { .lineCount = { 0, 2, 0 } };
    TEST_ASSERT_EQUAL_INT(-1, PickChatterMood(&nightOnly, 0, 0));      // nothing for daytime
    Chatter none = { .lineCount = { 0, 0, 0 } };
    TEST_ASSERT_EQUAL_INT(-1, PickChatterMood(&none, 1, 1));
    TEST_ASSERT_EQUAL_INT(-1, PickChatterMood(NULL, 0, 0));
}

// ---- Dialogue sets (several conversations per script) ----

void test_LoadDialogueSet_ReadsEveryConversation(void) {
    const char *path = WriteTempDialogueFile(
        "LINES\n2\nHello.\nWelcome!\n\nLINES\n1\nBack again?\n\n\nLINES\n3\nA\nB\nC\n\n");
    TEST_ASSERT_NOT_NULL(path);
    static DialogueSet set;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogueSet(&set, path));
    TEST_ASSERT_EQUAL_INT(3, set.conversationCount);
    TEST_ASSERT_EQUAL_INT(2, set.conversations[0].lineCount);
    TEST_ASSERT_EQUAL_STRING("Welcome!", set.conversations[0].lines[1]);
    TEST_ASSERT_EQUAL_STRING("Back again?", set.conversations[1].lines[0]);
    TEST_ASSERT_EQUAL_INT(3, set.conversations[2].lineCount);
    TEST_ASSERT_EQUAL_STRING("C", set.conversations[2].lines[2]);
}

void test_LoadDialogueSet_OneBlockIsOneConversation(void) {
    const char *path = WriteTempDialogueFile("LINES\n1\nJust the one thing to say.\n");
    TEST_ASSERT_NOT_NULL(path);
    static DialogueSet set;
    TEST_ASSERT_EQUAL_INT(1, LoadDialogueSet(&set, path));
    TEST_ASSERT_EQUAL_INT(1, set.conversationCount);
}

void test_LoadDialogueSet_RejectsBadBlocks(void) {
    static DialogueSet set;
    const char *const bad[] = {
        "LINES\n1\nHi\nstray text\n",                 // text between blocks
        "LINES\n1\nHi\n\nLINE\n1\nHo\n",              // misspelled marker
        "LINES\n1\nHi\n\nLINES\n2\nHo\n",             // block cut short
        "LINES\n1\nHi\n\nLINES\n0\n",                 // empty block after the first
        "LINES\n1\nHi\n\nLINES\nlots\nHo\n",          // bad count
    };
    for (size_t i = 0; i < sizeof(bad) / sizeof(bad[0]); ++i) {
        const char *path = WriteTempDialogueFile(bad[i]);
        TEST_ASSERT_NOT_NULL(path);
        set.conversationCount = 99;
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, LoadDialogueSet(&set, path), bad[i]);
        TEST_ASSERT_EQUAL_INT(0, set.conversationCount);  // zeroed, not partial
    }
}

void test_LoadDialogueSet_RejectsTooManyConversations(void) {
    char content[1024] = "";
    for (int i = 0; i <= DIALOGUE_MAX_CONVERSATIONS; ++i) {
        strncat(content, "LINES\n1\nHi\n", sizeof(content) - strlen(content) - 1);
    }
    static DialogueSet set;
    const char *path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSet(&set, path));

    // Exactly the maximum is fine.
    content[0] = '\0';
    for (int i = 0; i < DIALOGUE_MAX_CONVERSATIONS; ++i) {
        strncat(content, "LINES\n1\nHi\n", sizeof(content) - strlen(content) - 1);
    }
    path = WriteTempDialogueFile(content);
    TEST_ASSERT_NOT_NULL(path);
    TEST_ASSERT_EQUAL_INT(1, LoadDialogueSet(&set, path));
    TEST_ASSERT_EQUAL_INT(DIALOGUE_MAX_CONVERSATIONS, set.conversationCount);
}

void test_LoadDialogueSet_NullArgumentsAndMissingFile(void) {
    static DialogueSet set;
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSet(NULL, "whatever.txt"));
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSet(&set, NULL));
    TEST_ASSERT_EQUAL_INT(0, LoadDialogueSet(&set, "/nonexistent/purple/dialogue.txt"));
    TEST_ASSERT_EQUAL_INT(0, set.conversationCount);
}

void test_NextConversation_FirstTalkThenNeverTheSameTwiceInARow(void) {
    static TalkMemory memory;
    InitTalkMemory(&memory, 12345u);
    TEST_ASSERT_EQUAL_INT(0, NextConversation(&memory, "dialogue/baker.txt", 3));
    int seen[3] = { 1, 0, 0 };
    int last = 0;
    for (int talk = 0; talk < 300; ++talk) {
        int next = NextConversation(&memory, "dialogue/baker.txt", 3);
        TEST_ASSERT_TRUE(next >= 0 && next < 3);
        TEST_ASSERT_NOT_EQUAL(last, next);
        seen[next] = 1;
        last = next;
    }
    TEST_ASSERT_TRUE(seen[1] && seen[2]);  // every conversation comes up
}

void test_NextConversation_EachNpcStartsFromTheirFirst(void) {
    static TalkMemory memory;
    InitTalkMemory(&memory, 0u);  // a zero seed is allowed
    TEST_ASSERT_EQUAL_INT(0, NextConversation(&memory, "dialogue/mayor.txt", 3));
    TEST_ASSERT_NOT_EQUAL(0, NextConversation(&memory, "dialogue/mayor.txt", 3));
    // Talking to the mayor doesn't count as talking to the baker.
    TEST_ASSERT_EQUAL_INT(0, NextConversation(&memory, "dialogue/baker.txt", 3));
}

void test_NextConversation_OneConversationIsAlwaysTheFirst(void) {
    static TalkMemory memory;
    InitTalkMemory(&memory, 7u);
    for (int talk = 0; talk < 5; ++talk) {
        TEST_ASSERT_EQUAL_INT(0, NextConversation(&memory, "dialogue/sign_north.txt", 1));
    }
    TEST_ASSERT_EQUAL_INT(0, NextConversation(NULL, "dialogue/baker.txt", 3));
    TEST_ASSERT_EQUAL_INT(0, NextConversation(&memory, NULL, 3));
}

void test_NextConversation_FullMemoryStillPicksAValidOne(void) {
    static TalkMemory memory;
    InitTalkMemory(&memory, 99u);
    char name[32];
    for (int i = 0; i < TALK_MEMORY_MAX; ++i) {
        snprintf(name, sizeof(name), "dialogue/npc%d.txt", i);
        NextConversation(&memory, name, 3);
    }
    TEST_ASSERT_EQUAL_INT(TALK_MEMORY_MAX, memory.count);
    for (int talk = 0; talk < 50; ++talk) {
        int next = NextConversation(&memory, "dialogue/newcomer.txt", 3);
        TEST_ASSERT_TRUE(next >= 0 && next < 3);
    }
}

// Printable ASCII characters the game's font has no glyph for (found by
// loading it as main.c does, and counting the glyphs raylib reports).
// Text using one would show '?' in its place. KenPixel has all 95; keep
// this list current if the font changes (Orbitron, the font before it,
// lacked '^').
#define FONT_MISSING_GLYPHS ""

static void AssertFontCanDraw(const char *text) {
    TEST_ASSERT_NULL_MESSAGE(strpbrk(text, FONT_MISSING_GLYPHS), text);
}

void test_ShippedText_UsesOnlyCharactersTheFontHas(void) {
    // Everything the game shows from data: dialogue lines, item names
    // (shown on pickup), and shop titles and ware names.
    static TileMap map;
    for (size_t m = 0; m < SHIPPED_MAP_COUNT; ++m) {
        LoadShippedMap(&map, SHIPPED_MAPS[m]);
        for (int i = 0; i < map.npcCount; ++i) {
            char path[512];
            snprintf(path, sizeof(path), "%s/%s", find_resource_directory(),
                     map.npcs[i].dialogueFile);
            static DialogueSet script;
            TEST_ASSERT_TRUE_MESSAGE(LoadDialogueSet(&script, path), map.npcs[i].dialogueFile);
            for (int c = 0; c < script.conversationCount; ++c) {
                const Dialogue *dialogue = &script.conversations[c];
                for (int l = 0; l < dialogue->lineCount; ++l) AssertFontCanDraw(dialogue->lines[l]);
            }
            static Chatter chatter;
            TEST_ASSERT_TRUE(LoadChatter(&chatter, path));
            for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) {
                for (int l = 0; l < chatter.lineCount[mood]; ++l) AssertFontCanDraw(chatter.lines[mood][l]);
            }
        }
        for (int i = 0; i < map.itemCount; ++i) AssertFontCanDraw(map.items[i].name);
    }
    const char *const shops[] = { "general", "smithy", "apothecary" };
    for (size_t s = 0; s < sizeof(shops) / sizeof(shops[0]); ++s) {
        const Shop *shop = FindShop(shops[s]);
        TEST_ASSERT_NOT_NULL(shop);
        AssertFontCanDraw(shop->title);
        for (int w = 0; w < shop->wareCount; ++w) AssertFontCanDraw(shop->wares[w].name);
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
    const float dt = 1.0f / 60.0f;
    PlayerCombatMovement(&pc, PLAYER_SPEED, 0.0f, dt, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(PLAYER_SPEED * dt, dx);

    TryStartAttack(&pc);
    PlayerCombatMovement(&pc, PLAYER_SPEED, 0.0f, dt, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dx);  // rooted while swinging
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dy);

    DamagePlayer(&pc, 1, (Vector2){0.0f, -1.0f});
    PlayerCombatMovement(&pc, PLAYER_SPEED, 0.0f, dt, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, dx);  // knockback overrides even a swing
    TEST_ASSERT_EQUAL_FLOAT(-KNOCKBACK_SPEED * dt, dy);

    PlayerCombatMovement(NULL, 60.0f, 120.0f, 0.5f * MAX_FRAME_TIME, &dx, &dy);
    TEST_ASSERT_EQUAL_FLOAT(60.0f * 0.5f * MAX_FRAME_TIME, dx);
    TEST_ASSERT_EQUAL_FLOAT(120.0f * 0.5f * MAX_FRAME_TIME, dy);
    PlayerCombatMovement(&pc, 1.0f, 2.0f, dt, NULL, &dy);  // must not crash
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
    TEST_ASSERT_EQUAL_FLOAT(startX + SLIME_CHASE_SPEED / 60.0f, e.actor.position.x);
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
    TEST_ASSERT_EQUAL_FLOAT(startY + KNOCKBACK_SPEED / 60.0f, e.actor.position.y);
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

// ==================== Review fixes ====================

void test_ReadLine_CrlfLineExactlyFillingBufferFits(void) {
    // "abcde" fills a 6-byte buffer; its "\r\n" (or a final "\r") must count
    // as the line break, not as an overlong line.
    FILE *fp = OpenTempText("abcde\r\nnext\r\nvwxyz\r");
    TEST_ASSERT_NOT_NULL(fp);
    char buf[6];
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("abcde", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("next", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("vwxyz", buf);
    TEST_ASSERT_EQUAL_INT(READLINE_EOF, ReadLine(fp, buf, sizeof(buf)));
    fclose(fp);
}

void test_ReadLine_CarriageReturnThenTextIsStillTooLong(void) {
    // A '\r' right after a full buffer that isn't a line break is just more
    // of an overlong line.
    FILE *fp = OpenTempText("abcde\rXY\nnext\n");
    TEST_ASSERT_NOT_NULL(fp);
    char buf[6];
    TEST_ASSERT_EQUAL_INT(READLINE_TOO_LONG, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, buf, sizeof(buf)));
    TEST_ASSERT_EQUAL_STRING("next", buf);
    fclose(fp);
}

void test_VisibleTileRange_ClampsToMapAndView(void) {
    TileMap map;
    memset(&map, 0, sizeof(map));
    map.width = 60;
    map.height = 40;
    int x0, y0, x1, y1;
    // A 320x160 view centered at (480, 320): pixels 320..640 x 240..400.
    TEST_ASSERT_TRUE(VisibleTileRange(&map, (Vector2){480.0f, 320.0f}, 320, 160,
                                      &x0, &y0, &x1, &y1));
    TEST_ASSERT_EQUAL_INT(10, x0);
    TEST_ASSERT_EQUAL_INT(20, x1);  // the tile starting at the far edge: one
    TEST_ASSERT_EQUAL_INT(7, y0);   // spare tile is harmless overdraw
    TEST_ASSERT_EQUAL_INT(12, y1);

    // A view larger than the map covers exactly the whole map.
    TEST_ASSERT_TRUE(VisibleTileRange(&map, (Vector2){960.0f, 640.0f}, 4000, 4000,
                                      &x0, &y0, &x1, &y1));
    TEST_ASSERT_EQUAL_INT(0, x0);
    TEST_ASSERT_EQUAL_INT(59, x1);
    TEST_ASSERT_EQUAL_INT(0, y0);
    TEST_ASSERT_EQUAL_INT(39, y1);
}

void test_VisibleTileRange_RejectsOffMapAndBadInput(void) {
    TileMap map;
    memset(&map, 0, sizeof(map));
    map.width = 4;
    map.height = 4;
    int x0 = -7, y0, x1, y1;
    TEST_ASSERT_FALSE(VisibleTileRange(&map, (Vector2){-1000.0f, 0.0f}, 100, 100, &x0, &y0, &x1, &y1));
    TEST_ASSERT_FALSE(VisibleTileRange(&map, (Vector2){NAN, 0.0f}, 100, 100, &x0, &y0, &x1, &y1));
    TEST_ASSERT_FALSE(VisibleTileRange(&map, (Vector2){0.0f, 0.0f}, 0, 100, &x0, &y0, &x1, &y1));
    TEST_ASSERT_FALSE(VisibleTileRange(NULL, (Vector2){0.0f, 0.0f}, 100, 100, &x0, &y0, &x1, &y1));
    TEST_ASSERT_FALSE(VisibleTileRange(&map, (Vector2){0.0f, 0.0f}, 100, 100, NULL, &y0, &x1, &y1));
    TEST_ASSERT_EQUAL_INT(-7, x0);  // untouched on failure
    map.width = 0;
    TEST_ASSERT_FALSE(VisibleTileRange(&map, (Vector2){0.0f, 0.0f}, 100, 100, &x0, &y0, &x1, &y1));
}

void test_UpdateEnemy_SlidesAroundWallWhileChasing(void) {
    // Player is mostly to the right but a little below; a wall blocks the
    // way right, so the slime moves down toward the player instead of
    // pressing into the wall.
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    for (int y = 0; y < 12; ++y) map.collision[y][3] = 1;
    Enemy e = SlimeAtTile(2, 4);
    e.actor.position.x = 3.0f * TILE_SIZE - e.actor.width;  // flush against the wall
    Actor player = ActorAtTile(5, 5, DIR_DOWN);
    float startX = e.actor.position.x;
    float startY = e.actor.position.y;
    UpdateEnemy(&e, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(startX, e.actor.position.x);
    TEST_ASSERT_EQUAL_FLOAT(startY + SLIME_CHASE_SPEED / 60.0f, e.actor.position.y);
    TEST_ASSERT_EQUAL_INT(DIR_RIGHT, e.actor.facing);  // still facing its target
}

void test_UpdateEnemy_NoSlideWhenPlayerIsDirectlyBehindWall(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    for (int y = 0; y < 12; ++y) map.collision[y][3] = 1;
    Enemy e = SlimeAtTile(2, 4);
    e.actor.position.x = 3.0f * TILE_SIZE - e.actor.width;
    Actor player = ActorAtTile(5, 4, DIR_DOWN);  // same row: nowhere to slide
    player.position.y = e.actor.position.y;
    float startY = e.actor.position.y;
    UpdateEnemy(&e, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_FLOAT(startY, e.actor.position.y);
}

void test_ClampFrameTime_CapsAndRejectsBadValues(void) {
    TEST_ASSERT_EQUAL_FLOAT(1.0f / 60.0f, ClampFrameTime(1.0f / 60.0f));
    TEST_ASSERT_EQUAL_FLOAT(MAX_FRAME_TIME, ClampFrameTime(2.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ClampFrameTime(-1.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ClampFrameTime(NAN));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ClampFrameTime(INFINITY));
}

void test_Speeds_NoFrameStepCanSkipAWall(void) {
    // MoveActor only checks where a step lands, so a step longer than an
    // actor or a tile could hop over a wall. The clamped frame time keeps
    // every speed's longest step well short of both.
    const float speeds[] = { PLAYER_SPEED, KNOCKBACK_SPEED, SLIME_CHASE_SPEED,
                             SLIME_WANDER_SPEED };
    for (size_t i = 0; i < sizeof(speeds) / sizeof(speeds[0]); ++i) {
        TEST_ASSERT_TRUE(speeds[i] * MAX_FRAME_TIME < PLAYER_SIZE);
        TEST_ASSERT_TRUE(speeds[i] * MAX_FRAME_TIME < TILE_SIZE);
    }
}

void test_Sword_CannotReachPastAWall(void) {
    // ResolveSwordHits doesn't check walls because it doesn't need to: the
    // blade is shorter than a wall tile is thick, and enemies never stand
    // in solid tiles. A longer sword or smaller tiles would need a check.
    TEST_ASSERT_TRUE(SWORD_REACH < TILE_SIZE);
}

void test_UpdateEnemy_SameDistanceAtAnyFrameRate(void) {
    // Half a second of chasing covers the same ground at 60 and 30 FPS.
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    Actor player = ActorAtTile(6, 5, DIR_DOWN);
    Enemy fast = SlimeAtTile(2, 5);
    Enemy slow = fast;
    for (int i = 0; i < 30; ++i) UpdateEnemy(&fast, &player, &map, NULL, 0, 1.0f / 60.0f);
    for (int i = 0; i < 15; ++i) UpdateEnemy(&slow, &player, &map, NULL, 0, 1.0f / 30.0f);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, SLIME_CHASE_SPEED * 0.5f,
                             fast.actor.position.x - TileSpawnPosition(2, 5).x);
    TEST_ASSERT_FLOAT_WITHIN(0.01f, fast.actor.position.x, slow.actor.position.x);
}

void test_UpdateEnemy_HugeFrameTimeCannotCrossAWall(void) {
    // Knocked back toward a one-tile wall during a 10-second hitch, the
    // slime still ends up on its own side.
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    for (int y = 0; y < 12; ++y) map.collision[y][4] = 1;
    Enemy e = SlimeAtTile(3, 5);
    Actor far = ActorAtTile(200, 200, DIR_DOWN);
    HitEnemy(&e, 1, (Vector2){1.0f, 0.0f});
    for (int i = 0; i < 20; ++i) UpdateEnemy(&e, &far, &map, NULL, 0, 10.0f);
    TEST_ASSERT_TRUE(e.actor.position.x + e.actor.width <= 4.0f * TILE_SIZE);
}

void test_UpdateEnemies_SlimesDontPileUp(void) {
    // Two slimes chasing the same player along one row: the one behind is
    // blocked by the one in front instead of merging into it -- which is
    // what happens when they ignore each other.
    TileMap map;
    MakeOpenMap(&map, 16, 12);
    Actor player = ActorAtTile(7, 5, DIR_DOWN);
    Enemy apart[2] = { SlimeAtTile(4, 5), SlimeAtTile(3, 5) };
    Enemy alone[2] = { apart[0], apart[1] };
    int mergedAlone = 0;
    for (int frame = 0; frame < 180; ++frame) {
        UpdateEnemies(apart, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
        TEST_ASSERT_FALSE(BoxesOverlap(
            (Rectangle){ apart[0].actor.position.x, apart[0].actor.position.y, PLAYER_SIZE, PLAYER_SIZE },
            (Rectangle){ apart[1].actor.position.x, apart[1].actor.position.y, PLAYER_SIZE, PLAYER_SIZE }));
        for (int i = 0; i < 2; ++i) UpdateEnemy(&alone[i], &player, &map, NULL, 0, 1.0f / 60.0f);
        mergedAlone |= BoxesOverlap(
            (Rectangle){ alone[0].actor.position.x, alone[0].actor.position.y, PLAYER_SIZE, PLAYER_SIZE },
            (Rectangle){ alone[1].actor.position.x, alone[1].actor.position.y, PLAYER_SIZE, PLAYER_SIZE });
    }
    TEST_ASSERT_TRUE(mergedAlone);
}

void test_UpdateEnemies_DefeatedSlimesDontBlock(void) {
    TileMap map;
    MakeOpenMap(&map, 16, 12);
    Actor player = ActorAtTile(7, 5, DIR_DOWN);
    Enemy enemies[2] = { SlimeAtTile(4, 5), SlimeAtTile(3, 5) };
    enemies[0].health = 0;  // lying right in the live one's path
    float startX = enemies[1].actor.position.x;
    for (int frame = 0; frame < 60; ++frame) {
        UpdateEnemies(enemies, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
    }
    TEST_ASSERT_TRUE(enemies[1].actor.position.x > startX + TILE_SIZE);
    UpdateEnemies(NULL, 2, &player, &map, NULL, 0, 1.0f / 60.0f);  // must not crash
}

// ==================== NPCs ====================

#define NPC_SIGN_SPRITE 1083        // tiny-town signpost
#define NPC_PERSON_SPRITE 2100      // tiny-dungeon person

static void AddNpc(TileMap *map, int tx, int ty, int sprite, const char *shop) {
    Npc *npc = &map->npcs[map->npcCount++];
    memset(npc, 0, sizeof(*npc));
    npc->tileX = tx;
    npc->tileY = ty;
    npc->sprite = sprite;
    snprintf(npc->dialogueFile, sizeof(npc->dialogueFile), "dialogue/test.txt");
    snprintf(npc->shop, sizeof(npc->shop), "%s", shop);
}

static Rectangle NpcBox(const NpcActor *npc) {
    return (Rectangle){ npc->actor.position.x, npc->actor.position.y,
                        npc->actor.width, npc->actor.height };
}

static Rectangle TileBox(int tx, int ty) {
    return (Rectangle){ (float)tx * TILE_SIZE, (float)ty * TILE_SIZE, TILE_SIZE, TILE_SIZE };
}

// A player far enough away (top-left of a big room) not to be noticed.
static Actor FarPlayer(void) {
    return ActorAtTile(0, 0, DIR_DOWN);
}

void test_SpawnNpcActors_SignsAndShopkeepersStayPeopleWander(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 2, 2, NPC_SIGN_SPRITE, "");
    AddNpc(&map, 5, 2, 2111, "general");
    AddNpc(&map, 8, 2, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 8, 6, 0, "");  // no sprite: the default wizard, a person
    NpcActor npcs[TILEMAP_MAX_NPCS];
    TEST_ASSERT_EQUAL_INT(4, SpawnNpcActors(&map, npcs, TILEMAP_MAX_NPCS, 1u));
    TEST_ASSERT_FALSE(npcs[0].person);
    TEST_ASSERT_FALSE(npcs[0].wanders);
    TEST_ASSERT_TRUE(npcs[1].person);
    TEST_ASSERT_FALSE(npcs[1].wanders);
    TEST_ASSERT_TRUE(npcs[2].person);
    TEST_ASSERT_TRUE(npcs[2].wanders);
    TEST_ASSERT_TRUE(npcs[3].wanders);
    for (int i = 0; i < 4; ++i) {
        Vector2 at = TileSpawnPosition(map.npcs[i].tileX, map.npcs[i].tileY);
        TEST_ASSERT_EQUAL_FLOAT(at.x, npcs[i].actor.position.x);
        TEST_ASSERT_EQUAL_FLOAT(at.y, npcs[i].home.y);
        TEST_ASSERT_NOT_EQUAL(0u, npcs[i].rng);
    }
    TEST_ASSERT_EQUAL_INT(2, SpawnNpcActors(&map, npcs, 2, 1u));  // capped at max
    TEST_ASSERT_EQUAL_INT(0, SpawnNpcActors(NULL, npcs, 4, 1u));
    TEST_ASSERT_EQUAL_INT(0, SpawnNpcActors(&map, NULL, 4, 1u));
}

void test_UpdateNpcActors_WanderersStrollButStayOnTheirLeash(void) {
    for (unsigned int seed = 1u; seed <= 20u; ++seed) {
        TileMap map;
        MakeOpenMap(&map, 20, 20);
        AddNpc(&map, 10, 10, NPC_PERSON_SPRITE, "");
        NpcActor npc;
        SpawnNpcActors(&map, &npc, 1, seed);
        Actor player = FarPlayer();
        int strolled = 0;
        for (int frame = 0; frame < 60 * 60; ++frame) {  // a minute
            UpdateNpcActors(&npc, 1, &player, &map, NULL, 0, 1.0f / 60.0f);
            TEST_ASSERT_TRUE(fabsf(npc.actor.position.x - npc.home.x) <= NPC_LEASH + 0.001f);
            TEST_ASSERT_TRUE(fabsf(npc.actor.position.y - npc.home.y) <= NPC_LEASH + 0.001f);
            strolled |= npc.actor.position.x != npc.home.x || npc.actor.position.y != npc.home.y;
        }
        TEST_ASSERT_TRUE(strolled);
    }
}

void test_UpdateNpcActors_SignsAndShopkeepersNeverMove(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 3, 3, NPC_SIGN_SPRITE, "");
    AddNpc(&map, 7, 7, NPC_PERSON_SPRITE, "smithy");
    NpcActor npcs[2];
    SpawnNpcActors(&map, npcs, 2, 3u);
    Actor player = FarPlayer();
    for (int frame = 0; frame < 60 * 30; ++frame) {
        UpdateNpcActors(npcs, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
    }
    for (int i = 0; i < 2; ++i) {
        TEST_ASSERT_EQUAL_FLOAT(npcs[i].home.x, npcs[i].actor.position.x);
        TEST_ASSERT_EQUAL_FLOAT(npcs[i].home.y, npcs[i].actor.position.y);
        TEST_ASSERT_EQUAL_INT(0, npcs[i].actor.animFrame);
    }
}

void test_UpdateNpcActors_StopsAndLooksAtANearbyPlayer(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 6, 6, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 2, 9, NPC_SIGN_SPRITE, "");
    NpcActor npcs[2];
    SpawnNpcActors(&map, npcs, 2, 9u);
    Actor player = ActorAtTile(5, 6, DIR_RIGHT);  // just to the person's left
    for (int frame = 0; frame < 60 * 10; ++frame) {
        UpdateNpcActors(npcs, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
        TEST_ASSERT_EQUAL_FLOAT(npcs[0].home.x, npcs[0].actor.position.x);
        TEST_ASSERT_EQUAL_FLOAT(npcs[0].home.y, npcs[0].actor.position.y);
        TEST_ASSERT_EQUAL_INT(DIR_LEFT, npcs[0].actor.facing);
    }
    player = ActorAtTile(7, 7, DIR_LEFT);  // now to the right (and below)
    UpdateNpcActors(npcs, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_INT(DIR_RIGHT, npcs[0].actor.facing);

    // The signpost doesn't turn, however close the player comes.
    player = ActorAtTile(1, 9, DIR_RIGHT);
    UpdateNpcActors(npcs, 2, &player, &map, NULL, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_INT(DIR_DOWN, npcs[1].actor.facing);
}

void test_TurnNpcToward_OnlySidewaysAndOnlyPeople(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 8, 8, NPC_SIGN_SPRITE, "");
    NpcActor npcs[2];
    SpawnNpcActors(&map, npcs, 2, 1u);
    Actor left = ActorAtTile(4, 5, DIR_RIGHT);
    Actor above = ActorAtTile(5, 4, DIR_DOWN);
    TurnNpcToward(&npcs[0], &left);
    TEST_ASSERT_EQUAL_INT(DIR_LEFT, npcs[0].actor.facing);
    TurnNpcToward(&npcs[0], &above);  // straight above: keeps looking left
    TEST_ASSERT_EQUAL_INT(DIR_LEFT, npcs[0].actor.facing);
    Actor nearSign = ActorAtTile(9, 8, DIR_LEFT);
    TurnNpcToward(&npcs[1], &nearSign);
    TEST_ASSERT_EQUAL_INT(DIR_DOWN, npcs[1].actor.facing);
    TurnNpcToward(NULL, &left);  // must not crash
    TurnNpcToward(&npcs[0], NULL);
}

void test_UpdateNpcActors_NeverStepOntoDoorsOrItems(void) {
    // Warps on every side and items on the diagonals: a stroller hemmed in
    // by them never sets foot on one, so it can't block a door or a pickup.
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    const int side[4][2] = { {5, 4}, {5, 6}, {4, 5}, {6, 5} };
    for (int i = 0; i < 4; ++i) {
        map.warps[map.warpCount++] = (Warp){ .triggerX = side[i][0], .triggerY = side[i][1],
                                             .destMap = "maps/town.map" };
    }
    const int corner[4][2] = { {4, 4}, {6, 4}, {4, 6}, {6, 6} };
    for (int i = 0; i < 4; ++i) {
        map.items[map.itemCount++] = (Item){ .tileX = corner[i][0], .tileY = corner[i][1],
                                             .itemId = i + 1, .name = "Thing" };
    }
    for (unsigned int seed = 1u; seed <= 10u; ++seed) {
        NpcActor npc;
        SpawnNpcActors(&map, &npc, 1, seed);
        Actor player = FarPlayer();
        for (int frame = 0; frame < 60 * 30; ++frame) {
            UpdateNpcActors(&npc, 1, &player, &map, NULL, 0, 1.0f / 60.0f);
            for (int i = 0; i < 4; ++i) {
                TEST_ASSERT_FALSE(BoxesOverlap(NpcBox(&npc), TileBox(side[i][0], side[i][1])));
                TEST_ASSERT_FALSE(BoxesOverlap(NpcBox(&npc), TileBox(corner[i][0], corner[i][1])));
            }
        }
    }
}

void test_UpdateNpcActors_NoOneWalksThroughAnyoneElse(void) {
    // Four strollers crowded together beside a wall and a fixed blocker
    // (an enemy): none ever overlaps another, the blocker, or the wall.
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    for (int x = 0; x < 12; ++x) map.collision[3][x] = 1;
    AddNpc(&map, 5, 4, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 6, 4, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 6, 5, NPC_PERSON_SPRITE, "");
    Rectangle enemy = { TileSpawnPosition(7, 5).x, TileSpawnPosition(7, 5).y, PLAYER_SIZE, PLAYER_SIZE };
    for (unsigned int seed = 1u; seed <= 10u; ++seed) {
        NpcActor npcs[4];
        SpawnNpcActors(&map, npcs, 4, seed);
        Actor player = ActorAtTile(11, 11, DIR_UP);
        for (int frame = 0; frame < 60 * 30; ++frame) {
            UpdateNpcActors(npcs, 4, &player, &map, &enemy, 1, 1.0f / 60.0f);
            for (int i = 0; i < 4; ++i) {
                TEST_ASSERT_FALSE(BoxCollidesTileMap(&map, NpcBox(&npcs[i]), TILE_SIZE));
                TEST_ASSERT_FALSE(BoxesOverlap(NpcBox(&npcs[i]), enemy));
                for (int j = i + 1; j < 4; ++j) {
                    TEST_ASSERT_FALSE(BoxesOverlap(NpcBox(&npcs[i]), NpcBox(&npcs[j])));
                }
            }
        }
    }
}

void test_UpdateNpcActors_BadInputIsSafe(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    NpcActor npc;
    SpawnNpcActors(&map, &npc, 1, 1u);
    Actor player = FarPlayer();
    UpdateNpcActors(NULL, 1, &player, &map, NULL, 0, 0.016f);
    UpdateNpcActors(&npc, 1, &player, NULL, NULL, 0, 0.016f);
    UpdateNpcActors(&npc, 1, NULL, &map, NULL, 0, 0.016f);   // nobody to notice
    UpdateNpcActors(&npc, 1, &player, &map, NULL, -5, 0.016f);
    const float odd[] = { NAN, INFINITY, -1.0f, 1000.0f };
    for (size_t i = 0; i < sizeof(odd) / sizeof(odd[0]); ++i) {
        for (int frame = 0; frame < 200; ++frame) {
            UpdateNpcActors(&npc, 1, &player, &map, NULL, 0, odd[i]);
        }
        TEST_ASSERT_TRUE(isfinite(npc.actor.position.x) && isfinite(npc.actor.position.y));
        TEST_ASSERT_TRUE(fabsf(npc.actor.position.x - npc.home.x) <= NPC_LEASH + 0.001f);
        TEST_ASSERT_TRUE(fabsf(npc.actor.position.y - npc.home.y) <= NPC_LEASH + 0.001f);
    }
}

static int InFront(const NpcActor *npcs, int count, Actor player) {
    return NpcInFront(npcs, count, &player);
}

void test_NpcInFront_FindsWhoThePlayerFaces(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    AddNpc(&map, 5, 8, NPC_SIGN_SPRITE, "");
    NpcActor npcs[2];
    SpawnNpcActors(&map, npcs, 2, 1u);
    // From the next tile on each side, facing the NPC.
    TEST_ASSERT_EQUAL_INT(0, InFront(npcs, 2, ActorAtTile(4, 5, DIR_RIGHT)));
    TEST_ASSERT_EQUAL_INT(0, InFront(npcs, 2, ActorAtTile(6, 5, DIR_LEFT)));
    TEST_ASSERT_EQUAL_INT(0, InFront(npcs, 2, ActorAtTile(5, 4, DIR_DOWN)));
    TEST_ASSERT_EQUAL_INT(0, InFront(npcs, 2, ActorAtTile(5, 6, DIR_UP)));
    // Between the two, it's whichever way the player faces.
    TEST_ASSERT_EQUAL_INT(1, InFront(npcs, 2, ActorAtTile(5, 7, DIR_DOWN)));
    // Facing away, or two tiles off: nobody.
    TEST_ASSERT_EQUAL_INT(-1, InFront(npcs, 2, ActorAtTile(4, 5, DIR_LEFT)));
    TEST_ASSERT_EQUAL_INT(-1, InFront(npcs, 2, ActorAtTile(3, 5, DIR_RIGHT)));
    // Anywhere in the next tile still reaches: pushed to its far edge.
    Actor far = ActorAtTile(4, 5, DIR_RIGHT);
    far.position.x = 4.0f * TILE_SIZE - far.width / 2.0f + 0.5f;  // centre just inside tile 4
    TEST_ASSERT_EQUAL_INT(0, NpcInFront(npcs, 2, &far));
    // A stroller found where it stands now, not on its map tile.
    npcs[0].actor.position.x += 28.0f;
    TEST_ASSERT_EQUAL_INT(-1, InFront(npcs, 2, ActorAtTile(5, 4, DIR_DOWN)));
    TEST_ASSERT_EQUAL_INT(0, InFront(npcs, 2, ActorAtTile(7, 5, DIR_LEFT)));
    TEST_ASSERT_EQUAL_INT(-1, NpcInFront(NULL, 2, &far));
    TEST_ASSERT_EQUAL_INT(-1, NpcInFront(npcs, 2, NULL));
}

// A chatty person: three lines for each mood.
static Chatter ChattyLines(void) {
    Chatter c;
    memset(&c, 0, sizeof(c));
    const char *words[CHATTER_MOOD_COUNT] = { "Day", "Night", "Rain" };
    for (int mood = 0; mood < CHATTER_MOOD_COUNT; ++mood) {
        c.lineCount[mood] = 3;
        for (int l = 0; l < 3; ++l) snprintf(c.lines[mood][l], sizeof(c.lines[mood][l]), "%s %d", words[mood], l);
    }
    return c;
}

void test_UpdateChatter_PeopleNearbyPipeUp(void) {
    TileMap map;
    MakeOpenMap(&map, 20, 20);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");    // near the player
    AddNpc(&map, 18, 18, NPC_PERSON_SPRITE, "");  // far away
    AddNpc(&map, 6, 6, NPC_SIGN_SPRITE, "");      // a sign, near
    NpcActor npcs[3];
    SpawnNpcActors(&map, npcs, 3, 4u);
    const Chatter chatter[3] = { ChattyLines(), ChattyLines(), ChattyLines() };
    Actor player = ActorAtTile(7, 5, DIR_LEFT);
    int spoke[3] = { 0, 0, 0 };
    for (int frame = 0; frame < (int)(60.0f * (CHATTER_FIRST_MAX + 0.5f)); ++frame) {
        UpdateChatter(npcs, chatter, 3, &player, 0, 0, 1.0f / 60.0f);
        for (int i = 0; i < 3; ++i) spoke[i] |= npcs[i].bubbleTimer > 0.0f;
    }
    TEST_ASSERT_TRUE(spoke[0]);   // within CHATTER_FIRST_MAX of arriving
    TEST_ASSERT_FALSE(spoke[1]);  // out of range
    TEST_ASSERT_FALSE(spoke[2]);  // signs never chat
}

void test_UpdateChatter_SuitsTheMomentAndVaries(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    NpcActor npc;
    SpawnNpcActors(&map, &npc, 1, 9u);
    Chatter chatter = ChattyLines();
    Actor player = ActorAtTile(6, 6, DIR_UP);
    int remarks = 0;
    int lastLine = -1;
    int prevTimer = 0;
    // Ten minutes in the rain: every remark is a rain line, never the same
    // one twice running, and remarks are spaced by at least the gap.
    float sinceLast = 1e9f;
    for (int frame = 0; frame < 60 * 600; ++frame) {
        UpdateChatter(&npc, &chatter, 1, &player, 1, 1, 1.0f / 60.0f);
        sinceLast += 1.0f / 60.0f;
        int talking = npc.bubbleTimer > 0.0f;
        if (talking && !prevTimer) {
            remarks++;
            TEST_ASSERT_EQUAL_INT(CHATTER_RAIN, npc.bubbleMood);
            TEST_ASSERT_NOT_EQUAL(lastLine, npc.bubbleLine);
            TEST_ASSERT_TRUE(npc.bubbleLine >= 0 && npc.bubbleLine < 3);
            TEST_ASSERT_TRUE(sinceLast >= CHATTER_BUBBLE_TIME + CHATTER_GAP_MIN - 0.05f);
            lastLine = npc.bubbleLine;
            sinceLast = 0.0f;
        }
        prevTimer = talking;
    }
    // Every 23.5-48.5 s: roughly 12-25 remarks in ten minutes.
    TEST_ASSERT_TRUE(remarks >= 11 && remarks <= 26);
}

void test_UpdateChatter_AtMostTwoAtOnce(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    for (int i = 0; i < 6; ++i) AddNpc(&map, 3 + i, 5, NPC_PERSON_SPRITE, "");
    NpcActor npcs[6];
    SpawnNpcActors(&map, npcs, 6, 2u);
    for (int i = 0; i < 6; ++i) npcs[i].chatterGap = 0.0f;  // all keen to talk
    Chatter chatter[6];
    for (int i = 0; i < 6; ++i) chatter[i] = ChattyLines();
    Actor player = ActorAtTile(5, 7, DIR_UP);
    int peak = 0;
    for (int frame = 0; frame < 60 * 120; ++frame) {
        UpdateChatter(npcs, chatter, 6, &player, 0, 0, 1.0f / 60.0f);
        int talking = 0;
        for (int i = 0; i < 6; ++i) talking += npcs[i].bubbleTimer > 0.0f;
        TEST_ASSERT_TRUE(talking <= CHATTER_MAX_BUBBLES);
        if (talking > peak) peak = talking;
    }
    TEST_ASSERT_EQUAL_INT(CHATTER_MAX_BUBBLES, peak);
}

void test_UpdateChatter_QuietWhenHushedOrWithNothingToSay(void) {
    TileMap map;
    MakeOpenMap(&map, 12, 12);
    AddNpc(&map, 5, 5, NPC_PERSON_SPRITE, "");
    NpcActor npc;
    SpawnNpcActors(&map, &npc, 1, 3u);
    npc.chatterGap = 0.0f;
    Chatter chatter = ChattyLines();
    Actor player = ActorAtTile(6, 5, DIR_LEFT);
    UpdateChatter(&npc, &chatter, 1, &player, 0, 0, 0.016f);
    TEST_ASSERT_TRUE(npc.bubbleTimer > 0.0f);
    HushNpc(&npc);  // the player started talking to them
    TEST_ASSERT_EQUAL_FLOAT(0.0f, npc.bubbleTimer);
    UpdateChatter(&npc, &chatter, 1, &player, 0, 0, 0.016f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, npc.bubbleTimer);  // and the gap still holds
    // Someone with nothing for the moment says nothing.
    Chatter nightOnly;
    memset(&nightOnly, 0, sizeof(nightOnly));
    nightOnly.lineCount[CHATTER_NIGHT] = 1;
    snprintf(nightOnly.lines[CHATTER_NIGHT][0], CHATTER_MAX_LINE_LEN, "Late.");
    npc.chatterGap = 0.0f;
    UpdateChatter(&npc, &nightOnly, 1, &player, 0, 0, 0.016f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, npc.bubbleTimer);
    UpdateChatter(&npc, &nightOnly, 1, &player, 1, 0, 0.016f);
    TEST_ASSERT_TRUE(npc.bubbleTimer > 0.0f);
    // Bad input is safe.
    UpdateChatter(NULL, &chatter, 1, &player, 0, 0, 0.016f);
    UpdateChatter(&npc, NULL, 1, &player, 0, 0, 0.016f);
    UpdateChatter(&npc, &chatter, 1, NULL, 0, 0, 0.016f);
    UpdateChatter(&npc, &chatter, 1, &player, 0, 0, NAN);
    HushNpc(NULL);
    TEST_ASSERT_TRUE(npc.bubbleTimer >= 0.0f && npc.bubbleTimer <= CHATTER_BUBBLE_TIME);
}

// ==================== Day and night ====================

void test_DayClock_RunsAWholeDayInDayLength(void) {
    DayClock clock;
    InitDayClock(&clock, DAY_START_HOUR);
    TEST_ASSERT_EQUAL_FLOAT(DAY_START_HOUR, clock.hour);
    TEST_ASSERT_EQUAL_INT(0, clock.day);
    for (int frame = 0; frame < (int)(DAY_LENGTH * 60.0f); ++frame) AdvanceDayClock(&clock, 1.0f / 60.0f);
    // Round again (to within a minute or so: 57,600 small float steps
    // round a little each).
    TEST_ASSERT_FLOAT_WITHIN(0.03f, DAY_START_HOUR, clock.hour);
    TEST_ASSERT_EQUAL_INT(1, clock.day);                            // past one midnight
    AdvanceDayClock(&clock, DAY_LENGTH / 2.0f);                     // half a day on
    TEST_ASSERT_FLOAT_WITHIN(0.03f, DAY_START_HOUR + 12.0f, clock.hour);
    // A huge step moves at most a day; bad steps don't move it.
    AdvanceDayClock(&clock, 1e9f);
    TEST_ASSERT_TRUE(clock.hour >= 0.0f && clock.hour < 24.0f);
    TEST_ASSERT_EQUAL_INT(2, clock.day);
    float hour = clock.hour;
    AdvanceDayClock(&clock, NAN);
    AdvanceDayClock(&clock, -5.0f);
    AdvanceDayClock(&clock, INFINITY);
    TEST_ASSERT_EQUAL_FLOAT(hour, clock.hour);
    InitDayClock(&clock, 30.0f);  // wraps
    TEST_ASSERT_EQUAL_FLOAT(6.0f, clock.hour);
    InitDayClock(&clock, -1.0f);
    TEST_ASSERT_EQUAL_FLOAT(23.0f, clock.hour);
    InitDayClock(&clock, NAN);
    TEST_ASSERT_EQUAL_FLOAT(DAY_START_HOUR, clock.hour);
    InitDayClock(NULL, 1.0f);  // must not crash
    AdvanceDayClock(NULL, 1.0f);
}

void test_NightAmount_DarkAtNightLightByDay(void) {
    TEST_ASSERT_EQUAL_FLOAT(0.0f, NightAmount(12.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, NightAmount(8.0f));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, NightAmount(17.5f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, NightAmount(0.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, NightAmount(3.0f));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, NightAmount(22.0f));
    // Dawn lightens and dusk darkens steadily, minute by minute.
    for (float h = 5.0f; h < 7.0f; h += 1.0f / 60.0f) TEST_ASSERT_TRUE(NightAmount(h + 1.0f / 60.0f) <= NightAmount(h));
    for (float h = 18.0f; h < 21.0f; h += 1.0f / 60.0f) TEST_ASSERT_TRUE(NightAmount(h + 1.0f / 60.0f) >= NightAmount(h));
    TEST_ASSERT_TRUE(NightAmount(6.0f) > 0.0f && NightAmount(6.0f) < 1.0f);
    TEST_ASSERT_EQUAL_FLOAT(NightAmount(1.0f), NightAmount(25.0f));  // wraps
    TEST_ASSERT_TRUE(isfinite(NightAmount(NAN)));
}

void test_DaylightTint_WhiteByDayBlueAtNightAndSmooth(void) {
    Color noon = DaylightTint(12.0f);
    TEST_ASSERT_EQUAL_UINT8(255, noon.r);
    TEST_ASSERT_EQUAL_UINT8(255, noon.g);
    TEST_ASSERT_EQUAL_UINT8(255, noon.b);
    Color midnight = DaylightTint(0.0f);
    TEST_ASSERT_TRUE(midnight.b > midnight.r && midnight.r < 128);  // dark and blue
    Color dusk = DaylightTint(19.0f);
    TEST_ASSERT_TRUE(dusk.r > dusk.b);                               // warm
    // No jumps: a minute never changes any channel by more than a little,
    // including across midnight.
    for (int minute = 0; minute <= 24 * 60; ++minute) {
        Color a = DaylightTint((float)minute / 60.0f);
        Color b = DaylightTint((float)(minute + 1) / 60.0f);
        TEST_ASSERT_TRUE(abs(a.r - b.r) <= 3 && abs(a.g - b.g) <= 3 && abs(a.b - b.b) <= 3);
        TEST_ASSERT_EQUAL_UINT8(255, a.a);
    }
    Color wrapped = DaylightTint(24.0f);
    TEST_ASSERT_EQUAL_UINT8(midnight.b, wrapped.b);
}

void test_FormatClock_TwentyFourHourTime(void) {
    char text[8];
    TEST_ASSERT_EQUAL_STRING("09:30", FormatClock(9.5f, text, (int)sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("00:00", FormatClock(0.0f, text, (int)sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("23:59", FormatClock(23.999f, text, (int)sizeof(text)));
    TEST_ASSERT_EQUAL_STRING("01:00", FormatClock(25.0f, text, (int)sizeof(text)));
    char tiny[3] = "xx";
    TEST_ASSERT_EQUAL_STRING("", FormatClock(9.0f, tiny, (int)sizeof(tiny)));
    TEST_ASSERT_NULL(FormatClock(9.0f, NULL, 8));
}

// ==================== Particles ====================

static int CountKind(const ParticleSystem *ps, ParticleKind kind) {
    int n = 0;
    for (int i = 0; i < ps->count; ++i) n += ps->particles[i].kind == kind;
    return n;
}

void test_EmitParticle_DropsWhenFullOrInvalid(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 0u);
    TEST_ASSERT_EQUAL_INT(0, ps.count);
    TEST_ASSERT_NOT_EQUAL(0u, ps.rng);
    Vector2 at = { 10.0f, 10.0f };
    Vector2 still = { 0.0f, 0.0f };
    TEST_ASSERT_FALSE(EmitParticle(&ps, PARTICLE_DUST, (Vector2){ NAN, 0.0f }, still, 1.0f));
    TEST_ASSERT_FALSE(EmitParticle(&ps, PARTICLE_DUST, at, (Vector2){ 0.0f, INFINITY }, 1.0f));
    TEST_ASSERT_FALSE(EmitParticle(&ps, PARTICLE_DUST, at, still, 0.0f));
    TEST_ASSERT_FALSE(EmitParticle(&ps, PARTICLE_DUST, at, still, NAN));
    TEST_ASSERT_FALSE(EmitParticle(NULL, PARTICLE_DUST, at, still, 1.0f));
    for (int i = 0; i < MAX_PARTICLES; ++i) {
        TEST_ASSERT_TRUE(EmitParticle(&ps, PARTICLE_DUST, at, still, 1.0f));
    }
    TEST_ASSERT_FALSE(EmitParticle(&ps, PARTICLE_DUST, at, still, 1.0f));
    TEST_ASSERT_EQUAL_INT(MAX_PARTICLES, ps.count);
    TEST_ASSERT_EQUAL_INT(0, EmitBurst(&ps, PARTICLE_SPLAT, at, 5, 50.0f, 1.0f));
    ClearParticles(&ps);
    TEST_ASSERT_EQUAL_INT(0, ps.count);
}

void test_EmitBurst_FliesOutThenSettlesAndExpires(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 4u);
    Vector2 centre = { 100.0f, 100.0f };
    TEST_ASSERT_EQUAL_INT(12, EmitBurst(&ps, PARTICLE_SPLAT, centre, 12, 90.0f, 0.5f));
    UpdateParticles(&ps, 0.1f);
    int spread = 0;
    for (int i = 0; i < ps.count; ++i) {
        const Particle *p = &ps.particles[i];
        float d = hypotf(p->position.x - centre.x, p->position.y - centre.y);
        TEST_ASSERT_TRUE(d <= 90.0f * 0.1f + 0.01f);  // no faster than speed
        spread += d > 1.0f;
        TEST_ASSERT_TRUE(ParticleAlpha(p) > 0.0f && ParticleAlpha(p) <= 1.0f);
    }
    TEST_ASSERT_TRUE(spread > 6);
    // Slowing down: the second tenth of a second covers less ground.
    float speedBefore = hypotf(ps.particles[0].velocity.x, ps.particles[0].velocity.y);
    UpdateParticles(&ps, 0.1f);
    TEST_ASSERT_TRUE(hypotf(ps.particles[0].velocity.x, ps.particles[0].velocity.y) < speedBefore);
    UpdateParticles(&ps, 0.5f);  // past every life (at most 0.5 s)
    TEST_ASSERT_EQUAL_INT(0, ps.count);
}

void test_EmitFootDust_OnlyWhileMovingAtItsRhythm(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 2u);
    Actor walker = ActorAtTile(3, 3, DIR_RIGHT);
    for (int frame = 0; frame < 60; ++frame) EmitFootDust(&ps, &walker, 0, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_INT(0, ps.count);  // standing: no dust
    EmitFootDust(&ps, &walker, 1, 1.0f / 60.0f);
    TEST_ASSERT_EQUAL_INT(1, ps.count);  // the first step puffs at once
    for (int frame = 1; frame < 60; ++frame) EmitFootDust(&ps, &walker, 1, 1.0f / 60.0f);
    // A second of walking: one puff every FOOT_DUST_INTERVAL.
    int expected = (int)(1.0f / FOOT_DUST_INTERVAL) + 1;
    TEST_ASSERT_INT_WITHIN(1, expected, CountKind(&ps, PARTICLE_DUST));
    // At the feet: the bottom of the box, near its middle.
    const Particle *p = &ps.particles[0];
    TEST_ASSERT_FLOAT_WITHIN(5.0f, walker.position.x + walker.width / 2.0f, p->position.x);
    TEST_ASSERT_FLOAT_WITHIN(3.0f, walker.position.y + walker.height, p->position.y);
    EmitFootDust(&ps, NULL, 1, 1.0f);  // must not crash
    EmitFootDust(&ps, &walker, 1, NAN);
}

void test_UpdateAmbient_KeepsTheViewStocked(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 8u);
    Rectangle view = { 100.0f, 200.0f, 600.0f, 300.0f };
    const AmbientKind kinds[] = { AMBIENT_BUTTERFLIES, AMBIENT_FIREFLIES, AMBIENT_DUST };
    const ParticleKind particleOf[] = { PARTICLE_BUTTERFLY, PARTICLE_FIREFLY, PARTICLE_MOTE };
    for (int k = 0; k < 3; ++k) {
        ClearParticles(&ps);
        TEST_ASSERT_TRUE(AmbientTarget(kinds[k]) > 0);
        UpdateAmbient(&ps, kinds[k], view);
        TEST_ASSERT_EQUAL_INT(AmbientTarget(kinds[k]), CountKind(&ps, particleOf[k]));
        for (int i = 0; i < ps.count; ++i) {
            Vector2 at = ps.particles[i].position;
            TEST_ASSERT_TRUE(at.x >= view.x && at.x <= view.x + view.width);
            TEST_ASSERT_TRUE(at.y >= view.y && at.y <= view.y + view.height);
        }
        // Topping up again adds nothing while they're all still in view.
        UpdateAmbient(&ps, kinds[k], view);
        TEST_ASSERT_EQUAL_INT(AmbientTarget(kinds[k]), ps.count);
    }
    // Walk far away: the old ones go, and the new view is stocked instead.
    Rectangle away = { 5000.0f, 5000.0f, 600.0f, 300.0f };
    UpdateAmbient(&ps, AMBIENT_DUST, away);
    TEST_ASSERT_EQUAL_INT(AmbientTarget(AMBIENT_DUST), ps.count);
    for (int i = 0; i < ps.count; ++i) TEST_ASSERT_TRUE(ps.particles[i].position.x >= 5000.0f);
}

void test_UpdateAmbient_NoneLeavesBurstsAlone(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 8u);
    Rectangle view = { 0.0f, 0.0f, 600.0f, 300.0f };
    EmitBurst(&ps, PARTICLE_SPARKLE, (Vector2){ 9000.0f, 9000.0f }, 4, 10.0f, 1.0f);
    UpdateAmbient(&ps, AMBIENT_NONE, view);
    TEST_ASSERT_EQUAL_INT(0, AmbientTarget(AMBIENT_NONE));
    // Bursts aren't ambient: kept even far outside the view.
    TEST_ASSERT_EQUAL_INT(4, ps.count);
    // A view that isn't a real rectangle is ignored.
    UpdateAmbient(&ps, AMBIENT_DUST, (Rectangle){ 0.0f, 0.0f, 0.0f, 300.0f });
    UpdateAmbient(&ps, AMBIENT_DUST, (Rectangle){ NAN, 0.0f, 600.0f, 300.0f });
    TEST_ASSERT_EQUAL_INT(4, ps.count);
    UpdateAmbient(NULL, AMBIENT_DUST, view);  // must not crash
}

void test_ParticleAlpha_AmbientFadesInAndOut(void) {
    Particle mote = { .kind = PARTICLE_MOTE, .life = 8.0f };
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ParticleAlpha(&mote));       // just born
    mote.age = 4.0f;
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ParticleAlpha(&mote));       // midlife
    mote.age = 7.9f;
    TEST_ASSERT_TRUE(ParticleAlpha(&mote) < 0.2f);             // nearly gone
    Particle splat = { .kind = PARTICLE_SPLAT, .life = 0.4f };
    TEST_ASSERT_EQUAL_FLOAT(1.0f, ParticleAlpha(&splat));      // bursts start solid
    splat.age = 0.3f;
    TEST_ASSERT_FLOAT_WITHIN(0.01f, 0.25f, ParticleAlpha(&splat));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ParticleAlpha(NULL));
    Particle broken = { .kind = PARTICLE_MOTE, .life = 0.0f };
    TEST_ASSERT_EQUAL_FLOAT(0.0f, ParticleAlpha(&broken));
}

void test_UpdateParticles_BadDeltaIsSafe(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 5u);
    UpdateAmbient(&ps, AMBIENT_BUTTERFLIES, (Rectangle){ 0.0f, 0.0f, 600.0f, 300.0f });
    int before = ps.count;
    UpdateParticles(&ps, NAN);
    UpdateParticles(&ps, -1.0f);
    UpdateParticles(&ps, INFINITY);
    TEST_ASSERT_EQUAL_INT(before, ps.count);  // none aged, none moved off
    for (int i = 0; i < ps.count; ++i) {
        TEST_ASSERT_TRUE(isfinite(ps.particles[i].position.x));
        TEST_ASSERT_EQUAL_FLOAT(0.0f, ps.particles[i].age);
    }
    UpdateParticles(NULL, 0.1f);  // must not crash
}

// ==================== Weather ====================

void test_InitWeather_StartsSetInAndVaries(void) {
    int seen[WEATHER_KIND_COUNT] = { 0 };
    for (unsigned int seed = 0u; seed < 200u; ++seed) {
        Weather w;
        InitWeather(&w, seed);
        TEST_ASSERT_TRUE((int)w.kind >= 0 && w.kind < WEATHER_KIND_COUNT);
        TEST_ASSERT_EQUAL_FLOAT(1.0f, w.strength);
        TEST_ASSERT_FALSE(w.fadingOut);
        TEST_ASSERT_NOT_EQUAL(0u, w.rng);
        seen[w.kind]++;
    }
    // Every kind turns up, and clear skies are the most common.
    for (int k = 0; k < WEATHER_KIND_COUNT; ++k) TEST_ASSERT_TRUE(seen[k] > 0);
    for (int k = 1; k < WEATHER_KIND_COUNT; ++k) TEST_ASSERT_TRUE(seen[WEATHER_CLEAR] > seen[k]);
}

void test_UpdateWeather_ChangesThroughAGradualFade(void) {
    Weather w;
    InitWeather(&w, 11u);
    SetWeather(&w, WEATHER_RAIN);
    float dt = 1.0f / 30.0f;
    int changes = 0;
    int hadToFade = 0;
    float lastRain = WeatherRain(&w);
    // Two hours of weather in 1/30 s steps.
    for (int frame = 0; frame < 30 * 60 * 120; ++frame) {
        WeatherKind before = w.kind;
        UpdateWeather(&w, dt);
        TEST_ASSERT_TRUE(w.strength >= 0.0f && w.strength <= 1.0f);
        if (w.kind != before) {
            changes++;
            // A new weather starts from nothing, and differs from the last.
            TEST_ASSERT_EQUAL_FLOAT(0.0f, w.strength);
            TEST_ASSERT_NOT_EQUAL(before, w.kind);
            hadToFade = 1;
        }
        // Rain never jumps: a frame changes it by at most one frame's fade.
        float rain = WeatherRain(&w);
        TEST_ASSERT_TRUE(fabsf(rain - lastRain) <= dt / WEATHER_FADE_TIME + 0.0001f);
        lastRain = rain;
    }
    TEST_ASSERT_TRUE(hadToFade);
    // Spells last 1-5 minutes, so two hours sees many changes but not
    // constant ones.
    TEST_ASSERT_TRUE(changes >= 20 && changes <= 130);
}

void test_UpdateWeather_SpellsLastTheirLength(void) {
    Weather w;
    InitWeather(&w, 5u);
    SetWeather(&w, WEATHER_FOG);
    TEST_ASSERT_TRUE(w.spellTimer >= WEATHER_SPELL_MIN && w.spellTimer <= WEATHER_SPELL_MAX);
    // Still fog, fully in, just before the spell ends.
    float spell = w.spellTimer;
    for (float t = 0.0f; t < spell - 1.0f; t += 0.5f) UpdateWeather(&w, 0.5f);
    TEST_ASSERT_EQUAL_INT(WEATHER_FOG, w.kind);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, WeatherFog(&w));
    SetWeather(&w, WEATHER_CLEAR);
    TEST_ASSERT_TRUE(w.spellTimer >= WEATHER_CLEAR_MIN && w.spellTimer <= WEATHER_CLEAR_MAX);
}

void test_UpdateWeather_OnlyStormsStrikeLightning(void) {
    const WeatherKind calm[] = { WEATHER_CLEAR, WEATHER_RAIN, WEATHER_FOG };
    for (size_t k = 0; k < 3; ++k) {
        Weather w;
        InitWeather(&w, 2u);
        SetWeather(&w, calm[k]);
        w.spellTimer = 1e9f;  // hold it
        for (int frame = 0; frame < 60 * 60; ++frame) {
            UpdateWeather(&w, 1.0f / 60.0f);
            TEST_ASSERT_EQUAL_FLOAT(0.0f, w.flash);
        }
    }
    Weather storm;
    InitWeather(&storm, 2u);
    SetWeather(&storm, WEATHER_STORM);
    storm.spellTimer = 1e9f;
    int strikes = 0;
    float lastFlash = 0.0f;
    for (int frame = 0; frame < 60 * 60; ++frame) {  // a minute of storm
        UpdateWeather(&storm, 1.0f / 60.0f);
        TEST_ASSERT_TRUE(storm.flash >= 0.0f && storm.flash <= 1.0f);
        if (storm.flash > lastFlash) strikes++;
        lastFlash = storm.flash;
    }
    // A strike every 4-12 seconds.
    TEST_ASSERT_TRUE(strikes >= (int)(60.0f / LIGHTNING_MAX_GAP) && strikes <= (int)(60.0f / LIGHTNING_MIN_GAP) + 1);
}

void test_Weather_RainFogAndGloomByKind(void) {
    Weather w;
    InitWeather(&w, 1u);
    SetWeather(&w, WEATHER_CLEAR);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherRain(&w));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherFog(&w));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherGloom(&w));
    SetWeather(&w, WEATHER_RAIN);
    float rain = WeatherRain(&w);
    float rainGloom = WeatherGloom(&w);
    TEST_ASSERT_TRUE(rain > 0.0f && rain < 1.0f);
    SetWeather(&w, WEATHER_STORM);
    TEST_ASSERT_EQUAL_FLOAT(1.0f, WeatherRain(&w));   // storms pour harder
    TEST_ASSERT_TRUE(WeatherGloom(&w) > rainGloom);   // and are darker
    SetWeather(&w, WEATHER_FOG);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherRain(&w));
    TEST_ASSERT_EQUAL_FLOAT(1.0f, WeatherFog(&w));
    w.strength = 0.5f;  // half set in: half as thick
    TEST_ASSERT_EQUAL_FLOAT(0.5f, WeatherFog(&w));
    TEST_ASSERT_EQUAL_STRING("storm", WeatherName(WEATHER_STORM));
    TEST_ASSERT_EQUAL_STRING("unknown", WeatherName(WEATHER_KIND_COUNT));
}

void test_Weather_BadInputIsSafe(void) {
    Weather w;
    InitWeather(&w, 0u);
    TEST_ASSERT_NOT_EQUAL(0u, w.rng);
    WeatherKind before = w.kind;
    SetWeather(&w, WEATHER_KIND_COUNT);         // out of range: ignored
    SetWeather(&w, (WeatherKind)-1);
    TEST_ASSERT_EQUAL_INT(before, w.kind);
    float timer = w.spellTimer;
    UpdateWeather(&w, NAN);
    UpdateWeather(&w, -10.0f);
    UpdateWeather(&w, INFINITY);
    TEST_ASSERT_EQUAL_FLOAT(timer, w.spellTimer);  // no time passed
    w.strength = NAN;
    TEST_ASSERT_TRUE(isfinite(WeatherRain(&w)) && isfinite(WeatherFog(&w)) && isfinite(WeatherGloom(&w)));
    InitWeather(NULL, 1u);  // none of these crash
    SetWeather(NULL, WEATHER_RAIN);
    UpdateWeather(NULL, 1.0f);
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherRain(NULL));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherFog(NULL));
    TEST_ASSERT_EQUAL_FLOAT(0.0f, WeatherGloom(NULL));
}

void test_EmitRainSplashes_FollowTheRain(void) {
    static ParticleSystem ps;
    InitParticles(&ps, 6u);
    Rectangle view = { 100.0f, 50.0f, 600.0f, 300.0f };
    // A second of the heaviest rain makes about RAIN_SPLASH_RATE splashes.
    for (int frame = 0; frame < 60; ++frame) EmitRainSplashes(&ps, view, 1.0f, 1.0f / 60.0f);
    int heavy = CountKind(&ps, PARTICLE_SPLASH);
    TEST_ASSERT_INT_WITHIN(2, (int)RAIN_SPLASH_RATE, heavy);
    for (int i = 0; i < ps.count; ++i) {
        Vector2 at = ps.particles[i].position;
        TEST_ASSERT_TRUE(at.x >= view.x && at.x <= view.x + view.width);
        TEST_ASSERT_TRUE(at.y >= view.y && at.y <= view.y + view.height);
    }
    // Light rain splashes less, but still does (the fraction carries over).
    ClearParticles(&ps);
    for (int frame = 0; frame < 60; ++frame) EmitRainSplashes(&ps, view, 0.1f, 1.0f / 60.0f);
    int light = CountKind(&ps, PARTICLE_SPLASH);
    TEST_ASSERT_INT_WITHIN(2, (int)(RAIN_SPLASH_RATE * 0.1f), light);
    // No rain, odd rain or a bad view: none.
    ClearParticles(&ps);
    EmitRainSplashes(&ps, view, 0.0f, 1.0f);
    EmitRainSplashes(&ps, view, NAN, 1.0f);
    EmitRainSplashes(&ps, (Rectangle){ 0.0f, 0.0f, -5.0f, 10.0f }, 1.0f, 1.0f);
    TEST_ASSERT_EQUAL_INT(0, ps.count);
    // One huge frame owes at most a second's worth.
    EmitRainSplashes(&ps, view, 1.0f, 1000.0f);
    TEST_ASSERT_TRUE(ps.count <= (int)RAIN_SPLASH_RATE);
    // Splashes stay put and are gone after their short life.
    UpdateParticles(&ps, RAIN_SPLASH_LIFE);
    TEST_ASSERT_EQUAL_INT(0, ps.count);
    EmitRainSplashes(NULL, view, 1.0f, 1.0f);  // must not crash
}

void test_CommitAtomicWrite_SyncsAndReplaces(void) {
    char dir[TEST_DIR_SIZE];
    TEST_ASSERT_NOT_NULL(MakeTempDir(dir, sizeof(dir), "purpletest"));
    char path[TEST_PATH_SIZE], tmp[160];
    snprintf(path, sizeof(path), "%s/f.txt", dir);
    for (int round = 0; round < 2; ++round) {
        FILE *fp = BeginAtomicWrite(path, tmp, sizeof(tmp));
        TEST_ASSERT_NOT_NULL(fp);
        fprintf(fp, "round %d\n", round);
        TEST_ASSERT_TRUE(CommitAtomicWrite(fp, tmp, path));
        TEST_ASSERT_FALSE(file_exists(tmp));
    }
    FILE *fp = fopen(path, "r");
    TEST_ASSERT_NOT_NULL(fp);
    char line[32];
    TEST_ASSERT_EQUAL_INT(READLINE_OK, ReadLine(fp, line, sizeof(line)));
    TEST_ASSERT_EQUAL_STRING("round 1", line);
    fclose(fp);
}

// ==================== Art assets ====================

void test_KenneySheets_LoadWithExpectedLayout(void) {
    // main.c's ART_* indices assume 12x11 tiles of 16px, packed (no
    // spacing): a different sheet would silently draw the wrong tiles.
    const char *sheets[] = { "kenney/tiny-dungeon.png", "kenney/tiny-town.png" };
    for (size_t i = 0; i < sizeof(sheets) / sizeof(sheets[0]); ++i) {
        char path[512];
        snprintf(path, sizeof(path), "%s/%s", find_resource_directory(), sheets[i]);
        Image img = LoadImage(path);  // CPU-side only: no window/GPU needed
        TEST_MSAN_UNPOISON(&img, sizeof(img));  // filled in by raylib
        TEST_ASSERT_NOT_NULL_MESSAGE(img.data, sheets[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(12 * 16, img.width, sheets[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(11 * 16, img.height, sheets[i]);
        UnloadImage(img);
    }
    char license[512];
    snprintf(license, sizeof(license), "%s/KENNEY-LICENSE.txt", find_resource_directory());
    TEST_ASSERT_TRUE(file_exists(license));
}


// ==================== Art ids, OVERLAY, NPC sprites ====================

void test_DecodeTileArt_MapsIdsToSheets(void) {
    int index = -1;
    TEST_ASSERT_EQUAL_INT(ART_SHEET_NONE, DecodeTileArt(0, &index));
    TEST_ASSERT_EQUAL_INT(-1, index);  // untouched for unknown ids
    TEST_ASSERT_EQUAL_INT(ART_SHEET_NONE, DecodeTileArt(999, &index));
    TEST_ASSERT_EQUAL_INT(ART_SHEET_TOWN, DecodeTileArt(1000, &index));
    TEST_ASSERT_EQUAL_INT(0, index);
    TEST_ASSERT_EQUAL_INT(ART_SHEET_TOWN, DecodeTileArt(1131, &index));
    TEST_ASSERT_EQUAL_INT(131, index);
    TEST_ASSERT_EQUAL_INT(ART_SHEET_NONE, DecodeTileArt(1132, &index));
    TEST_ASSERT_EQUAL_INT(ART_SHEET_DUNGEON, DecodeTileArt(2084, &index));
    TEST_ASSERT_EQUAL_INT(84, index);
    TEST_ASSERT_EQUAL_INT(ART_SHEET_NONE, DecodeTileArt(2132, &index));
    TEST_ASSERT_EQUAL_INT(ART_SHEET_NONE, DecodeTileArt(-1, &index));
    TEST_ASSERT_EQUAL_INT(ART_SHEET_DUNGEON, DecodeTileArt(2000, NULL));
}

void test_LoadTileMap_AcceptsFourDigitTileIds(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n1025,9999\nCOLLISION\n0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_UINT16(1025, map.tiles[0][0]);
    TEST_ASSERT_EQUAL_UINT16(9999, map.tiles[0][1]);
}

void test_LoadTileMap_RejectsTileIdOverMax(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 2\nHEIGHT 1\nTILES\n0,10000\nCOLLISION\n0,0\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_FALSE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(0, map.width);
}

void test_LoadTileMap_OverlayIsOptional(void) {
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, TestRoomMapPath()));
    for (int y = 0; y < map.height; ++y) {
        for (int x = 0; x < map.width; ++x) TEST_ASSERT_EQUAL_UINT16(0, map.overlay[y][x]);
    }
}

void test_LoadTileMap_ParsesOverlay(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 2\nTILES\n1000,1000,1000\n1000,1000,1000\n"
        "COLLISION\n0,1,0\n0,0,0\nOVERLAY\n0,1016,0\n1081,0,2082\n"
        "WARPS\n0\nNPCS\n0\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_UINT16(0, map.overlay[0][0]);
    TEST_ASSERT_EQUAL_UINT16(1016, map.overlay[0][1]);
    TEST_ASSERT_EQUAL_UINT16(1081, map.overlay[1][0]);
    TEST_ASSERT_EQUAL_UINT16(2082, map.overlay[1][2]);
    TEST_ASSERT_EQUAL_UINT8(1, map.collision[0][1]);
}

void test_LoadTileMap_RejectsBadOverlay(void) {
    const char *bodies[] = {
        "OVERLAY\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n0\n",          // missing a row
        "OVERLAY\n0,0\n0\nWARPS\n0\nNPCS\n0\nITEMS\n0\n",       // short row
        "OVERLAY\n0,0\n0,10000\nWARPS\n0\nNPCS\n0\nITEMS\n0\n", // id over max
        "OVERLAY\n0,0\n0,-1\nWARPS\n0\nNPCS\n0\nITEMS\n0\n",    // negative
        "OVERLAYS\n0,0\n0,0\nWARPS\n0\nNPCS\n0\nITEMS\n0\n",    // misspelled marker
        "OVERLAY\n0,0\n0,0\nNPCS\n0\nITEMS\n0\n",               // WARPS missing after it
        "OVERLAY\n0,0\n0,0\n",                                  // EOF after it
    };
    for (size_t i = 0; i < sizeof(bodies) / sizeof(bodies[0]); ++i) {
        char text[512];
        snprintf(text, sizeof(text), "WIDTH 2\nHEIGHT 2\nTILES\n0,0\n0,0\nCOLLISION\n0,0\n0,0\n%s",
                 bodies[i]);
        const char *path = WriteTempMapFile(text);
        TEST_ASSERT_NOT_NULL(path);
        TileMap map;
        TEST_ASSERT_FALSE_MESSAGE(LoadTileMap(&map, path), bodies[i]);
        TEST_ASSERT_EQUAL_INT(0, map.width);
    }
}

void test_LoadTileMap_NpcSpriteIsOptional(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 4\nHEIGHT 1\nTILES\n0,0,0,0\nCOLLISION\n0,0,0,0\nWARPS\n0\n"
        "NPCS\n2\n0,0,dialogue/mayor.txt\n2,0,dialogue/child.txt,2098\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(2, map.npcCount);
    TEST_ASSERT_EQUAL_INT(0, map.npcs[0].sprite);
    TEST_ASSERT_EQUAL_STRING("dialogue/mayor.txt", map.npcs[0].dialogueFile);
    TEST_ASSERT_EQUAL_INT(2098, map.npcs[1].sprite);
    TEST_ASSERT_EQUAL_STRING("dialogue/child.txt", map.npcs[1].dialogueFile);
}

void test_LoadTileMap_RejectsBadNpcSprite(void) {
    const char *lines[] = {
        "0,0,dialogue/a.txt,10000",
        "0,0,dialogue/a.txt,-1",
        "0,0,dialogue/a.txt,abc",
        "0,0,dialogue/a.txt,",
        "0,0,dialogue/a.txt,1000,",
        "0,0,dialogue/a.txt,1000,general,1",
        "0,0,dialogue/a.txt,1000,a_shop_name_too_long",
    };
    for (size_t i = 0; i < sizeof(lines) / sizeof(lines[0]); ++i) {
        char text[256];
        snprintf(text, sizeof(text),
                 "WIDTH 1\nHEIGHT 1\nTILES\n0\nCOLLISION\n0\nWARPS\n0\nNPCS\n1\n%s\nITEMS\n0\n",
                 lines[i]);
        const char *path = WriteTempMapFile(text);
        TEST_ASSERT_NOT_NULL(path);
        TileMap map;
        TEST_ASSERT_FALSE_MESSAGE(LoadTileMap(&map, path), lines[i]);
    }
}

void test_LoadTileMap_AcceptsMaxNpcs(void) {
    char text[2048];
    // Each snprintf's return is checked before it moves the write position,
    // so a larger TILEMAP_MAX_NPCS fails the test instead of overflowing text.
    size_t used = 0;
    int n = snprintf(text, sizeof(text),
                     "WIDTH 24\nHEIGHT 1\nTILES\n0%s\nCOLLISION\n0%s\nWARPS\n0\nNPCS\n%d\n",
                     ",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0",
                     ",0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0,0", TILEMAP_MAX_NPCS);
    TEST_ASSERT_TRUE(n >= 0 && (size_t)n < sizeof(text) - used);
    used += (size_t)n;
    for (int i = 0; i < TILEMAP_MAX_NPCS; ++i) {
        n = snprintf(text + used, sizeof(text) - used, "%d,0,dialogue/a.txt,%d\n", i, 2084 + i);
        TEST_ASSERT_TRUE(n >= 0 && (size_t)n < sizeof(text) - used);
        used += (size_t)n;
    }
    n = snprintf(text + used, sizeof(text) - used, "ITEMS\n0\n");
    TEST_ASSERT_TRUE(n >= 0 && (size_t)n < sizeof(text) - used);
    const char *path = WriteTempMapFile(text);
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_TRUE(LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_INT(TILEMAP_MAX_NPCS, map.npcCount);
    TEST_ASSERT_EQUAL_INT(2084 + TILEMAP_MAX_NPCS - 1, map.npcs[TILEMAP_MAX_NPCS - 1].sprite);
}


// ==================== Corner assist ====================

// A 5x4 map whose row 1 is wall except for a one-tile opening at x=2.
static void MakeDoorwayMap(TileMap *map) {
    memset(map, 0, sizeof(*map));
    map->width = 5;
    map->height = 4;
    for (int x = 0; x < 5; ++x) map->collision[1][x] = (x != 2);
}

// Walk `steps` frames of (dx, dy) with corner assist.
static void WalkAssisted(Actor *a, float dx, float dy, int steps, const TileMap *map,
                         const Rectangle *blockers, int count) {
    for (int i = 0; i < steps; ++i) {
        MoveActorWithCornerAssist(a, dx, dy, map, TILE_SIZE, blockers, count);
    }
}

void test_CornerAssist_SlidesIntoDoorwayWhenOffCentre(void) {
    TileMap map;
    MakeDoorwayMap(&map);
    // Standing below the opening but 10 px left of centre: a plain move up
    // is stopped by the wall's corner.
    Actor plain = ActorAtTile(2, 2, DIR_UP);
    plain.position.x -= 10.0f;
    Actor assisted = plain;
    for (int i = 0; i < 40; ++i) MoveActor(&plain, 0.0f, -3.0f, &map, TILE_SIZE);
    TEST_ASSERT_TRUE(plain.position.y >= 2.0f * TILE_SIZE);

    WalkAssisted(&assisted, 0.0f, -3.0f, 40, &map, NULL, 0);
    TEST_ASSERT_TRUE(assisted.position.y < 1.0f * TILE_SIZE);  // through to row 0
    // It slid only as far as needed to fit the opening.
    TEST_ASSERT_TRUE(assisted.position.x >= 2.0f * TILE_SIZE);
    TEST_ASSERT_TRUE(assisted.position.x + PLAYER_SIZE <= 3.0f * TILE_SIZE);
}

void test_CornerAssist_SlidesFromEitherSide(void) {
    TileMap map;
    MakeDoorwayMap(&map);
    Actor a = ActorAtTile(2, 2, DIR_UP);
    a.position.x += 12.0f;  // right of centre, centre still in the opening's column
    WalkAssisted(&a, 0.0f, -3.0f, 40, &map, NULL, 0);
    TEST_ASSERT_TRUE(a.position.y < 1.0f * TILE_SIZE);
}

void test_CornerAssist_NoSlideWhenOpeningNotAhead(void) {
    // Centre under a wall tile (x=1): nothing ahead is open, so no slide.
    TileMap map;
    MakeDoorwayMap(&map);
    Actor a = ActorAtTile(1, 2, DIR_UP);
    Vector2 start = a.position;
    WalkAssisted(&a, 0.0f, -3.0f, 20, &map, NULL, 0);
    TEST_ASSERT_EQUAL_FLOAT(start.x, a.position.x);
    TEST_ASSERT_TRUE(a.position.y >= 2.0f * TILE_SIZE);
}

void test_CornerAssist_NoSlideWhenBlockerInOpening(void) {
    TileMap map;
    MakeDoorwayMap(&map);
    Rectangle npc = { TileSpawnPosition(2, 1).x, TileSpawnPosition(2, 1).y,
                      PLAYER_SIZE, PLAYER_SIZE };
    Actor a = ActorAtTile(2, 2, DIR_UP);
    a.position.x -= 10.0f;
    Vector2 start = a.position;
    WalkAssisted(&a, 0.0f, -3.0f, 20, &map, &npc, 1);
    TEST_ASSERT_EQUAL_FLOAT(start.x, a.position.x);
}

void test_CornerAssist_UnblockedMoveIsUnchanged(void) {
    // In the open, corner assist moves exactly like MoveActorWithBlockers.
    TileMap map;
    MakeOpenMap(&map, 6, 6);
    Actor a = ActorAtTile(2, 2, DIR_UP);
    a.position.x += 5.0f;
    Actor b = a;
    MoveActorWithCornerAssist(&a, 0.0f, -3.0f, &map, TILE_SIZE, NULL, 0);
    MoveActorWithBlockers(&b, 0.0f, -3.0f, &map, TILE_SIZE, NULL, 0);
    TEST_ASSERT_EQUAL_FLOAT(b.position.x, a.position.x);
    TEST_ASSERT_EQUAL_FLOAT(b.position.y, a.position.y);
}

void test_CornerAssist_WorksHorizontallyAndIgnoresDiagonalsAndNull(void) {
    // A wall column at x=1 with an opening at y=2.
    TileMap map;
    memset(&map, 0, sizeof(map));
    map.width = 4;
    map.height = 5;
    for (int y = 0; y < 5; ++y) map.collision[y][1] = (y != 2);
    Actor a = ActorAtTile(2, 2, DIR_LEFT);
    a.position.y += 9.0f;
    WalkAssisted(&a, -3.0f, 0.0f, 40, &map, NULL, 0);
    TEST_ASSERT_TRUE(a.position.x < 1.0f * TILE_SIZE);

    Actor d = ActorAtTile(2, 3, DIR_LEFT);
    Actor e = d;
    MoveActorWithCornerAssist(&d, -3.0f, -3.0f, &map, TILE_SIZE, NULL, 0);
    MoveActorWithBlockers(&e, -3.0f, -3.0f, &map, TILE_SIZE, NULL, 0);
    TEST_ASSERT_EQUAL_FLOAT(e.position.x, d.position.x);
    TEST_ASSERT_EQUAL_FLOAT(e.position.y, d.position.y);

    MoveActorWithCornerAssist(NULL, 0.0f, -3.0f, &map, TILE_SIZE, NULL, 0);
    Actor f = ActorAtTile(2, 3, DIR_UP);
    MoveActorWithCornerAssist(&f, 0.0f, -3.0f, NULL, TILE_SIZE, NULL, 0);
}

void test_CornerAssist_HugePositionsDoNotOverflowTileIndex(void) {
    // Found by fuzz_actor_move: a centre so far out (or a tile size so
    // small) that centre / tileSize is beyond int, or infinite, made the
    // tile-index casts undefined behaviour. Corner assist must just not
    // slide. Only a UBSan build sees the UB itself; this pins the behaviour.
    TileMap map;
    MakeDoorwayMap(&map);
    const float positions[] = { 1.0e30f, -1.0e30f, 3.0e9f, -2147483648.0f, FLT_MAX, -FLT_MAX };
    const float tileSizes[] = { TILE_SIZE, 1.0f, 1.0e-30f };
    for (size_t p = 0; p < sizeof(positions) / sizeof(positions[0]); ++p) {
        for (size_t t = 0; t < sizeof(tileSizes) / sizeof(tileSizes[0]); ++t) {
            Actor a = ActorAtTile(2, 2, DIR_UP);
            a.position.x = positions[p];
            a.position.y = positions[p];
            Actor b = a;
            MoveActorWithCornerAssist(&a, 0.0f, -3.0f, &map, tileSizes[t], NULL, 0);
            MoveActorWithBlockers(&b, 0.0f, -3.0f, &map, tileSizes[t], NULL, 0);
            TEST_ASSERT_EQUAL_FLOAT(b.position.x, a.position.x);
            TEST_ASSERT_EQUAL_FLOAT(b.position.y, a.position.y);
            a = b;
            MoveActorWithCornerAssist(&a, -3.0f, 0.0f, &map, tileSizes[t], NULL, 0);
            MoveActorWithBlockers(&b, -3.0f, 0.0f, &map, tileSizes[t], NULL, 0);
            TEST_ASSERT_EQUAL_FLOAT(b.position.x, a.position.x);
            TEST_ASSERT_EQUAL_FLOAT(b.position.y, a.position.y);
        }
    }
}

// ==================== Gold and shops ====================

void test_SaveAndLoadSaveGame_RoundTripsGoldAndPotions(void) {
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), NULL));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/old_wood.map");
    save.spawnTileX = 20;
    save.spawnTileY = 22;
    save.gold = 137;
    save.potions = 3;
    AddSaveGameItem(&save, ITEM_ID_STEEL_SWORD, "Steel Sword");
    SaveSaveGame(&save);

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_STRING("maps/old_wood.map", loaded.mapPath);
    TEST_ASSERT_EQUAL_INT(137, loaded.gold);
    TEST_ASSERT_EQUAL_INT(3, loaded.potions);
    TEST_ASSERT_TRUE(SaveGameHasItem(&loaded, ITEM_ID_STEEL_SWORD));
}

void test_LoadSaveGame_SaveFromBeforeGoldLoadsWithNoGold(void) {
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/town.map;27;12\n1;Rusty Key\n"));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_STRING("maps/town.map", save.mapPath);
    TEST_ASSERT_EQUAL_INT(0, save.gold);
    TEST_ASSERT_EQUAL_INT(0, save.potions);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
}

void test_LoadSaveGame_RejectsBadGoldOrPotions(void) {
    const char *firstLines[] = {
        "maps/town.map;1;1;-1;0\n",
        "maps/town.map;1;1;10000;0\n",
        "maps/town.map;1;1;5;6\n",
        "maps/town.map;1;1;5;-1\n",
        "maps/town.map;1;1;gold;0\n",
        "maps/town.map;1;1;5\n",          // gold without potions
        "maps/town.map;1;1;5;0;0\n",      // a field too many
    };
    for (size_t i = 0; i < sizeof(firstLines) / sizeof(firstLines[0]); ++i) {
        char home[TEST_DIR_SIZE];
        TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), firstLines[i]));
        SaveGame save;
        LoadSaveGame(&save);
        TEST_ASSERT_EQUAL_STRING_MESSAGE("", save.mapPath, firstLines[i]);
        TEST_ASSERT_EQUAL_INT_MESSAGE(0, save.gold, firstLines[i]);
    }
}

void test_LoadSaveGame_AcceptsGoldAndPotionsAtTheirCaps(void) {
    char home[TEST_DIR_SIZE];
    char line[64];
    snprintf(line, sizeof(line), "maps/town.map;1;1;%d;%d\n", SAVEGAME_MAX_GOLD,
             SAVEGAME_MAX_POTIONS);
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), line));
    SaveGame save;
    LoadSaveGame(&save);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_GOLD, save.gold);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_POTIONS, save.potions);
}

void test_SaveSaveGame_RefusesOutOfRangeGold(void) {
    char home[TEST_DIR_SIZE];
    TEST_ASSERT_TRUE(SetUpSaveHome(home, sizeof(home), "maps/town.map;1;1;10;0\n"));
    SaveGame save = {0};
    snprintf(save.mapPath, sizeof(save.mapPath), "maps/town.map");
    save.gold = SAVEGAME_MAX_GOLD + 1;
    SaveSaveGame(&save);
    save.gold = 0;
    save.potions = -1;
    SaveSaveGame(&save);

    SaveGame loaded;
    LoadSaveGame(&loaded);
    TEST_ASSERT_EQUAL_INT(10, loaded.gold);  // the earlier save is untouched
}

void test_LoadTileMap_ParsesNpcShop(void) {
    const char *path = WriteTempMapFile(
        "WIDTH 3\nHEIGHT 1\nTILES\n0,0,0\nCOLLISION\n0,0,0\nWARPS\n0\nNPCS\n2\n"
        "0,0,dialogue/a.txt,2087,smithy\n2,0,dialogue/b.txt,2087\nITEMS\n0\n");
    TEST_ASSERT_NOT_NULL(path);
    TileMap map;
    TEST_ASSERT_EQUAL_INT(1, LoadTileMap(&map, path));
    TEST_ASSERT_EQUAL_STRING("smithy", map.npcs[0].shop);
    TEST_ASSERT_EQUAL_INT(2087, map.npcs[0].sprite);
    TEST_ASSERT_EQUAL_STRING("", map.npcs[1].shop);
}

void test_FindShop_KnowsEachShopAndNothingElse(void) {
    TEST_ASSERT_NOT_NULL(FindShop("general"));
    TEST_ASSERT_NOT_NULL(FindShop("smithy"));
    TEST_ASSERT_NOT_NULL(FindShop("apothecary"));
    TEST_ASSERT_NULL(FindShop("bakery"));
    TEST_ASSERT_NULL(FindShop(""));
    TEST_ASSERT_NULL(FindShop(NULL));
}

void test_Shops_SellWhatTheyShould(void) {
    // Every ware is priced and fits the save; one-off wares have distinct
    // ids clear of the ids maps give items.
    const char *const ids[] = { "general", "smithy", "apothecary" };
    int seen[8];
    int seenCount = 0;
    int potions = 0, swords = 0, keepsakes = 0;
    for (size_t s = 0; s < 3; ++s) {
        const Shop *shop = FindShop(ids[s]);
        TEST_ASSERT_NOT_NULL(shop);
        TEST_ASSERT_TRUE(shop->wareCount > 0 && shop->wareCount <= SHOP_MAX_WARES);
        for (int i = 0; i < shop->wareCount; ++i) {
            const Ware *ware = &shop->wares[i];
            TEST_ASSERT_TRUE(ware->price > 0);
            TEST_ASSERT_TRUE(strlen(ware->name) < SAVEGAME_ITEM_NAME_LEN);
            if (ware->kind == WARE_POTION) { potions++; continue; }
            swords += ware->kind == WARE_SWORD;
            keepsakes += ware->kind == WARE_KEEPSAKE;
            TEST_ASSERT_TRUE(ware->itemId >= 100);
            for (int k = 0; k < seenCount; ++k) TEST_ASSERT_NOT_EQUAL(seen[k], ware->itemId);
            seen[seenCount++] = ware->itemId;
        }
    }
    TEST_ASSERT_TRUE(potions > 0);
    TEST_ASSERT_EQUAL_INT(1, swords);
    TEST_ASSERT_TRUE(keepsakes > 0);
}

static const Ware *WareOfKind(const char *shopId, WareKind kind) {
    const Shop *shop = FindShop(shopId);
    for (int i = 0; shop && i < shop->wareCount; ++i) {
        if (shop->wares[i].kind == kind) return &shop->wares[i];
    }
    return NULL;
}

void test_BuyWare_PaysAndGrantsPotion(void) {
    const Ware *potion = WareOfKind("apothecary", WARE_POTION);
    TEST_ASSERT_NOT_NULL(potion);
    SaveGame save = {0};
    save.gold = potion->price + 1;
    TEST_ASSERT_EQUAL_INT(PURCHASE_OK, BuyWare(&save, potion));
    TEST_ASSERT_EQUAL_INT(1, save.gold);
    TEST_ASSERT_EQUAL_INT(1, save.potions);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
}

void test_BuyWare_NotEnoughGoldChangesNothing(void) {
    const Ware *sword = WareOfKind("smithy", WARE_SWORD);
    TEST_ASSERT_NOT_NULL(sword);
    SaveGame save = {0};
    save.gold = sword->price - 1;
    TEST_ASSERT_EQUAL_INT(PURCHASE_NOT_ENOUGH_GOLD, BuyWare(&save, sword));
    TEST_ASSERT_EQUAL_INT(sword->price - 1, save.gold);
    TEST_ASSERT_EQUAL_INT(0, save.itemCount);
}

void test_BuyWare_OneOffWareSellsOnce(void) {
    const Ware *sword = WareOfKind("smithy", WARE_SWORD);
    TEST_ASSERT_NOT_NULL(sword);
    SaveGame save = {0};
    save.gold = sword->price * 2;
    TEST_ASSERT_EQUAL_INT(SWORD_DAMAGE, SwordDamageFor(&save));
    TEST_ASSERT_EQUAL_INT(PURCHASE_OK, BuyWare(&save, sword));
    TEST_ASSERT_EQUAL_INT(sword->price, save.gold);
    TEST_ASSERT_TRUE(SaveGameHasItem(&save, sword->itemId));
    TEST_ASSERT_EQUAL_INT(UPGRADED_SWORD_DAMAGE, SwordDamageFor(&save));
    TEST_ASSERT_EQUAL_INT(PURCHASE_ALREADY_OWNED, BuyWare(&save, sword));
    TEST_ASSERT_EQUAL_INT(sword->price, save.gold);
    TEST_ASSERT_EQUAL_INT(1, save.itemCount);
}

void test_BuyWare_RefusesWhenFull(void) {
    const Ware *potion = WareOfKind("apothecary", WARE_POTION);
    const Ware *rope = WareOfKind("general", WARE_KEEPSAKE);
    TEST_ASSERT_NOT_NULL(potion);
    TEST_ASSERT_NOT_NULL(rope);
    SaveGame save = {0};
    save.gold = SAVEGAME_MAX_GOLD;
    save.potions = SAVEGAME_MAX_POTIONS;
    TEST_ASSERT_EQUAL_INT(PURCHASE_FULL, BuyWare(&save, potion));
    for (int i = 0; i < SAVEGAME_MAX_ITEMS; ++i) AddSaveGameItem(&save, i, "Pebble");
    TEST_ASSERT_EQUAL_INT(PURCHASE_FULL, BuyWare(&save, rope));
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_GOLD, save.gold);
    TEST_ASSERT_EQUAL_INT(PURCHASE_INVALID, BuyWare(NULL, potion));
    TEST_ASSERT_EQUAL_INT(PURCHASE_INVALID, BuyWare(&save, NULL));
}

void test_AddGold_StopsAtTheCap(void) {
    SaveGame save = {0};
    TEST_ASSERT_EQUAL_INT(5, AddGold(&save, 5));
    TEST_ASSERT_EQUAL_INT(0, AddGold(&save, 0));
    TEST_ASSERT_EQUAL_INT(0, AddGold(&save, -3));
    save.gold = SAVEGAME_MAX_GOLD - 2;
    TEST_ASSERT_EQUAL_INT(2, AddGold(&save, 10));
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_GOLD, save.gold);
    TEST_ASSERT_EQUAL_INT(0, AddGold(&save, 1));
    TEST_ASSERT_EQUAL_INT(0, AddGold(NULL, 1));
}

void test_DrinkPotion_HealsOnlyWhenHurt(void) {
    SaveGame save = {0};
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    save.potions = 2;
    TEST_ASSERT_FALSE(DrinkPotion(&save, &pc));  // full health: keep it
    TEST_ASSERT_EQUAL_INT(2, save.potions);

    pc.health = PLAYER_MAX_HEALTH - 1;
    TEST_ASSERT_TRUE(DrinkPotion(&save, &pc));
    TEST_ASSERT_EQUAL_INT(PLAYER_MAX_HEALTH, pc.health);  // never over max
    TEST_ASSERT_EQUAL_INT(1, save.potions);

    pc.health = 1;
    TEST_ASSERT_TRUE(DrinkPotion(&save, &pc));
    TEST_ASSERT_EQUAL_INT(1 + POTION_HEAL, pc.health);
    TEST_ASSERT_FALSE(DrinkPotion(&save, &pc));  // none left

    save.potions = 1;
    pc.health = 0;
    TEST_ASSERT_FALSE(DrinkPotion(&save, &pc));  // defeated
    TEST_ASSERT_FALSE(DrinkPotion(NULL, &pc));
    TEST_ASSERT_FALSE(DrinkPotion(&save, NULL));
}

void test_SlimeGoldAmount_StaysInRange(void) {
    unsigned int rng = 12345u;
    int seenMin = 0, seenMax = 0;
    for (int i = 0; i < 1000; ++i) {
        int amount = SlimeGoldAmount(&rng);
        TEST_ASSERT_TRUE(amount >= SLIME_GOLD_MIN && amount <= SLIME_GOLD_MAX);
        seenMin |= amount == SLIME_GOLD_MIN;
        seenMax |= amount == SLIME_GOLD_MAX;
    }
    TEST_ASSERT_TRUE(seenMin && seenMax);
    TEST_ASSERT_EQUAL_INT(SLIME_GOLD_MIN, SlimeGoldAmount(NULL));
}

void test_DropGoldFromDefeated_DropsOncePerEnemy(void) {
    Enemy enemies[3] = { SlimeAtTile(2, 2), SlimeAtTile(5, 5), SlimeAtTile(8, 8) };
    enemies[0].health = 0;
    enemies[2].health = 0;
    GoldDrop drops[MAX_GOLD_DROPS];
    int count = 0;
    TEST_ASSERT_EQUAL_INT(2, DropGoldFromDefeated(enemies, 3, drops, &count, MAX_GOLD_DROPS));
    TEST_ASSERT_EQUAL_INT(2, count);
    TEST_ASSERT_TRUE(drops[0].amount >= SLIME_GOLD_MIN && drops[0].amount <= SLIME_GOLD_MAX);
    // Centred on the slime it came from.
    float cx = enemies[0].actor.position.x + enemies[0].actor.width / 2.0f;
    TEST_ASSERT_EQUAL_FLOAT(cx, drops[0].box.x + drops[0].box.width / 2.0f);
    TEST_ASSERT_EQUAL_INT(0, DropGoldFromDefeated(enemies, 3, drops, &count, MAX_GOLD_DROPS));
    TEST_ASSERT_EQUAL_INT(2, count);
}

void test_DropGoldFromDefeated_WaitsForRoom(void) {
    Enemy enemies[2] = { SlimeAtTile(2, 2), SlimeAtTile(5, 5) };
    enemies[0].health = 0;
    enemies[1].health = 0;
    GoldDrop drops[1];
    int count = 0;
    TEST_ASSERT_EQUAL_INT(1, DropGoldFromDefeated(enemies, 2, drops, &count, 1));
    TEST_ASSERT_FALSE(enemies[1].looted);  // still owed its gold
    count = 0;
    TEST_ASSERT_EQUAL_INT(1, DropGoldFromDefeated(enemies, 2, drops, &count, 1));
    TEST_ASSERT_TRUE(enemies[1].looted);
    TEST_ASSERT_EQUAL_INT(0, DropGoldFromDefeated(NULL, 2, drops, &count, 1));
}

void test_CollectGoldDrops_PicksUpOnlyWhatThePlayerTouches(void) {
    GoldDrop drops[2] = {
        { { 10.0f, 10.0f, GOLD_DROP_SIZE, GOLD_DROP_SIZE }, 3 },
        { { 200.0f, 200.0f, GOLD_DROP_SIZE, GOLD_DROP_SIZE }, 4 },
    };
    int count = 2;
    SaveGame save = {0};
    Rectangle player = { 0.0f, 0.0f, PLAYER_SIZE, PLAYER_SIZE };
    TEST_ASSERT_EQUAL_INT(3, CollectGoldDrops(drops, &count, player, &save));
    TEST_ASSERT_EQUAL_INT(3, save.gold);
    TEST_ASSERT_EQUAL_INT(1, count);
    TEST_ASSERT_EQUAL_INT(4, drops[0].amount);  // the far pile stays
    TEST_ASSERT_EQUAL_INT(0, CollectGoldDrops(drops, &count, player, &save));
}

void test_CollectGoldDrops_FullPurseStillClearsThePile(void) {
    GoldDrop drops[1] = { { { 0.0f, 0.0f, GOLD_DROP_SIZE, GOLD_DROP_SIZE }, 5 } };
    int count = 1;
    SaveGame save = {0};
    save.gold = SAVEGAME_MAX_GOLD;
    Rectangle player = { 0.0f, 0.0f, PLAYER_SIZE, PLAYER_SIZE };
    CollectGoldDrops(drops, &count, player, &save);
    TEST_ASSERT_EQUAL_INT(0, count);
    TEST_ASSERT_EQUAL_INT(SAVEGAME_MAX_GOLD, save.gold);
}

void test_ResolveSwordHits_UsesTheSwordsDamage(void) {
    PlayerCombat pc;
    InitPlayerCombat(&pc);
    TEST_ASSERT_EQUAL_INT(SWORD_DAMAGE, pc.swordDamage);
    pc.swordDamage = UPGRADED_SWORD_DAMAGE;
    Actor player = ActorAtTile(5, 5, DIR_RIGHT);
    Enemy enemies[1] = { SlimeAtTile(6, 5) };
    TryStartAttack(&pc);
    TEST_ASSERT_EQUAL_INT(1, ResolveSwordHits(&pc, &player, enemies, 1));
    TEST_ASSERT_FALSE(IsEnemyAlive(&enemies[0]));  // one swing kills a slime
}

int main(void) {
    // Line-buffer stdout. When LeakSanitizer finds a leak it ends the
    // process without flushing stdio, so with full buffering (the default
    // when output goes to a log) the last results and Unity's summary were
    // lost, and a test failure could pass for a leak.
    setvbuf(stdout, NULL, _IOLBF, 0);
    UNITY_BEGIN();

    // Critical null pointer tests first (fail fast)
    RUN_TEST(test_MoveActor_NullActorDoesNotCrash);
    RUN_TEST(test_FindWarpAt_NullMapReturnsNull);
    RUN_TEST(test_FindItemAt_NullMapReturnsNull);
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
    RUN_TEST(test_FindResourceFile_OverlongPathIsEmptyNotTruncated);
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
    RUN_TEST(test_LoadTileMapFromStream_NullArgs);
    RUN_TEST(test_LoadTileMapFromStream_MatchesLoadTileMap);
    RUN_TEST(test_LoadTileMapFromStream_LeavesStreamOpen);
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
    RUN_TEST(test_LoadTileMap_ParsesValidItems);
    RUN_TEST(test_LoadTileMap_RejectsMissingItemsMarker);
    RUN_TEST(test_LoadTileMap_RejectsNegativeItemCount);
    RUN_TEST(test_LoadTileMap_RejectsItemCountOverMax);
    RUN_TEST(test_LoadTileMap_RejectsMalformedItemLine);
    RUN_TEST(test_LoadTileMap_RejectsItemTileOutOfBounds);
    RUN_TEST(test_FindItemAt_FindsExactMatch);
    RUN_TEST(test_FindItemAt_ReturnsNullForNoMatch);

    // Dialogue tests
    RUN_TEST(test_LoadDialogueStreams_NullArgs);
    RUN_TEST(test_LoadDialogueStreams_MatchPathLoaders);
    RUN_TEST(test_LoadDialogueStreams_LeaveStreamOpen);
    RUN_TEST(test_LoadDialogueSet_ParsesValidScript);
    RUN_TEST(test_LoadDialogueSet_RejectsMissingLinesMarker);
    RUN_TEST(test_LoadDialogueSet_RejectsNegativeCount);
    RUN_TEST(test_LoadDialogueSet_RejectsCountOverMax);
    RUN_TEST(test_LoadDialogueSet_RejectsTruncatedFile);
    RUN_TEST(test_LoadDialogueSet_RejectsOversizedLine);
    RUN_TEST(test_LoadDialogueSet_ZeroLinesIsValid);

    // SaveGame tests
    RUN_TEST(test_LoadSaveGameFromStream_NullArgs);
    RUN_TEST(test_LoadSaveGameFromStream_MatchesLoadSaveGame);
    RUN_TEST(test_LoadSaveGameFromStream_LeavesStreamOpen);
    RUN_TEST(test_LoadSaveGame_NoFileReturnsEmpty);
    RUN_TEST(test_SaveAndLoadSaveGame_RoundTrips);
    RUN_TEST(test_AddSaveGameItem_IgnoresDuplicate);
    RUN_TEST(test_AddSaveGameItem_IgnoresWhenFull);
    RUN_TEST(test_AddSaveGameItem_NullNameDoesNotCrash);
    RUN_TEST(test_LoadSaveGame_SkipsMalformedItemLine);
    RUN_TEST(test_LoadSaveGame_MalformedFirstLineMeansNoSave);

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
    RUN_TEST(test_FindItemAt_FindsLaterEntryAndMissesSameColumn);
    RUN_TEST(test_LoadDialogueSet_AcceptsCrlfLineEndings);
    RUN_TEST(test_LoadDialogueSet_RejectsMissingCountLine);
    RUN_TEST(test_LoadDialogueSet_RejectsNonNumericCount);
    RUN_TEST(test_LoadDialogueSet_AcceptsLineOneBelowMaxLength);
    RUN_TEST(test_LoadDialogueSet_RejectsLineExactlyAtMaxLength);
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
    RUN_TEST(test_ParseKeyedInt_RequiresKeywordSeparatorAndWholeValue);
    RUN_TEST(test_SplitFields_ExactCountOnly);
    RUN_TEST(test_CopyBoundedString_RejectsEmptyAndOversized);
    RUN_TEST(test_ReadLine_OverlongLineIsReportedAndSkippedWhole);
    RUN_TEST(test_ReadLine_LineExactlyFillingBufferFits);
    RUN_TEST(test_ReadLine_InvalidArgumentsReturnEof);
    RUN_TEST(test_GetDataFilePath_UsesHomeOrCwd);
#ifdef _WIN32
    RUN_TEST(test_GetDataDir_PrefersAppDataOnWindows);
#endif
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
    RUN_TEST(test_LoadDialogueSet_RejectsCountTrailingGarbage);
    RUN_TEST(test_LoadDialogueSet_RejectsLineLongerThanReadBuffer);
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
    RUN_TEST(test_ShippedMaps_UseOnlyKnownArt);
    RUN_TEST(test_ShippedMaps_OnlyTheOldWoodHasMonsters);
    RUN_TEST(test_ShippedMaps_OldWoodSlimesStartAwayFromTheRoad);
    RUN_TEST(test_ShippedMaps_EveryShopkeeperRunsARealShop);
    RUN_TEST(test_ShippedMaps_EveryNpcHasDialogueAndRoomToTalk);
    RUN_TEST(test_ShippedMaps_WarpsLandSafelyAndLeadBack);
    RUN_TEST(test_ShippedMaps_EveryInteriorIsReachableFromTown);
    RUN_TEST(test_ShippedMaps_TownCentreIsANewGameSpawn);
    RUN_TEST(test_ShippedMaps_ItemsLieOnOpenGround);
    RUN_TEST(test_ShippedMaps_ItemIdsAreUniqueAndClearOfShopWares);
    RUN_TEST(test_ShippedDialogue_LinesFitTheDialogueBox);
    RUN_TEST(test_ShippedText_UsesOnlyCharactersTheFontHas);
    RUN_TEST(test_ShippedDialogue_PeopleVarySignsDont);
    RUN_TEST(test_LoadDialogueSet_ReadsEveryConversation);
    RUN_TEST(test_LoadDialogueSet_OneBlockIsOneConversation);
    RUN_TEST(test_LoadDialogueSet_RejectsBadBlocks);
    RUN_TEST(test_LoadDialogueSet_RejectsTooManyConversations);
    RUN_TEST(test_LoadDialogueSet_NullArgumentsAndMissingFile);
    RUN_TEST(test_NextConversation_FirstTalkThenNeverTheSameTwiceInARow);
    RUN_TEST(test_NextConversation_EachNpcStartsFromTheirFirst);
    RUN_TEST(test_NextConversation_OneConversationIsAlwaysTheFirst);
    RUN_TEST(test_NextConversation_FullMemoryStillPicksAValidOne);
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
    RUN_TEST(test_ReadLine_CrlfLineExactlyFillingBufferFits);
    RUN_TEST(test_ReadLine_CarriageReturnThenTextIsStillTooLong);
    RUN_TEST(test_VisibleTileRange_ClampsToMapAndView);
    RUN_TEST(test_VisibleTileRange_RejectsOffMapAndBadInput);
    RUN_TEST(test_UpdateEnemy_SlidesAroundWallWhileChasing);
    RUN_TEST(test_UpdateEnemy_NoSlideWhenPlayerIsDirectlyBehindWall);
    RUN_TEST(test_ClampFrameTime_CapsAndRejectsBadValues);
    RUN_TEST(test_Speeds_NoFrameStepCanSkipAWall);
    RUN_TEST(test_Sword_CannotReachPastAWall);
    RUN_TEST(test_UpdateEnemy_SameDistanceAtAnyFrameRate);
    RUN_TEST(test_UpdateEnemy_HugeFrameTimeCannotCrossAWall);
    RUN_TEST(test_UpdateEnemies_SlimesDontPileUp);
    RUN_TEST(test_UpdateEnemies_DefeatedSlimesDontBlock);
    RUN_TEST(test_LoadTileMap_ParsesAmbientSection);
    RUN_TEST(test_LoadTileMap_RejectsMalformedAmbient);
    RUN_TEST(test_ShippedMaps_EachHasItsAmbience);
    RUN_TEST(test_SpawnNpcActors_SignsAndShopkeepersStayPeopleWander);
    RUN_TEST(test_UpdateNpcActors_WanderersStrollButStayOnTheirLeash);
    RUN_TEST(test_UpdateNpcActors_SignsAndShopkeepersNeverMove);
    RUN_TEST(test_UpdateNpcActors_StopsAndLooksAtANearbyPlayer);
    RUN_TEST(test_TurnNpcToward_OnlySidewaysAndOnlyPeople);
    RUN_TEST(test_UpdateNpcActors_NeverStepOntoDoorsOrItems);
    RUN_TEST(test_UpdateNpcActors_NoOneWalksThroughAnyoneElse);
    RUN_TEST(test_UpdateNpcActors_BadInputIsSafe);
    RUN_TEST(test_NpcInFront_FindsWhoThePlayerFaces);
    RUN_TEST(test_EmitParticle_DropsWhenFullOrInvalid);
    RUN_TEST(test_EmitBurst_FliesOutThenSettlesAndExpires);
    RUN_TEST(test_EmitFootDust_OnlyWhileMovingAtItsRhythm);
    RUN_TEST(test_UpdateAmbient_KeepsTheViewStocked);
    RUN_TEST(test_UpdateAmbient_NoneLeavesBurstsAlone);
    RUN_TEST(test_ParticleAlpha_AmbientFadesInAndOut);
    RUN_TEST(test_UpdateParticles_BadDeltaIsSafe);
    RUN_TEST(test_LoadTileMap_ParsesOutdoorsMarker);
    RUN_TEST(test_ShippedMaps_OnlyTownAndWoodAreOutdoors);
    RUN_TEST(test_InitWeather_StartsSetInAndVaries);
    RUN_TEST(test_UpdateWeather_ChangesThroughAGradualFade);
    RUN_TEST(test_UpdateWeather_SpellsLastTheirLength);
    RUN_TEST(test_UpdateWeather_OnlyStormsStrikeLightning);
    RUN_TEST(test_Weather_RainFogAndGloomByKind);
    RUN_TEST(test_Weather_BadInputIsSafe);
    RUN_TEST(test_EmitRainSplashes_FollowTheRain);
    RUN_TEST(test_ShippedDialogue_PeopleChatterSignsDont);
    RUN_TEST(test_LoadChatter_ReadsEachMood);
    RUN_TEST(test_LoadChatter_RejectsMalformedChatter);
    RUN_TEST(test_PickChatterMood_RainThenNightThenAnyTime);
    RUN_TEST(test_UpdateChatter_PeopleNearbyPipeUp);
    RUN_TEST(test_UpdateChatter_SuitsTheMomentAndVaries);
    RUN_TEST(test_UpdateChatter_AtMostTwoAtOnce);
    RUN_TEST(test_UpdateChatter_QuietWhenHushedOrWithNothingToSay);
    RUN_TEST(test_DayClock_RunsAWholeDayInDayLength);
    RUN_TEST(test_NightAmount_DarkAtNightLightByDay);
    RUN_TEST(test_DaylightTint_WhiteByDayBlueAtNightAndSmooth);
    RUN_TEST(test_FormatClock_TwentyFourHourTime);
    RUN_TEST(test_CommitAtomicWrite_SyncsAndReplaces);
    RUN_TEST(test_KenneySheets_LoadWithExpectedLayout);
    RUN_TEST(test_DecodeTileArt_MapsIdsToSheets);
    RUN_TEST(test_LoadTileMap_AcceptsFourDigitTileIds);
    RUN_TEST(test_LoadTileMap_RejectsTileIdOverMax);
    RUN_TEST(test_LoadTileMap_OverlayIsOptional);
    RUN_TEST(test_LoadTileMap_ParsesOverlay);
    RUN_TEST(test_LoadTileMap_RejectsBadOverlay);
    RUN_TEST(test_LoadTileMap_NpcSpriteIsOptional);
    RUN_TEST(test_LoadTileMap_RejectsBadNpcSprite);
    RUN_TEST(test_LoadTileMap_AcceptsMaxNpcs);
    RUN_TEST(test_CornerAssist_SlidesIntoDoorwayWhenOffCentre);
    RUN_TEST(test_CornerAssist_SlidesFromEitherSide);
    RUN_TEST(test_CornerAssist_NoSlideWhenOpeningNotAhead);
    RUN_TEST(test_CornerAssist_NoSlideWhenBlockerInOpening);
    RUN_TEST(test_CornerAssist_UnblockedMoveIsUnchanged);
    RUN_TEST(test_CornerAssist_WorksHorizontallyAndIgnoresDiagonalsAndNull);
    RUN_TEST(test_CornerAssist_HugePositionsDoNotOverflowTileIndex);

    // Gold and shops
    RUN_TEST(test_SaveAndLoadSaveGame_RoundTripsGoldAndPotions);
    RUN_TEST(test_LoadSaveGame_SaveFromBeforeGoldLoadsWithNoGold);
    RUN_TEST(test_LoadSaveGame_RejectsBadGoldOrPotions);
    RUN_TEST(test_LoadSaveGame_AcceptsGoldAndPotionsAtTheirCaps);
    RUN_TEST(test_SaveSaveGame_RefusesOutOfRangeGold);
    RUN_TEST(test_LoadTileMap_ParsesNpcShop);
    RUN_TEST(test_FindShop_KnowsEachShopAndNothingElse);
    RUN_TEST(test_Shops_SellWhatTheyShould);
    RUN_TEST(test_BuyWare_PaysAndGrantsPotion);
    RUN_TEST(test_BuyWare_NotEnoughGoldChangesNothing);
    RUN_TEST(test_BuyWare_OneOffWareSellsOnce);
    RUN_TEST(test_BuyWare_RefusesWhenFull);
    RUN_TEST(test_AddGold_StopsAtTheCap);
    RUN_TEST(test_DrinkPotion_HealsOnlyWhenHurt);
    RUN_TEST(test_SlimeGoldAmount_StaysInRange);
    RUN_TEST(test_DropGoldFromDefeated_DropsOncePerEnemy);
    RUN_TEST(test_DropGoldFromDefeated_WaitsForRoom);
    RUN_TEST(test_CollectGoldDrops_PicksUpOnlyWhatThePlayerTouches);
    RUN_TEST(test_CollectGoldDrops_FullPurseStillClearsThePile);
    RUN_TEST(test_ResolveSwordHits_UsesTheSwordsDamage);

    return UNITY_END();
}
