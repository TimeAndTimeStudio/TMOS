#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMA/scripts/tma_ui.sh"
: "${TMOS_CLI_SUDO_POLICY:=required}"
export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMOS INTEL MESA BUILD' "$ROOT" "$TMOS_LOG_ROOT/TMOS/intel-mesa-build/output.log" "$0" "$@"
tma_ui_begin 'TMOS INTEL MESA BUILD'
tma_plan_singleton "action-${BASHPID}-intel-mesa" 'TMOS INTEL MESA BUILD'

# Report real Meson/Ninja progress instead of leaving the parent stage at 0%
# until the whole Intel Mesa build exits (the 11/20 stage in the CLI plan).
INTEL_MESA_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
INTEL_MESA_SETUP=intel-mesa-setup
INTEL_MESA_BUILD=intel-mesa-build
INTEL_MESA_INSTALL=intel-mesa-install
if [[ -n $INTEL_MESA_STAGE ]]; then
  tma_progress_phase "$INTEL_MESA_STAGE" "$INTEL_MESA_SETUP" 'Configure Intel Mesa' 3
  tma_progress_phase "$INTEL_MESA_STAGE" "$INTEL_MESA_BUILD" 'Compile Intel Mesa' 95
  tma_progress_phase "$INTEL_MESA_STAGE" "$INTEL_MESA_INSTALL" 'Install Intel Mesa to staging' 2
fi
intel_mesa_done() {
  [[ -z $INTEL_MESA_STAGE ]] || tma_progress_update "$INTEL_MESA_STAGE" "$1" 1 1 tasks counter
}

