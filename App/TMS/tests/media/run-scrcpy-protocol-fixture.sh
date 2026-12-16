#!/usr/bin/env bash
set -euo pipefail
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-scrcpy-protocol-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror \
  "$ROOT/src/media/scrcpy-protocol.c" \
  "$ROOT/tests/media/scrcpy-protocol.c" -o "$binary"
"$binary"
