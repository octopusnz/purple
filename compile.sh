#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: compile.sh
#    Description: Bash build script to assist with compiling
#=========================================================================

set -euo pipefail
set -E
# Ensure predictable field splitting
IFS=$' \t\n'

# Enable alias expansion in non-interactive shell
shopt -s expand_aliases
# Prefer a locally built toolchain in /usr/local/bin; fall back to whatever
# is on PATH (a distro's packages, or a CI runner's).
find_tool() {
    if [ -x "/usr/local/bin/$1" ]; then
        echo "/usr/local/bin/$1"
    else
        command -v "$1" 2>/dev/null || echo "$1"
    fi
}
# The compiler for the production and test builds: gcc unless CC names
# another (CI builds with CC=clang too, since each compiler warns about
# different things). EXTRA_CFLAGS adds flags to those builds, e.g. -Werror.
# Set before the aliases below, which would make command -v print alias
# text instead of a path.
BUILD_CC="${CC:-$(find_tool gcc)}"
read -r -a EXTRA_FLAGS <<< "${EXTRA_CFLAGS:-}"

# Expanded once, here, on purpose: each tool's path is looked up at startup.
# shellcheck disable=SC2139
alias gcc="$(find_tool gcc)"
# shellcheck disable=SC2139
alias clang="$(find_tool clang)"
# shellcheck disable=SC2139
alias clang-tidy="$(find_tool clang-tidy)"
# shellcheck disable=SC2139
alias scan-build="$(find_tool scan-build)"

# True if a controlling terminal is available. Without one (CI, IDE agents,
# nohup), opening /dev/tty fails, and bash reports that failed redirection
# before any 2>/dev/null on the same command takes effect.
HAVE_TTY=false
if { : >/dev/tty; } 2>/dev/null; then HAVE_TTY=true; fi

# Cleanup handler: kill background fuzz progress indicator on any exit or interrupt
FUZZ_PROGRESS_PID=""
cleanup() {
    if [ -n "${FUZZ_PROGRESS_PID}" ]; then
        kill "${FUZZ_PROGRESS_PID}" 2>/dev/null || true
        wait "${FUZZ_PROGRESS_PID}" 2>/dev/null || true
        if [ "$HAVE_TTY" = true ]; then printf '\r%-80s\r' '' >/dev/tty; fi
    fi
}
trap cleanup EXIT INT TERM

