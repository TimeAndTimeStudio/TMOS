#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMA/scripts/tma_ui.sh"
: "${TMOS_CLI_SUDO_POLICY:=required}"
export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMOS VM MESA BUILD' "$ROOT" "$TMOS_LOG_ROOT/TMOS/vm-mesa-build/output.log" "$0" "$@"
tma_ui_begin 'TMOS VM MESA BUILD'
tma_plan_singleton "action-${BASHPID}-vm-mesa" 'TMOS VM MESA BUILD'

# The VM target has no vendor GPU driver. Plymouth uses the kernel's DRM/KMS
# device; GNOME renders through llvmpipe and kms_swrast on virtio-gpu, bochs,
# VMware SVGA and QXL. Keep this stack separate from the AMD and Intel Mesa
# packages so neither real-GPU payload ships the software renderer.
VM_MESA_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
VM_MESA_SETUP=vm-mesa-setup
VM_MESA_BUILD=vm-mesa-build
VM_MESA_INSTALL=vm-mesa-install
if [[ -n $VM_MESA_STAGE ]]; then
  tma_progress_phase "$VM_MESA_STAGE" "$VM_MESA_SETUP" 'Configure VM Mesa' 3
  tma_progress_phase "$VM_MESA_STAGE" "$VM_MESA_BUILD" 'Compile VM Mesa' 95
  tma_progress_phase "$VM_MESA_STAGE" "$VM_MESA_INSTALL" 'Install VM Mesa to staging' 2
fi
vm_mesa_done() {
  [[ -z $VM_MESA_STAGE ]] || tma_progress_update "$VM_MESA_STAGE" "$1" 1 1 tasks counter
}

