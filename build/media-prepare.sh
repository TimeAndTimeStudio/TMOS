#!/usr/bin/env bash
# Owner: Time And Time Studio
# media-prepare.sh — make the locked media RPMs available for an image build.
#
# Called by build.sh before the guest media steps. When the host cache matches
# the lock the RPMs are copied into the output package directory and the guest
# can skip its Mesa/Intel/FFmpeg compile phases.
set -Eeuo pipefail
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$HERE/.." && pwd)"
. "$HERE/media-cache.sh"

OUT="${TMOS_TMOS_OUTPUT_ROOT:-$ROOT/../TMOS-data/output/TMOS}/packages"
mkdir -p "$OUT"

components=(libva amd-mesa intel-media intel-mesa ffmpeg)
missing=0
for component in "${components[@]}"; do
  media_cache_ok "$component" || { missing=1; break; }
done

if (( missing )); then
  echo 'media-prepare: cache incomplete; building the locked stack on the host'
  bash "$HERE/host-media-build.sh" build
fi

for component in "${components[@]}"; do
  dir=$(media_cache_dir "$component")
  for rpm in "$dir"/*.rpm; do
    [[ -s $rpm ]] || continue
    cp -a -- "$rpm" "$OUT/"
    (cd "$OUT" && sha256sum "$(basename "$rpm")" >"$(basename "$rpm").sha256")
  done
done
echo "media-prepare: media RPMs ready in $OUT"
