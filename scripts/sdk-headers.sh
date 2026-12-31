#!/usr/bin/env bash
# Copy the pinned SDK's headers out of the toolchain image into build/sdk, so
# the exact API this project compiles against can be read and searched.
#
#   scripts/sdk-headers.sh   -> build/sdk/include/{rdpq.h, display.h, t3d/..., ...}
set -euo pipefail
source "$(dirname "$0")/env.sh"
mkdir -p "$ROOT/build/sdk"
docker run --rm "$IMAGE" tar -C /opt/libdragon/mips64-elf -cf - include | tar -C "$ROOT/build/sdk" -xf -
echo "SDK headers in build/sdk/include"
