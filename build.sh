#!/usr/bin/env bash
#
# BC-250 CU Unlock - full build.
#
#   1. build the native Xtensa CU payload (cu.bin/cu.h + CuMeta.h) in the
#      bc250-xtensa container (payload/, shared with BC250-DXEv3-SMU-Governor)
#   2. build the DXE .efi/.ffs via the shared DXEBUILD build script
#
# Usage: ./build.sh
# Env:   CONTAINER_ENGINE (podman)
#        XTENSA_IMAGE     (localhost/bc250-xtensa:latest)
#        BUILD_XTENSA_IMAGE=1  rebuild the toolchain image first
#        NO_CONTAINER=1   use host toolchains (payload needs python3;
#                         driver needs EDK2_DIR)
#        plus any build_ffs.sh overrides (ARCH, TARGET, TOOL_CHAIN_TAG, ...)

set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
CONTAINER_ENGINE="${CONTAINER_ENGINE:-podman}"
XTENSA_IMAGE="${XTENSA_IMAGE:-localhost/bc250-xtensa:latest}"

echo "== 0. toolchain image"
if [[ "${BUILD_XTENSA_IMAGE:-0}" == "1" ]]; then
  "$CONTAINER_ENGINE" build -t "$XTENSA_IMAGE" "$ROOT/tools/xtensa"
fi

echo "== 1. SMU payloads"
"$ROOT/payload/build.sh"

echo "== 2. DXE driver"
"$ROOT/build_ffs.sh"

echo
echo "== artifacts"
ls -1 "$ROOT/Build/Output/" | sed 's/^/   Build\/Output\//'
