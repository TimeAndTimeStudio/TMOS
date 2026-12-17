#!/usr/bin/env bash
# Owner: Time And Time Studio
# media-import.sh — record media RPMs built inside the target-release guest
# (or any matching build root) into the host cache.
#
# The host may run an older Fedora than the image target. Those artifacts are a
# different LLVM/glibc ABI, so only RPMs whose dist tag matches the lock release
# are accepted. Usage: build/media-import.sh <dir-with-tmos-*.rpm>
set -Eeuo pipefail
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$HERE/.." && pwd)"

. "$HERE/media-lock.sh"
src=${1:-}
[[ -n $src && -d $src ]] || {
  echo "usage: $0 <dir-with-tmos-media-rpms>" >&2
  exit 2
}
# Declare the build root before media-cache.sh derives its cache key.
export TMOS_MEDIA_BUILD_FEDORA=$TMOS_LOCK_FEDORA
. "$HERE/media-cache.sh"

imported=0
import_one() { # component rpm-file expected-version
  local component=$1 file=$2 want=$3 rpm release got
  rpm="$src/$file"
  [[ -s $rpm ]] || { echo "media-import: $file is missing" >&2; return 1; }
  release=$(rpm -qp --qf '%{RELEASE}' "$rpm" 2>/dev/null || true)
  [[ $release == *".fc$TMOS_LOCK_FEDORA"* ]] || {
    echo "media-import: $file was built for '$release', lock target is fc$TMOS_LOCK_FEDORA" >&2
    return 1
  }
  got=$(rpm -qp --qf '%{VERSION}' "$rpm" 2>/dev/null || true)
  # intel-media embeds the GmmLib version in its RPM version (26.3.5.22.10.2),
  # so the locked version is a prefix rather than the whole string.
  [[ $got == "$want" || $got == "$want".* ]] || {
    echo "media-import: $file is version '$got', lock requires '$want'" >&2
    return 1
  }
  media_cache_record "$component" "$rpm"
  imported=$((imported + 1))
}

failures=0
import_one libva tmos-libva.rpm "$TMOS_LOCK_LIBVA" || failures=$((failures + 1))
import_one amd-mesa tmos-amd-mesa.rpm "${TMOS_LOCK_MESA#mesa-}" || failures=$((failures + 1))
import_one intel-mesa tmos-intel-mesa.rpm "${TMOS_LOCK_MESA#mesa-}" || failures=$((failures + 1))
import_one intel-media tmos-intel-media.rpm "${TMOS_LOCK_INTEL_MEDIA#intel-media-}" || failures=$((failures + 1))
import_one ffmpeg tmos-ffmpeg.rpm "${TMOS_LOCK_FFMPEG#n}" || failures=$((failures + 1))

media_cache_status
echo "media-import: $imported component(s) recorded from $src"
((failures == 0)) || { echo "media-import: $failures component(s) were not imported" >&2; exit 1; }