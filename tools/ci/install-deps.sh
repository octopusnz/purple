#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: tools/ci/install-deps.sh
#    Description: Installs the build dependencies (toolchain, raylib,
#                 Unity) on a fresh Linux, macOS or Windows (MSYS2 UCRT64)
#                 machine, such as a CI runner, at the versions the
#                 project is developed with
#=========================================================================

set -euo pipefail

RAYLIB_VERSION="6.0"
UNITY_VERSION="v2.6.1"

# Root in containers (no sudo there); sudo on CI runners and desktops.
# MSYS2 on Windows has no sudo and needs none.
SUDO=""
case "$(uname -s)" in
    MINGW*|UCRT*|CLANG*|MSYS*) ;;
    *) if [ "$(id -u)" -ne 0 ]; then SUDO="sudo"; fi ;;
esac

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

# raylib from source at the pinned release, so every platform builds and
# tests against the same version.
build_raylib() {
    local prefix="$1" shared="$2"
    shift 2  # any further arguments go to cmake (e.g. a generator)
    echo "Building raylib $RAYLIB_VERSION into $prefix..."
    git clone --quiet --depth 1 --branch "$RAYLIB_VERSION" \
        https://github.com/raysan5/raylib.git "$WORK_DIR/raylib"
    cmake -S "$WORK_DIR/raylib" -B "$WORK_DIR/raylib/build" \
        -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=OFF \
        -DBUILD_SHARED_LIBS="$shared" -DCMAKE_INSTALL_PREFIX="$prefix" "$@" >/dev/null
    cmake --build "$WORK_DIR/raylib/build" --parallel >/dev/null
    $SUDO cmake --install "$WORK_DIR/raylib/build" >/dev/null
    # The sources include <raylib/raylib.h> (and <raylib/rlgl.h>), but
    # raylib installs its headers straight into include/; mirror them
    # into include/raylib/ as on the development machines.
    $SUDO mkdir -p "$prefix/include/raylib"
    $SUDO cp "$prefix/include/raylib.h" "$prefix/include/raymath.h" \
        "$prefix/include/rlgl.h" "$prefix/include/raylib/"
}

# Unity is three source files; the build scripts compile unity.c straight
# from <prefix>/include/unity.
install_unity() {
    local prefix="$1"
    echo "Installing Unity $UNITY_VERSION into $prefix/include/unity..."
    git clone --quiet --depth 1 --branch "$UNITY_VERSION" \
        https://github.com/ThrowTheSwitch/Unity.git "$WORK_DIR/unity"
    $SUDO mkdir -p "$prefix/include/unity"
    $SUDO cp "$WORK_DIR/unity/src/unity.c" "$WORK_DIR/unity/src/unity.h" \
        "$WORK_DIR/unity/src/unity_internals.h" "$prefix/include/unity/"
}

case "$(uname -s)" in
    Linux)
        echo "Installing packages..."
        export DEBIAN_FRONTEND=noninteractive
        $SUDO apt-get update -qq
        # Compilers and checkers, then the X11/GL/Wayland headers raylib's
        # bundled GLFW needs to build.
        $SUDO apt-get install -y -qq --no-install-recommends \
            build-essential cmake git ca-certificates pkg-config \
            valgrind shellcheck python3 \
            libx11-dev libxrandr-dev libxinerama-dev libxcursor-dev libxi-dev \
            libgl1-mesa-dev libglu1-mesa-dev libasound2-dev \
            libwayland-dev libxkbcommon-dev wayland-protocols >/dev/null
        # compile.sh links raylib dynamically, as a distro package would.
        build_raylib /usr/local ON
        $SUDO ldconfig
        install_unity /usr/local
        ;;
    Darwin)
        echo "Installing packages..."
        # compile-mac.sh picks the newest Homebrew gcc-NN on PATH.
        brew install --quiet gcc cmake
        # Static, like a source-built raylib on the dev machine.
        build_raylib "$(brew --prefix)" OFF
        install_unity "$(brew --prefix)"
        ;;
    MINGW*|UCRT*|CLANG*)
        # An MSYS2 compiler shell (UCRT64 recommended): MINGW_PREFIX is its
        # install root (/ucrt64) and MINGW_PACKAGE_PREFIX its package names.
        echo "Installing packages..."
        pacman -S --needed --noconfirm --noprogressbar \
            git \
            "${MINGW_PACKAGE_PREFIX}-gcc" \
            "${MINGW_PACKAGE_PREFIX}-cmake" \
            "${MINGW_PACKAGE_PREFIX}-ninja" \
            "${MINGW_PACKAGE_PREFIX}-cppcheck" >/dev/null
        # Static, so compile-windows.sh's -static main.exe needs no DLLs.
        # (Unity isn't installed: the tests aren't ported to Windows yet.)
        build_raylib "$MINGW_PREFIX" OFF -G Ninja
        ;;
    MSYS*)
        echo "Run this from the MSYS2 UCRT64 shell, not the plain MSYS shell." >&2
        exit 1
        ;;
    *)
        echo "Unsupported platform: $(uname -s)" >&2
        exit 1
        ;;
esac

echo "Dependencies installed."
