#!/usr/bin/env bash
# Cross-compile librobx.so for Android arm64 with the NDK.
# Requires ANDROID_NDK (r25+) and cmake + ninja on PATH.
set -euo pipefail
cd "$(dirname "$0")/.."

: "${ANDROID_NDK:?set ANDROID_NDK to your NDK path}"
API="${API:-24}"

if [ ! -d third_party/luau ]; then
    ./scripts/fetch_luau.sh
fi

cmake -S . -B build/android-arm64 \
    -G Ninja \
    -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
    -DANDROID_ABI=arm64-v8a \
    -DANDROID_PLATFORM="android-$API" \
    -DCMAKE_BUILD_TYPE=Release \
    -DLUAU_DIR="$PWD/third_party/luau"

cmake --build build/android-arm64 -j"$(nproc)"

echo "[+] built: build/android-arm64/librobx.so"
