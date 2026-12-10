#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: compile-mac.sh
#    Description: Bash build script to assist with compiling
#=========================================================================

set -euo pipefail
set -E
# Ensure predictable field splitting
IFS=$' \t\n'

# Enable alias expansion in non-interactive shell
shopt -s expand_aliases
# Prefer the newest versioned Homebrew GCC (gcc-NN) on PATH, so a new major
# release is picked up without editing this list; /usr/bin/gcc is Apple clang.
find_gnu_gcc() {
    local v
    for v in $(seq 30 -1 10); do
        if command -v "gcc-$v" >/dev/null 2>&1; then
            command -v "gcc-$v"
            return
        fi
    done
    command -v gcc 2>/dev/null || echo "gcc"
}
# Expanded once, here, on purpose: each tool's path is looked up at startup.
# shellcheck disable=SC2139
alias gcc="$(find_gnu_gcc)"
# shellcheck disable=SC2139
alias clang="$(command -v clang 2>/dev/null || echo "clang")"
# Homebrew's LLVM keeps clang-tidy/scan-build out of PATH (it's keg-only), so
# fall back to its bin directory when they aren't found on PATH.
HOMEBREW_LLVM_BIN="/opt/homebrew/opt/llvm/bin"
find_llvm_tool() {
    if command -v "$1" >/dev/null 2>&1; then
        command -v "$1"
    elif [ -x "$HOMEBREW_LLVM_BIN/$1" ]; then
        echo "$HOMEBREW_LLVM_BIN/$1"
    fi
}
CLANG_TIDY_BIN="$(find_llvm_tool clang-tidy)"
SCAN_BUILD_BIN="$(find_llvm_tool scan-build)"

# True if a controlling terminal is available for the live fuzz progress
# line. Without one (CI, IDE agents, nohup), writes to /dev/tty fail and,
# under `set -e`, would abort the script before it reports results.
HAVE_TTY=false
if { : >/dev/tty; } 2>/dev/null; then HAVE_TTY=true; fi

# Report (instead of silently "passing") an analysis tool that isn't installed.
skip_tool() {
    echo "  Skipping $1: not installed ($2)"
}

# Debug-mode reporting. Each check prints one line here as well as writing
# its log; static analysers only report, but sanitizer or Valgrind errors
# (or a sanitizer binary that failed to build) make the run exit non-zero.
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

# Warn if 'gcc' resolved to Apple clang (macOS ships /usr/bin/gcc as a clang alias)
# Not piped: under pipefail, grep -q stopping early could fail the pipe.
if grep -q "Apple clang" <<< "$(gcc --version 2>&1)"; then
    echo "Warning: 'gcc' resolves to Apple clang, not GNU GCC."
    echo "Install Homebrew GCC to get real GCC: brew install gcc"
fi

# Millisecond epoch timestamp: use gdate (GNU coreutils) if available, else python3
epoch_ms() {
    if command -v gdate &>/dev/null; then
        gdate +%s%3N
    else
        python3 -c "import time; print(int(time.time() * 1000))"
    fi
}

# Timeout command: prefer gtimeout (GNU coreutils) over BSD timeout
TIMEOUT_CMD=$(command -v gtimeout 2>/dev/null || command -v timeout 2>/dev/null || echo "timeout")

# Ensure Homebrew include/lib paths are searched (required on Apple Silicon)
export CPATH="/opt/homebrew/include${CPATH:+:$CPATH}"
export LIBRARY_PATH="/opt/homebrew/lib${LIBRARY_PATH:+:$LIBRARY_PATH}"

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
        echo "Building coverage-guided FUZZ TESTING binaries (extended 120-minute run)..."
    elif [ "$1" = "--msan" ] || [ "$1" = "msan" ]; then
        # MemorySanitizer is Linux-only; the script says so and exits 2.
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
        echo "Usage: $0 [--debug|debug|--test|test|--leaks|leaks|--fuzz|fuzz|--fuzz-long|fuzz-long|--clean|clean]"
        echo "  No arguments: Production build with optimizations"
        echo "  --debug or debug: Debug build with ASAN, UBSan, and Valgrind checks"
        echo "  --test or test: Build and run unit tests"
        echo "  --leaks or leaks: Run the unit tests under this platform's leak checker"
        echo "                    (macOS: leaks; Linux: Valgrind, else LeakSanitizer)"
        echo "  --fuzz or fuzz: Build and run coverage-guided fuzz testing (60s per target, 7 min total)"
        echo "                  (FUZZ_SECONDS=<n> sets the time per target)"
        echo "  --fuzz-long or fuzz-long: Extended fuzz testing (12 min per target, 84 min total)"
        echo "  --clean or clean: Remove all binaries and object files"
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

