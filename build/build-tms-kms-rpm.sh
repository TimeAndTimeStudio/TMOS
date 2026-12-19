#!/usr/bin/env bash
set -Eeuo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD TMS KMS RPM' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD TMS KMS RPM'
tma_plan_singleton "action-${BASHPID}-build-tms-kms-rpm" 'TMOS BUILD BUILD TMS KMS RPM'

ROOT="$TMOS_REPO_ROOT"
TOP="$TMOS_WORK_ROOT/TMOS/tms-kms-rpm"
PAYLOAD="$TOP/payload"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-tms-kms.rpm"

command -v cc >/dev/null || { printf 'build-tms-kms-rpm: cc is required.\n' >&2; exit 1; }
command -v pkg-config >/dev/null || { printf 'build-tms-kms-rpm: pkg-config is required.\n' >&2; exit 1; }
pkg-config --exists gio-unix-2.0 libdrm || {
    printf 'build-tms-kms-rpm: install glib2-devel and libdrm-devel on the build host.\n' >&2
    exit 1
}

rm -rf -- "$TOP"
mkdir -p "$PAYLOAD/usr/libexec/tmos" "$PAYLOAD/usr/lib/systemd/system" \
    "$PAYLOAD/usr/share/polkit-1/actions" \
    "$PAYLOAD/etc/systemd/system/multi-user.target.wants" \
    "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,TMP} "$(dirname -- "$PACKAGE_OUT")"
cc -std=c17 -O2 -Wall -Wextra -Werror "$ROOT/App/TMS/src/kms/tms-kms-broker.c" \
    -o "$PAYLOAD/usr/libexec/tmos/tms-kms-broker" \
    $(pkg-config --cflags --libs gio-unix-2.0 libdrm) -pthread
install -m 0644 "$ROOT/runtime/config/tms-kms/tms-kms-broker.service" \
    "$PAYLOAD/usr/lib/systemd/system/tms-kms-broker.service"
install -m 0644 "$ROOT/runtime/config/tms-kms/com.tmos.tms.capture-screen.policy" \
    "$PAYLOAD/usr/share/polkit-1/actions/com.tmos.tms.capture-screen.policy"
grep -Eq '^CapabilityBoundingSet=.*(^|[[:space:]])CAP_SYS_ADMIN([[:space:]]|$)' \
    "$PAYLOAD/usr/lib/systemd/system/tms-kms-broker.service" || {
    printf 'build-tms-kms-rpm: broker unit must grant CAP_SYS_ADMIN for DRM GETFB2 exports.\n' >&2
    exit 1
}
grep -Fq 'NoNewPrivileges=yes' "$PAYLOAD/usr/lib/systemd/system/tms-kms-broker.service" || {
    printf 'build-tms-kms-rpm: broker unit must retain NoNewPrivileges hardening.\n' >&2
    exit 1
}
grep -Fq 'DeviceAllow=char-drm rw' "$PAYLOAD/usr/lib/systemd/system/tms-kms-broker.service" || {
    printf 'build-tms-kms-rpm: broker unit must allow DRM character devices via char-drm.\n' >&2
    exit 1
}
ln -s /usr/lib/systemd/system/tms-kms-broker.service \
    "$PAYLOAD/etc/systemd/system/multi-user.target.wants/tms-kms-broker.service"

cat >"$TOP/SPECS/tmos-tms-kms.spec" <<'SPEC'
Name: tmos-tms-kms
Version: 1.0.0
Release: 16%{?dist}
Summary: TMOS TMS DRM/KMS screen capture broker
License: MIT
BuildArch: x86_64
AutoReqProv: yes
Requires: glib2
Requires: libdrm
Requires: polkit
Requires: systemd
%global __os_install_post %{nil}
%global __spec_install_post %{nil}

%description
Root-owned, Polkit-authorized DRM/KMS broker for TMS. It exports active AMD
display planes as DMA-BUF file descriptors and never accepts commands or paths.

%prep
%build
%install
mkdir -p %{buildroot}
cp -a --no-preserve=ownership %{_tmos_kms_source}/. %{buildroot}/
find %{buildroot} \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' \
    > %{_builddir}/tmos-tms-kms.files

%files -f %{_builddir}/tmos-tms-kms.files
SPEC

builder=$(command -v rpmbuild || true)
builder_options=()
if [[ -z $builder ]]; then
    builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
    [[ -x $builder ]] || { printf 'build-tms-kms-rpm: rpmbuild is unavailable.\n' >&2; exit 1; }
    export LD_LIBRARY_PATH="$TMOS_TOOLS_ROOT/rpm-tools/usr/lib64:$TMOS_TOOLS_ROOT/rpm-tools/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    builder_options+=(
        --define "_rpmconfigdir $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm"
        --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/elf.attr"
        --load "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/fileattrs/libsymlink.attr"
        --define "__find_provides $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-provides"
        --define "__find_requires $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/find-requires"
    )
fi
"$builder" "${builder_options[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
    --define "_tmos_kms_source $PAYLOAD" -bb "$TOP/SPECS/tmos-tms-kms.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name 'tmos-tms-kms-1.0.0-*.rpm' -print -quit)
[[ -s $rpm_file ]] || { printf 'build-tms-kms-rpm: rpmbuild did not produce tmos-tms-kms.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
files=$(rpm -qlp "$PACKAGE_OUT")
grep -Fxq /usr/libexec/tmos/tms-kms-broker <<<"$files"
grep -Fxq /usr/lib/systemd/system/tms-kms-broker.service <<<"$files"
grep -Fxq /usr/share/polkit-1/actions/com.tmos.tms.capture-screen.policy <<<"$files"
printf 'Built TMOS KMS broker package: %s\n' "$PACKAGE_OUT"
