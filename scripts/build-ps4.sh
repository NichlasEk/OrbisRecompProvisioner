#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd "$(dirname "$0")/.." && pwd)"
SDK="${OO_PS4_TOOLCHAIN:-/opt/openorbis/OpenOrbis/PS4Toolchain}"
BUILD_DIR="${ROOT}/build-ps4"

export OO_PS4_TOOLCHAIN="$SDK"

cmake -S "$ROOT" -B "$BUILD_DIR" \
  -DCMAKE_TOOLCHAIN_FILE="$ROOT/cmake/OrbisToolchain.cmake" \
  -DOO_PS4_TOOLCHAIN="$SDK" \
  -DCMAKE_BUILD_TYPE=Release \
  -DORBIS_PROVISIONER_BUILD_TESTS=OFF

cmake --build "$BUILD_DIR" -j"$(nproc)"

echo ""
echo "Built PS4 eboot.bin: $BUILD_DIR/app/eboot.bin"
ls -la "$BUILD_DIR/app/eboot.bin" "$BUILD_DIR/app/sce_module/"
