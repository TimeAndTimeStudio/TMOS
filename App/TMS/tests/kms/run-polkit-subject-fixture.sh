#!/usr/bin/env bash
set -Eeuo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-kms-polkit-subject.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT
cc -std=c17 -Wall -Wextra -Werror "$root/tests/kms/polkit-subject.test.c" \
  $(pkg-config --cflags --libs gio-2.0) -o "$binary"
"$binary"
printf 'Polkit unix-process subject and CheckAuthorization reply types: PASS\n'
