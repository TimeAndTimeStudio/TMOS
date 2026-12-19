#!/usr/bin/env bash
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD INTEL MEDIA RPM' "$ROOT" "$ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD INTEL MEDIA RPM'
tma_plan_singleton "action-${BASHPID}-intel-media-rpm" 'TMOS BUILD INTEL MEDIA RPM'

[[ $# == 0 ]] || { printf 'Usage: build/build-intel-media-rpm.sh\n' >&2; exit 2; }
payload="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/intel-media/${TMOS_INTEL_MEDIA_TAG:-intel-media-26.2.4}-${TMOS_GMMLIB_TAG:-intel-gmmlib-22.10.0}/libva-${TMOS_LIBVA_VERSION:-2.23.0}/payload"
manifest="$payload/usr/share/tmos/intel-media-build-manifest.json"
[[ -s $manifest ]] || { printf 'Intel media payload manifest is missing: %s\n' "$manifest" >&2; exit 1; }
version=$(node -e 'const m=require(process.argv[1]); console.log(`${m.mediaTag.replace(/^intel-media-/ , "")}.${m.gmmlibTag.replace(/^intel-gmmlib-/ , "")}`)' "$manifest")
[[ -n $version ]] || { printf 'Could not derive Intel media package version.\n' >&2; exit 1; }
[[ -s $payload/usr/lib64/dri/iHD_drv_video.so ]] || { printf 'Intel media payload lacks iHD.\n' >&2; exit 1; }
[[ ! -e $payload/usr/lib64/dri/i965_drv_video.so ]] || { printf 'Intel media payload still contains legacy i965.\n' >&2; exit 1; }
TOP="$TMOS_WORK_ROOT/TMOS/intel-media-rpm"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-media.rpm"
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
cat >"$TOP/SPECS/tmos-intel-media.spec" <<'SPEC'
Name: tmos-intel-media
Version: @VERSION@
Release: 1%{?dist}
Summary: TMOS Intel VA-API driver and GmmLib
License: MIT
BuildArch: x86_64
Requires: libva.so.2()(64bit)
AutoReqProv: yes
%global __os_install_post %{nil}
%global __spec_install_post %{nil}
%description
Intel iHD VA-API driver and GmmLib for the Intel N100 (Alder Lake-N) target.
The legacy i965 driver is not included because older Intel GPUs use the
Server profile, which installs no graphics stack.
%prep
%build
%install
mkdir -p %{buildroot}
cp -a --no-preserve=ownership %{_tmos_intel_media_source}/. %{buildroot}/
find %{buildroot}/usr \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' > %{_builddir}/files
%files -f %{_builddir}/files
SPEC
sed -i "s/@VERSION@/$version/" "$TOP/SPECS/tmos-intel-media.spec"
[[ ! -f $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files ]] || opts+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
"$builder" "${opts[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
  --define "_tmos_intel_media_source $payload" -bb "$TOP/SPECS/tmos-intel-media.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name 'tmos-intel-media-*.rpm' -print -quit)
[[ -s $rpm_file ]] || { printf 'rpmbuild did not produce the Intel media package.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/iHD_drv_video.so" || { printf 'Intel media RPM lacks iHD.\n' >&2; exit 1; }
if rpm -qlp "$PACKAGE_OUT" | grep -Fq "/usr/lib64/dri/i965_drv_video.so"; then
  printf 'Intel media RPM must not ship legacy i965.\n' >&2; exit 1
fi
rpm -qlp "$PACKAGE_OUT" | grep -Eq '/usr/lib64/libigdgmm[.]so' || { printf 'Intel media RPM lacks GmmLib.\n' >&2; exit 1; }
printf 'Built Intel VA-API RPM: %s\n' "$PACKAGE_OUT"
