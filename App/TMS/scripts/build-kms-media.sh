#!/usr/bin/env bash
set -euo pipefail

ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
OUT="${1:?usage: build-kms-media.sh OUTPUT_PATH}"
TMOS_DATA="${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}"
SDK="${TMOS_FFMPEG_SDK_ROOT:-$TMOS_DATA/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/${TMOS_FFMPEG_TAG:-n9.0}}"
FFMPEG_LIBS=""
FFMPEG_INCLUDES=""
FFMPEG_TAG=""
FFMPEG_COMMIT=""
TEMP_SDK=""

die() { printf 'build-kms-media: %s\n' "$*" >&2; exit 1; }

# TMS's native media engine must compile against the exact FFmpeg SDK produced
# by the current build round (build-amd-media-stack.sh writes the matching
# headers, shared libraries and VERSION manifest under $SDK). There is no
# build-cache fallback: if the SDK is missing, build the AMD media stack first.
if [[ ! -s "$SDK/VERSION" ]]; then
  die "TMOS FFmpeg SDK is missing at $SDK; build the AMD media stack first (no build cache fallback)"
fi

FFMPEG_LIBS="$SDK/usr/lib64"
FFMPEG_INCLUDES="$SDK/usr/include"
if [[ -z "$FFMPEG_TAG" ]]; then
  FFMPEG_TAG="$(sed -nE 's/^FFmpeg tag: (n[0-9]+[.][0-9]+([.][0-9]+)?)$/\1/p' "$SDK/VERSION")"
  FFMPEG_COMMIT="$(sed -nE 's/^FFmpeg commit: ([0-9a-f]{40})$/\1/p' "$SDK/VERSION")"
fi
[[ "$FFMPEG_TAG" =~ ^n[0-9]+\.[0-9]+([.][0-9]+)?$ && "$FFMPEG_COMMIT" =~ ^[0-9a-f]{40}$ ]] ||
  die "TMOS FFmpeg SDK does not identify a stable release tag and exact source commit"
[[ -d "$FFMPEG_INCLUDES/libavutil" && -e "$FFMPEG_LIBS/libavcodec.so" && \
   -e "$FFMPEG_LIBS/libavfilter.so" && -e "$FFMPEG_LIBS/libavformat.so" ]] ||
  die "TMOS FFmpeg SDK is incomplete; rebuild the AMD media stack"
command -v cc >/dev/null || die "cc is required"
command -v pkg-config >/dev/null || die "pkg-config is required"
PKG_CONFIG_PATH="$SDK/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}" \
  pkg-config --exists egl glesv2 libdrm vulkan libva libavcodec libavfilter libavformat libavutil libswscale ||
  die "EGL, GLES2, libdrm, Vulkan, VA-API and selected TMOS FFmpeg SDK development files are required"
FFMPEG_PKG_CONFIG_PATH="$SDK/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
codec_major=$(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --modversion libavcodec | cut -d. -f1)
filter_major=$(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --modversion libavfilter | cut -d. -f1)
format_major=$(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --modversion libavformat | cut -d. -f1)
[[ $codec_major =~ ^[0-9]+$ && $filter_major =~ ^[0-9]+$ && $format_major =~ ^[0-9]+$ ]] ||
  die "could not resolve selected FFmpeg library ABI versions"

tmp="$(mktemp "${TMPDIR:-/tmp}/tms-kms-media.XXXXXX")"
trap 'rm -f "$tmp"; [[ -z "${TEMP_SDK:-}" ]] || rm -rf "$TEMP_SDK"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror \
  -I"$FFMPEG_INCLUDES" \
  $(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --cflags egl glesv2 libdrm vulkan libva) \
  "$ROOT/src/kms/client.c" \
  "$ROOT/src/media/kms-gpu-compositor.c" "$ROOT/src/media/kms-vulkan-copy.c" \
  "$ROOT/src/media/overlay-frame-socket.c" \
  "$ROOT/src/media/preview-frame-socket.c" \
  "$ROOT/src/media/ffmpeg-drm-frame.c" \
  "$ROOT/src/media/ffmpeg-vaapi-decoder.c" \
  "$ROOT/src/media/scrcpy-protocol.c" \
  "$ROOT/src/media/tms-kms-media.c" \
  "-DTMS_FFMPEG_BUILD_TAG=\"$FFMPEG_TAG\"" \
  "-DTMS_FFMPEG_BUILD_COMMIT=\"$FFMPEG_COMMIT\"" \
  -L"$FFMPEG_LIBS" -Wl,-rpath-link,"$FFMPEG_LIBS" -Wl,-z,defs -Wl,-rpath,/usr/lib64 \
  $(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --libs libavfilter libavformat libavcodec libavutil libswscale libswresample) \
  $(PKG_CONFIG_PATH="$FFMPEG_PKG_CONFIG_PATH" pkg-config --libs egl glesv2 libdrm vulkan libva) \
  -o "$tmp"
GPU_ABI="$(sed -n 's/^#define TMS_KMS_GPU_COMPOSITOR_ABI_VERSION \([0-9][0-9]*\)u$/\1/p' "$ROOT/src/media/kms-gpu-compositor.h")"
[[ "$GPU_ABI" =~ ^[0-9]+$ ]] || die "could not determine compositor ABI"
LD_LIBRARY_PATH="$FFMPEG_LIBS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$tmp" --version | \
  grep -Eq "^TMS_KMS_MEDIA_PROTOCOL=4 preview=2 ffmpeg_tag=${FFMPEG_TAG} ffmpeg_commit=${FFMPEG_COMMIT} libavcodec=${codec_major} libavfilter=${filter_major} libavformat=${format_major} gpu_abi=${GPU_ABI}$" ||
  die "built media engine has an unexpected FFmpeg ABI"
install -D -m 0755 "$tmp" "$OUT"
printf 'Built DRM/KMS media engine against TMOS FFmpeg SDK: %s\n' "$OUT"
