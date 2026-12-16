#!/usr/bin/env bash
# Real-GPU check: the capture mask must black out exactly the preview rectangle
# in the composed framebuffer, leaving the rest of the screen visible.
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
# The build guest runs preflight before the media stack and EGL headers are
# installed; those environments have no GPU fixture to run.
if ! command -v cc >/dev/null || ! command -v pkg-config >/dev/null ||
   ! pkg-config --exists egl glesv2 libdrm vulkan || [[ ! -e /dev/dri/renderD128 ]]; then
  echo 'capture-mask GPU fixture skipped (no compiler, EGL headers or render node)'
  exit 0
fi
binary="$(mktemp "${TMPDIR:-/tmp}/tms-capture-mask-gpu.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror $(pkg-config --cflags egl glesv2 libdrm vulkan) \
  "$APP_ROOT/tests/media/capture-mask-gpu.test.c" "$APP_ROOT/src/media/kms-vulkan-copy.c" \
  -o "$binary" $(pkg-config --libs egl glesv2 libdrm vulkan)
set +e
"$binary"
rc=$?
set -e
if [[ $rc -eq 77 ]]; then
  echo 'capture-mask GPU fixture skipped (no DRM render node in this environment)'
  exit 0
fi
exit "$rc"