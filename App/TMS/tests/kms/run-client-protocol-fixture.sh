#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
CC="${CC:-cc}"
command -v "$CC" >/dev/null || { printf 'A C compiler is required for the KMS client fixture.\n' >&2; exit 1; }
binary="$(mktemp "${TMPDIR:-/tmp}/tms-kms-client-fixture.XXXXXX")"
trap 'rm -f "$binary"' EXIT
"$CC" -std=c17 -O2 -Wall -Wextra -Werror -DTMS_KMS_TESTING \
  -I "$ROOT/src/kms" "$ROOT/src/kms/client.c" \
  "$ROOT/tests/kms/client-protocol.c" -pthread -o "$binary"
"$binary"
