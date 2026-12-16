#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
payload=${1:-$ROOT/gpu-amd/mesa}
manifest="$payload/share/tmos/mesa-build-manifest.json"
checksum_manifest="$payload/share/tmos/mesa-payload.sha256"
fail() { printf 'verify-amd-mesa: %s\n' "$*" >&2; exit 1; }
[[ -s $manifest ]] || fail "missing build manifest: $manifest"
[[ -s $checksum_manifest ]] || fail "missing payload checksum manifest: $checksum_manifest"
(cd "$payload" && sha256sum --check --status share/tmos/mesa-payload.sha256) || fail 'payload file checksum mismatch'
while IFS= read -r -d '' link; do
  [[ -e $link ]] || fail "payload contains a dangling symlink: $link"
done < <(find "$payload" -type l -print0)
[[ -s $payload/lib64/libgbm.so.1 && -s $payload/lib64/libEGL_mesa.so.0 ]] || fail 'GBM or Mesa EGL vendor runtime is missing'
[[ -s $payload/lib64/libGLX_mesa.so.0 ]] || fail 'GLX vendor runtime (OpenGL) is missing'
gallium=$(find "$payload/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium ]] || fail 'Gallium runtime is missing'
if [[ ! -e $payload/lib64/dri/radeonsi_dri.so ]]; then
  # New Mesa EGL/GBM loaders link directly to Gallium and no longer install
  # per-driver DRI aliases. Verify that layout rather than requiring an alias.
  command -v readelf >/dev/null 2>&1 || fail 'readelf is required to verify direct Gallium loading'
  [[ -s $payload/lib64/gbm/dri_gbm.so ]] || fail 'Gallium GBM backend is missing'
  for loader in "$payload/lib64/libEGL_mesa.so.0" "$payload/lib64/gbm/dri_gbm.so"; do
    LC_ALL=C readelf -d "$loader" | grep -F "Shared library: [${gallium##*/}]" >/dev/null ||
      fail "loader does not link to the packaged Gallium runtime: $loader"
  done
  LC_ALL=C readelf --dyn-syms --wide "$gallium" | awk '
    $7 != "UND" && $8 ~ /^amdgpu_winsys_create(@|$)/ { found = 1 }
    END { exit !found }
  ' || fail 'Gallium runtime is missing the AMDGPU winsys entry point'
fi
[[ -e $payload/lib64/dri/radeonsi_drv_video.so ]] || fail 'AMD VA-API driver is missing'
[[ -s $payload/lib64/libRusticlOpenCL.so ]] || fail 'AMD Rusticl OpenCL library is missing'
[[ -s $payload/etc/OpenCL/vendors/tmos-rusticl.icd ]] || fail 'AMD Rusticl OpenCL ICD registration is missing'
[[ $(<"$payload/etc/OpenCL/vendors/tmos-rusticl.icd") == /usr/lib64/libRusticlOpenCL.so ]] || fail 'AMD Rusticl OpenCL ICD path is invalid'
other_icd=$(find "$payload/etc/OpenCL/vendors" -maxdepth 1 \( -type f -o -type l \) -name '*.icd' ! -name 'tmos-rusticl.icd' -print -quit)
[[ -z $other_icd ]] || fail "unexpected duplicate OpenCL ICD registration: $other_icd"
find "$payload/lib64" -maxdepth 2 -type f -path '*/clc*/*-amdgcn-mesa-mesa3d.bc' -print -quit | grep -q . || fail 'AMD Rusticl libclc runtime bitcode is missing'
[[ -s $payload/lib64/libvulkan_radeon.so ]] || fail 'RADV Vulkan driver is missing'
find "$payload/share/vulkan/icd.d" -maxdepth 1 -type f -name '*radeon*.json' -print -quit 2>/dev/null | grep -q . || fail 'AMD Vulkan ICD is missing'
find "$payload/share/glvnd/egl_vendor.d" -maxdepth 1 -type f -name '*mesa*.json' -print -quit 2>/dev/null | grep -q . || fail 'Mesa EGL vendor file is missing'
for dri in swrast_dri.so kms_swrast_dri.so; do
  [[ ! -e $payload/lib64/dri/$dri ]] || fail "software DRI driver must not be shipped in the AMD Mesa payload: $dri"
done
for dri in virtio_gpu_dri.so vmwgfx_dri.so virtio_gpu_drv_video.so; do
  [[ ! -e $payload/lib64/dri/$dri ]] || fail "VM GPU driver must not be shipped: $dri"
done
# Keep the AMD payload from pulling in non-AMD hardware drivers, while allowing
# the VM/software drivers that GNOME needs under QEMU, VMware, and VirtualBox.
if find "$payload" \( -iname '*llvmpipe*' -o -iname '*softpipe*' -o -iname '*lavapipe*' -o -iname '*nouveau*' -o -iname '*intel*' \) -print -quit | grep -q .; then
  fail 'payload contains a non-AMD hardware or unsupported software driver component'
fi
grep -Fq '"gallium_drivers":"radeonsi"' "$manifest" || fail 'manifest does not declare the AMD-only Gallium driver'
grep -Fq '"vulkan_drivers":"amd"' "$manifest" || fail 'manifest does not declare AMD-only Vulkan'
grep -Fq '"platforms":"wayland,x11"' "$manifest" || fail 'manifest does not declare Wayland and X11 platforms'
grep -Fq '"glvnd":"enabled"' "$manifest" || fail 'manifest does not declare GLVND EGL'
grep -Fq '"glx":"dri"' "$manifest" || fail 'manifest does not enable GLX'
grep -Fq '"opencl":"rusticl"' "$manifest" || fail 'manifest does not declare Rusticl OpenCL'
grep -Fq '"opencl_drivers":"radeonsi"' "$manifest" || fail 'manifest does not enable OpenCL for radeonsi'
libclc_path=$(sed -nE 's/.*"opencl_libclc_path":"([^"]+)".*/\1/p' "$manifest")
[[ $libclc_path == /usr/lib64/clc* && -d $payload/${libclc_path#/usr/} ]] || fail 'manifest libclc path does not exist in the AMD payload'
printf 'Verified AMD Mesa payload %s from %s.\n' "$(sed -nE 's/.*"version":"([^"]+)".*/\1/p' "$manifest")" "$manifest"