[[ $# == 0 ]] || { printf 'Usage: build/build-intel-mesa.sh\n' >&2; exit 2; }
fedora=${TMOS_FEDORA_RELEASE:-44}
tag=${TMOS_MESA_RESOLVED_TAG:-}
[[ $tag =~ ^mesa-[0-9]+\.[0-9]+\.[0-9]+$ ]] || { printf 'Intel Mesa requires a selected stable Mesa tag.\n' >&2; exit 1; }
[[ $(rpm -E '%{fedora}') == "$fedora" && $(rpm -E '%{_arch}') == x86_64 ]] || {
  printf 'Intel Mesa build host must be Fedora %s x86_64; cross-release target-root integration is not complete.\n' "$fedora" >&2; exit 1;
}
source_root="$TMOS_CACHE_ROOT/mesa/fedora-$fedora"
source="$source_root/$tag"
work="$TMOS_WORK_ROOT/mesa-intel/fedora-$fedora/$tag"
payload="$ROOT/gpu-intel/mesa"
mkdir -p "$source_root" "$work"
if [[ ! -d $source/.git ]]; then
  temp="$source_root/.${tag}.intel-clone-${BASHPID}"
  clone_ok=0
  for attempt in 1 2 3; do
    rm -rf -- "$temp"
    if timeout 300 git -c http.version=HTTP/1.1 clone --depth 1 --branch "$tag" --single-branch \
         https://gitlab.freedesktop.org/mesa/mesa.git "$temp"; then
      clone_ok=1; break
    fi
    printf 'Mesa source clone attempt %s failed; retrying.\n' "$attempt" >&2
    sleep $((attempt * 5))
  done
  ((clone_ok)) || { printf 'Mesa source clone failed after retries.\n' >&2; exit 1; }
  mv -- "$temp" "$source"
fi
[[ $(git -C "$source" describe --tags --exact-match HEAD 2>/dev/null || true) == "$tag" ]] || {
  printf 'Intel Mesa source does not match selected tag %s.\n' "$tag" >&2; exit 1;
}
commit=$(git -C "$source" rev-parse HEAD)
[[ -z ${TMOS_MESA_COMMIT:-} || $commit == "$TMOS_MESA_COMMIT" ]] || {
  printf 'Intel Mesa commit differs from the selected build manifest.\n' >&2; exit 1;
}
bash "$ROOT/build/install-dep-mesa.sh"
options_file="$source/meson.options"
[[ -s $options_file ]] || options_file="$source/meson_options.txt"
[[ -s $options_file ]] || { printf 'Mesa source has no Meson options file.\n' >&2; exit 1; }
for option in platforms glx gallium-drivers vulkan-drivers egl gles2 gbm; do
  grep -Eq "^[[:space:]]*['\"]$option['\"][[:space:]]*," "$options_file" || {
    printf 'Selected Mesa release lacks required Meson option %s.\n' "$option" >&2; exit 1;
  }
done
build="$work/build"
stage="$work/stage"
fingerprint="$work/configuration.txt"
# The TMOS Intel GNOME target is the N100 (Alder Lake-N, Gen12) plus the VM
# TMOS intentionally supports real Intel GPUs only; VM GPUs (virgl/svga) are
# not built. llvmpipe/kms_swrast remain as the software fallback.
flags=(--prefix=/usr --libdir=lib64 --buildtype=release --wrap-mode=nodownload
  -Dplatforms=wayland,x11 -Dglx=dri -Degl=enabled -Dglvnd=enabled -Dgbm=enabled
  -Dgles1=enabled -Dgles2=enabled -Dshared-glapi=enabled
  -Dgallium-drivers=iris,llvmpipe -Dvulkan-drivers=intel
  -Dgallium-va=disabled -Dllvm=enabled -Dbuild-tests=false '-Dtools=[]')
{
  printf 'fedora=%s\ntag=%s\ncommit=%s\n' "$fedora" "$tag" "$commit"
  printf 'flags='; printf '%q ' "${flags[@]}"; printf '\n'
  cc --version | head -n1; meson --version; ninja --version
} >"$fingerprint.new"
new_fingerprint_hash=$(sha256sum "$fingerprint.new" | cut -d' ' -f1)
if [[ -s $fingerprint && -s $work/configuration.sha256 && \
      $new_fingerprint_hash == "$(<"$work/configuration.sha256")" && \
      -s $payload/share/tmos/mesa-build-manifest.json ]]; then
  printf 'Intel Mesa %s cache matches the selected release and flags.\n' "$tag"
  exit 0
fi
if [[ -d $build && -s $fingerprint && $(sha256sum "$fingerprint" | cut -d' ' -f1) == "$new_fingerprint_hash" ]]; then
  keep_build=1
else
  keep_build=0
fi
mv "$fingerprint.new" "$fingerprint"
((keep_build == 1)) || rm -rf -- "$build"
rm -rf -- "$stage" "$payload"
if [[ -s $build/meson-private/coredata.dat ]]; then
  tma_tool_progress "$INTEL_MESA_SETUP" 'Configure Intel Mesa' none items \
    meson setup "$build" "$source" --reconfigure "${flags[@]}"
else
  tma_tool_progress "$INTEL_MESA_SETUP" 'Configure Intel Mesa' none items \
    meson setup "$build" "$source" "${flags[@]}"
fi
intel_mesa_done "$INTEL_MESA_SETUP"
tma_tool_progress "$INTEL_MESA_BUILD" 'Compile Intel Mesa' ninja items \
  ninja -C "$build" -j"$(nproc)"
tma_tool_progress "$INTEL_MESA_INSTALL" 'Install Intel Mesa to staging' none items \
  env DESTDIR="$stage" meson install -C "$build"
intel_mesa_done "$INTEL_MESA_INSTALL"
[[ -d $stage/usr/lib64 && -d $stage/usr/share ]] || {
  printf 'Intel Mesa staging output is missing /usr/lib64 or /usr/share.\n' >&2; exit 1;
}
mkdir -p "$payload"
cp -a "$stage/usr/." "$payload/"
gallium=$(find "$payload/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium && -s $payload/lib64/libEGL_mesa.so.0 && -s $payload/lib64/gbm/dri_gbm.so ]] || {
  printf 'Intel Mesa output lacks the direct Gallium EGL/GBM runtime.\n' >&2; exit 1;
}
for driver in iris llvmpipe; do
  [[ -s $build/src/gallium/drivers/$driver/lib$driver.a ]] || {
    printf 'Intel Mesa build is missing Gallium driver target %s.\n' "$driver" >&2; exit 1;
  }
done
for dri in swrast_dri.so kms_swrast_dri.so; do
  find "$payload/lib64/dri" \( -type f -o -type l \) -name "$dri" -print -quit | grep -q . || {
    printf 'Intel Mesa output is missing software DRI driver %s.\n' "$dri" >&2
    exit 1
  }
done
for dri in virtio_gpu_dri.so vmwgfx_dri.so virtio_gpu_drv_video.so; do
  if find "$payload/lib64/dri" \( -type f -o -type l \) -name "$dri" -print -quit | grep -q .; then
    printf 'Intel Mesa output must not ship VM GPU driver %s.\n' "$dri" >&2
    exit 1
  fi
done
for loader in "$payload/lib64/libEGL_mesa.so.0" "$payload/lib64/gbm/dri_gbm.so"; do
  LC_ALL=C readelf -d "$loader" | grep -F "Shared library: [${gallium##*/}]" >/dev/null || {
    printf 'Intel Mesa loader does not link to the packaged Gallium runtime: %s\n' "$loader" >&2; exit 1;
  }
done
for driver in libvulkan_intel.so; do
  find "$payload/lib64" \( -type f -o -type l \) -name "$driver" -print -quit | grep -q . || {
    printf 'Intel Mesa output is missing Vulkan driver %s.\n' "$driver" >&2; exit 1;
  }
done
for icd in intel_icd.x86_64.json; do
  find "$payload/share/vulkan/icd.d" \( -type f -o -type l \) -name "$icd" -print -quit | grep -q . || {
    printf 'Intel Mesa output is missing Vulkan ICD %s.\n' "$icd" >&2; exit 1;
  }
done
[[ -s $payload/lib64/libGLX_mesa.so.0 ]] || {
  printf 'Intel Mesa output is missing the GLX vendor library (OpenGL).\n' >&2; exit 1
}
if find "$payload/lib64" \( -type f -o -type l \) -name 'libGLX_system.so*' -print -quit | grep -q .; then
  printf 'Intel Mesa output must not ship the system GLX vendor library.\n' >&2; exit 1
fi
mkdir -p "$payload/share/tmos"
configuration_hash=$(sha256sum "$fingerprint" | cut -d' ' -f1)
printf '{"vendor":"intel","tag":"%s","version":"%s","commit":"%s","fedora":"%s","gallium":"iris,llvmpipe","vulkan":"intel","gpu":"intel-n100","wayland":true,"x11":true,"glx":"dri","fingerprint":"%s"}\n' \
  "$tag" "${tag#mesa-}" "$commit" "$fedora" "$configuration_hash" >"$payload/share/tmos/mesa-build-manifest.json"
printf '%s\n' "$configuration_hash" >"$work/configuration.sha256"
printf 'Built Intel Mesa %s (%s) into %s\n' "$tag" "$commit" "$payload"
