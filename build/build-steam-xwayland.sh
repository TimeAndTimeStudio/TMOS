#!/usr/bin/env bash
# Build the self-contained Xwayland bundle for Steam.
#
# Steam needs an X11 display; the TD desktop is Wayland-only, so Xwayland ships
# inside /opt/tmos/steam with its own libraries and xkb data. Nothing is
# installed into the system: the RPMs are unpacked with rpm2cpio and only the
# runtime files are copied out. The build guest is unprivileged, so this never
# uses dnf --installroot (which needs chroot).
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
for tool in dnf rpm rpm2cpio ldd tar sha256sum cpio gzip find; do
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
mkdir -p "$root" "$bundle/bin" "$bundle/lib64" "$bundle/share"

extract_rpm() {
    local rpm_file=$1
    [[ -s $rpm_file ]] || return 1
    rpm2cpio "$rpm_file" | ( cd "$root" && cpio -idm --quiet 2>/dev/null )
}

# The 64-bit bundle must never pick the i686 twin from a multi-arch snapshot.
find_rpm() {
    local name=$1 match
    match=$(find "$rpm_dir" -maxdepth 1 -type f -name "$name-[0-9]*.x86_64.rpm" -print -quit)
    [[ -n $match ]] || match=$(find "$rpm_dir" -maxdepth 1 -type f -name "$name-[0-9]*.noarch.rpm" -print -quit)
    printf '%s\n' "$match"
}

xwayland_rpm=$(find_rpm 'xorg-x11-server-Xwayland')
xkb_rpm=$(find_rpm 'xkeyboard-config')
[[ -n $xwayland_rpm && -n $xkb_rpm ]] || {
    echo 'build-steam-xwayland: the snapshot lacks Xwayland or xkeyboard-config.' >&2
    exit 1
}
extract_rpm "$xwayland_rpm"
extract_rpm "$xkb_rpm"
xwayland="$root/usr/bin/Xwayland"
[[ -x $xwayland ]] || { echo 'build-steam-xwayland: Xwayland binary is missing.' >&2; exit 1; }

# Resolve the ELF closure against the snapshot repository metadata.
provider_for() {
    local soname=$1 spec name rpm_file
    for spec in "${soname}()(64bit)" "$soname" "*/${soname}"; do
        name=$(dnf -q --repo=snap --repofrompath="snap,file://$rpm_dir" \
            --releasever="$fedora" --forcearch=x86_64 \
            repoquery --whatprovides "$spec" --qf '%{name}' 2>/dev/null | head -n1)
        [[ -n $name ]] || continue
        rpm_file=$(find_rpm "$name")
        [[ -n $rpm_file ]] && { printf '%s\n' "$rpm_file"; return 0; }
    done
    # Fallback: scan the snapshot's provides directly.
    for rpm_file in "$rpm_dir"/*.x86_64.rpm "$rpm_dir"/*.noarch.rpm; do
        rpm -qp --provides "$rpm_file" 2>/dev/null | grep -Fqx "${soname}()(64bit)" && {
            printf '%s\n' "$rpm_file"; return 0;
        }
    done
    return 1
}

for _round in $(seq 1 12); do
    mapfile -t missing < <(LD_LIBRARY_PATH="$root/usr/lib64:$root/lib64" \
        ldd "$xwayland" 2>/dev/null | awk '/not found/ {print $1}' | sort -u)
    ((${#missing[@]})) || break
    progress=0
    for soname in "${missing[@]}"; do
        provider=$(provider_for "$soname") || continue
        extract_rpm "$provider"
        progress=1
    done
    ((progress)) || break
done
mapfile -t remaining < <(LD_LIBRARY_PATH="$root/usr/lib64:$root/lib64" \
    ldd "$xwayland" 2>/dev/null | awk '/not found/ {print $1}' | sort -u)
((${#remaining[@]} == 0)) || {
    printf 'build-steam-xwayland: unresolved libraries: %s\n' "${remaining[*]}" >&2
    exit 1
}

cp -a "$xwayland" "$bundle/bin/Xwayland"
# Bundle every library the binary resolves against; the target may not carry
# X/GL libraries (libGL.so.1 from libglvnd was the first gap). Glibc and the
# loader always come from the system and must not be shadowed.
while IFS= read -r resolved_lib; do
    case ${resolved_lib##*/} in
        libc.so.*|libm.so.*|libpthread*|libdl.so.*|librt.so.*|libgcc_s.so.*|ld-linux*) continue ;;
    esac
    [[ -f $resolved_lib ]] && cp -a "$resolved_lib" "$bundle/lib64/"
done < <(LD_LIBRARY_PATH="$root/usr/lib64:$root/lib64" ldd "$xwayland" 2>/dev/null |
    awk '/=> \// {print $3}' | sort -u)
for dir in "$root"/usr/lib64 "$root"/lib64; do
    for lib in "$dir"/*.so "$dir"/*.so.*; do
        [[ -f $lib ]] || continue
        cp -a "$lib" "$bundle/lib64/" 2>/dev/null || true
    done
done
[[ -d $root/usr/share/X11/xkb ]] || {
    echo 'build-steam-xwayland: xkb data is missing.' >&2; exit 1;
}
mkdir -p "$bundle/share/X11" "$bundle/share/tmos"
cp -a "$root/usr/share/X11/xkb" "$bundle/share/X11/"
{
    printf '{\n  "bundle": "steam-xwayland",\n  "fedora": %s,\n  "packages": [' "$fedora"
    first=1
    for rpm_file in "$xwayland_rpm" "$xkb_rpm"; do
        nevra=$(rpm -qp --qf '%{NEVRA}' "$rpm_file" 2>/dev/null || true)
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