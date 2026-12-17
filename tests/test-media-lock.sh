#!/usr/bin/env bash
# Verify the host media lock + cache helpers (no network required).
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
LOCK="$ROOT/config/media-versions.lock.json"
[[ -s $LOCK ]] || { echo 'test-media-lock: lock missing' >&2; exit 1; }

# shellcheck source=build/media-cache.sh
TMOS_MEDIA_CACHE_ROOT=$(mktemp -d /tmp/tmos-media-cache.XXXXXX)
export TMOS_MEDIA_CACHE_ROOT
. "$ROOT/build/media-cache.sh"
# The cache only accepts artifacts built for the image target release, so the
# test records as if it had run in that root.
TMOS_MEDIA_BUILD_RELEASE=$TMOS_LOCK_FEDORA
export TMOS_MEDIA_BUILD_RELEASE

[[ -n $TMOS_LOCK_MESA && -n $TMOS_LOCK_GMMLIB && -n $TMOS_LOCK_INTEL_MEDIA && -n $TMOS_LOCK_LIBVA && -n $TMOS_LOCK_FFMPEG ]] || {
  echo 'test-media-lock: lock keys incomplete' >&2; exit 1; }

echo 'rpm payload' >"$TMOS_MEDIA_CACHE_ROOT/sample.rpm"
media_cache_record amd-mesa "$TMOS_MEDIA_CACHE_ROOT/sample.rpm" >/dev/null
media_cache_ok amd-mesa || { echo 'test-media-lock: cache verify failed' >&2; exit 1; }

echo 'tampered' >>"$TMOS_MEDIA_CACHE_ROOT/amd-mesa/sample.rpm"
if media_cache_ok amd-mesa; then
  echo 'test-media-lock: tamper not detected' >&2; exit 1
fi

# Artifacts built for another release are a different ABI and must be stale.
TMOS_MEDIA_BUILD_RELEASE=$((TMOS_LOCK_FEDORA - 1))
media_cache_record intel-media "$TMOS_MEDIA_CACHE_ROOT/sample.rpm" >/dev/null
TMOS_MEDIA_BUILD_RELEASE=$TMOS_LOCK_FEDORA
if media_cache_ok intel-media; then
  echo 'test-media-lock: foreign-release artifact accepted' >&2; exit 1
fi

# The owner-only update must refuse without the explicit opt-in.
if TMOS_MEDIA_LOCK_UPDATE=0 timeout 5 bash "$ROOT/tools/media-version-check.sh" --update >/dev/null 2>&1; then
  echo 'test-media-lock: --update ran without owner opt-in' >&2; exit 1
fi
rm -rf -- "$TMOS_MEDIA_CACHE_ROOT"
echo 'test-media-lock: ok'