# Display a live progress line to /dev/tty while the fuzz log is being written.
# Reads the growing log file to report the current target and elapsed time.
# Run in the background; kill the PID when the fuzzing block completes.
# Arguments: <log_file> <total_run_targets> <timeout_per_target_seconds>
fuzz_progress() {
    set +euo pipefail  # Never let a failed grep/sed kill the indicator
    local log_file="$1"
    local total="$2"
    local timeout_each="$3"
    local total_seconds=$(( timeout_each * total ))
    local start sp elapsed remaining label completed last_target spin eta_str
    local spinners='/-\|'
    start=$(date +%s)
    sp=0

    while true; do
        elapsed=$(( $(date +%s) - start ))
        spin="${spinners:$(( sp % 4 )):1}"
        sp=$(( sp + 1 ))

        completed=0
        last_target=""
        if [ -f "$log_file" ]; then
            completed=$(grep -c "^--- Running" "$log_file" 2>/dev/null)
            last_target=$(grep "^--- Running" "$log_file" 2>/dev/null | tail -1 \
                | sed 's/^--- Running \(.*\) fuzzer.*/\1/')
        fi

        if [ -n "$last_target" ]; then
            label="[${completed}/${total}] Running: ${last_target}"
        else
            label="Building targets"
        fi

        remaining=$(( total_seconds - elapsed ))
        if [ "$remaining" -le 0 ]; then
            eta_str="finishing..."
        elif [ "$remaining" -ge 60 ]; then
            eta_str="~$(( remaining / 60 ))m$(( remaining % 60 ))s remaining"
        else
            eta_str="~${remaining}s remaining"
        fi

        if [ "$HAVE_TTY" = true ]; then
            printf '\r  [%s] %-52s %ds elapsed, %s' \
                "$spin" "$label" "$elapsed" "$eta_str" >/dev/tty
        fi
        sleep 1
    done
}

