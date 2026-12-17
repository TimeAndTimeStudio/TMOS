#!/usr/bin/env bash
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD INTEL MEDIA STACK' "$ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD INTEL MEDIA STACK'
tma_plan_singleton "action-${BASHPID}-intel-media-stack" 'TMOS BUILD INTEL MEDIA STACK'

[[ $# == 0 ]] || { printf 'Usage: build/build-intel-media-stack.sh\n' >&2; exit 2; }
stage=${TMOS_CLI_CURRENT_STAGE:-${TMOS_CLI_PARENT_STAGE:-}}
phase() {
  [[ -z $stage ]] || tma_progress_phase "$stage" "$1" "$2" "$3"
}
phase_done() {
  [[ -z $stage ]] || tma_progress_update "$stage" "$1" 1 1 "$2" counter
}
phase_run() {
  local id=$1 label=$2 parser=$3 unit=$4
  shift 4
  if [[ -n $stage ]]; then
    tma_tool_progress "$id" "$label" "$parser" "$unit" "$@" || return $?
    [[ $parser == ninja || $parser == git ]] || phase_done "$id" "$unit"
    return 0
  fi
  "$@"
}
fedora=${TMOS_FEDORA_RELEASE:-44}
libva_version=${TMOS_LIBVA_VERSION:-}
case $libva_version in
  2.23.0) media_tag=${TMOS_INTEL_MEDIA_TAG:-intel-media-26.2.4}; gmmlib_tag=${TMOS_GMMLIB_TAG:-intel-gmmlib-22.10.0} ;;
  2.24.1) media_tag=${TMOS_INTEL_MEDIA_TAG:-intel-media-26.3.5}; gmmlib_tag=${TMOS_GMMLIB_TAG:-intel-gmmlib-22.10.2} ;;
  *) printf 'Intel media stack has no verified pairing for libva %s.\n' "${libva_version:-<unset>}" >&2; exit 2 ;;
esac
[[ $(rpm -E '%{fedora}') == "$fedora" && $(rpm -E '%{_arch}') == x86_64 ]] || {
  printf 'Intel media stack requires a Fedora %s x86_64 build root; cross-release target-root integration is still required.\n' "$fedora" >&2
  exit 1
}

source_root="$TMOS_CACHE_ROOT/intel-media"
work="$TMOS_WORK_ROOT/TMOS/fedora-$fedora/intel-media/${media_tag}-${gmmlib_tag}/libva-$libva_version"
payload="$work/payload"
sdk="$TMOS_DATA_ROOT/sdk/fedora-$fedora/libva/$libva_version"
libva_pc="$sdk/usr/lib64/pkgconfig"
media_sdk="$work/media-sdk"
[[ -s $libva_pc/libva.pc && -s $TMOS_BUILD_MANIFEST ]] || {
  printf 'Intel media stack requires the selected TMOS libva SDK and build manifest.\n' >&2; exit 1;
}
mkdir -p "$source_root" "$work"

phase gmmlib-source 'GmmLib source' 2
phase gmmlib-cfg 'GmmLib configure' 1
phase gmmlib-build 'GmmLib compile' 4
phase gmmlib-stage 'GmmLib stage' 1
phase media-source 'iHD source' 3
phase media-submodules 'iHD submodules' 1
phase media-cfg 'iHD configure' 2
phase media-build 'iHD compile' 80
phase media-stage 'iHD stage' 1
phase media-verify 'Verify Intel media' 1

checkout_tag() {
  local phase_id=$1 label=$2 repo=$3 tag=$4 dir=$5 expected=$6
  if [[ ! -d $dir/.git ]]; then
    local temporary="${dir}.clone-${BASHPID}"
    rm -rf -- "$temporary"
    phase_run "$phase_id" "$label" git objects git -c http.version=HTTP/1.1 clone --progress --depth 1 --branch "$tag" --single-branch "$repo" "$temporary"
    mv -- "$temporary" "$dir"
  else
    phase_done "$phase_id" objects
  fi
  [[ $(git -C "$dir" describe --tags --exact-match HEAD 2>/dev/null || true) == "$tag" ]] || {
    printf 'Intel media source %s does not match selected stable tag %s.\n' "$dir" "$tag" >&2; exit 1;
  }
  local actual
  actual=$(git -C "$dir" rev-parse HEAD)
  [[ -n $expected && $actual == "$expected" ]] || {
    printf 'Intel media source %s commit differs from the locked version manifest.\n' "$dir" >&2; exit 1;
  }
}

