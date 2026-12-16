#!/usr/bin/env bash
# The media engine may only mask a rectangle measured on the display it is
# capturing. This runs the real reader from tms-kms-media.c against scratch
# mask files; it skips when the TMOS FFmpeg SDK is not materialized.
set -euo pipefail
APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
REPO_ROOT="$(cd -- "$APP_ROOT/../.." && pwd)"
SDK="${TMOS_FFMPEG_SDK_ROOT:-${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/${TMOS_FFMPEG_TAG:-n9.0}}"
if [[ ! -d "$SDK/usr/include/libavutil" ]]; then
  # Preflight may run without an explicit tag; use any materialized TMOS SDK.
  sdk_root="${SDK%/ffmpeg/*}/ffmpeg"
  candidate=$(find "$sdk_root" -mindepth 2 -maxdepth 2 -type f -name VERSION 2>/dev/null | sort | tail -n1 || true)
  if [[ -n $candidate ]]; then
    SDK="$(dirname "$candidate")"
  fi
fi
if [[ ! -d "$SDK/usr/include/libavutil" ]] || ! command -v cc >/dev/null; then
  echo "capture-mask reader fixture skipped (no FFmpeg SDK or compiler)"
  exit 0
fi
binary="$(mktemp "${TMPDIR:-/tmp}/tms-capture-mask-reader.XXXXXX")"
trap 'rm -f "$binary"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror -ffunction-sections -fdata-sections -Wl,--gc-sections \
  -I"$SDK/usr/include" "$APP_ROOT/tests/media/capture-mask-reader.test.c" -o "$binary"
"$binary"