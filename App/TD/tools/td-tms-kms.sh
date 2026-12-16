#!/usr/bin/env bash
# Owner: Time And Time Studio
# td-tms-kms.sh — build the TMS DRM/KMS broker + client for the TD image.
#
# The broker/client live in App/TMS/src/kms and only need gio-unix-2.0 +
# libdrm, both present on the build host.  Outputs land in build/tms-kms/ and
# are copied into the full image by tools/td-full-rootfs.sh.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
TMOS_ROOT="$(cd -- "$TD_ROOT/../.." && pwd)"
SRC="$TMOS_ROOT/App/TMS/src/kms"
OUT="${TD_TMS_KMS_OUT:-$TD_ROOT/build/tms-kms}"

command -v cc >/dev/null || { echo 'td-tms-kms: cc not found' >&2; exit 1; }
pkg-config --exists gio-unix-2.0 libdrm || {
  echo 'td-tms-kms: need gio-unix-2.0 and libdrm (devel) on the host' >&2
  exit 1
}

mkdir -p "$OUT"
cc -std=c17 -O2 -Wall -Wextra -Werror "$SRC/tms-kms-broker.c" \
  -o "$OUT/tms-kms-broker" \
  $(pkg-config --cflags --libs gio-unix-2.0 libdrm) -pthread
cc -std=c17 -O2 -Wall -Wextra -Werror -I"$SRC" \
  "$SRC/tms-kms-client.c" "$SRC/client.c" \
  -o "$OUT/tms-kms-client" \
  $(pkg-config --cflags --libs gio-unix-2.0 libdrm) -pthread
printf 'td-tms-kms: %s (broker + client)\n' "$OUT"