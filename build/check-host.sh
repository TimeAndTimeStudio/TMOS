#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
export TMOS_CLI_SUDO_POLICY=required
tma_ui_bootstrap 'TMOS BUILD CHECK HOST' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD CHECK HOST'
tma_plan_singleton "action-${BASHPID}-check-host" 'TMOS BUILD CHECK HOST'
HOST_STAGE=${TMOS_CLI_CURRENT_STAGE:-}
if [[ -n $HOST_STAGE ]]; then
    tma_progress_phase "$HOST_STAGE" host-tools 'Check required build commands' 1
    tma_progress_phase "$HOST_STAGE" host-install 'Install missing host dependencies' 1
    tma_progress_phase "$HOST_STAGE" host-media-deps 'Install media build development files' 1
    tma_progress_phase "$HOST_STAGE" host-verify 'Verify installed build dependencies' 1
fi

die() { printf 'check-host: %s\n' "$*" >&2; exit 1; }
command -v rpm >/dev/null || die "rpm is required to identify the build host"
command -v dnf >/dev/null || die "dnf is required for Fedora package resolution"
source "$TMOS_REPO_ROOT/build/host-target-policy.sh"

install_host_packages() { dnf install -y "$@"; }

fedora_release=$(rpm -E '%{fedora}')
host_arch=$(rpm -E '%{_arch}')
target_fedora=${TMOS_FEDORA_RELEASE:-44}
tmos_assert_host_target_fedora "$fedora_release" "$target_fedora" "$host_arch" || exit 1

required_tools=(cc c++ make git nasm pkg-config cmake meson ninja dracut depmod cpio mformat mcopy python3 rsvg-convert rpm2cpio rpmbuild \
    mkfs.vfat mkfs.ext4 parted dnf5 rpmkeys chroot useradd passwd cp blkid curl createrepo_c \
    lsblk udevadm systemctl grub2-mkconfig efibootmgr blockdev chpasswd realpath rm flock \
    readelf file sha256sum tar gzip xz zstd df find awk sed grep sort nproc node)
missing=()
checked=0
for tool in "${required_tools[@]}"; do
    command -v "$tool" >/dev/null || missing+=("$tool")
    checked=$((checked + 1))
    [[ -z $HOST_STAGE ]] || tma_progress_update "$HOST_STAGE" host-tools \
        "$checked" "$(( ${#required_tools[@]} + 1 ))" commands counter
done
ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SQUASHFS_TOOL="$TMOS_TOOLS_ROOT/squashfs-tools/root/usr/bin/mksquashfs"
command -v mksquashfs >/dev/null || [[ -x "$SQUASHFS_TOOL" ]] || missing+=(mksquashfs)
[[ -z $HOST_STAGE ]] || tma_progress_update "$HOST_STAGE" host-tools \
    "$((checked + 1))" "$(( ${#required_tools[@]} + 1 ))" commands counter