# Check for mode
DEBUG_MODE=false
TEST_MODE=false
LEAKS_MODE=false
FUZZ_MODE=false
FUZZ_LONG_MODE=false
if [ $# -gt 0 ]; then
    if [ "$1" = "--debug" ] || [ "$1" = "debug" ]; then
        DEBUG_MODE=true
        echo "Building in DEBUG mode with ASAN, UBSan, and Valgrind checks..."
    elif [ "$1" = "--test" ] || [ "$1" = "test" ]; then
        TEST_MODE=true
        echo "Building and running UNIT TESTS..."
    elif [ "$1" = "--leaks" ] || [ "$1" = "leaks" ]; then
        LEAKS_MODE=true
        echo "Building and running UNIT TESTS under a LEAK CHECKER..."
    elif [ "$1" = "--fuzz" ] || [ "$1" = "fuzz" ]; then
        FUZZ_MODE=true
        echo "Building coverage-guided FUZZ TESTING binaries..."
    elif [ "$1" = "--fuzz-long" ] || [ "$1" = "fuzz-long" ]; then
        FUZZ_MODE=true
        FUZZ_LONG_MODE=true
        echo "Building coverage-guided FUZZ TESTING binaries (extended 84-minute run)..."
    elif [ "$1" = "--msan" ] || [ "$1" = "msan" ]; then
        # MemorySanitizer has its own script (Linux and clang only).
        exec tools/msan.sh
    elif [ "$1" = "--clean" ] || [ "$1" = "clean" ]; then
        echo "Cleaning binaries and object files..."
        if [ -d build ]; then
            echo "Removing build directory"
            rm -rf build
        fi
        echo "Clean complete."
        exit 0
    else
        echo "Error: Invalid argument '$1'"
        echo "Usage: $0 [--debug|debug|--test|test|--leaks|leaks|--fuzz|fuzz|--fuzz-long|fuzz-long|--msan|msan|--clean|clean]"
        echo "  No arguments: Production build with optimizations"
        echo "  --debug or debug: Debug build with ASAN, UBSan, and Valgrind checks"
        echo "  --test or test: Build and run unit tests"
        echo "  --leaks or leaks: Run the unit tests under this platform's leak checker"
        echo "                    (macOS: leaks; Linux: Valgrind, else LeakSanitizer)"
        echo "  --fuzz or fuzz: Build and run coverage-guided fuzz testing (60s per target, 7 min total)"
        echo "                  (FUZZ_SECONDS=<n> sets the time per target)"
        echo "  --fuzz-long or fuzz-long: Extended fuzz testing (12 min per target, 84 min total)"
        echo "  --msan or msan: Unit tests and a short pass of every fuzzer under MemorySanitizer"
        echo "                  (uninitialised reads; MSAN_FUZZ_SECONDS=<n> sets the time per target)"
        echo "  --clean or clean: Remove all binaries and object files"
        echo "Production and test builds use \$CC (default gcc) and add \$EXTRA_CFLAGS."
        exit 1
    fi
else
    echo "Building in PRODUCTION mode with optimizations..."
fi

# Create directories if they don't exist
mkdir -p build
# One corpus per fuzz target: a shared folder made every target load (and
# spend time on) inputs written for the others.
mkdir -p fuzz/corpus/{resource_path,tilemap_parse,actor_move,actor_animation,combat,dialogue_parse,savegame_load}
mkdir -p logs

# Each mode removes only the binaries it's about to rebuild, so (say) a
# test run doesn't delete the game a production build just made.
if [ "$FUZZ_MODE" = false ] && [ "$DEBUG_MODE" = false ] && [ "$TEST_MODE" = false ] && [ "$LEAKS_MODE" = false ]; then
    if [ -f build/main ]; then
        echo "Removing old production binary..."
        rm build/main
    fi
fi

if [ "$DEBUG_MODE" = true ]; then
    if [ -f build/main-asan ]; then
        echo "Removing old ASAN binary..."
        rm build/main-asan
    fi
    if [ -f build/main-valgrind ]; then
        echo "Removing old Valgrind binary..."
        rm build/main-valgrind
    fi
    if [ -f build/main-ubsan ]; then
        echo "Removing old UBSan binary..."
        rm build/main-ubsan
    fi
    if [ -f main-ubsan ]; then
        echo "Removing old UBSan binary..."
        rm main-ubsan
    fi
fi

# Debug-mode reporting. Each check prints one line here as well as writing
# its log; static analysers only report, but sanitizer or Valgrind errors
# make the run exit non-zero at the end.
SOURCE_FINDING='^[A-Za-z0-9_./-]+\.[ch]:[0-9]+:[0-9]+: '
RUNTIME_FAILURES=0
count_lines() {  # <log> <extended regex>
    grep -cE "$2" "$1" || true
}
report_runtime() {  # <label> <log> <1 if errors were found>
    if [ "$3" -eq 1 ]; then
        echo "  $1: ERRORS FOUND (see $2)"
        RUNTIME_FAILURES=$((RUNTIME_FAILURES + 1))
    else
        echo "  $1: clean"
    fi
}
# A tool that isn't installed is reported, not silently counted as clean.
have_tool() {  # <command> <label>
    if command -v "$1" >/dev/null 2>&1; then return 0; fi
    echo "  $2: NOT RUN ($1 is not installed)"
    return 1
}

# Function to format elapsed time (shows ms if < 1s, otherwise seconds)
format_elapsed_time() {
    local elapsed_ms=$1
    if [ "$elapsed_ms" -lt 1000 ]; then
        echo "${elapsed_ms}ms"
    else
        local elapsed_s=$((elapsed_ms / 1000))
        echo "${elapsed_s}s"
    fi
}

# Print a progress line each time a new fuzz target starts.
# Runs in the background; killed by the parent when the fuzz block completes.
# Arguments: <log_file> <total_run_targets>
fuzz_progress() {
    set +euo pipefail
    local log_file="$1"
    local total="$2"
    local last_target="" current_target="" completed=0

    echo "  Building fuzz targets..."
    while true; do
        sleep 2
        if [ -f "$log_file" ]; then
            completed=$(grep -c "^--- Running" "$log_file" 2>/dev/null || echo 0)
            current_target=$(grep "^--- Running" "$log_file" 2>/dev/null | tail -1 \
                | sed 's/^--- Running \(.*\) fuzzer.*/\1/')
        fi
        if [ -n "$current_target" ] && [ "$current_target" != "$last_target" ]; then
            echo "  [${completed}/${total}] ${current_target}"
            last_target="$current_target"
        fi
    done
}

# Set compilation flags based on mode
BUILD_START_TIME=$(date +%s%3N)
if [ "$DEBUG_MODE" = true ]; then
    # Debug build with sanitizers
    echo "Compiling with GCC..."
    GCC_LOG="logs/gcc_$(date +%Y-%m-%d_%H-%M-%S).log"

    # Capture each build's output separately so logs are clean even though
    # asan / ubsan / valgrind targets are built in parallel.
    _asan_tmp=$(mktemp)
    _ubsan_tmp=$(mktemp)
    _valgrind_tmp=$(mktemp)
    _asan_status=0
    _ubsan_status=0
    _valgrind_status=0

    {
        echo "--- Building main-asan ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-asan \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -std=c99 -pipe \
            -fsanitize=address \
            -lraylib -lm -lpthread -ldl -lrt -lX11 2>&1
    } > "$_asan_tmp" &
    _asan_pid=$!

    {
        echo "--- Building main-ubsan ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-ubsan \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -std=c99 -pipe \
            -fsanitize=undefined -fno-sanitize-recover=undefined \
            -lraylib -lm -lpthread -ldl -lrt -lX11 2>&1
    } > "$_ubsan_tmp" &
    _ubsan_pid=$!

    {
        # -fanalyzer runs on this build only. Sanitizer instrumentation
        # confuses it: UBSan's own NULL checks look like the code checking
        # a pointer it already used (a false positive in ParseRow).
        echo "--- Building main-valgrind ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-valgrind \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -fanalyzer -std=c99 -pipe \
            -lraylib -lm -lpthread -ldl -lrt -lX11 2>&1
    } > "$_valgrind_tmp" || _valgrind_status=$?

    # Wait for each build on its own: "wait pid1 pid2" returns only the last
    # one's status, which let a failed ASan build go unnoticed.
    wait "$_asan_pid" || _asan_status=$?
    wait "$_ubsan_pid" || _ubsan_status=$?

    {
        echo "=== GCC Compilation ==="
        echo "GCC Version: $(gcc --version | head -1)"
        echo "Started: $(date)"
        echo ""
        cat "$_asan_tmp"
        echo ""
        cat "$_ubsan_tmp"
        echo ""
        cat "$_valgrind_tmp"
        echo ""
        echo "Completed: $(date)"
    } > "$GCC_LOG"

    rm -f "$_asan_tmp" "$_ubsan_tmp" "$_valgrind_tmp"
    unset _asan_tmp _ubsan_tmp _valgrind_tmp _asan_pid _ubsan_pid

    # Stop here if any build failed: the checks below would otherwise run
    # a missing binary and report it clean.
    _build_failed=false
    for _build in "main-asan:$_asan_status" "main-ubsan:$_ubsan_status" "main-valgrind:$_valgrind_status"; do
        if [ "${_build#*:}" -ne 0 ]; then
            echo "Error: GCC build of ${_build%%:*} failed (exit code ${_build#*:})" >&2
            _build_failed=true
        fi
    done
    if [ "$_build_failed" = true ]; then
        grep -E "error:" "$GCC_LOG" | head -20 >&2 || true
        echo "See $GCC_LOG for the full output." >&2
        exit 1
    fi
    unset _asan_status _ubsan_status _valgrind_status _build _build_failed
    echo "  GCC: $(count_lines "$GCC_LOG" "${SOURCE_FINDING}(warning|error):") warning(s) across the three builds (see $GCC_LOG)"
    
    # Clean up old GCC log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/gcc_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/gcc_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo "Compiling with Clang..."
    CLANG_LOG="logs/clang_$(date +%Y-%m-%d_%H-%M-%S).log"
    _clang_status=0
    {
        echo "=== Clang Compilation ==="
        echo "Clang Version: $(clang --version | head -1)"
        echo "Started: $(date)"
        echo ""
        echo "--- Building main-clang ---"
        clang main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-clang \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 -std=c99 -pipe \
            -lraylib -lm -lpthread -ldl -lrt -lX11 2>&1 || _clang_status=$?
        echo ""
        echo "Completed: $(date)"
    } > "$CLANG_LOG" 2>&1
    if [ "$_clang_status" -ne 0 ]; then
        echo "Error: Clang build of main-clang failed (exit code $_clang_status)" >&2
        grep -E "error:" "$CLANG_LOG" | head -20 >&2 || true
        echo "See $CLANG_LOG for the full output." >&2
        exit 1
    fi
    unset _clang_status
    echo "  Clang: $(count_lines "$CLANG_LOG" "${SOURCE_FINDING}(warning|error):") warning(s) (see $CLANG_LOG)"
    
    # Clean up old Clang log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/clang_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/clang_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
elif [ "$TEST_MODE" = true ]; then
    # Test build
    echo "Compiling tests..."
    "$BUILD_CC" resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c \
        /usr/local/include/unity/unity.c test/test.c \
        -o build/test_runner -Wall -Wextra -Wpedantic -std=c99 -pipe -I. \
        ${EXTRA_FLAGS[@]+"${EXTRA_FLAGS[@]}"} \
        -lraylib -lm -lpthread -ldl -lrt -lX11
elif [ "$LEAKS_MODE" = true ]; then
    # Leak-check build: tools/leakcheck.sh picks the checker for this
    # platform and says which flags the binary needs for it.
    LEAK_TOOL="$(tools/leakcheck.sh --tool)"
    read -r -a LEAK_FLAGS <<< "$(tools/leakcheck.sh --flags)"
    echo "Leak checker: $LEAK_TOOL"
    echo "Compiling tests..."
    gcc resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c \
        /usr/local/include/unity/unity.c test/test.c \
        -o build/test_runner-leaks -Wall -Wextra -Wpedantic -std=c99 -I. \
        "${LEAK_FLAGS[@]}" \
        -lraylib -lm -lpthread -ldl -lrt -lX11
elif [ "$FUZZ_MODE" = false ] && [ "$DEBUG_MODE" = false ] && [ "$TEST_MODE" = false ] && [ "$LEAKS_MODE" = false ]; then
    # Production build with size optimizations
    "$BUILD_CC" main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main \
        -Wall -Wextra -Wpedantic -std=c99 -Os -s -flto=auto -pipe -DNDEBUG \
        ${EXTRA_FLAGS[@]+"${EXTRA_FLAGS[@]}"} \
        -ffunction-sections -fdata-sections -fomit-frame-pointer \
        -fno-asynchronous-unwind-tables -fno-unwind-tables \
        -Wl,--gc-sections -Wl,--as-needed -Wl,-O1 \
        -lraylib -lm -lpthread -ldl -lrt -lX11
    strip --strip-all build/main
    echo "Production build complete"
fi

# Run debug checks only in debug mode
if [ "$DEBUG_MODE" = true ]; then
    echo "Running cppcheck static analysis..."
    CPPCHECK_LOG="logs/cppcheck_$(date +%Y-%m-%d_%H-%M-%S).log"
    CHECKERS_REPORT=$(mktemp)
    {
        echo "=== Cppcheck Static Analysis ==="
        echo "Cppcheck Version: $(cppcheck --version)"
        echo "Started: $(date)"
        echo ""
        cppcheck --check-level=exhaustive --enable=all --inconclusive \
            --verbose --force --suppress=missingIncludeSystem \
            --suppress=staticFunction:resource.c --std=c99 \
            --checkers-report="$CHECKERS_REPORT" \
            main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c 2>&1 || true
        echo ""
        echo "=== Checkers Report ==="
        cat "$CHECKERS_REPORT"
        echo ""
        echo "Completed: $(date)"
    } > "$CPPCHECK_LOG"
    rm "$CHECKERS_REPORT"
    if have_tool cppcheck cppcheck; then
        echo "  cppcheck: $(count_lines "$CPPCHECK_LOG" "${SOURCE_FINDING}(error|warning|style|performance|portability):") finding(s) (see $CPPCHECK_LOG)"
    fi
    
    # Clean up old cppcheck log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/cppcheck_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/cppcheck_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo "Running clang-tidy static analysis..."
    CLANGTIDY_LOG="logs/clang-tidy_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Clang-Tidy Static Analysis ==="
        echo "Clang-Tidy Version: $(clang-tidy --version 2>&1 | grep -i 'version' | head -1)"
        echo "Started: $(date)"
        echo ""
        clang-tidy main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -- \
            -std=c99 -I. -I/usr/include 2>&1 || true
        echo ""
        echo "Completed: $(date)"
    } > "$CLANGTIDY_LOG"
    if have_tool clang-tidy clang-tidy; then
        echo "  clang-tidy: $(count_lines "$CLANGTIDY_LOG" "${SOURCE_FINDING}(warning|error):") warning(s) (see $CLANGTIDY_LOG)"
    fi
    
    # Clean up old clang-tidy log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/clang-tidy_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/clang-tidy_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo "Running scan-build static analysis..."
    SCANBUILD_LOG="logs/scan-build_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Scan-Build Static Analysis ==="
        echo "Clang Version: $(clang --version 2>&1 | grep -i 'version' | head -1)"
        echo "Started: $(date)"
        echo ""
        scan-build -o build/scan-build-results gcc main.c \
            resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o /dev/null -std=c99 \
            -lraylib -lm -lpthread -ldl -lrt -lX11 2>&1 || true
        echo ""
        echo "Completed: $(date)"
    } > "$SCANBUILD_LOG"
    if have_tool scan-build scan-build; then
        echo "  scan-build: $(grep -oE "(No|[0-9]+) bugs? found" "$SCANBUILD_LOG" | tail -1 || echo "no result") (see $SCANBUILD_LOG)"
    fi
    
    # Clean up old scan-build log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/scan-build_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/scan-build_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo "Running AddressSanitizer check..."
    ASAN_LOG="logs/asan_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== AddressSanitizer Analysis ==="
        echo "GCC Version: $(gcc --version | head -1)"
        echo "Sanitizer: AddressSanitizer (ASAN)"
        echo "Started: $(date)"
        echo ""
        timeout 5 ./build/main-asan 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$ASAN_LOG" 2>&1
    
    # Add status summary
    if grep -q "ERROR: AddressSanitizer" "$ASAN_LOG"; then
        echo "Status: MEMORY ERRORS DETECTED" >> "$ASAN_LOG"
        report_runtime "AddressSanitizer" "$ASAN_LOG" 1
    else
        echo "Status: No memory errors detected" >> "$ASAN_LOG"
        report_runtime "AddressSanitizer" "$ASAN_LOG" 0
    fi
    echo "Completed: $(date)" >> "$ASAN_LOG"
    
    # Clean up old ASAN log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/asan_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/asan_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi

    echo "Running UBSan check..."
    UBSAN_LOG="logs/ubsan_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== UndefinedBehaviorSanitizer Analysis ==="
        echo "GCC Version: $(gcc --version | head -1)"
        echo "Sanitizer: UndefinedBehaviorSanitizer (UBSan)"
        echo "Started: $(date)"
        echo ""
        timeout 5 ./build/main-ubsan 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$UBSAN_LOG" 2>&1

    # Add status summary
    if grep -q "runtime error:" "$UBSAN_LOG"; then
        echo "Status: UNDEFINED BEHAVIOR DETECTED" >> "$UBSAN_LOG"
        report_runtime "UBSan" "$UBSAN_LOG" 1
    else
        echo "Status: No undefined behavior detected" >> "$UBSAN_LOG"
        report_runtime "UBSan" "$UBSAN_LOG" 0
    fi
    echo "Completed: $(date)" >> "$UBSAN_LOG"

    # Clean up old UBSan log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/ubsan_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/ubsan_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo "Checking with Valgrind for memory issues..."
    VALGRIND_LOG="logs/valgrind_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Valgrind Memory Analysis ==="
        echo "Valgrind Version: $(valgrind --version)"
        echo "Started: $(date)"
        echo ""
        # Valgrind runs the game many times slower than native: it can
        # take ~20s just to get through GPU driver start-up, so give it
        # long enough to reach the game loop. Being killed mid-frame leaves
        # the GPU driver's memory "possibly lost" (tens of thousands of
        # records), so, like tools/leakcheck.sh, only definite and indirect
        # leaks count; invalid reads/writes and uninitialised use still do.
        timeout 30 valgrind --leak-check=full -s \
            --show-leak-kinds=definite,indirect \
            --errors-for-leak-kinds=definite,indirect \
            --suppressions=valgrind.supp ./build/main-valgrind 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$VALGRIND_LOG" 2>&1
    
    # Add status summary
    if ! command -v valgrind >/dev/null 2>&1; then
        echo "Status: NOT RUN - valgrind is not installed" >> "$VALGRIND_LOG"
        have_tool valgrind Valgrind || true
    elif grep -q "ERROR SUMMARY: [1-9]" "$VALGRIND_LOG"; then
        echo "Status: MEMORY ERRORS DETECTED" >> "$VALGRIND_LOG"
        report_runtime "Valgrind" "$VALGRIND_LOG" 1
    elif ! grep -q "ERROR SUMMARY:" "$VALGRIND_LOG"; then
        # No summary means Valgrind itself didn't finish its report.
        echo "Status: NO RESULT - Valgrind produced no error summary" >> "$VALGRIND_LOG"
        report_runtime "Valgrind (no error summary)" "$VALGRIND_LOG" 1
    else
        echo "Status: No critical memory errors detected" >> "$VALGRIND_LOG"
        report_runtime "Valgrind" "$VALGRIND_LOG" 0
    fi
    echo "Completed: $(date)" >> "$VALGRIND_LOG"
    
    
    # Clean up old Valgrind log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/valgrind_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/valgrind_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    TOTAL_END_TIME=$(date +%s%3N)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total debug execution time: ${TOTAL_ELAPSED}"
    if [ "$RUNTIME_FAILURES" -gt 0 ]; then
        echo "Runtime checks found errors in $RUNTIME_FAILURES of 3 (see the logs above)"
        exit 1
    fi

