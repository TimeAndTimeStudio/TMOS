#!/usr/bin/env bash
set -euo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
payload=${1:-$ROOT/gpu-vm/mesa}
manifest="$payload/share/tmos/mesa-build-manifest.json"
fail() { printf 'verify-vm-mesa: %s\n' "$*" >&2; exit 1; }
[[ -s $manifest ]] || fail "missing build manifest: $manifest"
[[ -s $payload/lib64/libgbm.so.1 && -s $payload/lib64/libEGL_mesa.so.0 ]] || fail 'GBM or Mesa EGL vendor runtime is missing'
[[ -s $payload/lib64/libGLX_mesa.so.0 ]] || fail 'GLX vendor runtime (OpenGL) is missing'
gallium=$(find "$payload/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium ]] || fail 'Gallium runtime is missing'
for dri in swrast_dri.so kms_swrast_dri.so; do
  [[ -e $payload/lib64/dri/$dri ]] || fail "software DRI driver is missing: $dri"
done
for dri in radeonsi_dri.so iris_dri.so radeonsi_drv_video.so; do
  [[ ! -e $payload/lib64/dri/$dri ]] || fail "real-GPU driver must not be shipped in the VM Mesa payload: $dri"
done
for loader in "$payload/lib64/libEGL_mesa.so.0" "$payload/lib64/gbm/dri_gbm.so"; do
  LC_ALL=C readelf -d "$loader" | grep -F "Shared library: [${gallium##*/}]" >/dev/null ||
    fail "loader does not link to the packaged Gallium runtime: $loader"
done
find "$payload/share/glvnd/egl_vendor.d" -maxdepth 1 -type f -name '*mesa*.json' -print -quit 2>/dev/null | grep -q . ||
  fail 'Mesa EGL vendor file is missing'
[[ -s $(find "$payload/lib64" -maxdepth 1 -type f -name 'libvulkan_lvp.so*' -print -quit) ]] ||
  fail 'software Vulkan (lavapipe) runtime is missing'
find "$payload/share/vulkan/icd.d" -maxdepth 1 -type f -name 'lvp_icd*.json' -print -quit 2>/dev/null | grep -q . ||
  fail 'lavapipe Vulkan ICD is missing'
grep -Fq '"gallium":"llvmpipe"' "$manifest" || fail 'manifest does not declare llvmpipe'
grep -Fq '"vulkan":"swrast"' "$manifest" || fail 'manifest does not declare software Vulkan (lavapipe)'
grep -Fq '"platforms":"wayland,x11"' "$manifest" || fail 'manifest does not declare Wayland and X11 platforms'
grep -Fq '"glvnd":"enabled"' "$manifest" || fail 'manifest does not declare GLVND EGL'
grep -Fq '"glx":"dri"' "$manifest" || fail 'manifest does not enable GLX'
printf 'Verified VM Mesa payload %s from %s.\n' "$(sed -nE 's/.*"version":"([^"]+)".*/\1/p' "$manifest")" "$manifest"