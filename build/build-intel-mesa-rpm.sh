#!/usr/bin/env bash
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD INTEL MESA RPM' "$ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD INTEL MESA RPM'
tma_plan_singleton "action-${BASHPID}-intel-mesa-rpm" 'TMOS BUILD INTEL MESA RPM'

payload="$ROOT/gpu-intel/mesa"
manifest="$payload/share/tmos/mesa-build-manifest.json"
[[ -s $manifest ]] || { printf 'Intel Mesa payload manifest is missing.\n' >&2; exit 1; }
version=$(sed -nE 's/.*"version":"([0-9]+(\.[0-9]+){1,2})".*/\1/p' "$manifest")
[[ $version =~ ^[0-9]+(\.[0-9]+){1,2}$ ]] || { printf 'Invalid Intel Mesa version.\n' >&2; exit 1; }
gallium=$(find "$payload/lib64" -maxdepth 1 -type f -name 'libgallium-*.so' -print -quit)
[[ -n $gallium && -s $payload/lib64/libEGL_mesa.so.0 && -s $payload/lib64/gbm/dri_gbm.so ]] || {
  printf 'Intel Mesa payload lacks the direct Gallium EGL/GBM runtime.\n' >&2; exit 1;
}
for loader in "$payload/lib64/libEGL_mesa.so.0" "$payload/lib64/gbm/dri_gbm.so"; do
  LC_ALL=C readelf -d "$loader" | grep -F "Shared library: [${gallium##*/}]" >/dev/null || {
    printf 'Intel Mesa loader does not link to its Gallium runtime: %s\n' "$loader" >&2; exit 1;
  }
done
TOP="$TMOS_WORK_ROOT/TMOS/intel-mesa-rpm"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-mesa.rpm"
builder=$(command -v rpmbuild || true)
opts=()
if [[ -z $builder ]]; then
  builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
  [[ -x $builder ]] || { printf 'Prepare rpmbuild by building the logos RPM first.\n' >&2; exit 1; }
  export LD_LIBRARY_PATH="$TMOS_TOOLS_ROOT/rpm-tools/usr/lib64:$TMOS_TOOLS_ROOT/rpm-tools/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
  opts+=(--define "_rpmconfigdir $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm"
    --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/elf.attr"
    --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/libsymlink.attr"
    --define "__find_provides $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-provides"
    --define "__find_requires $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-requires")
fi
rm -rf "$TOP"
mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,TMP} "$TMOS_TMOS_OUTPUT_ROOT/packages"
cat >"$TOP/SPECS/tmos-intel-mesa.spec" <<'SPEC'
Name: tmos-intel-mesa
Version: @VERSION@
Release: 1%{?dist}
Summary: TMOS Intel Mesa graphics stack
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
Conflicts: tmos-amd-mesa
Conflicts: tmos-vm-mesa
Requires: elfutils-libelf, expat, glibc, libdrm, libffi, libgcc, llvm-libs
Requires: libstdc++, libwayland-client, libwayland-server, libxml2, zlib-ng-compat, libzstd
AutoReqProv: yes
%global __os_install_post %{nil}
%global __spec_install_post %{nil}
%description
TMOS Mesa built for Intel Iris, Crocus, ANV and HasVK GPUs. The mutually exclusive
AMD Mesa package provides the same common system paths.
%prep
%build
%install
mkdir -p %{buildroot}/usr
cp -a --no-preserve=ownership %{_tmos_intel_mesa_source}/. %{buildroot}/usr/
# Mesa ships build-only pkg-config files (dri.pc, gbm.pc). Their
# 'Requires.private: libdrm' line makes find-requires emit a runtime
# requirement on pkgconfig(libdrm), but the offline installer snapshot has no
# libdrm-devel. These .pc files are only used at build time, so strip the
# Requires lines exactly like the AMD Mesa RPM before generating file lists.
for pc in $(find %{buildroot} -type f -name '*.pc' 2>/dev/null); do
    sed -Ei '/^Requires(\.private)?[[:space:]]*:/d' "$pc" || true
done
rm -f %{buildroot}/usr/lib64/dri/virtio_gpu_dri.so \
      %{buildroot}/usr/lib64/dri/vmwgfx_dri.so \
      %{buildroot}/usr/lib64/dri/virtio_gpu_drv_video.so
find %{buildroot}/usr \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' > %{_builddir}/files
%files -f %{_builddir}/files
SPEC
sed -i "s/@VERSION@/$version/" "$TOP/SPECS/tmos-intel-mesa.spec"
[[ ! -f $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files ]] || opts+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
"$builder" "${opts[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
  --define "_tmos_intel_mesa_source $payload" -bb "$TOP/SPECS/tmos-intel-mesa.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name "tmos-intel-mesa-${version}-*.rpm" -print -quit)
[[ -s $rpm_file ]] || { printf 'rpmbuild did not produce the Intel Mesa package.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
rpm -qp --provides "$PACKAGE_OUT" | grep -Fq 'libgbm.so.1()(64bit)' || { printf 'Intel Mesa RPM lacks libgbm provider.\n' >&2; exit 1; }
rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/${gallium##*/}" || { printf 'Intel Mesa RPM lacks its Gallium runtime.\n' >&2; exit 1; }
for dri in swrast_dri.so kms_swrast_dri.so; do
  rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/$dri" || {
    printf 'Intel Mesa RPM is missing software DRI driver %s.\n' "$dri" >&2
    exit 1
  }
done
for dri in virtio_gpu_dri.so vmwgfx_dri.so virtio_gpu_drv_video.so; do
  if rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/$dri"; then
    printf 'Intel Mesa RPM must not ship VM GPU driver %s.\n' "$dri" >&2
    exit 1
  fi
done
if rpm -qp --requires "$PACKAGE_OUT" | grep -q '^pkgconfig('; then
  printf 'Intel Mesa RPM still requires build-only pkgconfig packages; strip .pc Requires lines.\n' >&2
  exit 1
fi
printf 'Built Intel Mesa RPM: %s\n' "$PACKAGE_OUT"
