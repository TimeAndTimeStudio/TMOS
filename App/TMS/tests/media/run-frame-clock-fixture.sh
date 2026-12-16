#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-frame-clock.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror "$root/tests/media/frame-clock.test.c" -o "$binary"
"$binary"
