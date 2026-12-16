#!/usr/bin/env bash
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-gpu-output-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror $(pkg-config --cflags egl glesv2 libdrm vulkan) \
  "$APP_ROOT/tests/media/gpu-output-lifetime.test.c" "$APP_ROOT/src/media/kms-vulkan-copy.c" \
  -o "$binary" $(pkg-config --libs egl glesv2 libdrm vulkan)
"$binary"
