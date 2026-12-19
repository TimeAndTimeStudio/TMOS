#!/usr/bin/env bash
# Owner: Time And Time Studio
# Packs the TMS app, server, UI and TikTok gateway. scrcpy is supplied by TMOS.
set -euo pipefail

ROOT="$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd)"
REPO_ROOT="$(cd -- "$ROOT/../.." && pwd)"
source "$REPO_ROOT/App/TMB/scripts/tma_ui.sh"
APP_OUTPUT_DIR="$(tmos_app_output_dir "$ROOT")"
tma_ui_bootstrap 'TMS PACK' "$REPO_ROOT" "$ROOT/pack.log" "$0" "$@"
tma_ui_begin 'TMS PACK'
tma_plan_singleton "action-${BASHPID}-pack" 'TMS PACK'
# TMS's copied TMA build stages the stripped Chromium runtime in the shared
# TMA/stage directory (package_tma.sh), not in TMS/tma/build.
APP_SRC="${TMOS_APP_WORK_ROOT:?TMOS_APP_WORK_ROOT is not configured}/TMA/stage"

die() { printf 'error: %s\n' "$*" >&2; exit 1; }

[[ -x "$APP_SRC/tms" ]] || die "app not built — run: ./build.sh"
"$ROOT/scripts/check-native-bridge.sh" "$APP_SRC/tms"
for required in content_shell.pak icudtl.dat snapshot_blob.bin v8_context_snapshot.bin libvulkan.so.1; do
  [[ -f "$APP_SRC/$required" ]] || die "missing $required from $APP_SRC"
done
command -v node >/dev/null || die "node is required to read the version"
command -v cc >/dev/null || die "cc is required to build the DRM/KMS tools"
command -v pkg-config >/dev/null || die "pkg-config is required to build the DRM/KMS tools"
pkg-config --exists egl glesv2 libdrm vulkan || die "EGL, GLES2, libdrm and Vulkan development files are required to build the KMS GPU compositor"

CLIENT_TMP="$(mktemp "${TMPDIR:-/tmp}/tms-kms-client.XXXXXX")"
GPU_PROBE_TMP="$(mktemp "${TMPDIR:-/tmp}/tms-kms-gpu-probe.XXXXXX")"
MEDIA_TMP="$(mktemp "${TMPDIR:-/tmp}/tms-kms-media.XXXXXX")"
GPU_TMP="$(mktemp "${TMPDIR:-/tmp}/libtms-kms-gpu.XXXXXX")"
GPU_ABI_TMP="$(mktemp "${TMPDIR:-/tmp}/libtms-kms-gpu-abi.XXXXXX")"
MEDIA_ABI_TMP="$(mktemp "${TMPDIR:-/tmp}/tms-kms-media-abi.XXXXXX")"
trap 'rm -f "$CLIENT_TMP" "$GPU_PROBE_TMP" "$MEDIA_TMP" "$GPU_TMP" "$GPU_ABI_TMP" "$MEDIA_ABI_TMP"' EXIT
cc -std=c17 -O2 -Wall -Wextra -Werror "$ROOT/src/kms/client.c" "$ROOT/src/kms/tms-kms-client.c" -o "$CLIENT_TMP"
cc -std=c17 -O2 -Wall -Wextra -Werror \
  $(pkg-config --cflags egl glesv2 libdrm vulkan) "$ROOT/src/kms/client.c" \
  "$ROOT/src/media/kms-gpu-compositor.c" "$ROOT/src/media/kms-vulkan-copy.c" "$ROOT/src/media/tms-kms-gpu-probe.c" \
  -o "$GPU_PROBE_TMP" $(pkg-config --libs egl glesv2 libdrm vulkan)
"$ROOT/scripts/build-kms-media.sh" "$MEDIA_TMP"
FFMPEG_RUNTIME_LIBS="${TMOS_FFMPEG_SDK_ROOT:-${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/${TMOS_FFMPEG_TAG:-n9.0}}/usr/lib64"
if [[ ! -e "$FFMPEG_RUNTIME_LIBS/libavcodec.so" ]]; then
  FFMPEG_CACHE="${TMOS_CACHE_ROOT:-${TMOS_DATA_ROOT:-$REPO_ROOT/../TMOS-data}/cache}/ffmpeg"
  FFMPEG_RUNTIME_LIBS="$FFMPEG_CACHE/libavcodec:$FFMPEG_CACHE/libavfilter:$FFMPEG_CACHE/libavformat:$FFMPEG_CACHE/libavutil:$FFMPEG_CACHE/libswresample:$FFMPEG_CACHE/libswscale:$FFMPEG_CACHE/libavdevice"
