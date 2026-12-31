#!/usr/bin/env bash
# Configures and builds one game version's library for the Android app (tools/android/package.sh packages it).
#
#   ANDROID_TOOLS=<folder> tools/android/build_app.sh usa|eu [sdl3]
#
# <folder>: see package.sh; also xxhash/xxhash.h and, for the movies, ffmpeg-android (ffmpeg.sh). "sdl3" first builds SDL3 (sdl3-src/SDL3-*) with the NDK into sdl3-android.
# RC_FETCH_CACHE=<folder> (optional): another build's _deps, whose checkouts are used instead of fetching them again.
set -euo pipefail
cd "$(dirname "$0")/../.."
A="${ANDROID_TOOLS:?folder with the Android tools}" V="${1:?usa or eu}" DEPS="${RC_FETCH_CACHE:-}"
command -v cygpath >/dev/null && { A="$(cygpath -m "$A")"; [ -z "$DEPS" ] || DEPS="$(cygpath -m "$DEPS")"; }
common=(-G Ninja "-DCMAKE_TOOLCHAIN_FILE=$A/android-ndk-r30/build/cmake/android.toolchain.cmake" -DANDROID_ABI=arm64-v8a
    -DANDROID_PLATFORM=android-29 -DCMAKE_BUILD_TYPE=Release)
if [ "${2:-}" = sdl3 ]; then
    cmake -S "$(ls -d "$A"/sdl3-src/SDL3-* | head -1)" -B "$A/sdl3-build" "${common[@]}" -DSDL_SHARED=ON -DSDL_STATIC=OFF \
        -DSDL_TESTS=OFF -DSDL_EXAMPLES=OFF -DSDL_ANDROID_JAR=OFF "-DCMAKE_INSTALL_PREFIX=$A/sdl3-android"
    ninja -C "$A/sdl3-build" -j 6 install
fi
fetch=()
[ -d "$A/ffmpeg-android" ] && fetch+=("-DPS2X_FFMPEG_ANDROID=$A/ffmpeg-android" -DPS2X_ENABLE_FFMPEG=ON)
if [ -n "$DEPS" ]; then
    fetch+=(-DFETCHCONTENT_FULLY_DISCONNECTED=ON)
    for d in raylib vulkan_headers volk imgui rlimgui; do
        fetch+=("-DFETCHCONTENT_SOURCE_DIR_$(tr a-z A-Z <<<"$d")=$DEPS/$d-src")
    done
fi
cmake -S . -B "build-app-$V" "${common[@]}" -DANDROID_STL=c++_static "-DRC_VERSION=$V" "-DSDL3_DIR=$A/sdl3-android/lib/cmake/SDL3" \
    "-DRC_XXHASH_INCLUDE=$A/xxhash" -DRC_IOP_EMULATOR=OFF -DRC_SAVE_STATES=OFF "${fetch[@]}"
ninja -C "build-app-$V" -j 6 rc_revenge_pro