media_tag=${TMOS_INTEL_MEDIA_TAG:-$media_tag}
gmmlib_tag=${TMOS_GMMLIB_TAG:-$gmmlib_tag}
media_source="$source_root/media-driver/$media_tag"
gmmlib_source="$source_root/gmmlib/$gmmlib_tag"
cached_manifest="$payload/usr/share/tmos/intel-media-build-manifest.json"
if [[ -s $cached_manifest && -s $payload/usr/lib64/dri/iHD_drv_video.so && \
      ! -e $payload/usr/lib64/dri/i965_drv_video.so && -e $payload/usr/lib64/libigdgmm.so ]] && \
  node - "$cached_manifest" "$fedora" "$libva_version" "$media_tag" \
    "${TMOS_INTEL_MEDIA_COMMIT:-}" "$gmmlib_tag" "${TMOS_GMMLIB_COMMIT:-}" <<'NODE'
const fs = require('node:fs');
const [file, fedora, libva, mediaTag, mediaCommit, gmmlibTag, gmmlibCommit] =
  process.argv.slice(2);
const m = JSON.parse(fs.readFileSync(file, 'utf8'));
process.exit(m.fedora === fedora && m.libva === libva &&
  m.mediaTag === mediaTag && m.mediaCommit === mediaCommit &&
  m.gmmlibTag === gmmlibTag && m.gmmlibCommit === gmmlibCommit &&
  Array.isArray(m.drivers) && m.drivers.length === 1 && m.drivers[0] === 'iHD' ? 0 : 1);
NODE
then
  printf 'Reusing locked Intel media payload: %s\n' "$payload"
  exit 0
fi
checkout_tag gmmlib-source 'GmmLib source' https://github.com/intel/gmmlib.git "$gmmlib_tag" "$gmmlib_source" "${TMOS_GMMLIB_COMMIT:-}"
checkout_tag media-source 'iHD source' https://github.com/intel/media-driver.git "$media_tag" "$media_source" "${TMOS_INTEL_MEDIA_COMMIT:-}"
phase_run media-submodules 'iHD submodules' git objects git -C "$media_source" submodule update --init --recursive

# Intel's CMake project expects the GmmLib source checkout beside the selected
# media-driver tag at ../gmmlib/Source. TMOS caches those tags independently.
media_gmmlib_sibling="$source_root/media-driver/gmmlib"
if [[ -e $media_gmmlib_sibling && ! -L $media_gmmlib_sibling ]]; then
  printf 'Unexpected non-symlink at Intel media sibling path %s.\n' "$media_gmmlib_sibling" >&2
  exit 1
fi
ln -sfn "$gmmlib_source" "$media_gmmlib_sibling"

for tool in cmake meson ninja make pkg-config git; do
  command -v "$tool" >/dev/null || { printf 'Missing Intel media build tool: %s\n' "$tool" >&2; exit 1; }
done
export PKG_CONFIG_PATH="$libva_pc${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
export PKG_CONFIG_LIBDIR="$libva_pc:/usr/lib64/pkgconfig:/usr/share/pkgconfig"
pkg-config --exists libva libdrm || { printf 'Intel media dependencies libva/libdrm are missing.\n' >&2; exit 1; }

rm -rf -- "$payload" "$work/gmmlib-stage" "$work/media-stage" "$media_sdk"
mkdir -p "$payload/usr/lib64/dri" "$payload/usr/share/tmos"

phase_run gmmlib-cfg 'GmmLib configure' none items cmake -S "$gmmlib_source" -B "$work/gmmlib-build" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib64 -DCMAKE_INSTALL_INCLUDEDIR=include
phase_run gmmlib-build 'GmmLib compile' percent items cmake --build "$work/gmmlib-build" --parallel "$(nproc)"
phase_run gmmlib-stage 'GmmLib stage' none items env DESTDIR="$work/gmmlib-stage" cmake --install "$work/gmmlib-build"

