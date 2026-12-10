#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: compile-windows.sh
#    Description: Bash build script for Windows, using MinGW-w64 GCC from
#                 MSYS2 (run it from the "MSYS2 UCRT64" shell)
#=========================================================================
#
# Production and debug (warnings + static analysis) builds of the game,
# and the unit tests. Leak checks and fuzzers aren't ported to Windows yet.
#
# Environment overrides:
#   CC             the compiler (default: gcc). Set it to a cross-compiler,
#                  such as x86_64-w64-mingw32-gcc, to build from Linux/macOS.
#   RAYLIB_PREFIX  where raylib is installed, with its headers in
#                  include/raylib/ (default: the compiler's own paths)
#   UNITY_DIR      the directory holding unity.c (default:
#                  <RAYLIB_PREFIX or MSYS2's prefix>/include/unity)
#   TEST_RUNNER    a command to run the test binary with, such as wine
#                  when cross-compiling (default: run it directly)

set -euo pipefail
IFS=$' \t\n'

CC="${CC:-gcc}"
# Everything but main.c: the game logic the unit tests link against.
LIB_SOURCES=(resource.c tilemap.c actor.c dialogue.c savegame.c game.c
             combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c)
SOURCES=(main.c "${LIB_SOURCES[@]}")
# raylib's Windows dependencies: OpenGL, GDI (window/context) and winmm
# (timers, audio).
WIN_LIBS=(-lraylib -lopengl32 -lgdi32 -lwinmm)
INCLUDES=()
if [ -n "${RAYLIB_PREFIX:-}" ]; then
    INCLUDES=(-I"$RAYLIB_PREFIX/include" -L"$RAYLIB_PREFIX/lib")
fi

usage() {
    echo "Usage: $0 [--debug|debug|--test|test|--clean|clean]"
    echo "  No arguments: Production build (build/main.exe, self-contained)"
    echo "  --debug or debug: Debug build with strict warnings, GCC's analyzer and cppcheck"
    echo "  --test or test: Build and run unit tests"
    echo "  --clean or clean: Remove all binaries"
}

# Native MSYS2 shells report MINGW64/UCRT64/CLANG64 (or MSYS); anywhere
# else this only works with a cross-compiler named in CC.
case "$(uname -s)" in
    MINGW*|UCRT*|CLANG*|MSYS*) ;;
    *)
        if [ "$CC" = "gcc" ]; then
            echo "Error: run this from the MSYS2 UCRT64 shell on Windows,"
            echo "or set CC to a MinGW-w64 cross-compiler (x86_64-w64-mingw32-gcc)."
            exit 1
        fi ;;
esac

MODE="production"
if [ $# -gt 0 ]; then
    case "$1" in
        --debug|debug) MODE="debug" ;;
        --test|test) MODE="test" ;;
        --clean|clean)
            echo "Cleaning binaries..."
            rm -rf build
            echo "Clean complete."
            exit 0 ;;
        *)
            echo "Error: Invalid argument '$1'"
            usage
            exit 1 ;;
    esac
fi

mkdir -p build logs
START=$(date +%s)

if [ "$MODE" = "production" ]; then
    echo "Building in PRODUCTION mode with optimizations..."
    rm -f build/main.exe
    # -mwindows: a GUI program, so no console window opens behind the game.
    # -static: bundle the MinGW runtime, so main.exe runs without its DLLs.
    "$CC" "${SOURCES[@]}" -o build/main.exe ${INCLUDES[@]+"${INCLUDES[@]}"} \
        -Wall -Wextra -Wpedantic -std=c99 -Os -flto -DNDEBUG \
        -ffunction-sections -fdata-sections -Wl,--gc-sections -s \
        -mwindows -static \
        "${WIN_LIBS[@]}"
    echo "Production build complete: build/main.exe"
