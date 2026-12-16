#!/usr/bin/env bash
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-overlay-geometry.XXXXXX")"
trap 'rm -f "$binary"' EXIT
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$APP_ROOT/tests/media/overlay-geometry.test.cc" -o "$binary"
"$binary"
