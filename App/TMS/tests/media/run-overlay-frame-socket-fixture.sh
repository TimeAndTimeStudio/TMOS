#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-overlay-socket-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
"${CC:-cc}" -std=c17 -O2 -Wall -Wextra -Werror \
  "$ROOT/src/media/overlay-frame-socket.c" \
  "$ROOT/tests/media/overlay-frame-socket.test.c" -o "$binary"
"$binary"