elif [ "$TEST_MODE" = true ]; then
    echo ""
    echo "Running unit tests..."
    echo "===================="
    # Captured rather than left to `set -e`, which would end the script
    # here and skip the failure message below.
    TEST_EXIT_CODE=0
    ./build/test_runner || TEST_EXIT_CODE=$?
    echo "===================="
    if [ $TEST_EXIT_CODE -eq 0 ]; then
        echo "All tests passed!"
    else
        echo "Tests failed with exit code $TEST_EXIT_CODE"
        exit $TEST_EXIT_CODE
    fi
    TOTAL_END_TIME=$(date +%s%3N)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total test execution time: ${TOTAL_ELAPSED}"

elif [ "$LEAKS_MODE" = true ]; then
    echo ""
    echo "Running unit tests under $LEAK_TOOL..."
    LEAKS_LOG="logs/leaks_$(date +%Y-%m-%d_%H-%M-%S).log"
    LEAK_EXIT_CODE=0
    {
        echo "=== Leak Check ==="
        echo "Checker: $LEAK_TOOL"
        echo "Started: $(date)"
        echo ""
        tools/leakcheck.sh --run ./build/test_runner-leaks
    } > "$LEAKS_LOG" 2>&1 || LEAK_EXIT_CODE=$?
    echo "Completed: $(date)" >> "$LEAKS_LOG"

    # Clean up old leak-check log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/leaks_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/leaks_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi

    # The unit tests run under the checker, so a test failure shows up
    # here too; Unity's summary line tells the two apart.
    TEST_SUMMARY="$(grep -E "^[0-9]+ Tests [0-9]+ Failures" "$LEAKS_LOG" | tail -1 || true)"
    echo "${TEST_SUMMARY:-Unit tests did not report a summary}"
    if [ -n "$TEST_SUMMARY" ] && ! grep -qE " 0 Failures" <<< "$TEST_SUMMARY"; then
        echo "Unit tests failed (see $LEAKS_LOG)"
        exit 1
    elif [ "$LEAK_EXIT_CODE" -eq 0 ]; then
        echo "No leaks detected"
    elif [ "$LEAK_EXIT_CODE" -eq 1 ]; then
        echo "LEAKS OR MEMORY ERRORS DETECTED (see $LEAKS_LOG)"
        exit 1
    else
        echo "Leak check could not run (exit code $LEAK_EXIT_CODE, see $LEAKS_LOG)"
        exit "$LEAK_EXIT_CODE"
    fi
    TOTAL_END_TIME=$(date +%s%3N)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total leak check time: ${TOTAL_ELAPSED}"

