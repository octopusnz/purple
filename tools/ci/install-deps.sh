#!/usr/bin/env bash
#=========================================================================
#    Purple
#    https://github.com/octopusnz/purple
#    Copyright (c) 2026 Jacob Doherty
#    SPDX-License-Identifier: MIT
#    File: tools/ci/install-deps.sh
#    Description: Installs the build dependencies (toolchain, raylib,
#                 Unity) on a fresh Linux or macOS machine, such as a CI
#                 runner, at the versions the project is developed with
#=========================================================================

set -euo pipefail

RAYLIB_VERSION="6.0"
UNITY_VERSION="v2.6.1"

# Root in containers (no sudo there); sudo on CI runners and desktops.
SUDO=""
if [ "$(id -u)" -ne 0 ]; then SUDO="sudo"; fi

WORK_DIR="$(mktemp -d)"
trap 'rm -rf "$WORK_DIR"' EXIT

# raylib from source at the pinned release, so every platform builds and
# tests against the same version.
build_raylib() {
    local prefix="$1" shared="$2"
    echo "Building raylib $RAYLIB_VERSION into $prefix..."
    git clone --quiet --depth 1 --branch "$RAYLIB_VERSION" \
        https://github.com/raysan5/raylib.git "$WORK_DIR/raylib"
    cmake -S "$WORK_DIR/raylib" -B "$WORK_DIR/raylib/build" \
        -DCMAKE_BUILD_TYPE=Release -DBUILD_EXAMPLES=OFF \
        -DBUILD_SHARED_LIBS="$shared" -DCMAKE_INSTALL_PREFIX="$prefix" >/dev/null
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
    *)
        echo "Unsupported platform: $(uname -s)" >&2
        exit 1
        ;;
esac

echo "Dependencies installed."