[[ $# == 0 ]] || { printf 'Usage: build/build-vm-mesa.sh\n' >&2; exit 2; }
fedora=${TMOS_FEDORA_RELEASE:-44}
tag=${TMOS_MESA_RESOLVED_TAG:-}
[[ $tag =~ ^mesa-[0-9]+\.[0-9]+\.[0-9]+$ ]] || { printf 'VM Mesa requires a selected stable Mesa tag.\n' >&2; exit 1; }
[[ $(rpm -E '%{fedora}') == "$fedora" && $(rpm -E '%{_arch}') == x86_64 ]] || {
  printf 'VM Mesa build host must be Fedora %s x86_64; cross-release target-root integration is not complete.\n' "$fedora" >&2; exit 1;
}
source_root="$TMOS_CACHE_ROOT/mesa/fedora-$fedora"
source="$source_root/$tag"
work="$TMOS_WORK_ROOT/mesa-vm/fedora-$fedora/$tag"
payload="$ROOT/gpu-vm/mesa"
mkdir -p "$source_root" "$work"
if [[ ! -d $source/.git && ! -s $source/meson.build ]]; then
  temp="$source_root/.${tag}.vm-clone-${BASHPID}"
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
  if ((clone_ok)); then
    mv -- "$temp" "$source"
  else
    # The smart-HTTP endpoint is rate-limited from some networks; the pinned
    # release archive on the same server carries the identical tree.
    printf 'Mesa clone unavailable; downloading the %s source archive.\n' "$tag" >&2
    archive="$source_root/.${tag}.archive-${BASHPID}"
    rm -rf -- "$archive"; mkdir -p "$archive"
    if ! curl -fL --retry 3 --retry-delay 3 -o "$archive.tar.gz" \
         "https://gitlab.freedesktop.org/mesa/mesa/-/archive/$tag/mesa-$tag.tar.gz"; then
      printf 'Mesa source clone and archive download both failed.\n' >&2; exit 1
    fi
    tar -xzf "$archive.tar.gz" -C "$archive" --strip-components=1
    rm -f -- "$archive.tar.gz"
    mv -- "$archive" "$source"
    printf '%s\n' "$tag" >"$source/TMOS-SOURCE-TAG"
  fi
fi
if [[ -d $source/.git ]]; then
  [[ $(git -C "$source" describe --tags --exact-match HEAD 2>/dev/null || true) == "$tag" ]] || {
    printf 'VM Mesa source does not match selected tag %s.\n' "$tag" >&2; exit 1;
  }
  commit=$(git -C "$source" rev-parse HEAD)
  [[ -z ${TMOS_MESA_COMMIT:-} || $commit == "$TMOS_MESA_COMMIT" ]] || {
    printf 'VM Mesa commit differs from the selected build manifest.\n' >&2; exit 1;
  }
else
  [[ -s $source/VERSION ]] || {
    printf 'VM Mesa archive source has no VERSION file.\n' >&2; exit 1;
  }
  [[ $(<"$source/VERSION") == "${tag#mesa-}" ]] || {
    printf 'VM Mesa archive source does not match selected tag %s.\n' "$tag" >&2; exit 1;
  }
  commit="archive:$tag"
  printf 'Using the pinned Mesa source archive for %s.\n' "$tag" >&2
fi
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
flags=(--prefix=/usr --libdir=lib64 --buildtype=release --wrap-mode=nodownload
  -Dplatforms=wayland,x11 -Dglx=dri -Degl=enabled -Dglvnd=enabled -Dgbm=enabled
  -Dgles1=enabled -Dgles2=enabled -Dshared-glapi=enabled
  -Dgallium-drivers=llvmpipe -Dvulkan-drivers=swrast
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
  printf 'VM Mesa %s cache matches the selected release and flags.\n' "$tag"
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
  tma_tool_progress "$VM_MESA_SETUP" 'Configure VM Mesa' none items \
    meson setup "$build" "$source" --reconfigure "${flags[@]}"
else
  tma_tool_progress "$VM_MESA_SETUP" 'Configure VM Mesa' none items \
    meson setup "$build" "$source" "${flags[@]}"
fi
vm_mesa_done "$VM_MESA_SETUP"
tma_tool_progress "$VM_MESA_BUILD" 'Compile VM Mesa' ninja items \
  ninja -C "$build" -j"$(nproc)"
tma_tool_progress "$VM_MESA_INSTALL" 'Install VM Mesa to staging' none items \
  env DESTDIR="$stage" meson install -C "$build"
vm_mesa_done "$VM_MESA_INSTALL"
[[ -d $stage/usr/lib64 && -d $stage/usr/share ]] || {
  printf 'VM Mesa staging output is missing /usr/lib64 or /usr/share.\n' >&2; exit 1;
}
mkdir -p "$payload"
cp -a "$stage/usr/." "$payload/"
gallium=$(find "$payload/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium && -s $payload/lib64/libEGL_mesa.so.0 && -s $payload/lib64/gbm/dri_gbm.so ]] || {
  printf 'VM Mesa output lacks the direct Gallium EGL/GBM runtime.\n' >&2; exit 1;
}
[[ -s $build/src/gallium/drivers/llvmpipe/libllvmpipe.a ]] || {
  printf 'VM Mesa build is missing the llvmpipe Gallium driver.\n' >&2; exit 1;
}
for dri in swrast_dri.so kms_swrast_dri.so; do
  find "$payload/lib64/dri" \( -type f -o -type l \) -name "$dri" -print -quit | grep -q . || {
    printf 'VM Mesa output is missing software DRI driver %s.\n' "$dri" >&2
    exit 1
  }
done
# kmsro may also emit per-device aliases (virtio_gpu_dri.so, vmwgfx_dri.so).
# They are optional: bochs and plain virtio-gpu fall back to kms_swrast_dri.so.
printf 'VM Mesa DRI drivers: %s\n' \
  "$(find "$payload/lib64/dri" -maxdepth 1 \( -type f -o -type l \) -name '*_dri.so' -printf '%f ' | sort)"
for loader in "$payload/lib64/libEGL_mesa.so.0" "$payload/lib64/gbm/dri_gbm.so"; do
  LC_ALL=C readelf -d "$loader" | grep -F "Shared library: [${gallium##*/}]" >/dev/null || {
    printf 'VM Mesa loader does not link to the packaged Gallium runtime: %s\n' "$loader" >&2; exit 1;
  }
done
[[ -s $payload/lib64/libGLX_mesa.so.0 ]] || {
  printf 'VM Mesa output is missing the GLX vendor library (OpenGL).\n' >&2; exit 1
}
mkdir -p "$payload/share/tmos"
configuration_hash=$(sha256sum "$fingerprint" | cut -d' ' -f1)
printf '{"vendor":"vm","tag":"%s","version":"%s","commit":"%s","fedora":"%s","gallium":"llvmpipe","vulkan":"swrast","platforms":"wayland,x11","glvnd":"enabled","gpu":"virtual","wayland":true,"x11":true,"glx":"dri","fingerprint":"%s"}\n' \
  "$tag" "${tag#mesa-}" "$commit" "$fedora" "$configuration_hash" >"$payload/share/tmos/mesa-build-manifest.json"
printf '%s\n' "$configuration_hash" >"$work/configuration.sha256"
printf 'Built VM Mesa %s (%s) into %s\n' "$tag" "$commit" "$payload"