# Set compilation flags based on mode
BUILD_START_TIME=$(epoch_ms)
if [ "$DEBUG_MODE" = true ]; then
    # Debug build with sanitizers
    echo "Compiling with GCC..."
    GCC_LOG="logs/gcc_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== GCC Compilation ==="
        echo "GCC Version: $(gcc --version | head -1)"
        echo "Started: $(date)"
        echo ""
        echo "--- Building main-asan ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-asan \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -std=c99 -fsanitize=address \
            -lraylib -lm \
            -framework CoreVideo -framework IOKit -framework Cocoa \
            -framework GLUT -framework OpenGL 2>&1
        echo ""
        echo "--- Building main-ubsan ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-ubsan \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -std=c99 \
            -fsanitize=undefined -fno-sanitize-recover=undefined \
            -lraylib -lm \
            -framework CoreVideo -framework IOKit -framework Cocoa \
            -framework GLUT -framework OpenGL 2>&1
        echo ""
        # -fanalyzer runs on this build only. Sanitizer instrumentation
        # confuses it: UBSan's own NULL checks look like the code checking
        # a pointer it already used (a false positive in ParseRow).
        echo "--- Building main-valgrind ---"
        gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-valgrind \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 \
            -fno-omit-frame-pointer -fanalyzer -std=c99 \
            -lraylib -lm \
            -framework CoreVideo -framework IOKit -framework Cocoa \
            -framework GLUT -framework OpenGL 2>&1
        echo ""
        echo "Completed: $(date)"
    } > "$GCC_LOG" 2>&1
    
    # Clean up old GCC log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/gcc_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/gcc_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    echo "  GCC: $(count_lines "$GCC_LOG" "${SOURCE_FINDING}(warning|error):") warning(s) across the three builds (see $GCC_LOG)"
    
    echo "Compiling with Clang..."
    CLANG_LOG="logs/clang_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Clang Compilation ==="
        echo "Clang Version: $(clang --version | head -1)"
        echo "Started: $(date)"
        echo ""
        echo "--- Building main-clang ---"
        clang main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main-clang \
            -Wall -Wextra -Wpedantic -Wunused -Wshadow -Wconversion \
            -Wsign-conversion -Wdouble-promotion -Wformat=2 -std=c99 \
            -lraylib -lm \
            -framework CoreVideo -framework IOKit -framework Cocoa \
            -framework GLUT -framework OpenGL 2>&1
        echo ""
        echo "Completed: $(date)"
    } > "$CLANG_LOG" 2>&1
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
    gcc resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c \
        /opt/homebrew/include/unity/unity.c test/test.c \
        -o build/test_runner -Wall -Wextra -Wpedantic -std=c99 -I. \
        -D_POSIX_C_SOURCE=200809L -D_DARWIN_C_SOURCE \
        -lraylib -lm \
        -framework CoreVideo -framework IOKit -framework Cocoa \
        -framework GLUT -framework OpenGL
elif [ "$LEAKS_MODE" = true ]; then
    # Leak-check build: tools/leakcheck.sh picks the checker for this
    # platform and says which flags the binary needs for it.
    LEAK_TOOL="$(tools/leakcheck.sh --tool)"
    read -r -a LEAK_FLAGS <<< "$(tools/leakcheck.sh --flags)"
    echo "Leak checker: $LEAK_TOOL"
    echo "Compiling tests..."
    gcc resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c \
        /opt/homebrew/include/unity/unity.c test/test.c \
        -o build/test_runner-leaks -Wall -Wextra -Wpedantic -std=c99 -I. \
        "${LEAK_FLAGS[@]}" \
        -D_POSIX_C_SOURCE=200809L -D_DARWIN_C_SOURCE \
        -lraylib -lm \
        -framework CoreVideo -framework IOKit -framework Cocoa \
        -framework GLUT -framework OpenGL
elif [ "$FUZZ_MODE" = false ] && [ "$DEBUG_MODE" = false ] && [ "$TEST_MODE" = false ] && [ "$LEAKS_MODE" = false ]; then
    # Production build with size optimizations
    gcc main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o build/main \
        -Wall -Wextra -Wpedantic -std=c99 -Os -flto -DNDEBUG \
        -ffunction-sections -fdata-sections -fomit-frame-pointer \
        -fno-asynchronous-unwind-tables -fno-unwind-tables \
        -Wl,-dead_strip \
        -lraylib -lm \
        -framework CoreVideo -framework IOKit -framework Cocoa \
        -framework GLUT -framework OpenGL
    strip -x build/main
    echo "Production build complete"
fi