elif [ "$FUZZ_MODE" = true ]; then
    echo ""
    echo "Compiling fuzz targets..."
    
    # Ensure clang is available for libFuzzer
    if ! command -v clang &> /dev/null; then
        echo "Error: clang is required for fuzzing. Please install clang."
        exit 1
    fi
    
    mkdir -p build/fuzz_artifacts
    # Artifacts left by earlier runs would otherwise be counted as this run's
    # findings. Move them aside (kept, so old failures can still be
    # reproduced) so the summary reports only what this run finds.
    mkdir -p build/fuzz_artifacts/previous
    find build/fuzz_artifacts -maxdepth 1 -type f -exec mv -f {} build/fuzz_artifacts/previous/ \;
    PREVIOUS_ARTIFACT_COUNT=$(find build/fuzz_artifacts/previous -type f | wc -l | tr -d ' ')
    
    FUZZ_LOG="logs/fuzz_$(date +%Y-%m-%d_%H-%M-%S).log"

    # Determine timeout now (in the parent shell) so fuzz_progress can compute ETA
    if [ "$FUZZ_LONG_MODE" = true ]; then
        FUZZ_TIMEOUT=720
        FUZZ_DESC="12 minutes"
    else
        # FUZZ_SECONDS shortens (or lengthens) the quick run, e.g. for CI.
        FUZZ_TIMEOUT="${FUZZ_SECONDS:-60}"
        case "$FUZZ_TIMEOUT" in
            ''|*[!0-9]*|0) echo "Error: FUZZ_SECONDS must be a positive whole number" >&2; exit 1 ;;
        esac
        FUZZ_DESC="$FUZZ_TIMEOUT seconds"
    fi

    # Start the progress indicator (prints one line per new target)
    fuzz_progress "$FUZZ_LOG" 7 &
    FUZZ_PROGRESS_PID=$!

    {
        echo "=== Fuzzing Campaign ==="
        echo "Clang Version: $(clang --version | head -1)"
        echo "Started: $(date)"
        echo ""
        echo "--- Building fuzz_resource_path target ---"
        clang resource.c fuzz/fuzz_resource_path.c -o build/fuzz_resource_path \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 2>&1
        echo ""
        echo "--- Building fuzz_tilemap_parse target ---"
        clang tilemap.c fileio.c fuzz/fuzz_tilemap_parse.c -o build/fuzz_tilemap_parse \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -lm 2>&1
        echo ""
        echo "--- Building fuzz_actor_move target ---"
        clang game.c tilemap.c actor.c fileio.c fuzz/fuzz_actor_move.c -o build/fuzz_actor_move \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -lm 2>&1
        echo ""
        echo "--- Building fuzz_actor_animation target ---"
        clang tilemap.c actor.c fileio.c fuzz/fuzz_actor_animation.c -o build/fuzz_actor_animation \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -lm 2>&1
        echo ""
        echo "--- Building fuzz_combat target ---"
        clang combat.c economy.c savegame.c game.c npc.c dialogue.c particles.c weather.c daynight.c tilemap.c actor.c fileio.c fuzz/fuzz_combat.c -o build/fuzz_combat \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -lm 2>&1
        echo ""
        echo "--- Building fuzz_dialogue_parse target ---"
        clang dialogue.c game.c tilemap.c actor.c fileio.c fuzz/fuzz_dialogue_parse.c -o build/fuzz_dialogue_parse \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -lm 2>&1
        echo ""
        echo "--- Building fuzz_savegame_load target ---"
        clang savegame.c fileio.c fuzz/fuzz_savegame_load.c -o build/fuzz_savegame_load \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 2>&1
        echo ""
        # Count initial corpus files
        INITIAL_CORPUS_COUNT=$(find fuzz/corpus -type f 2>/dev/null | wc -l)
        echo "Corpus count: $INITIAL_CORPUS_COUNT"
        echo ""
        echo "--- Running resource path fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_resource_path \
            -max_len=512 \
            -artifact_prefix=build/fuzz_artifacts/resource_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/resource_path/ 2>&1 || true
        echo ""
        echo "--- Running tilemap parse fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_tilemap_parse \
            -max_len=2048 \
            -artifact_prefix=build/fuzz_artifacts/tilemap_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/tilemap_parse/ 2>&1 || true
        echo ""
        echo "--- Running actor move fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_actor_move \
            -max_len=32 \
            -artifact_prefix=build/fuzz_artifacts/actor_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/actor_move/ 2>&1 || true
        echo ""
        echo "--- Running actor animation fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_actor_animation \
            -max_len=64 \
            -artifact_prefix=build/fuzz_artifacts/actor_anim_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/actor_animation/ 2>&1 || true
        echo ""
        echo "--- Running combat fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_combat \
            -max_len=2048 \
            -artifact_prefix=build/fuzz_artifacts/combat_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/combat/ 2>&1 || true
        echo ""
        echo "--- Running dialogue parse fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_dialogue_parse \
            -max_len=1024 \
            -artifact_prefix=build/fuzz_artifacts/dialogue_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/dialogue_parse/ 2>&1 || true
        echo ""
        echo "--- Running savegame load fuzzer ($FUZZ_DESC) ---"
        timeout "$FUZZ_TIMEOUT" ./build/fuzz_savegame_load \
            -max_len=2048 \
            -artifact_prefix=build/fuzz_artifacts/savegame_ \
            -use_value_profile=1 \
            -timeout=5 \
            fuzz/corpus/savegame_load/ 2>&1 || true
        echo ""
        # Count final corpus files and display statistics
        FINAL_CORPUS_COUNT=$(find fuzz/corpus -type f 2>/dev/null | wc -l)
        NEW_CORPUS_FILES=$((FINAL_CORPUS_COUNT - INITIAL_CORPUS_COUNT))
        echo "Corpus count: $FINAL_CORPUS_COUNT"
        echo "Corpus created: $NEW_CORPUS_FILES"
        echo ""
        echo "Completed: $(date)"
    } > "$FUZZ_LOG" 2>&1

    # Stop the progress indicator
    kill "$FUZZ_PROGRESS_PID" 2>/dev/null || true
    wait "$FUZZ_PROGRESS_PID" 2>/dev/null || true
    echo "Fuzzing complete."
    
    # Clean up old fuzz log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/fuzz_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/fuzz_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    
    echo ""
    
    # Display corpus statistics in terminal
    FINAL_CORPUS_COUNT=$(find fuzz/corpus -type f 2>/dev/null | wc -l)
    INITIAL_CORPUS_COUNT=$(grep "^Corpus count:" "$FUZZ_LOG" | head -1 | awk '{print $3}')
    NEW_CORPUS_FILES=$((FINAL_CORPUS_COUNT - INITIAL_CORPUS_COUNT))
    echo "Corpus count: $FINAL_CORPUS_COUNT"
    echo "Corpus created: $NEW_CORPUS_FILES"
    echo ""
    
    # Check this run's artifacts for failures (terminal output and log file).
    # Only the top level counts: earlier runs' artifacts were moved to
    # previous/ before fuzzing. libFuzzer names failures crash-, leak-,
    # timeout- and oom-; slow-unit- files are informational and not counted.
    count_artifacts() {
        find build/fuzz_artifacts -maxdepth 1 -type f -name "*$1-*" 2>/dev/null | wc -l | tr -d ' '
    }
    CRASH_COUNT=$(count_artifacts crash)
    LEAK_COUNT=$(count_artifacts leak)
    TIMEOUT_COUNT=$(count_artifacts timeout)
    OOM_COUNT=$(count_artifacts oom)
    ISSUE_COUNT=$((CRASH_COUNT + LEAK_COUNT + TIMEOUT_COUNT + OOM_COUNT))

    if [ "$PREVIOUS_ARTIFACT_COUNT" -gt 0 ]; then
        echo "Not counted: $PREVIOUS_ARTIFACT_COUNT artifact(s) from earlier runs in build/fuzz_artifacts/previous/"
        echo ""
    fi

    if [ "$ISSUE_COUNT" -gt 0 ]; then
        echo "Fuzzer found issues:"
        for kind in crash leak timeout oom; do
            n=$(count_artifacts "$kind")
            if [ "$n" -gt 0 ]; then
                echo "  $kind: $n"
                find build/fuzz_artifacts -maxdepth 1 -type f -name "*$kind-*" 2>/dev/null | head -5 | sed 's/^/    /' || true
            fi
        done

        # Append summary to log file
        {
            echo ""
            echo "=== FAILURE ARTIFACTS ==="
            find build/fuzz_artifacts -maxdepth 1 -type f \( -name "*crash-*" -o -name "*leak-*" \
                -o -name "*timeout-*" -o -name "*oom-*" \) 2>/dev/null
            echo ""
            echo "=== RESULTS SUMMARY ==="
            echo "Crashes: $CRASH_COUNT"
            echo "Memory Leaks: $LEAK_COUNT"
            echo "Timeouts: $TIMEOUT_COUNT"
            echo "Out of memory: $OOM_COUNT"
            echo "Status: FAIL - Issues detected"
        } >> "$FUZZ_LOG"

        exit 1
    fi

    echo "No crashes, leaks, timeouts or out-of-memory errors detected!"
    {
        echo ""
        echo "=== RESULTS SUMMARY ==="
        echo "Crashes: 0"
        echo "Memory Leaks: 0"
        echo "Timeouts: 0"
        echo "Out of memory: 0"
        echo "Status: PASS - No issues detected"
    } >> "$FUZZ_LOG"

    TOTAL_END_TIME=$(date +%s%3N)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total fuzz execution time: ${TOTAL_ELAPSED}"

elif [ "$DEBUG_MODE" = false ] && [ "$TEST_MODE" = false ] && [ "$LEAKS_MODE" = false ] && [ "$FUZZ_MODE" = false ] && [ "$FUZZ_LONG_MODE" = false ]; then
    # Production mode total time
    TOTAL_END_TIME=$(date +%s%3N)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total build time: ${TOTAL_ELAPSED}"
fi


