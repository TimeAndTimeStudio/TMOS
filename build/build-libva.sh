#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/App/TMB/scripts/tma_ui.sh"
: "${TMOS_CLI_SUDO_POLICY:=none}"
export TMOS_CLI_SUDO_POLICY
tma_ui_bootstrap 'TMOS BUILD BUILD LIBVA DRM' "$ROOT" "$TMOS_LOG_ROOT/TMOS/libva-build/output.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD LIBVA DRM'
tma_plan_singleton "action-${BASHPID}-build-libva" 'TMOS BUILD BUILD LIBVA DRM'

LIBVA_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
LIBVA_SETUP=libva-setup
LIBVA_BUILD=libva-build
LIBVA_INSTALL=libva-install
if [[ -n $LIBVA_STAGE ]]; then
    tma_progress_phase "$LIBVA_STAGE" "$LIBVA_SETUP" 'Configure DRM libva' 3
    tma_progress_phase "$LIBVA_STAGE" "$LIBVA_BUILD" 'Compile DRM libva' 95
    tma_progress_phase "$LIBVA_STAGE" "$LIBVA_INSTALL" 'Install DRM libva to staging' 2
fi
libva_done() {
    [[ -z $LIBVA_STAGE ]] || tma_progress_update "$LIBVA_STAGE" "$1" 1 1 tasks counter
}

