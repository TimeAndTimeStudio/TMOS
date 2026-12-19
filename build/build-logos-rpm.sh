#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD LOGOS RPM' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD LOGOS RPM'
tma_plan_singleton "action-${BASHPID}-build-logos-rpm" 'TMOS BUILD BUILD LOGOS RPM'
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
ART="$TMOS_WORK_ROOT/TMOS/branding-root/usr/share/tmos/branding"
node "$ROOT/build/prune-branding.cjs"
TOP="$TMOS_WORK_ROOT/TMOS/logos-rpm"
builder=$(command -v rpmbuild || true)
if [[ -z $builder ]]; then
    builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
    private_libs="$TMOS_TOOLS_ROOT/rpm-tools/usr/lib64:$TMOS_TOOLS_ROOT/rpm-tools/lib64"
    if ! LD_LIBRARY_PATH="$private_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$builder" --version >/dev/null 2>&1; then
        mkdir -p "$TMOS_TOOLS_ROOT/rpm-tools/downloads"
        dnf5 download --resolve --repo=fedora --repo=updates \
            --destdir="$TMOS_TOOLS_ROOT/rpm-tools/downloads" rpm-build
        for package in "$TMOS_TOOLS_ROOT/rpm-tools/downloads/"*.rpm; do
            rpmkeys --checksig "$package"
            rpm2cpio "$package" | cpio -idm --quiet -D "$TMOS_TOOLS_ROOT/rpm-tools"
        done
    fi
    export LD_LIBRARY_PATH="$private_libs${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
fi
[[ -s "$ART/usr/share/pixmaps/tmos-logo.svg" ]] || {
    echo 'TMOS artwork is missing; run build/build-live-root.sh first.' >&2
    exit 1
}
mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,TMP}
tar -C "$ART" -czf "$TOP/SOURCES/tmos-logos.tar.gz" usr
cat >"$TOP/SPECS/tmos-logos.spec" <<'SPEC'
Name: tmos-logos
Version: @DISTRO_VERSION@
Release: 3
Summary: TMOS distribution artwork
License: GPL-3.0-or-later
BuildArch: noarch
Source0: tmos-logos.tar.gz
Provides: system-logos = %{version}-%{release}
Provides: gnome-logos = %{version}-%{release}
Provides: redhat-logos = %{version}-%{release}
Conflicts: fedora-logos
Obsoletes: fedora-logos
AutoReqProv: no
%global __os_install_post %{nil}
%global __spec_install_post %{nil}

%description
TMOS artwork providing the system-logos dependency used by Plymouth.
Compatibility artwork paths contain TMOS logos.

%prep
%build
%install
mkdir -p %{buildroot}
tar -xzf %{SOURCE0} -C %{buildroot}
find %{buildroot}/usr -type f -o -type l | sed 's|^%{buildroot}||' > %{_builddir}/tmos-logos.files

%files -f %{_builddir}/tmos-logos.files
SPEC
sed -i "s/@DISTRO_VERSION@/$DISTRO_VERSION/g" "$TOP/SPECS/tmos-logos.spec"
builder_options=()
if [[ -f "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files" ]]; then
    builder_options+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
fi
"$builder" "${builder_options[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" -bb "$TOP/SPECS/tmos-logos.spec"
install -D -m 0644 "$TOP/RPMS/noarch/tmos-logos-$DISTRO_VERSION-2.noarch.rpm" "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-logos.rpm"
echo "Built $TMOS_TMOS_OUTPUT_ROOT/packages/tmos-logos.rpm (Provides: system-logos)."
