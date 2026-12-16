#!/usr/bin/env bash
set -euo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
payload=${1:-$ROOT/gpu-amd/mesa}
[[ -s $payload/lib64/libRusticlOpenCL.so ]] || { echo "Rusticl library missing: $payload/lib64/libRusticlOpenCL.so" >&2; exit 2; }
shopt -s nullglob
render_nodes=(/dev/dri/renderD*)
((${#render_nodes[@]} > 0)) || { echo 'No DRM render node is visible; run this test in the active desktop session.' >&2; exit 2; }
command -v pkg-config >/dev/null 2>&1 && pkg-config --exists OpenCL || {
  echo 'OpenCL development files are required (ocl-icd-devel/opencl-headers).' >&2; exit 2;
}

tmp=$(mktemp -d "${TMPDIR:-/tmp}/tmos-rusticl-smoke.XXXXXX")
trap 'rm -rf -- "$tmp"' EXIT
mkdir -p "$tmp/vendors"
printf '%s\n' "$payload/lib64/libRusticlOpenCL.so" >"$tmp/vendors/tmos-rusticl.icd"
cc -O2 -Wall -Wextra -Werror $(pkg-config --cflags OpenCL) \
  "$ROOT/tests/opencl/rusticl-smoke.c" -o "$tmp/rusticl-smoke" \
  $(pkg-config --libs OpenCL)
OCL_ICD_VENDORS="$tmp/vendors" \
RUSTICL_ENABLE=radeonsi \
LD_LIBRARY_PATH="$payload/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
"$tmp/rusticl-smoke"
