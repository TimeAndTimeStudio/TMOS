#!/usr/bin/env bash
# Build the self-contained Xwayland bundle for Steam.
#
# Steam needs an X11 display; the TD desktop is Wayland-only, so Xwayland ships
# inside /opt/tmos/steam with its own libraries and xkb data. Nothing is
# installed into the system: the RPMs are unpacked into a temporary installroot
# from the offline snapshot and only the runtime files are copied out.
#
# Usage: build-steam-xwayland.sh RPM-DIR OUTPUT-DIR
set -euo pipefail

rpm_dir=${1:-}
output_dir=${2:-}
[[ -n $rpm_dir && -n $output_dir ]] || {
    echo 'usage: build-steam-xwayland.sh RPM-DIR OUTPUT-DIR' >&2
    exit 2
}
[[ -d $rpm_dir ]] || { echo "build-steam-xwayland: $rpm_dir is not a directory." >&2; exit 1; }
for tool in dnf rpm ldd tar sha256sum cpio gzip find; do
    command -v "$tool" >/dev/null || {
        echo "build-steam-xwayland: $tool is required." >&2
        exit 1
    }
done
fedora=${TMOS_FEDORA_RELEASE:-45}
work=$(mktemp -d "${TMOS_DATA_ROOT:?}/work/TMOS/tmp/steam-xwayland.XXXXXX")
trap 'rm -rf "$work"' EXIT
root=$work/root
bundle=$work/bundle/steam
mkdir -p "$bundle/bin" "$bundle/lib64" "$bundle/share"

# Resolve from the offline snapshot only: the mirror never changes mid-build.
dnf --assumeyes --color=never --releasever="$fedora" --forcearch=x86_64 \
    --installroot="$root" --disablerepo='*' \
    --repofrompath="snap,file://$rpm_dir" --repo=snap \
    --setopt=install_weak_deps=False --setopt=gpgcheck=0 \
    install xorg-x11-server-Xwayland xkeyboard-config >/dev/null

xwayland="$root/usr/bin/Xwayland"
[[ -x $xwayland ]] || { echo 'build-steam-xwayland: Xwayland binary is missing.' >&2; exit 1; }
cp -a "$xwayland" "$bundle/bin/Xwayland"

# Copy every shared library the binary resolves against, plus the usual loader
# locations (Xwayland loads modules late, so ldd alone is not sufficient).
copy_lib() {
    local candidate=$1
    [[ -f $candidate ]] || return 0
    cp -a "$candidate" "$bundle/lib64/"
}
while IFS= read -r lib; do
    copy_lib "$lib"
done < <(LD_LIBRARY_PATH="$root/usr/lib64:$root/lib64" ldd "$xwayland" 2>/dev/null |
    awk '/=> \// {print $3} /^[[:space:]]*\// {print $1}' | sort -u)
for dir in "$root"/usr/lib64 "$root"/lib64; do
    for pattern in 'libXfont2.so*' 'libxkbcommon.so*' 'libxkbcommon-x11.so*' \
        'libxkbfile.so*' 'libpixman-1.so*' 'libepoxy.so*' 'libtirpc.so*' \
        'libXau.so*' 'libXdmcp.so*' 'libxcb.so*' 'libxcb-xkb.so*' 'libdrm.so*' \
        'libgbm.so*' 'libX11.so*' 'libX11-xcb.so*' 'libXext.so*' 'libXfixes.so*' \
        'libXrender.so*' 'libXrandr.so*' 'libXtst.so*' 'libXi.so*' 'libfontenc.so*' \
        'libfreetype.so*' 'libharfbuzz.so*' 'libpng*.so*' 'libz.so*' 'libexpat.so*' \
        'libbsd.so*' 'libmd.so*' 'libselinux.so*' 'libpcre2-8.so*' 'libglapi.so*'; do
        for match in "$dir"/$pattern; do
            [[ -f $match ]] && copy_lib "$match"
        done
    done
done
# Xwayland's xkb data and locale-free keymap search path.
if [[ -d $root/usr/share/X11/xkb ]]; then
    mkdir -p "$bundle/share/X11"
    cp -a "$root/usr/share/X11/xkb" "$bundle/share/X11/"
fi

mkdir -p "$bundle/share/tmos"
{
    printf '{\n  "bundle": "steam-xwayland",\n  "fedora": %s,\n  "packages": [' "$fedora"
    first=1
    for pkg in xorg-x11-server-Xwayland xkeyboard-config; do
        nevra=$(rpm --root "$root" -q --qf '%{NEVRA}' "$pkg" 2>/dev/null || true)
        [[ -n $nevra ]] || continue
        ((first)) || printf ', '
        first=0
        printf '"%s"' "$nevra"
    done
    printf ']\n}\n'
} >"$bundle/share/tmos/steam-xwayland-manifest.json"

mkdir -p "$output_dir"
tar -C "$work/bundle" -czf "$output_dir/steam-xwayland.tar.gz" steam
(cd "$output_dir" && sha256sum steam-xwayland.tar.gz >steam-xwayland.tar.gz.sha256)
printf 'build-steam-xwayland: wrote %s (%s bytes)\n' \
    "$output_dir/steam-xwayland.tar.gz" "$(stat -c %s "$output_dir/steam-xwayland.tar.gz")"