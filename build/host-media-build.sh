#!/usr/bin/env bash
# Owner: Time And Time Studio
# host-media-build.sh — build the locked media stack on the host, once.
#
# Components are keyed by the lock file hash: when the cache manifest matches,
# the build is skipped. This is the host-side replacement for the guest Mesa /
# Intel / FFmpeg compile phases (see docs/td/HOST-MEDIA-BUILD-PLAN.md).
set -Eeuo pipefail
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$HERE/.." && pwd)"
. "$HERE/media-cache.sh"

mode=${1:-status}
case $mode in
  status)
    printf 'lock: %s (fedora %s, sha256 %.12s…)\n' "$TMOS_MEDIA_LOCK" "$TMOS_LOCK_FEDORA" "$TMOS_MEDIA_LOCK_SHA256"
    printf 'mesa %s · intel-media %s · gmmlib %s · libva %s · ffmpeg %s\n' \
      "$TMOS_LOCK_MESA" "$TMOS_LOCK_INTEL_MEDIA" "$TMOS_LOCK_GMMLIB" "$TMOS_LOCK_LIBVA" "$TMOS_LOCK_FFMPEG"
    media_cache_status
    ;;
  build)
    export TMOS_TMOS_OUTPUT_ROOT="${TMOS_TMOS_OUTPUT_ROOT:-$ROOT/../TMOS-data/output/TMOS}"
    # Host cache builds run unprivileged; only an explicit opt-in asks for sudo.
    export TMOS_CLI_SUDO_POLICY="${TMOS_MEDIA_SUDO_POLICY:-none}"
    rm -rf "${TMOS_TMOS_OUTPUT_ROOT:?}/packages" >/dev/null 2>&1 || true
    mkdir -p "$TMOS_TMOS_OUTPUT_ROOT/packages"
    build_libva() {
      media_cache_ok libva && { echo 'host-media-build: libva cached'; return 0; }
      echo "host-media-build: libva $TMOS_LOCK_LIBVA"
      bash "$ROOT/build/build-libva.sh"
      media_cache_record libva "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-libva.rpm"
    }
    build_amd_mesa() {
      media_cache_ok amd-mesa && { echo 'host-media-build: amd-mesa cached'; return 0; }
      echo "host-media-build: amd-mesa $TMOS_LOCK_MESA"
      bash "$ROOT/build/build-amd-mesa.sh"
      bash "$ROOT/build/build-amd-mesa-rpm.sh"
      media_cache_record amd-mesa "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-amd-mesa.rpm"
    }
    build_intel_media() {
      media_cache_ok intel-media && { echo 'host-media-build: intel-media cached'; return 0; }
      echo "host-media-build: intel-media $TMOS_LOCK_INTEL_MEDIA (gmmlib $TMOS_LOCK_GMMLIB)"
      bash "$ROOT/build/build-intel-media-stack.sh"
      bash "$ROOT/build/build-intel-media-rpm.sh"
      media_cache_record intel-media "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-media.rpm"
    }
    build_intel_mesa() {
      media_cache_ok intel-mesa && { echo 'host-media-build: intel-mesa cached'; return 0; }
      echo "host-media-build: intel-mesa $TMOS_LOCK_MESA"
      bash "$ROOT/build/build-intel-mesa.sh"
      bash "$ROOT/build/build-intel-mesa-rpm.sh"
      media_cache_record intel-mesa "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-mesa.rpm"
    }
    build_ffmpeg() {
      media_cache_ok ffmpeg && { echo 'host-media-build: ffmpeg cached'; return 0; }
      echo "host-media-build: ffmpeg $TMOS_LOCK_FFMPEG"
      bash "$ROOT/build/build-amd-media-stack.sh"
      bash "$ROOT/build/build-ffmpeg-rpm.sh"
      media_cache_record ffmpeg "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-ffmpeg.rpm"
    }
    build_libva
    build_amd_mesa
    build_intel_media
    build_intel_mesa
    build_ffmpeg
    media_cache_status
    ;;
  *)
    echo "usage: $0 [status|build]" >&2
    exit 2
    ;;
esac
