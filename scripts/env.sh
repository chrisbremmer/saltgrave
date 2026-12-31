#!/usr/bin/env bash
# Shared settings for the build and run scripts. Source, don't execute.
ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)"
# The image tag encodes the pinned RDK and Tiny3D commits; bump it together
# with the ARGs in toolchain/Dockerfile.
IMAGE="saltgrave-n64-toolchain:rdk69b2092-t3d62e0695"
ROM_NAME="saltgrave"
ARES_BIN="${ARES_BIN:-/Applications/ares.app/Contents/MacOS/ares}"
