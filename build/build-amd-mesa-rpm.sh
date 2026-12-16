#!/usr/bin/env bash
set -Eeuo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD AMD MESA RPM' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD AMD MESA RPM'
tma_plan_singleton "action-${BASHPID}-build-amd-mesa-rpm" 'TMOS BUILD BUILD AMD MESA RPM'

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
MESA_SOURCE="$ROOT/gpu-amd/mesa"
TOP="$TMOS_WORK_ROOT/TMOS/amd-mesa-rpm"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-amd-mesa.rpm"

bash "$ROOT/build/verify-amd-mesa-payload.sh" "$MESA_SOURCE"
[[ -s "$MESA_SOURCE/lib64/libgbm.so.1" || -L "$MESA_SOURCE/lib64/libgbm.so.1" ]] || {
    printf 'build-amd-mesa-rpm: project Mesa is missing libgbm.so.1.\n' >&2
    exit 1
}
gallium=$(find "$MESA_SOURCE/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium ]] || { printf 'build-amd-mesa-rpm: project Mesa Gallium library is missing.\n' >&2; exit 1; }
mesa_version=${gallium##*/libgallium-}
mesa_version=${mesa_version%.so}
[[ $mesa_version =~ ^[0-9]+([.][0-9]+){1,2}$ ]] || {
    printf 'build-amd-mesa-rpm: invalid Mesa version in %s.\n' "$gallium" >&2
    exit 1
}

builder=$(command -v rpmbuild || true)
builder_options=()
builder_libs=
if [[ -z $builder ]]; then
    builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
    builder_libs="$TMOS_TOOLS_ROOT/rpm-tools/usr/lib64:$TMOS_TOOLS_ROOT/rpm-tools/lib64"
    [[ -x $builder ]] || {
        printf 'build-amd-mesa-rpm: run build/build-logos-rpm.sh first to prepare rpmbuild.\n' >&2
        exit 1
    }
    export LD_LIBRARY_PATH="$builder_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    builder_options+=(
        --define "_rpmconfigdir $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm"
        --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/elf.attr"
        --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/libsymlink.attr"
        --define "__find_provides $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-provides"
        --define "__find_requires $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-requires"
    )
fi

rm -rf "$TOP"
mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,TMP} "$TMOS_TMOS_OUTPUT_ROOT/packages"
find "$MESA_SOURCE" -mindepth 1 \( -type f -o -type l \) ! -path "$MESA_SOURCE/etc/*" -printf '/usr/%P\n' >"$TOP/SOURCES/tmos-amd-mesa.files"
find "$MESA_SOURCE/etc" -mindepth 1 \( -type f -o -type l \) -printf '/etc/OpenCL/vendors/%f\n' 2>/dev/null >>"$TOP/SOURCES/tmos-amd-mesa.files"
sort -o "$TOP/SOURCES/tmos-amd-mesa.files" "$TOP/SOURCES/tmos-amd-mesa.files"
[[ -s "$TOP/SOURCES/tmos-amd-mesa.files" ]] || {
    printf 'build-amd-mesa-rpm: project Mesa payload is empty.\n' >&2
    exit 1
}

cat >"$TOP/SPECS/tmos-amd-mesa.spec" <<'SPEC'
Name: tmos-amd-mesa
Version: @MESA_VERSION@
Release: 1%{?dist}
Summary: TMOS bundled AMD Mesa graphics and VA-API drivers
License: MIT
BuildArch: x86_64
Provides: mesa-filesystem%{?_isa} = %{version}-%{release}
Provides: mesa-dri-drivers%{?_isa} = %{version}-%{release}
Provides: mesa-libEGL%{?_isa} = %{version}-%{release}
# Satisfies libglvnd-glx's hard requirement without installing Fedora's
# mesa-libGL (which would drag in mesa-dri-drivers). The GLX vendor
# library is built into this package by -Dglx=dri.
Provides: mesa-libGL%{?_isa} = %{version}-%{release}
Provides: mesa-libgbm%{?_isa} = %{version}-%{release}
Provides: mesa-vulkan-drivers%{?_isa} = %{version}-%{release}
Provides: libgbm.so.1()(64bit)
Conflicts: tmos-intel-mesa
Conflicts: tmos-vm-mesa
AutoReqProv: yes
Requires: elfutils-libelf
Requires: expat
Requires: glibc
Requires: libdrm
Requires: libffi
Requires: libgcc
Requires: llvm-libs
Requires: libstdc++
Requires: libwayland-client
Requires: libxml2
Requires: libwayland-server
Requires: ncurses-libs
Requires: spirv-tools-libs
# The Rusticl OpenCL backend (libRusticlOpenCL.so) and Gallium link against
# libclang-cpp.so.N and libLLVMSPIRVLib.so.N at runtime. These are separate
# Fedora packages (clang-libs, spirv-llvm-translator) that AutoReqProv would
# otherwise flag as unsatisfiable "nothing provides libclang-cpp.so.N()" /
# "libLLVMSPIRVLib.so.N()". Require them by package so the SONAME capabilities
# always resolve against the embedded snapshot.
Requires: clang-libs
Requires: spirv-llvm-translator
Requires: xz-libs
Requires: zlib-ng-compat
Requires: ocl-icd
Requires: libzstd
%global __os_install_post %{nil}
%global __spec_install_post %{nil}

