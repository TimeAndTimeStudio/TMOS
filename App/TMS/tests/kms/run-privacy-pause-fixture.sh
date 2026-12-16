#!/usr/bin/env bash
set -euo pipefail
root="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
binary="$(mktemp "${TMPDIR:-/tmp}/tms-kms-privacy.XXXXXX")"
trap 'rm -f -- "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror -Wno-unused-function -DTMS_KMS_TESTING \
  "$root/tests/kms/privacy-pause.test.c" "$root/src/kms/client.c" \
  $(pkg-config --cflags --libs gio-2.0 libdrm) -pthread -o "$binary"
"$binary"
