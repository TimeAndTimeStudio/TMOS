#!/usr/bin/env bash
set -euo pipefail

FFMPEG_BIN="${1:-/usr/bin/ffmpeg}"
MEDIA_ENGINE="${2:?usage: check-ffmpeg-runtime.sh FFMPEG_BIN MEDIA_ENGINE}"
EXPECTED_GPU_ABI="${3:-}"
RPM_QUERY="${TMS_RPM_QUERY:-rpm}"
LDD="${TMS_LDD:-ldd}"
FFMPEG_MANIFEST="${TMS_FFMPEG_MANIFEST:-/usr/share/tmos/media-stack-versions.txt}"

die() { printf 'TMS FFmpeg runtime check: %s\n' "$*" >&2; exit 1; }
owner_of() {
  "$RPM_QUERY" -qf --qf '%{NAME}\n' "$1" 2>/dev/null || return 1
}
run_tmos_runtime() {
  env -u LD_PRELOAD -u LD_AUDIT -u LD_ORIGIN_PATH \
    LD_LIBRARY_PATH=/usr/lib64:/usr/lib "$@"
}

[[ -x "$FFMPEG_BIN" ]] || die "TMOS FFmpeg executable is missing: $FFMPEG_BIN"
[[ -x "$MEDIA_ENGINE" ]] || die "DRM/KMS media engine is missing: $MEDIA_ENGINE"
command -v "$RPM_QUERY" >/dev/null 2>&1 || die "rpm is required to verify package ownership"
command -v "$LDD" >/dev/null 2>&1 || die "ldd is required to verify loaded FFmpeg libraries"

ffmpeg_owner="$(owner_of "$FFMPEG_BIN")" || die "cannot identify the FFmpeg package owning $FFMPEG_BIN"
[[ "$ffmpeg_owner" == tmos-ffmpeg ]] ||
  die "$FFMPEG_BIN is owned by '$ffmpeg_owner', expected tmos-ffmpeg"

engine_version="$(run_tmos_runtime "$MEDIA_ENGINE" --version 2>/dev/null)" || die "cannot query the DRM/KMS media engine build identity"
if [[ -n "$EXPECTED_GPU_ABI" ]]; then
  [[ "$EXPECTED_GPU_ABI" =~ ^[0-9]+$ && " $engine_version " == *" gpu_abi=$EXPECTED_GPU_ABI "* ]] ||
    die "media engine compositor ABI is incompatible (expected $EXPECTED_GPU_ABI); rebuild the native media tools"
  [[ "$engine_version" == 'TMS_KMS_MEDIA_PROTOCOL=4 preview=2 '* ]] ||
    die "media engine preview protocol is incompatible; rebuild the native media tools"
fi
expected_tag="$(sed -nE 's/.* ffmpeg_tag=(n[0-9]+[.][0-9]+([.][0-9]+)?) .*/\1/p' <<<"$engine_version")"
expected_commit="$(sed -nE 's/.* ffmpeg_commit=([0-9a-f]{40}) .*/\1/p' <<<"$engine_version")"
[[ "$expected_tag" =~ ^n[0-9]+\.[0-9]+([.][0-9]+)?$ && "$expected_commit" =~ ^[0-9a-f]{40}$ ]] ||
  die "media engine does not embed a verified TMOS FFmpeg tag and commit"
ffmpeg_version="$(run_tmos_runtime "$FFMPEG_BIN" -hide_banner -version 2>/dev/null | sed -n '1s/^ffmpeg version \([^ ]*\).*/\1/p')" || true
[[ "$ffmpeg_version" == "$expected_tag" ]] ||
  die "/usr/bin/ffmpeg is version '$ffmpeg_version', but the media engine was built for $expected_tag"
[[ -r "$FFMPEG_MANIFEST" ]] || die "TMOS FFmpeg build manifest is missing: $FFMPEG_MANIFEST"
grep -Fxq "FFmpeg: FFmpeg/FFmpeg $expected_tag ($expected_commit)" "$FFMPEG_MANIFEST" ||
  die "TMOS FFmpeg package build identity does not match media engine ($expected_tag, $expected_commit)"

declare -A required=( [libavcodec]=0 [libavfilter]=0 [libavformat]=0 [libavutil]=0 )
for binary in "$FFMPEG_BIN" "$MEDIA_ENGINE"; do
  ldd_output="$(run_tmos_runtime "$LDD" "$binary" 2>&1)" || die "cannot inspect dependencies for $binary: $ldd_output"
  grep -Fq 'not found' <<<"$ldd_output" && die "$binary has unresolved shared libraries"
  while read -r soname library_path; do
    [[ -n "$soname" ]] || continue
    component="${soname%%.so*}"
    [[ "$library_path" == /* && -e "$library_path" ]] ||
      die "$soname did not resolve to an installed library path for $binary"
    library_owner="$(owner_of "$library_path")" ||
      die "cannot identify the package owning $library_path"
    [[ "$library_owner" == tmos-ffmpeg ]] ||
      die "$soname used by $binary is loaded from $library_path owned by '$library_owner', expected tmos-ffmpeg"
    if [[ -v "required[$component]" ]]; then required[$component]=1; fi
  done < <(awk '$1 ~ /^(libav|libsw|libpostproc)[a-z0-9_]*[.]so([.][0-9]+)*$/ && $2 == "=>" { print $1, $3 }' <<<"$ldd_output")
done

for component in "${!required[@]}"; do
  [[ "${required[$component]}" == 1 ]] || die "media engine does not load $component from TMOS FFmpeg"
done

printf 'Verified /usr/bin/ffmpeg, package manifest, and native media libraries match TMOS FFmpeg %s (%s).\n' \
  "$expected_tag" "$expected_commit"
