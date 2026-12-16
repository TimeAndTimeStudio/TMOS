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
    echo 'host-media-build: runner not wired yet (see docs/td/HOST-MEDIA-BUILD-PLAN.md step 2)'
    exit 3
    ;;
  *)
    echo "usage: $0 [status|build]" >&2
    exit 2
    ;;
esac
