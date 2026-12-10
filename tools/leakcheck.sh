#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: tools/leakcheck.sh
#    Description: Runs a program under the best leak checker this platform
#                 has, so compile.sh and compile-mac.sh share one policy
#=========================================================================
#
# Usage:
#   tools/leakcheck.sh --tool          Print the checker that will be used
#   tools/leakcheck.sh --flags         Print the extra compiler flags the
#                                      binary needs for that checker
#   tools/leakcheck.sh --run <binary>  Run <binary> under the checker;
#                                      exits 0 if clean, 1 on leaks or
#                                      memory errors, 2 if no checker or
#                                      the binary itself failed
#
# The checker, by platform:
#   macOS  leaks(1), built into the OS (ASan's leak detection doesn't run
#          on Apple Silicon, and Valgrind doesn't support it)
#   Linux  Valgrind if installed (also finds uninitialised reads),
#          otherwise LeakSanitizer via -fsanitize=address
#
# Override the choice with LEAKCHECK_TOOL=leaks|valgrind|lsan.

set -euo pipefail

SCRIPT_DIR="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_DIR="$(dirname "$SCRIPT_DIR")"

pick_tool() {
    if [ -n "${LEAKCHECK_TOOL:-}" ]; then
        echo "$LEAKCHECK_TOOL"
        return
    fi
    case "$(uname -s)" in
        Darwin)
            echo "leaks" ;;
        Linux)
            if command -v valgrind >/dev/null 2>&1; then
                echo "valgrind"
            else
                echo "lsan"
            fi ;;
        *)
            echo "none" ;;
    esac
}

TOOL="$(pick_tool)"

case "${1:-}" in
    --tool)
        echo "$TOOL"
        ;;
    --flags)
        # Debug info and frame pointers give readable stack traces with
        # every checker; only LeakSanitizer needs instrumentation.
        flags="-g -O0 -fno-omit-frame-pointer"
        if [ "$TOOL" = "lsan" ]; then
            flags="$flags -fsanitize=address"
        fi
        echo "$flags"
        ;;
    --run)
        if [ $# -lt 2 ]; then
            echo "Usage: $0 --run <binary> [args...]" >&2
            exit 2
        fi
        shift
        case "$TOOL" in
            leaks)
                # leaks(1) exits 1 when it finds leaks, and also when the
                # program itself fails; its report tells the two apart.
                # MallocStackLogging records where each leaked block was
                # allocated, so the report can point at the source line.
                #
                # macOS only lets leaks(1) read a process's memory if the
                # binary carries the get-task-allow entitlement. Without it
                # leaks still finds every leak, but warns the process "is
                # not debuggable" and can't show what a leaked block held.
                # So ad-hoc sign the binary with that entitlement first
                # (a debug build is not enough: this is about signing).
                entitlements="$(mktemp)"
                cat > "$entitlements" <<'PLIST'
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0"><dict>
    <key>com.apple.security.get-task-allow</key><true/>
</dict></plist>
PLIST
                if ! codesign -s - -f --entitlements "$entitlements" "$1" >/dev/null 2>&1; then
                    echo "Note: couldn't sign $1 for leaks; leaked-block contents won't be shown." >&2
                fi
                rm -f "$entitlements"
                status=0
                MallocStackLogging=1 leaks --atExit -- "$@" || status=$?
                exit "$status"
                ;;
            valgrind)
                # Exit code 1 is reserved for leaks and memory errors so a
                # failing test (any other non-zero code) stays distinct.
                exec valgrind --leak-check=full --show-leak-kinds=definite,indirect \
                    --errors-for-leak-kinds=definite,indirect \
                    --error-exitcode=1 --track-origins=yes \
                    --suppressions="$REPO_DIR/valgrind.supp" "$@"
                ;;
            lsan)
                # LeakSanitizer exits 23 on leaks; map it to 1 to match the
                # other checkers. The binary must have been built with
                # the flags from --flags.
                status=0
                ASAN_OPTIONS="detect_leaks=1:exitcode=23${ASAN_OPTIONS:+:$ASAN_OPTIONS}" \
                    "$@" || status=$?
                if [ "$status" -eq 23 ]; then exit 1; fi
                exit "$status"
                ;;
            *)
                echo "No leak checker known for $(uname -s)." >&2
                echo "Set LEAKCHECK_TOOL=leaks|valgrind|lsan to choose one." >&2
                exit 2
                ;;
        esac
        ;;
    *)
        echo "Usage: $0 --tool | --flags | --run <binary> [args...]" >&2
        exit 2
        ;;
esac