# GmmLib's pkg-config metadata is prefix=/usr. Build against an isolated merged
# SDK so neither it nor libva headers/libs are accidentally taken from the host.
mkdir -p "$media_sdk/usr"
cp -a "$work/gmmlib-stage/usr/." "$media_sdk/usr/"
cp -a "$sdk/usr/." "$media_sdk/usr/"
gmmlib_pc="$media_sdk/usr/lib64/pkgconfig/igdgmm.pc"
[[ -s $gmmlib_pc ]] || { printf 'Staged GmmLib pkg-config metadata is missing.\n' >&2; exit 1; }
node - "$gmmlib_pc" "$work/gmmlib-stage/usr" <<'NODE'
const fs = require('node:fs');
const [file, prefix] = process.argv.slice(2);
let data = fs.readFileSync(file, 'utf8');
data = data.replace(/^prefix=.*$/m, `prefix=${prefix}`)
  .replace(/^includedir=.*$/m, 'includedir=${prefix}/include/igdgmm')
  .replace(/^libdir=.*$/m, 'libdir=${prefix}/lib64');
const tmp = `${file}.tmp`;
fs.writeFileSync(tmp, data, { mode: 0o644 });
fs.renameSync(tmp, file);
NODE
unset PKG_CONFIG_SYSROOT_DIR
export PKG_CONFIG_PATH="$media_sdk/usr/lib64/pkgconfig:$libva_pc"
export PKG_CONFIG_LIBDIR="$media_sdk/usr/lib64/pkgconfig:$libva_pc:/usr/lib64/pkgconfig:/usr/share/pkgconfig"
pkg-config --exists libva libdrm igdgmm || {
  printf 'Intel media SDK is missing selected libva, libdrm, or staged GmmLib metadata.\n' >&2; exit 1;
}

phase_run media-cfg 'iHD configure' none items cmake -S "$media_source" -B "$work/media-build" \
  -DCMAKE_BUILD_TYPE=Release -DCMAKE_INSTALL_PREFIX=/usr \
  -DCMAKE_INSTALL_LIBDIR=lib64 -DCMAKE_INSTALL_DATADIR=share \
  -DCMAKE_POLICY_VERSION_MINIMUM=3.5 \
  -DCMAKE_PROJECT_INCLUDE="$ROOT/build/intel-media-driver-compiler-options.cmake" \
  -DTMOS_INTEL_MEDIA_SOURCE="$media_source" \
  -DCMAKE_SHARED_LINKER_FLAGS="-L$media_sdk/usr/lib64" \
  -DCMAKE_PREFIX_PATH="$media_sdk/usr" \
  -DCMAKE_C_FLAGS='-O2 -march=x86-64 -mtune=generic' \
  -DCMAKE_CXX_FLAGS='-O2 -march=x86-64 -mtune=generic -Wno-error=dangling-pointer'
phase_run media-build 'iHD compile' percent items cmake --build "$work/media-build" --parallel "$(nproc)"
phase_run media-stage 'iHD stage' none items env DESTDIR="$work/media-stage" cmake --install "$work/media-build"

# TMOS targets Intel N100 (Alder Lake-N) graphics. Its VA-API driver is iHD;
# the legacy i965 driver only covered Gen4-Gen9 and is intentionally not built.
for staged_root in "$work/gmmlib-stage" "$work/media-stage"; do
  [[ -d $staged_root/usr ]] || { printf 'Intel media build has an empty install stage: %s\n' "$staged_root" >&2; exit 1; }
  cp -a "$staged_root/usr/." "$payload/usr/"
done
[[ -s $payload/usr/lib64/dri/iHD_drv_video.so ]] || {
  printf 'Intel media payload is missing /usr/lib64/dri/iHD_drv_video.so.\n' >&2; exit 1;
}
[[ ! -e $payload/usr/lib64/dri/i965_drv_video.so ]] || {
  printf 'Intel media payload must not ship the legacy i965 driver.\n' >&2; exit 1;
}
[[ -s $payload/usr/lib64/libigdgmm.so ]] || {
  find "$payload/usr/lib64" -maxdepth 1 -name 'libigdgmm.so.*' -print -quit | grep -q . || {
    printf 'Intel media payload is missing the GmmLib runtime.\n' >&2; exit 1;
  }
}
phase_done media-verify checks
printf '{"fedora":"%s","libva":"%s","mediaTag":"%s","mediaCommit":"%s","gmmlibTag":"%s","gmmlibCommit":"%s","gpu":"intel-n100","drivers":["iHD"]}\n' \
  "$fedora" "$libva_version" "$media_tag" "${TMOS_INTEL_MEDIA_COMMIT:?}" \
  "$gmmlib_tag" "${TMOS_GMMLIB_COMMIT:?}" \
  >"$payload/usr/share/tmos/intel-media-build-manifest.json"
printf 'Built pinned Intel iHD media payload: %s\n' "$payload"
