#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-preview-timing.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT
c++ -std=c++17 -O2 -Wall -Wextra -Werror "$root/tests/media/preview-timing.test.cc" -o "$binary"
"$binary"