elif [ "$MODE" = "test" ]; then
    echo "Building and running UNIT TESTS..."
    UNITY_DIR="${UNITY_DIR:-${RAYLIB_PREFIX:-${MINGW_PREFIX:-/ucrt64}}/include/unity}"
    if [ ! -f "$UNITY_DIR/unity.c" ]; then
        echo "Error: Unity not found in $UNITY_DIR (run tools/ci/install-deps.sh, or set UNITY_DIR)"
        exit 1
    fi
    rm -f build/test_runner.exe
    echo "Compiling tests..."
    # -static, so the runner needs no MinGW DLLs on PATH (or under wine).
    "$CC" "${LIB_SOURCES[@]}" "$UNITY_DIR/unity.c" test/test.c \
        -o build/test_runner.exe -I. -I"$UNITY_DIR/.." ${INCLUDES[@]+"${INCLUDES[@]}"} \
        -Wall -Wextra -Wpedantic -std=c99 -static \
        "${WIN_LIBS[@]}"

    echo ""
    echo "Running unit tests..."
    echo "===================="
    read -r -a RUNNER <<< "${TEST_RUNNER:-}"
    TEST_EXIT_CODE=0
    ${RUNNER[@]+"${RUNNER[@]}"} ./build/test_runner.exe || TEST_EXIT_CODE=$?
    echo "===================="
    if [ "$TEST_EXIT_CODE" -eq 0 ]; then
        echo "All tests passed!"
    else
        echo "Tests failed with exit code $TEST_EXIT_CODE"
        exit "$TEST_EXIT_CODE"
    fi
else
    echo "Building in DEBUG mode with strict warnings and static analysis..."
    GCC_LOG="logs/gcc-windows_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== GCC Compilation (Windows) ==="
        echo "GCC Version: $("$CC" --version | head -1)"
        echo "Started: $(date)"
        echo ""
    } > "$GCC_LOG"
    # The compiler's own exit status, not the log footer's, decides
    # whether the build failed.
    STATUS=0
    # No ASan/UBSan: MinGW GCC doesn't ship their runtimes. The console
    # stays (no -mwindows) so raylib's log output is visible.
    "$CC" "${SOURCES[@]}" -o build/main-debug.exe ${INCLUDES[@]+"${INCLUDES[@]}"} \
        -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
        -Wsign-conversion -Wdouble-promotion -Wformat=2 \
        -g -O0 -fno-omit-frame-pointer -fanalyzer -std=c99 \
        "${WIN_LIBS[@]}" >> "$GCC_LOG" 2>&1 || STATUS=$?
    printf '\nCompleted: %s\n' "$(date)" >> "$GCC_LOG"

    WARNINGS=$(grep -c "warning:" "$GCC_LOG" || true)
    if [ "$STATUS" -ne 0 ]; then
        echo "Debug build FAILED (see $GCC_LOG)"
        exit "$STATUS"
    fi
    echo "Debug build complete: build/main-debug.exe ($WARNINGS warnings, see $GCC_LOG)"

    if command -v cppcheck >/dev/null 2>&1; then
        echo "Running cppcheck static analysis..."
        CPPCHECK_LOG="logs/cppcheck-windows_$(date +%Y-%m-%d_%H-%M-%S).log"
        # _WIN32 is set so cppcheck follows the Windows branches.
        cppcheck --check-level=exhaustive --enable=all --inconclusive --force \
            --suppress=missingIncludeSystem --suppress=staticFunction:resource.c \
            --std=c99 -D_WIN32 -I. "${SOURCES[@]}" > "$CPPCHECK_LOG" 2>&1 || true
        echo "cppcheck report: $CPPCHECK_LOG"
    else
        echo "Skipping cppcheck (not installed; pacman -S mingw-w64-ucrt-x86_64-cppcheck)"
    fi

    # Keep only the 2 most recent logs of each kind.
    for kind in gcc-windows cppcheck-windows; do
        # shellcheck disable=SC2012
        ls -t logs/"$kind"_*.log 2>/dev/null | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    done
fi

echo ""
echo "Total build time: $(( $(date +%s) - START ))s"
