#!/usr/bin/env bash
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-preview-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror \
  "$APP_ROOT/src/media/preview-frame-socket.c" \
  "$APP_ROOT/tests/media/preview-frame-socket.test.c" -o "$binary"
"$binary"