# Run debug checks only in debug mode
if [ "$DEBUG_MODE" = true ]; then
    echo "Running cppcheck static analysis..."
    if ! command -v cppcheck >/dev/null 2>&1; then
        skip_tool cppcheck "brew install cppcheck"
    else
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
    echo "  cppcheck: $(count_lines "$CPPCHECK_LOG" "${SOURCE_FINDING}(error|warning|style|performance|portability):") finding(s) (see $CPPCHECK_LOG)"
    
    # Clean up old cppcheck log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/cppcheck_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/cppcheck_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    fi
    
    echo "Running clang-tidy static analysis..."
    if [ -z "$CLANG_TIDY_BIN" ]; then
        skip_tool clang-tidy "brew install llvm"
    else
    CLANGTIDY_LOG="logs/clang-tidy_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Clang-Tidy Static Analysis ==="
        echo "Clang-Tidy Version: $("$CLANG_TIDY_BIN" --version 2>&1 | grep -i 'version' | head -1)"
        echo "Started: $(date)"
        echo ""
        # Homebrew's clang-tidy doesn't know the macOS SDK or Homebrew's
        # include dir on its own, so pass both (raylib lives under the latter).
        "$CLANG_TIDY_BIN" main.c resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -- \
            -std=c99 -I. -I/opt/homebrew/include -isysroot "$(xcrun --show-sdk-path)" 2>&1 || true
        echo ""
        echo "Completed: $(date)"
    } > "$CLANGTIDY_LOG"
    echo "  clang-tidy: $(count_lines "$CLANGTIDY_LOG" "${SOURCE_FINDING}(warning|error):") warning(s) (see $CLANGTIDY_LOG)"
    
    # Clean up old clang-tidy log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/clang-tidy_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/clang-tidy_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    fi
    
    echo "Running scan-build static analysis..."
    if [ -z "$SCAN_BUILD_BIN" ]; then
        skip_tool scan-build "brew install llvm"
    else
    SCANBUILD_LOG="logs/scan-build_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Scan-Build Static Analysis ==="
        echo "Clang Version: $(clang --version 2>&1 | grep -i 'version' | head -1)"
        echo "Started: $(date)"
        echo ""
        "$SCAN_BUILD_BIN" -o build/scan-build-results clang main.c \
            resource.c tilemap.c actor.c dialogue.c savegame.c game.c combat.c economy.c npc.c particles.c weather.c daynight.c fileio.c -o /dev/null -std=c99 \
            -lraylib -lm \
            -framework CoreVideo -framework IOKit -framework Cocoa \
            -framework GLUT -framework OpenGL 2>&1 || true
        echo ""
        echo "Completed: $(date)"
    } > "$SCANBUILD_LOG"
    echo "  scan-build: $(grep -oE "(No|[0-9]+) bugs? found" "$SCANBUILD_LOG" | tail -1 || echo "no result") (see $SCANBUILD_LOG)"
    
    # Clean up old scan-build log files (keep only 2 most recent)
    # shellcheck disable=SC2012
    if [ "$(ls logs/scan-build_*.log 2>/dev/null | wc -l)" -gt 2 ]; then
        # shellcheck disable=SC2012
        ls -t logs/scan-build_*.log | sed -n '3,$p' | while read -r file; do
            rm "$file"
        done
    fi
    fi
    
    echo "Running AddressSanitizer check..."
    ASAN_LOG="logs/asan_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== AddressSanitizer Analysis ==="
        echo "GCC Version: $(gcc --version | head -1)"
        echo "Sanitizer: AddressSanitizer (ASAN)"
        echo "Started: $(date)"
        echo ""
        $TIMEOUT_CMD 5 ./build/main-asan 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$ASAN_LOG" 2>&1
    
    # Add status summary
    if [ ! -x build/main-asan ]; then
        echo "Status: NOT RUN - build/main-asan failed to build (see $GCC_LOG)" >> "$ASAN_LOG"
        echo "  AddressSanitizer: NOT RUN (build failed, see $GCC_LOG)"
        RUNTIME_FAILURES=$((RUNTIME_FAILURES + 1))
    elif grep -q "ERROR: AddressSanitizer" "$ASAN_LOG"; then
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
        $TIMEOUT_CMD 5 ./build/main-ubsan 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$UBSAN_LOG" 2>&1

    # Add status summary
    if [ ! -x build/main-ubsan ]; then
        echo "Status: NOT RUN - build/main-ubsan failed to build (see $GCC_LOG)" >> "$UBSAN_LOG"
        echo "  UBSan: NOT RUN (build failed, see $GCC_LOG)"
        RUNTIME_FAILURES=$((RUNTIME_FAILURES + 1))
    elif grep -q "runtime error:" "$UBSAN_LOG"; then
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
    if ! command -v valgrind >/dev/null 2>&1; then
        # Valgrind has no Apple Silicon support; the ASan run above covers
        # the same leak/memory-error checks there.
        skip_tool valgrind "unsupported on Apple Silicon; ASan covers memory errors"
    else
    VALGRIND_LOG="logs/valgrind_$(date +%Y-%m-%d_%H-%M-%S).log"
    {
        echo "=== Valgrind Memory Analysis ==="
        echo "Valgrind Version: $(valgrind --version)"
        echo "Started: $(date)"
        echo ""
        # Same policy as compile.sh: long enough to reach the game loop,
        # and only definite/indirect leaks count (a killed process leaves
        # the GPU driver's memory "possibly lost").
        $TIMEOUT_CMD 30 valgrind --leak-check=full -s \
            --show-leak-kinds=definite,indirect \
            --errors-for-leak-kinds=definite,indirect \
            --suppressions=valgrind.supp ./build/main-valgrind 2>&1 || true
        echo ""
        echo "=== Analysis Complete ==="
    } > "$VALGRIND_LOG" 2>&1
    
    # Add status summary
    if grep -q "ERROR SUMMARY: [1-9]" "$VALGRIND_LOG"; then
        echo "Status: MEMORY ERRORS DETECTED" >> "$VALGRIND_LOG"
        report_runtime "Valgrind" "$VALGRIND_LOG" 1
    elif ! grep -q "ERROR SUMMARY:" "$VALGRIND_LOG"; then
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
    fi
    TOTAL_END_TIME=$(epoch_ms)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total debug execution time: ${TOTAL_ELAPSED}"
    if [ "$RUNTIME_FAILURES" -gt 0 ]; then
        echo "Runtime checks failed or found errors: $RUNTIME_FAILURES (see the logs above)"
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
    TOTAL_END_TIME=$(epoch_ms)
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
    TOTAL_END_TIME=$(epoch_ms)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total leak check time: ${TOTAL_ELAPSED}"

