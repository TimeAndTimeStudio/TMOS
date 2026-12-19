#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMB/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD PREPARE SIGNED UEFI' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD PREPARE SIGNED UEFI'
tma_plan_singleton "action-${BASHPID}-prepare-signed-uefi" 'TMOS BUILD PREPARE SIGNED UEFI'
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
WORK="$TMOS_WORK_ROOT/TMOS/signed-uefi"
mkdir -p "$WORK/rpms" "$WORK/repos"
cp "$ROOT/config/repos/fedora-direct.repo" "$WORK/repos/fedora-direct.repo"
cat >"$WORK/dnf.conf" <<EOF
[main]
reposdir=$WORK/repos
cachedir=$WORK/cache
logdir=$WORK/log
gpgcheck=1
install_weak_deps=False
EOF
# Download official signed executables; never rebuild or modify their PE images.
# DNF reuses its cache and skips downloading an existing identical RPM.
dnf5 --config="$WORK/dnf.conf" --releasever="$BASE_FEDORA_RELEASE" --forcearch=x86_64 \
    download --arch=x86_64 --destdir="$WORK/rpms" shim-x64 grub2-efi-x64
rm -rf "$WORK/root" "$WORK/EFI"
mkdir -p "$WORK/root" "$WORK/EFI/BOOT" "$WORK/EFI/fedora"
for package_name in shim-x64 grub2-efi-x64; do
    package=$(find "$WORK/rpms" -maxdepth 1 -name "${package_name}-*.rpm" -print | sort -V | tail -n 1)
    [[ -n $package ]] || { echo "Missing signed RPM: $package_name" >&2; exit 1; }
    signature_report=$(LC_ALL=C rpmkeys --checksig "$package")
    printf '%s\n' "$signature_report"
    [[ $signature_report == *'digests signatures OK'* ]] || {
        echo "RPM has no verified Fedora signature: $package" >&2
        exit 1
    }
    rpm2cpio "$package" | (cd "$WORK/root" && cpio -idm --quiet --no-absolute-filenames --no-preserve-owner)
done
for spec in 'shimx64.efi:BOOTX64.EFI' 'grubx64.efi:grubx64.efi' 'mmx64.efi:mmx64.efi'; do
    source_name=${spec%%:*}
    dest_name=${spec#*:}
    source_file=$(find "$WORK/root" -path "*/EFI/fedora/$source_name" -type f -print -quit)
    [[ -s $source_file ]] || { echo "Missing signed EFI executable: $source_name" >&2; exit 1; }
    install -m 0644 "$source_file" "$WORK/EFI/BOOT/$dest_name"
done
cp "$WORK/EFI/BOOT/grubx64.efi" "$WORK/EFI/fedora/grubx64.efi"
node "$ROOT/build/check-pe-signatures.cjs" "$WORK/EFI/BOOT/BOOTX64.EFI" "$WORK/EFI/BOOT/"*.efi