if (($#)); then
    printf 'Usage: build/build-libva.sh\n' >&2
    exit 2
fi

VERSION=${TMOS_LIBVA_VERSION:-2.23.0}
[[ $VERSION =~ ^[0-9]+[.][0-9]+[.][0-9]+$ ]] || {
    printf 'build-libva: invalid libva version: %s\n' "$VERSION" >&2
    exit 2
}
TAG="$VERSION"
SOURCE_ROOT="$TMOS_CACHE_ROOT/libva"
SOURCE="$SOURCE_ROOT/fedora-${TMOS_FEDORA_RELEASE:-44}/$TAG"
WORK="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/libva/$TAG"
BUILD="$WORK/build"
STAGE="$WORK/stage"
PAYLOAD="$WORK/payload"
SDK="$TMOS_DATA_ROOT/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/libva/$VERSION"
PACKAGE_OUT="$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-libva.rpm"
mkdir -p "$SOURCE_ROOT" "$WORK" "$(dirname -- "$PACKAGE_OUT")"

for tool in git meson ninja rpm pkg-config; do
    command -v "$tool" >/dev/null 2>&1 || {
        printf 'build-libva: required build tool is missing: %s\n' "$tool" >&2
        exit 1
    }
done
pkg-config --exists libdrm || {
    printf 'build-libva: libdrm development files are missing.\n' >&2
    exit 1
}

if [[ ! -d $SOURCE/.git ]]; then
    mkdir -p "$(dirname -- "$SOURCE")"
    temporary_source="$(dirname -- "$SOURCE")/.${TAG}.clone-${BASHPID}"
    rm -rf -- "$temporary_source"
    git -c http.version=HTTP/1.1 clone --depth 1 --branch "$TAG" \
        https://github.com/intel/libva.git "$temporary_source"
    mv -- "$temporary_source" "$SOURCE"
fi
[[ $(git -C "$SOURCE" describe --tags --exact-match HEAD 2>/dev/null || true) == "$TAG" ]] || {
    printf 'build-libva: cached source does not match stable tag %s.\n' "$TAG" >&2; exit 1;
}
COMMIT=$(git -C "$SOURCE" rev-parse HEAD)
if [[ -n ${TMOS_LIBVA_COMMIT:-} && $COMMIT != "$TMOS_LIBVA_COMMIT" ]]; then
    printf 'build-libva: source commit differs from the build selection manifest.\n' >&2; exit 1
fi
grep -Eq "version[[:space:]]*:[[:space:]]*'$VERSION'" "$SOURCE/meson.build" || {
    printf 'build-libva: source checkout does not match expected version %s.\n' "$VERSION" >&2
    exit 1
}

build_flags=(--prefix=/usr --libdir=lib64 --buildtype=release --wrap-mode=nodownload
    -Ddisable_drm=false -Dwith_x11=no -Dwith_glx=no -Dwith_wayland=no -Dwith_win32=no
    -Denable_docs=false)
fingerprint_file="$WORK/configuration.txt"
{
    printf 'version=%s\ncommit=%s\n' "$VERSION" "$COMMIT"
    printf 'flags='; printf '%q ' "${build_flags[@]}"; printf '\n'
    cc --version | head -n 1
    meson --version
    ninja --version
    pkg-config --modversion libdrm
} >"$fingerprint_file.new"
fingerprint=$(sha256sum "$fingerprint_file.new" | cut -d' ' -f1)

rm -rf -- "$BUILD" "$STAGE" "$PAYLOAD"
tma_tool_progress "$LIBVA_SETUP" 'Configure DRM libva' none items \
    meson setup "$BUILD" "$SOURCE" "${build_flags[@]}"
libva_done "$LIBVA_SETUP"
tma_tool_progress "$LIBVA_BUILD" 'Compile DRM libva' ninja items \
    ninja -C "$BUILD" -j"$(nproc)"
tma_tool_progress "$LIBVA_INSTALL" 'Install DRM libva to staging' none items \
    env DESTDIR="$STAGE" meson install -C "$BUILD"
libva_done "$LIBVA_INSTALL"

mkdir -p "$PAYLOAD/usr/share/tmos"
mkdir -p "$PAYLOAD/usr/lib64"
for library in libva.so.2 libva-drm.so.2; do
    found=0
    while IFS= read -r -d '' item; do
        cp -a -- "$item" "$PAYLOAD/usr/lib64/${item##*/}"
        found=1
    done < <(find "$STAGE/usr/lib64" -maxdepth 1 \( -type f -o -type l \) \
        -name "$library*" -print0)
    ((found == 1)) || {
        printf 'build-libva: build did not produce required DRM runtime %s.\n' "$library" >&2
        exit 1
    }
done
if find "$PAYLOAD" -type f -o -type l | grep -Eq 'libva-(x11|glx|wayland)'; then
    printf 'build-libva: DRM-only payload unexpectedly contains an X11/GLX/Wayland library.\n' >&2
    exit 1
fi
readelf --version-info "$PAYLOAD/usr/lib64/libva.so.2" | grep -Fq 'VA_API_0.33.0' || {
    printf 'build-libva: output does not export the VA-API ABI required by TMOS FFmpeg.\n' >&2
    exit 1
}
printf '{"version":"%s","tag":"%s","commit":"%s","drm":true,"x11":false,"glx":false,"wayland":false,"fingerprint":"%s"}\n' \
    "$VERSION" "$TAG" "$COMMIT" "$fingerprint" >"$PAYLOAD/usr/share/tmos/libva-build-manifest.json"

# Keep the exact headers, pkg-config file and libraries used for the runtime
# RPM in the private build SDK. FFmpeg links against this copy, never Fedora's
# libva-devel package.
rm -rf -- "$SDK"
mkdir -p "$SDK/usr/include" "$SDK/usr/lib64/pkgconfig" "$SDK/usr/share/tmos"
cp -a -- "$STAGE/usr/include/va" "$SDK/usr/include/va"
cp -a -- "$STAGE/usr/lib64/libva.so"* "$SDK/usr/lib64/"
# FFmpeg enables its DRM display backend only when pkg-config finds
# libva-drm (check_pkg_config vaapi_drm "libva-drm" ... vaGetDisplayDRM).
# Without libva-drm the build succeeds but every -vaapi_device render node
# fails with "No VA display found", which makes TMS and TMV refuse to start.
cp -a -- "$STAGE/usr/lib64/libva-drm.so"* "$SDK/usr/lib64/"
for pc_file in libva.pc libva-drm.pc; do
    cp -a -- "$STAGE/usr/lib64/pkgconfig/$pc_file" "$SDK/usr/lib64/pkgconfig/$pc_file"
    sed -i "s|^prefix=/usr$|prefix=$SDK/usr|" "$SDK/usr/lib64/pkgconfig/$pc_file"
done
cp -- "$PAYLOAD/usr/share/tmos/libva-build-manifest.json" "$SDK/usr/share/tmos/"
PKG_CONFIG_PATH="$SDK/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}" \
    pkg-config --exists libva libva-drm || {
    printf 'build-libva: SDK does not expose libva and libva-drm pkg-config metadata.\n' >&2
    exit 1
}
PKG_CONFIG_PATH="$SDK/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}" \
    pkg-config --cflags --libs libva | grep -Fq -- "$SDK/usr"
PKG_CONFIG_PATH="$SDK/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}" \
    pkg-config --cflags --libs libva-drm | grep -Fq -- "$SDK/usr"

builder=$(command -v rpmbuild || true)
builder_options=()
if [[ -z $builder ]]; then
    builder="$TMOS_TOOLS_ROOT/rpm-tools/usr/bin/rpmbuild"
    [[ -x $builder ]] || {
        printf 'build-libva: rpmbuild not found; build the logo RPM first to prepare it.\n' >&2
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
TOP="$WORK/rpm"
rm -rf -- "$TOP"
mkdir -p "$TOP"/{BUILD,RPMS,SOURCES,SPECS,SRPMS,TMP}
cat >"$TOP/SPECS/tmos-libva.spec" <<'SPEC'
Name: tmos-libva
Version: @VERSION@
Release: 1%{?dist}
Summary: TMOS VA-API DRM runtime built without X11 or GLX
License: MIT
BuildArch: x86_64
AutoReqProv: yes
%global __os_install_post %{nil}
%global __spec_install_post %{nil}

%description
Project-built libva core and DRM backend. X11, GLX and Wayland backends are
disabled so AMD VA-API use through DRM does not pull the desktop GLX stack.

%prep
%build
%install
mkdir -p %{buildroot}
cp -a --no-preserve=ownership %{_tmos_libva_payload}/. %{buildroot}/
find %{buildroot}/usr \( -type f -o -type l \) -print | sed 's|^%{buildroot}||' \
    > %{_builddir}/tmos-libva.files

%files -f %{_builddir}/tmos-libva.files
SPEC
sed -i "s/@VERSION@/$VERSION/" "$TOP/SPECS/tmos-libva.spec"
if [[ -f "$TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files" ]]; then
    builder_options+=(--define "__check_files $TMOS_TOOLS_ROOT/rpm-tools/usr/lib/rpm/check-files")
fi
"$builder" "${builder_options[@]}" --define "_topdir $TOP" --define "_tmppath $TOP/TMP" \
    --define "_tmos_libva_payload $PAYLOAD" -bb "$TOP/SPECS/tmos-libva.spec"
rpm_file=$(find "$TOP/RPMS" -type f -name "tmos-libva-${VERSION}-*.rpm" -print -quit)
[[ -s $rpm_file ]] || { printf 'build-libva: rpmbuild did not create tmos-libva.\n' >&2; exit 1; }
install -m 0644 "$rpm_file" "$PACKAGE_OUT"
sha256sum "$PACKAGE_OUT" >"$PACKAGE_OUT.sha256"
rpm -qp --provides "$PACKAGE_OUT" | grep -Fq 'libva.so.2(VA_API_0.33.0)(64bit)' || {
    printf 'build-libva: package does not provide the required VA-API 0.33 ABI.\n' >&2
    exit 1
}
rpm -qp --requires "$PACKAGE_OUT" | grep -Fq 'libGL.so.1' && {
    printf 'build-libva: DRM-only package unexpectedly requires GLX.\n' >&2
    exit 1
}
rpm -qlp "$PACKAGE_OUT" | grep -Eq '/libva-(x11|glx|wayland)[.]so' && {
    printf 'build-libva: package contains a forbidden non-DRM libva backend.\n' >&2
    exit 1
}
mv -f -- "$fingerprint_file.new" "$fingerprint_file"
printf 'Built DRM-only libva %s as %s.\n' "$VERSION" "$PACKAGE_OUT"
printf 'libva FFmpeg build SDK: %s\n' "$SDK"
