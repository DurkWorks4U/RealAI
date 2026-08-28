#!/usr/bin/env bash
# Build libCustomAI.so for arm64-v8a. Requires $ANDROID_NDK to point at an NDK
# (r26+ recommended). Run ./third_party/fetch.sh first.
set -euo pipefail

: "${ANDROID_NDK:?Set ANDROID_NDK to your NDK path (e.g. ~/Android/Sdk/ndk/26.3.11579264)}"

HERE="$(cd "$(dirname "$0")" && pwd)"
BUILD="$HERE/build"

cmake -B "$BUILD" -S "$HERE" \
  -DCMAKE_TOOLCHAIN_FILE="$ANDROID_NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-24 \
  -DCMAKE_BUILD_TYPE=Release

cmake --build "$BUILD" -j"$(nproc 2>/dev/null || echo 4)"

echo
echo "Built: $BUILD/libCustomAI.so"
ls -la "$BUILD/libCustomAI.so" 2>/dev/null || echo "(check build output above)"
