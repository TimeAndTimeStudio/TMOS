#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-title-parser.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT
c++ -std=c++17 -O2 -Wall -Wextra -Werror -I"$root/../TMA" "$root/tests/media/title-parser.test.cc" -o "$binary"
"$binary"
printf 'TMS bounded title geometry parser fixture passed\n'
