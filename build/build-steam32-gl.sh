#!/bin/bash
# Build the Steam-only 32-bit OpenGL bundle.
#
# Steam's client is 32-bit and needs libGL/libGLX_mesa, but TMOS intentionally
# replaces the system Mesa with the x86_64-only tmesa stack. Installing Fedora's
# i686 Mesa system-wide would conflict with tmesa's arch-independent files
# (share/drirc.d) and drag the whole 32-bit stack into dnf. Instead this script
# repacks only the libraries Steam needs into a self-contained bundle that the
# Steam launcher wrapper puts on LD_LIBRARY_PATH; nothing else on the system
# sees it.
#
# Drivers are pruned to the hardware TMOS supports: radeonsi (AMD RX 6600)
# and iris (Intel N100 / Alder Lake-N). Older Intel GPUs such as the i5 3rd
# gen use the Server profile, which installs no graphics stack. Fedora's Mesa
# ships one libgallium megadriver; only the per-driver symlinks can be pruned.
#
# Usage: build-steam32-gl.sh RPM-DIR OUTPUT-DIR
set -euo pipefail

rpm_dir=${1:-}
output_dir=${2:-}
[[ -n $rpm_dir && -n $output_dir ]] || {
    echo 'usage: build-steam32-gl.sh RPM-DIR OUTPUT-DIR' >&2
    exit 2
}
[[ -d $rpm_dir ]] || {
    echo "build-steam32-gl: $rpm_dir is not a directory." >&2
    exit 1
}
for tool in rpm rpm2cpio cpio tar sha256sum find cp; do
    command -v "$tool" >/dev/null || {
        echo "build-steam32-gl: $tool is required." >&2
        exit 1
    }
done

tmp_parent="${TMOS_DATA_ROOT:?}/work/TMOS/tmp"
mkdir -p "$tmp_parent"
work=$(mktemp -d "$tmp_parent/tmos-steam32-gl.XXXXXX")
trap 'rm -rf "$work"' EXIT
root=$work/root
bundle=$work/bundle/steam32-gl
mkdir -p "$root" "$bundle/lib/dri" "$bundle/lib/gbm" \
    "$bundle/share/glvnd/egl_vendor.d" "$bundle/share/tmos"

