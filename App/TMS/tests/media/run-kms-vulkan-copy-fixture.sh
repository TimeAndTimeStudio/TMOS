#!/usr/bin/env bash
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-vulkan-copy-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror $(pkg-config --cflags vulkan libdrm) \
  "$APP_ROOT/tests/media/kms-vulkan-copy.test.c" \
  -o "$binary" $(pkg-config --libs vulkan libdrm)
"$binary"
