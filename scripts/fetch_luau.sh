#!/usr/bin/env bash
# Fetch and build a static Luau into third_party/luau.
set -euo pipefail
cd "$(dirname "$0")/.."

if [ ! -d third_party/luau ]; then
    mkdir -p third_party
    git clone --depth 1 https://github.com/luau-lang/luau.git third_party/luau
fi

cmake -S third_party/luau -B third_party/luau/build \
    -DCMAKE_BUILD_TYPE=Release \
    -DLUAU_BUILD_CLI=OFF \
    -DLUAU_BUILD_TESTS=OFF
cmake --build third_party/luau/build -j"$(nproc)"
echo "Luau headers/libs ready under third_party/luau"