%description
The TMOS-bundled AMD-only Mesa stack. This package records the project-built
Mesa libraries and drivers in the RPM database so Fedora desktop dependencies
can resolve without installing Fedora Mesa packages from DNF.

%prep
%build
%install
mkdir -p %{buildroot}/usr
find %{_tmos_mesa_source} -mindepth 1 -maxdepth 1 ! -name etc -exec cp -a --no-preserve=ownership {} %{buildroot}/usr/ \;
if [ -d %{_tmos_mesa_source}/etc ]; then
    mkdir -p %{buildroot}/etc/OpenCL/vendors
    cp -a --no-preserve=ownership %{_tmos_mesa_source}/etc/OpenCL/vendors/. %{buildroot}/etc/OpenCL/vendors/
fi
# Mesa ships pkg-config files (dri.pc, gbm.pc) whose build-only
# 'Requires.private: libdrm' hints make find-requires emit a bogus runtime
# dependency on libdrm-devel (pkgconfig(libdrm) >= X). These .pc files are only
# consumed at build time by downstream pkg-config; the target never compiles
# against them. Strip the build-only Requires lines from the shipped .pc files
# so the RPM carries only real runtime dependencies and no false libdrm-devel
# requirement that the embedded snapshot does not provide.
for pc in $(find %{buildroot} -type f -name '*.pc' 2>/dev/null); do
    sed -Ei '/^Requires(\.private)?[[:space:]]*:/d' "$pc" || true
done
# TMOS does not support VM GPUs.
rm -f %{buildroot}/usr/lib64/dri/virtio_gpu_dri.so \
      %{buildroot}/usr/lib64/dri/vmwgfx_dri.so \
      %{buildroot}/usr/lib64/dri/virtio_gpu_drv_video.so
find %{buildroot} \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' \
    > %{_builddir}/tmos-amd-mesa.files

%files -f %{_builddir}/tmos-amd-mesa.files
SPEC
sed -i "s/@MESA_VERSION@/$mesa_version/" "$TOP/SPECS/tmos-amd-mesa.spec"

if [[ -f "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files" ]]; then
    builder_options+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
fi
"$builder" "${builder_options[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
    --define "_tmos_mesa_source $MESA_SOURCE" \
    -bb "$TOP/SPECS/tmos-amd-mesa.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name "tmos-amd-mesa-${mesa_version}-*.rpm" -print -quit)
[[ -s $rpm_file ]] || { printf 'build-amd-mesa-rpm: rpmbuild did not produce the AMD Mesa package.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
rpm -qp --provides "$PACKAGE_OUT" | grep -Fq 'libgbm.so.1()(64bit)' || {
    printf 'build-amd-mesa-rpm: RPM does not provide libgbm.so.1()(64bit).\n' >&2
    exit 1
}
if rpm -qp --requires "$PACKAGE_OUT" | grep -q '^pkgconfig('; then
    printf 'build-amd-mesa-rpm: RPM still requires build-only pkgconfig packages; strip .pc Requires lines.\n' >&2
    exit 1
fi
rpm -qlp "$PACKAGE_OUT" | grep -Fq '/usr/lib64/dri/radeonsi_drv_video.so' || {
    printf 'build-amd-mesa-rpm: RPM is missing the AMD VA-API driver.\n' >&2
    exit 1
}
for dri in swrast_dri.so kms_swrast_dri.so; do
    if rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/$dri"; then
        printf 'build-amd-mesa-rpm: RPM must not ship software DRI driver %s.\n' "$dri" >&2
        exit 1
    fi
done
for dri in virtio_gpu_dri.so vmwgfx_dri.so virtio_gpu_drv_video.so; do
    if rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/$dri"; then
        printf 'build-amd-mesa-rpm: RPM must not ship VM GPU driver %s.\n' "$dri" >&2
        exit 1
    fi
done
printf 'Built TMOS AMD Mesa %s as %s.\n' "$mesa_version" "$PACKAGE_OUT"
