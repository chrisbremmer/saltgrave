#!/usr/bin/env bash
# Reproducible build entry point. Runs `make` inside the pinned toolchain
# container, building the container image first if it does not exist yet.
#
#   ./build.sh              build saltgrave.z64
#   ./build.sh BENCH=1      build saltgrave-bench.z64, the measuring ROM (see the Makefile)
#   ./build.sh clean        remove build output
#   ./build.sh <target...>  any other Makefile target (e.g. PROFILE=1 all)
set -euo pipefail
source "$(dirname "$0")/scripts/env.sh"

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo ">> building toolchain image $IMAGE (one-time, a few minutes)"
  docker build -t "$IMAGE" "$ROOT/toolchain"
fi

exec docker run --rm \
  -v "$ROOT":/game -w /game \
  "$IMAGE" make -j"$(getconf _NPROCESSORS_ONLN)" "$@"
