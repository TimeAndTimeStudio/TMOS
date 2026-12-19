#!/usr/bin/env bash
set -Eeuo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD FFMPEG RPM' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD FFMPEG RPM'
tma_plan_singleton "action-${BASHPID}-build-ffmpeg-rpm" 'TMOS BUILD BUILD FFMPEG RPM'

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
FFMPEG_SOURCE="${TMOS_FFMPEG_PAYLOAD_ROOT:-$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/${TMOS_FFMPEG_TAG:-n9.0}/payload}"
TOP="$TMOS_WORK_ROOT/TMOS/ffmpeg-rpm"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-ffmpeg.rpm"

for tool in ffmpeg ffprobe ffplay; do
    [[ -x "$FFMPEG_SOURCE/usr/bin/$tool" ]] || {
        printf 'build-ffmpeg-rpm: missing %s; run build/build-amd-media-stack.sh first.\n' "$tool" >&2
        exit 1
    }
done
ffmpeg_version=$(sed -nE 's|^FFmpeg: FFmpeg/FFmpeg n([0-9]+([.][0-9]+){1,2}) .*|\1|p' \
    "$FFMPEG_SOURCE/usr/share/tmos/media-stack-versions.txt")
[[ $ffmpeg_version =~ ^[0-9]+([.][0-9]+){1,2}$ ]] || {
    printf 'build-ffmpeg-rpm: invalid FFmpeg version in the payload manifest.\n' >&2
    exit 1
}

builder=$(command -v rpmbuild || true)
builder_options=()
if [[ -z $builder ]]; then
    builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
    [[ -x $builder ]] || {
        printf 'build-ffmpeg-rpm: run build/build-logos-rpm.sh first to prepare rpmbuild.\n' >&2
        exit 1
    }
    export LD_LIBRARY_PATH="$TMOS_TOOLS_ROOT/rpm-tools/usr/lib64:$TMOS_TOOLS_ROOT/rpm-tools/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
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
cat >"$TOP/SPECS/tmos-ffmpeg.spec" <<'SPEC'
Name: tmos-ffmpeg
Version: @FFMPEG_VERSION@
Release: 2%{?dist}
Summary: TMOS project-built FFmpeg with VA-API hardware encoding
License: GPL-3.0-or-later
BuildArch: x86_64
Provides: ffmpeg = %{version}-%{release}
Provides: ffmpeg-free = %{version}-%{release}
Provides: ffmpeg-libs%{?_isa} = %{version}-%{release}
AutoReqProv: yes
%global __os_install_post %{nil}
%global __spec_install_post %{nil}

%description
The TMOS-built FFmpeg tools and shared libraries. RPM records file ownership
and library dependencies while the installer excludes Fedora FFmpeg packages.
This package is rebuilt with the TMOS image and its selected GPU stacks.

%prep
%build
%install
mkdir -p %{buildroot}
cp -a --no-preserve=ownership %{_tmos_ffmpeg_source}/. %{buildroot}/
find %{buildroot}/usr \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' \
    > %{_builddir}/tmos-ffmpeg.files

%files -f %{_builddir}/tmos-ffmpeg.files
SPEC
sed -i "s/@FFMPEG_VERSION@/$ffmpeg_version/" "$TOP/SPECS/tmos-ffmpeg.spec"
if [[ -f "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files" ]]; then
    builder_options+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
fi
"$builder" "${builder_options[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
    --define "_tmos_ffmpeg_source $FFMPEG_SOURCE" -bb "$TOP/SPECS/tmos-ffmpeg.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name "tmos-ffmpeg-${ffmpeg_version}-*.rpm" -print -quit)
[[ -s $rpm_file ]] || { printf 'build-ffmpeg-rpm: rpmbuild did not produce the package.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
provides=$(rpm -qp --provides "$PACKAGE_OUT")
grep -Eq '^libavcodec[.]so[.][0-9]+[(][)][(]64bit[)]$' <<<"$provides" || {
    printf 'build-ffmpeg-rpm: RPM does not provide its libavcodec shared library.\n' >&2
    exit 1
}
files=$(rpm -qlp "$PACKAGE_OUT")
for tool in ffmpeg ffprobe ffplay; do
    grep -Fxq "/usr/bin/$tool" <<<"$files" || {
        printf 'build-ffmpeg-rpm: RPM is missing %s.\n' "$tool" >&2
        exit 1
    }
done
if rpm -qp --requires "$PACKAGE_OUT" | grep -Eq 'ocl-icd|libOpenCL'; then
    printf 'build-ffmpeg-rpm: RPM must not require OpenCL after the AMD-only split.\n' >&2
    exit 1
fi
printf 'Built TMOS FFmpeg %s as %s.\n' "$ffmpeg_version" "$PACKAGE_OUT"