fi
LD_LIBRARY_PATH="$FFMPEG_RUNTIME_LIBS${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
  "$MEDIA_TMP" --version >"$MEDIA_ABI_TMP"
cc -std=c17 -O2 -Wall -Wextra -Werror -fPIC -shared -Wl,-z,defs \
  $(pkg-config --cflags egl glesv2 libdrm vulkan) "$ROOT/src/media/kms-gpu-compositor.c" "$ROOT/src/media/kms-vulkan-copy.c" \
  -o "$GPU_TMP" $(pkg-config --libs egl glesv2 libdrm vulkan)
sed -n 's/^#define TMS_KMS_GPU_COMPOSITOR_ABI_VERSION \([0-9][0-9]*\)u$/\1/p' \
  "$ROOT/src/media/kms-gpu-compositor.h" >"$GPU_ABI_TMP"
[[ "$(wc -l <"$GPU_ABI_TMP")" -eq 1 ]] || die "could not determine the KMS GPU compositor ABI version"

VER="$(cat "$ROOT/APP_VERSION")"
NAME="tms-$VER"
DIST="$APP_OUTPUT_DIR"
OUT="$DIST/$NAME"

printf 'Packing %s …\n' "$NAME"
rm -rf "$OUT"
mkdir -p "$OUT"

# Chromium shell and runtime files.
cp -a "$APP_SRC/." "$OUT/"
rm -f -- "$OUT/browser.svg" "$OUT/tmb.svg" "$OUT/tms.svg"
rm -f "$OUT/content_shell.log"

# TMS server, interface, TikTok gateway and metadata. The Android scene uses
# the scrcpy tools installed by TMOS under /usr/libexec/tmos/scrcpy.
rm -rf "$OUT/src" "$OUT/web" "$OUT/TTS"
cp -a "$ROOT/src" "$OUT/src"
cp -a "$ROOT/web" "$OUT/web"
cp -a "$ROOT/TTS" "$OUT/TTS"
mkdir -p "$OUT/tools"
cp "$ROOT/APP_VERSION" "$OUT/APP_VERSION"
cp "$ROOT/run-tms.sh" "$OUT/run-tms.sh"
cp "$ROOT/scripts/check-ffmpeg-runtime.sh" "$OUT/check-ffmpeg-runtime.sh"
cp "$ROOT/scripts/check-native-bridge.sh" "$OUT/check-native-bridge.sh"
cp "$ROOT/TMS.desktop" "$OUT/TMS.desktop"
cp "$ROOT/web/favicon.svg" "$OUT/favicon.svg"
cp "$REPO_ROOT/App/TMC/src/app-process.cjs" "$REPO_ROOT/App/TMB/scripts/managed_app_lifecycle.sh" "$OUT/"

chmod +x "$OUT/run-tms.sh" "$OUT/check-ffmpeg-runtime.sh" "$OUT/check-native-bridge.sh" "$OUT/tms"

rm -f "$OUT/tools/tms-desktop-capture"
cp "$CLIENT_TMP" "$OUT/tools/tms-kms-client"
chmod +x "$OUT/tools/tms-kms-client"
cp "$GPU_PROBE_TMP" "$OUT/tools/tms-kms-gpu-probe"
chmod 0755 "$OUT/tools/tms-kms-gpu-probe"
cp "$MEDIA_TMP" "$OUT/tools/tms-kms-media"
cp "$MEDIA_ABI_TMP" "$OUT/tools/tms-kms-media.abi"
chmod 0755 "$OUT/tools/tms-kms-media"
chmod 0644 "$OUT/tools/tms-kms-media.abi"
cp "$GPU_TMP" "$OUT/tools/libtms-kms-gpu.so"
chmod 0644 "$OUT/tools/libtms-kms-gpu.so"
cp "$GPU_ABI_TMP" "$OUT/tools/libtms-kms-gpu.so.abi"
chmod 0644 "$OUT/tools/libtms-kms-gpu.so.abi"

node "$ROOT/../TMA/scripts/prepare_app_bundle.cjs" "$OUT" tms "$VER"
command -v desktop-file-validate >/dev/null && desktop-file-validate "$OUT/TMS.desktop"
tar -C "$DIST" -czf "$DIST/$NAME.tar.gz" "$NAME"

printf '\n  folder    %s  (%s)\n' "$OUT" "$(du -sh --apparent-size "$OUT" | cut -f1)"
printf '  tarball   %s  (%s)\n' "$DIST/$NAME.tar.gz" "$(du -sh "$DIST/$NAME.tar.gz" | cut -f1)"
printf '\nRun from the extracted folder with: ./run-tms.sh\n'
