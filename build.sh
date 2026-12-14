#!/usr/bin/env bash
# Reproducible Docker builder for Battlefield: Bad Company 2 Android (arm64-v8a).
#
# Usage:
#   ./build.sh --lazy                                     # 100% clean-room Lazy-JIT APK (no game files needed)
#   ./build.sh "/path/to/Battlefield Bad Company 2"       # Self-Build AOT APK (precompiled ARM64 + Lazy-JIT fallback)
#   ./build.sh "/path/to/BattlefieldBC2.zip"              # Self-Build AOT APK from ZIP archive
set -euo pipefail

ROOT="$(cd "$(dirname "$0")" && pwd)"
IMAGE="${BFBC2_BUILD_IMAGE:-bfbc2-build:1}"

if [[ $# -lt 1 ]]; then
  echo "Usage:" >&2
  echo "  $0 --lazy                                     Build clean-room Lazy-JIT APK" >&2
  echo "  $0 \"/path/to/Battlefield Bad Company 2\"       Build Self-Build AOT APK from your PC copy" >&2
  exit 2
fi

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
  echo "=== Building Docker image $IMAGE (first run only) ==="
  docker build -t "$IMAGE" "$ROOT/build"
fi

if [[ "$1" == "--lazy" ]]; then
  exec docker run --rm \
    -v "$ROOT:/w" \
    -w /w \
    "$IMAGE" sh tools/build_lazy_all.sh
fi

GAME_SRC="$(realpath "$1")"
if [[ -d "$GAME_SRC" ]]; then
  MOUNT_DST="/game"
else
  MOUNT_DST="/game-input/$(basename "$GAME_SRC")"
fi

exec docker run --rm \
  -v "$ROOT:/w" \
  -v "$GAME_SRC:$MOUNT_DST:ro" \
  -w /w \
  "$IMAGE" sh tools/build_all.sh "$MOUNT_DST"