elif [ "$FUZZ_MODE" = true ]; then
    echo ""
    echo "Compiling fuzz targets..."
    
    # Fuzzing requires LLVM clang with libFuzzer (Apple's clang does not ship libFuzzer).
    # Use Homebrew LLVM explicitly; Apple's system clang will not work.
    FUZZ_CLANG="/opt/homebrew/opt/llvm/bin/clang"
    if [ ! -x "$FUZZ_CLANG" ]; then
        echo "Error: Homebrew LLVM clang is required for fuzzing (Apple's clang lacks libFuzzer)."
        echo "Install with: brew install llvm"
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

    # Start the live progress indicator (writes to /dev/tty, not the log)
    fuzz_progress "$FUZZ_LOG" 7 "$FUZZ_TIMEOUT" &
    FUZZ_PROGRESS_PID=$!

    {
        echo "=== Fuzzing Campaign ==="
        echo "Clang Version: $($FUZZ_CLANG --version | head -1)"
        echo "Started: $(date)"
        echo ""
        echo "--- Building fuzz_resource_path target ---"
        $FUZZ_CLANG resource.c fuzz/fuzz_resource_path.c -o build/fuzz_resource_path \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 2>&1
        echo ""
        echo "--- Building fuzz_tilemap_parse target ---"
        $FUZZ_CLANG tilemap.c fileio.c fuzz/fuzz_tilemap_parse.c -o build/fuzz_tilemap_parse \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -I/opt/homebrew/include -lm 2>&1
        echo ""
        echo "--- Building fuzz_actor_move target ---"
        $FUZZ_CLANG game.c tilemap.c actor.c fileio.c fuzz/fuzz_actor_move.c -o build/fuzz_actor_move \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -I/opt/homebrew/include -lm 2>&1
        echo ""
        echo "--- Building fuzz_actor_animation target ---"
        $FUZZ_CLANG tilemap.c actor.c fileio.c fuzz/fuzz_actor_animation.c -o build/fuzz_actor_animation \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -I/opt/homebrew/include -lm 2>&1
        echo ""
        echo "--- Building fuzz_combat target ---"
        $FUZZ_CLANG combat.c economy.c savegame.c game.c npc.c dialogue.c particles.c weather.c daynight.c tilemap.c actor.c fileio.c fuzz/fuzz_combat.c -o build/fuzz_combat \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -I/opt/homebrew/include -lm 2>&1
        echo ""
        echo "--- Building fuzz_dialogue_parse target ---"
        $FUZZ_CLANG dialogue.c game.c tilemap.c actor.c fileio.c fuzz/fuzz_dialogue_parse.c -o build/fuzz_dialogue_parse \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 -I/opt/homebrew/include -lm 2>&1
        echo ""
        echo "--- Building fuzz_savegame_load target ---"
        $FUZZ_CLANG savegame.c fileio.c fuzz/fuzz_savegame_load.c -o build/fuzz_savegame_load \
            -fsanitize=fuzzer,address,undefined -fno-sanitize-recover=undefined \
            -fsanitize-coverage=inline-8bit-counters,indirect-calls \
            -std=c99 -Wall -Wextra -g -O1 2>&1
        echo ""
        # Count initial corpus files
        INITIAL_CORPUS_COUNT=$(find fuzz/corpus -type f 2>/dev/null | wc -l)
        echo "Corpus count: $INITIAL_CORPUS_COUNT"
        echo ""
        echo "--- Running resource path fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_resource_path \
            -max_len=512 \
            -artifact_prefix=build/fuzz_artifacts/resource_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/resource_path/ 2>&1 || true
        echo ""
        echo "--- Running tilemap parse fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_tilemap_parse \
            -max_len=2048 \
            -artifact_prefix=build/fuzz_artifacts/tilemap_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/tilemap_parse/ 2>&1 || true
        echo ""
        echo "--- Running actor move fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_actor_move \
            -max_len=32 \
            -artifact_prefix=build/fuzz_artifacts/actor_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/actor_move/ 2>&1 || true
        echo ""
        echo "--- Running actor animation fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_actor_animation \
            -max_len=64 \
            -artifact_prefix=build/fuzz_artifacts/actor_anim_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/actor_animation/ 2>&1 || true
        echo ""
        echo "--- Running combat fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_combat \
            -max_len=2048 \
            -artifact_prefix=build/fuzz_artifacts/combat_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/combat/ 2>&1 || true
        echo ""
        echo "--- Running dialogue parse fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_dialogue_parse \
            -max_len=1024 \
            -artifact_prefix=build/fuzz_artifacts/dialogue_ \
            -use_value_profile=1 \
            -timeout=2 \
            fuzz/corpus/dialogue_parse/ 2>&1 || true
        echo ""
        echo "--- Running savegame load fuzzer ($FUZZ_DESC) ---"
        $TIMEOUT_CMD "$FUZZ_TIMEOUT" ./build/fuzz_savegame_load \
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

    # Stop the progress indicator and clear its line
    kill "$FUZZ_PROGRESS_PID" 2>/dev/null || true
    wait "$FUZZ_PROGRESS_PID" 2>/dev/null || true
    FUZZ_PROGRESS_PID=""
    if [ "$HAVE_TTY" = true ]; then printf '\r%-80s\r' '' >/dev/tty; fi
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

    TOTAL_END_TIME=$(epoch_ms)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total fuzz execution time: ${TOTAL_ELAPSED}"

elif [ "$DEBUG_MODE" = false ] && [ "$TEST_MODE" = false ] && [ "$LEAKS_MODE" = false ] && [ "$FUZZ_MODE" = false ] && [ "$FUZZ_LONG_MODE" = false ]; then
    # Production mode total time
    TOTAL_END_TIME=$(epoch_ms)
    TOTAL_ELAPSED_MS=$((TOTAL_END_TIME - BUILD_START_TIME))
    TOTAL_ELAPSED=$(format_elapsed_time "$TOTAL_ELAPSED_MS")
    echo ""
    echo "Total build time: ${TOTAL_ELAPSED}"
fi


