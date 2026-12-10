#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: tools/msan.sh
#    Description: Runs the unit tests, then a short pass of every fuzz
#                 target, under MemorySanitizer, which reports reads of
#                 uninitialised memory (ASan and UBSan don't). Run it as
#                 ./compile.sh --msan.
#
#    MSan exists only in clang on Linux. It needs all code that writes
#    memory the program reads to be instrumented: libc is handled by the
#    sanitizer runtime, and the game's own code never calls raylib; the
#    one test that does (LoadImage) marks raylib's results initialised.
#
#    Environment:
#      MSAN_CC             the compiler (default clang)
#      MSAN_FUZZ_SECONDS   time per fuzz target (default 10)
#      UNITY_DIR           where unity.c lives (default /usr/local/include/unity)
#
#    Exit status: 0 clean, 1 MSan (or a test or fuzz target) failed,
#    2 MSan can't run here.
#=========================================================================

set -euo pipefail

cd "$(dirname "$0")/.."

CC="${MSAN_CC:-clang}"
FUZZ_SECONDS="${MSAN_FUZZ_SECONDS:-10}"
UNITY_DIR="${UNITY_DIR:-/usr/local/include/unity}"

case "$FUZZ_SECONDS" in
    ''|*[!0-9]*|0) echo "Error: MSAN_FUZZ_SECONDS must be a positive whole number" >&2; exit 2 ;;
esac
if [ "$(uname -s)" != "Linux" ]; then
    echo "MemorySanitizer runs only on Linux (clang has no MSan for $(uname -s))." >&2
    exit 2
fi
if ! command -v "$CC" >/dev/null; then
    echo "Error: $CC not found; MemorySanitizer needs clang." >&2
    exit 2
fi

# Track where uninitialised memory came from (slower, far clearer reports),
# and stop at the first report.
MSAN_FLAGS=(-fsanitize=memory -fsanitize-memory-track-origins=2
            -fno-omit-frame-pointer -g -O1 -std=c99 -Wall -Wextra)
export MSAN_OPTIONS="halt_on_error=1:abort_on_error=0:exitcode=86"

LIB_SOURCES=(resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c
             economy.c npc.c particles.c weather.c daynight.c fileio.c)

mkdir -p build logs build/fuzz_artifacts
LOG="logs/msan_$(date +%Y-%m-%d_%H-%M-%S).log"
FAILED=()

# Keep the two most recent logs, as the other modes do.
prune_logs() {
    # shellcheck disable=SC2012
    ls -t logs/msan_*.log 2>/dev/null | sed -n '3,$p' | while read -r file; do rm -f "$file"; done
}
trap prune_logs EXIT

{
    echo "=== MemorySanitizer ==="
    echo "Compiler: $("$CC" --version | head -1)"
    echo "Started: $(date)"
    echo ""
} > "$LOG"

# ----- Unit tests -----
echo "Compiling unit tests with MemorySanitizer..."
if ! "$CC" "${LIB_SOURCES[@]}" "$UNITY_DIR/unity.c" test/test.c -I. -I"$UNITY_DIR/.." \
        -o build/test_runner-msan "${MSAN_FLAGS[@]}" -lraylib -lm >> "$LOG" 2>&1; then
    echo "Error: the MSan test build failed (see $LOG)" >&2
    exit 1
fi
echo "Running unit tests under MemorySanitizer..."
TEST_STATUS=0
{ echo "--- Unit tests ---"; ./build/test_runner-msan; } >> "$LOG" 2>&1 || TEST_STATUS=$?
echo "" >> "$LOG"
SUMMARY="$(grep -E "^[0-9]+ Tests [0-9]+ Failures" "$LOG" | tail -1 || true)"
if [ "$TEST_STATUS" -eq 0 ]; then
    echo "  Unit tests: clean (${SUMMARY:-no summary})"
else
    echo "  Unit tests: FAILED (exit code $TEST_STATUS${SUMMARY:+, $SUMMARY})"
    FAILED+=("unit tests")
fi

# ----- Fuzz targets -----
# The same targets and sources as compile.sh --fuzz; keep the two in step.
# name|sources|max_len
FUZZ_TARGETS=(
    "resource_path|resource.c|512"
    "tilemap_parse|tilemap.c fileio.c|2048"
    "actor_move|game.c tilemap.c actor.c fileio.c|32"
    "actor_animation|tilemap.c actor.c fileio.c|64"
    "combat|combat.c economy.c savegame.c game.c npc.c dialogue.c particles.c weather.c daynight.c tilemap.c actor.c fileio.c|2048"
    "dialogue_parse|dialogue.c game.c tilemap.c actor.c fileio.c|1024"
    "savegame_load|savegame.c fileio.c|2048"
)
echo "Fuzzing each target for ${FUZZ_SECONDS}s under MemorySanitizer..."
for entry in "${FUZZ_TARGETS[@]}"; do
    IFS='|' read -r name sources max_len <<< "$entry"
    read -r -a srcs <<< "$sources"
    mkdir -p "fuzz/corpus/$name"
    {
        echo "--- Building fuzz_${name}-msan ---"
    } >> "$LOG"
    if ! "$CC" "${srcs[@]}" "fuzz/fuzz_${name}.c" -o "build/fuzz_${name}-msan" \
            -fsanitize=fuzzer "${MSAN_FLAGS[@]}" -lm >> "$LOG" 2>&1; then
        echo "  fuzz_$name: BUILD FAILED"
        FAILED+=("fuzz_$name (build)")
        continue
    fi
    STATUS=0
    {
        echo "--- Running fuzz_${name}-msan (${FUZZ_SECONDS}s) ---"
        "./build/fuzz_${name}-msan" -max_total_time="$FUZZ_SECONDS" -max_len="$max_len" \
            -timeout=10 -artifact_prefix="build/fuzz_artifacts/msan_${name}_" \
            "fuzz/corpus/$name/"
    } >> "$LOG" 2>&1 || STATUS=$?
    echo "" >> "$LOG"
    if [ "$STATUS" -eq 0 ]; then
        echo "  fuzz_$name: clean"
    else
        echo "  fuzz_$name: FAILED (exit code $STATUS)"
        FAILED+=("fuzz_$name")
    fi
done

{
    echo "Completed: $(date)"
    if [ "${#FAILED[@]}" -eq 0 ]; then
        echo "Status: PASS - no uninitialised reads"
    else
        echo "Status: FAIL - ${FAILED[*]}"
    fi
} >> "$LOG"

if [ "${#FAILED[@]}" -gt 0 ]; then
    echo "MemorySanitizer found problems in: ${FAILED[*]}"
    echo "Reports are in $LOG (search for 'WARNING: MemorySanitizer')."
    grep -m1 -A12 "WARNING: MemorySanitizer" "$LOG" >&2 || true
    exit 1
fi
echo "No uninitialised reads detected (see $LOG)"