# Exact source packages (i686) that provide the 32-bit GL stack.
patterns=(
    'libglvnd-1.*.i686.rpm'
    'libglvnd-glx-[0-9]*.i686.rpm'
    'libglvnd-egl-[0-9]*.i686.rpm'
    'mesa-libGL-[0-9]*.i686.rpm'
    'mesa-libEGL-[0-9]*.i686.rpm'
    'mesa-libgbm-[0-9]*.i686.rpm'
    'mesa-dri-drivers-[0-9]*.i686.rpm'
    'llvm-libs-[0-9]*.i686.rpm'
    'elfutils-libelf-[0-9]*.i686.rpm'
    'libxml2-[0-9]*.i686.rpm'
    'libstdc++-[0-9]*.i686.rpm'
    'libwayland-client-[0-9]*.i686.rpm'
    'libxcb-1.*.i686.rpm'
    'libxshmfence-[0-9]*.i686.rpm'
    'lm_sensors-libs-[0-9]*.i686.rpm'
    'libedit-[0-9]*.i686.rpm'
    'spirv-tools-libs-[0-9]*.i686.rpm'
    'libzstd-[0-9]*.i686.rpm'
    'libgcc-[0-9]*.i686.rpm'
    'libX11-[0-9]*.i686.rpm'
    'libX11-xcb-[0-9]*.i686.rpm'
    'libXext-[0-9]*.i686.rpm'
    'libXfixes-[0-9]*.i686.rpm'
    'libXau-[0-9]*.i686.rpm'
    'libXxf86vm-[0-9]*.i686.rpm'
    'expat-[0-9]*.i686.rpm'
    'libffi-[0-9]*.i686.rpm'
    'zlib-ng-compat-[0-9]*.i686.rpm'
    'ncurses-libs-[0-9]*.i686.rpm'
    'xz-libs-[0-9]*.i686.rpm'
)
shopt -s nullglob
source_rpms=()
for pattern in "${patterns[@]}"; do
    matches=("$rpm_dir"/$pattern)
    ((${#matches[@]} == 1)) || {
        printf 'build-steam32-gl: expected one %s in %s, found %s.\n' \
            "$pattern" "$rpm_dir" "${#matches[@]}" >&2
        exit 1
    }
    source_rpms+=("${matches[0]}")
    rpm2cpio "${matches[0]}" | { (cd "$root" && cpio -id --quiet); cat >/dev/null; }
done
shopt -u nullglob

copy_libs() {
    local missing=0
    for pattern in "$@"; do
        shopt -s nullglob
        matches=("$root"/usr/lib/$pattern "$root"/lib/$pattern)
        shopt -u nullglob
        ((${#matches[@]} > 0)) || {
            printf 'build-steam32-gl: no files matching usr/lib/%s or lib/%s.\n' "$pattern" "$pattern" >&2
            missing=1
            continue
        }
        cp -a "${matches[@]}" "$bundle/lib/"
    done
    ((missing == 0))
}

# GLX/EGL dispatch (libglvnd), Mesa vendor libraries, Gallium runtime + LLVM,
# and the 32-bit X11/compression/C++ support libraries they link against.
copy_libs 'libGL.so.1*' 'libGLX.so.0*' 'libGLdispatch.so.0*' \
    'libEGL.so.1*' 'libGLX_mesa.so.0*' 'libEGL_mesa.so.0*' 'libgbm.so.1*' \
    'libgallium-*.so' 'libLLVM.so.23.1*' 'libelf.so.1*' 'libelf-*.so*' \
    'libxml2.so.16*' 'libstdc++.so.6*' 'libwayland-client.so.0*' \
    'libxcb.so.1*' 'libxcb-*.so.*' 'libxshmfence.so.1*' 'libsensors.so.4*' \
    'libedit.so.0*' 'libSPIRV-Tools.so*' 'libzstd.so.1*' \
    'libgcc_s.so.1*' 'libX11.so.6*' 'libX11-xcb.so.1*' 'libXext.so.6*' \
    'libXfixes.so.3*' 'libXau.so.6*' 'libXxf86vm.so.1*' 'libexpat.so.1*' 'libffi.so.8*' \
    'libz.so.1*' 'libncursesw.so.6*' 'libtinfo.so.6*' 'liblzma.so.5*' || {
    echo 'build-steam32-gl: a required 32-bit GL library is missing.' >&2
    exit 1
}

# Mesa's DRI/GBM loader plus the two supported driver aliases.
cp -a "$root/usr/lib/dri/libdril_dri.so" "$bundle/lib/dri/"
cp -a "$root/usr/lib/gbm/dri_gbm.so" "$bundle/lib/gbm/"
for driver in radeonsi iris; do
    [[ -L $root/usr/lib/dri/${driver}_dri.so ]] || {
        printf 'build-steam32-gl: Mesa does not provide %s_dri.so.\n' "$driver" >&2
        exit 1
    }
    cp -a "$root/usr/lib/dri/${driver}_dri.so" "$bundle/lib/dri/"
done

# glvnd EGL vendor manifest pointing at the bundled Mesa EGL library.
cat >"$bundle/share/glvnd/egl_vendor.d/50_mesa_tmos32.json" <<'JSON'
{
    "file_format_version": "1.0.0",
    "ICD": {
        "library_path": "libEGL_mesa.so.0"
    }
}
JSON

# Reproducible manifest with the exact Fedora NEVRAs and payload digests.
{
    printf '{\n  "bundle": "steam32-gl",\n  "drivers": ["radeonsi", "iris"],\n'
    printf '  "packages": [\n'
    first=1
    for source_rpm in "${source_rpms[@]}"; do
        nevra=$(rpm -qp --qf '%{NEVRA}' "$source_rpm")
        digest=$(sha256sum "$source_rpm")
        digest=${digest%% *}
        ((first)) || printf ',\n'
        first=0
        printf '    {"nevra": "%s", "sha256": "%s"}' "$nevra" "$digest"
    done
    printf '\n  ],\n  "files": [\n'
    first=1
    while IFS= read -r file; do
        ((first)) || printf ',\n'
        first=0
        printf '    "%s"' "$file"
    done < <(cd "$bundle" && find . -mindepth 1 \( -type f -o -type l \) | LC_ALL=C sort | sed 's#^[.]/##')
    printf '\n  ]\n}\n'
} >"$bundle/share/tmos/steam32-gl-manifest.json"

# The bundle must never carry VM/software drivers: they are pruned by design.
if find "$bundle/lib/dri" \( -name 'llvmpipe_dri.so' -o -name 'swrast_dri.so' \
        -o -name 'vmwgfx_dri.so' -o -name 'virtio_gpu_dri.so' \) -print -quit | grep -q .; then
    echo 'build-steam32-gl: a pruned VM/software driver leaked into the bundle.' >&2
    exit 1
fi

mkdir -p "$output_dir"
# Record only the GL/Mesa/LLVM i686 RPMs that must be dropped from the offline
# snapshot (so they never conflict with x86_64 tmesa). Keep base runtime i686
# RPMs like libgcc/libXau in the repo so dnf dependency resolution stays intact.
for source_rpm in "${source_rpms[@]}"; do
    base=$(basename "$source_rpm")
    case "$base" in
        libgcc-*.i686.rpm|libXau-*.i686.rpm) continue ;;
    esac
    printf '%s\n' "$base"
done >"$output_dir/steam32-gl.source-rpms"
tar -C "$work/bundle" -czf "$output_dir/steam32-gl.tar.gz" steam32-gl
(cd "$output_dir" && sha256sum steam32-gl.tar.gz >steam32-gl.tar.gz.sha256)
printf 'build-steam32-gl: wrote %s (%s bytes) with drivers %s\n' \
    "$output_dir/steam32-gl.tar.gz" \
    "$(stat -c %s "$output_dir/steam32-gl.tar.gz")" 'radeonsi,iris'