if ((${#missing[@]})); then
    printf 'Missing build tools: %s\n' "${missing[*]}" >&2

    # Install only Fedora packages that provide the missing commands. The
    # actual image build stays rootless; elevation is used only by DNF here.
    declare -A package_for_tool=(
        [cc]=gcc
        [c++]=gcc-c++
        [make]=make
        [git]=git
        [nasm]=nasm
        [pkg-config]=pkgconf-pkg-config
        [cmake]=cmake
        [meson]=meson
        [ninja]=ninja-build
        [dracut]=dracut
        [depmod]=kmod
        [cpio]=cpio
        [mformat]=mtools
        [mcopy]=mtools
        [python3]=python3
        [rsvg-convert]=librsvg2-tools
        [rpm2cpio]=rpm-build
        [rpmbuild]=rpm-build
        [mkfs.vfat]=dosfstools
        [mkfs.ext4]=e2fsprogs
        [parted]=parted
        [dnf5]=dnf5
        [rpmkeys]=rpm
        [chroot]=coreutils
        [useradd]=shadow-utils
        [passwd]=shadow-utils
        [cp]=coreutils
        [blkid]=util-linux
        [lsblk]=util-linux
        [udevadm]=systemd-udev
        [systemctl]=systemd
        [grub2-mkconfig]=grub2-tools
        [efibootmgr]=efibootmgr
        [blockdev]=util-linux
        [chpasswd]=shadow-utils
        [realpath]=coreutils
        [rm]=coreutils
        [flock]=util-linux
        [curl]=curl
        [createrepo_c]=createrepo_c
        [readelf]=binutils
        [file]=file
        [sha256sum]=coreutils
        [tar]=tar
        [gzip]=gzip
        [xz]=xz
        [zstd]=zstd
        [df]=coreutils
        [find]=findutils
        [awk]=gawk
        [sed]=sed
        [grep]=grep
        [sort]=coreutils
        [nproc]=coreutils
        [node]=nodejs
    )
    packages=()
    for tool in "${missing[@]}"; do
        # mksquashfs may be provided by the build's private tools under out/.
        [[ "$tool" == mksquashfs ]] && continue
        package=${package_for_tool[$tool]:-}
        [[ -n "$package" ]] || die "no Fedora package mapping for missing tool: $tool"
        packages+=("$package")
    done
    if ((${#packages[@]})); then
        mapfile -t packages < <(printf '%s\n' "${packages[@]}" | sort -u)
        if [[ -n $HOST_STAGE ]]; then
            if ((EUID == 0)); then
                tma_tool_progress host-install 'Install missing host dependencies' dnf5 packages \
                    dnf install -y "${packages[@]}"
            elif command -v sudo >/dev/null; then
                tma_tool_progress host-install 'Install missing host dependencies' dnf5 packages \
                    sudo dnf install -y "${packages[@]}"
            else
                die 'missing build tools require administrator access through sudo.'
            fi
        elif ((EUID == 0)); then
            install_host_packages "${packages[@]}"
        elif command -v sudo >/dev/null; then
            sudo dnf install -y "${packages[@]}"
        else
            die "missing build dependencies; install sudo or rerun with permission to use DNF"
        fi
    else
        [[ -z $HOST_STAGE ]] || tma_progress_update "$HOST_STAGE" host-install 1 1 packages counter
    fi

    # Verify the commands after installation rather than assuming DNF supplied
    # every tool (for example, mksquashfs can come from the private build).
    remaining=()
    for tool in "${missing[@]}"; do
        if [[ "$tool" == mksquashfs ]]; then
            [[ -x "$SQUASHFS_TOOL" ]] || remaining+=("$tool")
        else
            command -v "$tool" >/dev/null || remaining+=("$tool")
        fi
    done
    if ((${#remaining[@]})); then
        printf 'Still missing build tools after DNF install: %s\n' "${remaining[*]}" >&2
        exit 1
    fi
fi
[[ -z $HOST_STAGE || ${#missing[@]} -gt 0 ]] || tma_progress_update "$HOST_STAGE" host-install 1 1 packages counter

host_media_tools_missing=0
command -v meson >/dev/null || host_media_tools_missing=1
command -v ninja >/dev/null || host_media_tools_missing=1
if command -v pkg-config >/dev/null && { ! pkg-config --exists openssl libdrm sdl2 gio-unix-2.0 || ((host_media_tools_missing)); }; then
    if ((EUID == 0)); then
        if [[ -n $HOST_STAGE ]]; then
            tma_tool_progress host-media-deps 'Install media build development files' dnf5 packages \
                dnf install -y meson ninja-build openssl-devel libdrm-devel sdl2-compat-devel glib2-devel
        else
            dnf install -y meson ninja-build openssl-devel libdrm-devel sdl2-compat-devel glib2-devel
        fi
    elif command -v sudo >/dev/null; then
        if [[ -n $HOST_STAGE ]]; then
            tma_tool_progress host-media-deps 'Install media build development files' dnf5 packages \
                sudo dnf install -y meson ninja-build openssl-devel libdrm-devel sdl2-compat-devel glib2-devel
        else
            sudo dnf install -y meson ninja-build openssl-devel libdrm-devel sdl2-compat-devel glib2-devel
        fi
    else
        die "Meson, Ninja, OpenSSL, libdrm, SDL2, and GLib development files are required to build TMOS media components"
    fi
    pkg-config --exists openssl libdrm sdl2 gio-unix-2.0 || die "TMS media/broker development files are still unavailable"
    command -v meson >/dev/null && command -v ninja >/dev/null || die "Meson and Ninja are still unavailable"
else
    [[ -z $HOST_STAGE ]] || tma_progress_update "$HOST_STAGE" host-media-deps 1 1 packages counter
fi

preflight_check() {
    local name=$1; shift
    if "$@"; then
        printf 'PASS: %s\n' "$name"
    else
        die "preflight failed: $name"
    fi
}

preflight_check 'repository root and release manifest' test -s "$TMOS_REPO_ROOT/config/release.conf"
preflight_check 'installer initrd overlay' test -x "$TMOS_REPO_ROOT/runtime/config/initrd-overlay/usr/libexec/tt-install-target"
preflight_check 'offline package manifests' test -s "$TMOS_REPO_ROOT/config/packages/installed-system.txt" -a -s "$TMOS_REPO_ROOT/config/packages/desktop-profile.txt" -a -s "$TMOS_REPO_ROOT/config/packages/amd-profile.txt"
preflight_check 'build output root is writable' test -w "$TMOS_DATA_ROOT"

min_free_gib=${TMOS_MIN_BUILD_FREE_GIB:-25}
[[ $min_free_gib =~ ^[0-9]+$ ]] || die "TMOS_MIN_BUILD_FREE_GIB must be an integer (GiB)."
available_kib=$(df -Pk "$TMOS_DATA_ROOT" | awk 'NR==2 {print $4}')
[[ $available_kib =~ ^[0-9]+$ ]] || die "could not determine free space for $TMOS_DATA_ROOT"
available_gib=$((available_kib / 1024 / 1024))
((available_gib >= min_free_gib)) || die "only ${available_gib} GiB is free under $TMOS_DATA_ROOT; need ${min_free_gib} GiB before compiling or assembling an image. Override TMOS_MIN_BUILD_FREE_GIB only if you have checked the expected staging size."
printf 'PASS: build storage has %s GiB free (minimum %s GiB)\n' "$available_gib" "$min_free_gib"

free_inodes=$(df -Pi "$TMOS_DATA_ROOT" | awk 'NR==2 {print $4}')
[[ $free_inodes =~ ^[0-9]+$ ]] || die "could not determine free inodes for $TMOS_DATA_ROOT"
storage_fs=$(stat -f -c %T -- "$TMOS_DATA_ROOT")
if [[ $storage_fs == btrfs && $free_inodes == 0 ]]; then
    # Btrfs allocates metadata dynamically and df -i reports zero/unbounded
    # inode counts. Its available data space is the relevant capacity check.
    printf 'PASS: build storage is Btrfs; inode capacity is dynamically allocated\n'
else
    ((free_inodes >= 100000)) || die "only $free_inodes free inodes remain under $TMOS_DATA_ROOT; need at least 100000 for source/build trees."
    printf 'PASS: build storage has %s free inodes\n' "$free_inodes"
fi

if [[ -e /dev/kvm && -r /dev/kvm && -w /dev/kvm ]] && command -v qemu-system-x86_64 >/dev/null; then
    printf 'PASS: QEMU/KVM appears available for post-build install testing\n'
else
    printf 'NOTE: QEMU/KVM is not available to this user; image build can proceed, but install testing must be done separately.\n'
fi

printf 'Build host: Fedora %s %s\n' "$fedora_release" "$host_arch"
printf 'Target policy: compile and assemble on the matching Fedora release only.\n'
printf 'Required build tools are available.\n'
[[ -z $HOST_STAGE ]] || tma_progress_update "$HOST_STAGE" host-verify 1 1 checks counter
