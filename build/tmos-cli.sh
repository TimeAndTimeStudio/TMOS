#!/usr/bin/env bash
set -euo pipefail

root=$(cd -- "$(dirname -- "$0")/.." && pwd)
source_file="$root/build/tmos-cli.c"
core_file="$root/build/cli_core.c"
header_file="$root/build/cli_core.h"
data_root=${TMOS_DATA_ROOT:-$(dirname -- "$root")/TMOS-data}
output="$data_root/tools/tmos-cli"
mkdir -p -- "$(dirname -- "$output")"

if [[ ! -x $output || $source_file -nt $output || $core_file -nt $output || $header_file -nt $output ]]; then
  compiler=cc
  if ! command -v "$compiler" >/dev/null 2>&1; then
    printf 'tmos-cli: no C compiler is available; using status-only fallback\n' >&2
    exit 127
  fi
  temporary=$(mktemp "$data_root/tools/.tmos-cli.XXXXXX")
  trap 'rm -f -- "$temporary"' EXIT
  "$compiler" -O2 -std=c17 -D_POSIX_C_SOURCE=200809L \
    -Wall -Wextra -Wpedantic -Werror -Wconversion -Wshadow -Wformat=2 \
    -I"$root/build" -o "$temporary" "$source_file" "$core_file"
  chmod 0755 "$temporary"
  mv -f -- "$temporary" "$output"
  trap - EXIT
fi

if [[ $# -gt 0 && $1 == ensure ]]; then
  exit 0
fi
exec "$output" "$@"
