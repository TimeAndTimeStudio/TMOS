#!/usr/bin/env bash
set -euo pipefail

APP_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)"
REPO_ROOT="$(cd -- "$APP_ROOT/../.." && pwd)"
TMOS_DATA="${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}"
SDK="$TMOS_DATA/sdk/amd-media/ffmpeg"
TEMP_SDK=""
tmp=""
trap '[[ -z "$tmp" ]] || rm -f "$tmp"; [[ -z "$TEMP_SDK" ]] || rm -rf "$TEMP_SDK"' EXIT
if [[ ! -d "$SDK/usr/include/libavutil" || ! -e "$SDK/usr/lib64/libavutil.so" ]]; then
  CACHE="${TMOS_CACHE_ROOT:-$TMOS_DATA/cache}/ffmpeg"
  [[ -x "$CACHE/ffmpeg" && -d "$CACHE/.git" ]] || {
    printf 'FFmpeg fixture: SDK is missing at %s and no TMOS FFmpeg cache exists at %s\n' "$SDK" "$CACHE" >&2
    exit 2
  }
  tag="$(git -C "$CACHE" describe --tags --exact-match HEAD 2>/dev/null || true)"
  commit="$(git -C "$CACHE" rev-parse HEAD 2>/dev/null || true)"
  [[ "$tag" =~ ^n[0-9]+\.[0-9]+([.][0-9]+)?$ && "$commit" =~ ^[0-9a-f]{40}$ ]] || {
    printf 'FFmpeg fixture: cache is not pinned to a verified stable FFmpeg nX.Y[.Z] revision\n' >&2
    exit 2
  }
  [[ "$("$CACHE/ffmpeg" -hide_banner -version 2>/dev/null | sed -n '1s/^ffmpeg version \([^ ]*\).*/\1/p')" == "$tag" ]] || {
    printf 'FFmpeg fixture: cache binary does not match checked-out tag %s\n' "$tag" >&2
    exit 2
  }
  TEMP_SDK="$(mktemp -d "${TMPDIR:-/tmp}/tms-ffmpeg-fixture-sdk.XXXXXX")"
  mkdir -p "$TEMP_SDK/usr/include" "$TEMP_SDK/usr/lib64"
  for component in libavcodec libavdevice libavfilter libavformat libavutil libswresample libswscale; do
    [[ -d "$CACHE/$component" ]] || { printf 'FFmpeg fixture: cache is missing %s headers\n' "$component" >&2; exit 2; }
    ln -s "$CACHE/$component" "$TEMP_SDK/usr/include/$component"
    for library in "$CACHE/$component"/*.so*; do
      [[ -e "$library" ]] && ln -s "$library" "$TEMP_SDK/usr/lib64/$(basename "$library")"
    done
  done
  SDK="$TEMP_SDK"
fi
command -v cc >/dev/null || { printf 'FFmpeg fixture: cc is required\n' >&2; exit 2; }
command -v pkg-config >/dev/null || { printf 'FFmpeg fixture: pkg-config is required\n' >&2; exit 2; }
pkg-config --exists libdrm || { printf 'FFmpeg fixture: libdrm headers are required\n' >&2; exit 2; }

tmp="$(mktemp "${TMPDIR:-/tmp}/tms-ffmpeg-drm-fixture.XXXXXX")"
cc -std=c17 -O2 -Wall -Wextra -Werror \
  $(pkg-config --cflags libdrm) \
  -I"$SDK/usr/include" -I"$APP_ROOT/src" \
  "$APP_ROOT/src/media/ffmpeg-drm-frame.c" \
  "$APP_ROOT/src/media/ffmpeg-vaapi-decoder.c" \
  "$APP_ROOT/tests/media/ffmpeg-drm-frame.test.c" \
  -L"$SDK/usr/lib64" -Wl,-rpath,"$SDK/usr/lib64" -lavcodec -lavutil -o "$tmp"
LD_LIBRARY_PATH="$SDK/usr/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$tmp"
