#!/usr/bin/env bash
set -Eeuo pipefail

TARGET_ROOT=${TMOS_REPAIR_ROOT:-/home/timeandtime/Mounts/TTOS_ROOT}
ROOT_UUID=06952941-9f98-4e97-a203-cc1a642fd89a
EFI_UUID=01C3-D95F
ROOT_LABEL=TMOS
EFI_LABEL=TMOS_EFI
ROOT_DEVICE=/dev/disk/by-uuid/$ROOT_UUID
EFI_DEVICE=/dev/disk/by-uuid/$EFI_UUID
TMC_ARCHIVE=${1:-}
TMB_ARCHIVE=${2:-}
mounted=0
efi_mounted=0

fail() { printf 'repair-mounted-system: %s\n' "$*" >&2; exit 1; }
[[ $EUID -eq 0 ]] || fail 'run through sudo from a terminal.'
[[ -s $TMC_ARCHIVE && -s $TMB_ARCHIVE ]] || fail 'usage: repair-mounted-system.sh TMC_ARCHIVE TMB_ARCHIVE'
command -v blkid >/dev/null && command -v e2label >/dev/null && command -v fatlabel >/dev/null &&
    command -v parted >/dev/null && command -v findmnt >/dev/null && command -v chroot >/dev/null ||
    fail 'required filesystem and GPT tools are missing.'

target=$(realpath -e -- "$TARGET_ROOT") || fail "target root is not mounted: $TARGET_ROOT"
[[ $target != / ]] || fail 'refusing to repair the development system root.'
root_dev=$(readlink -f -- "$ROOT_DEVICE") || fail "root UUID $ROOT_UUID is not present."
efi_dev=$(readlink -f -- "$EFI_DEVICE") || fail "EFI UUID $EFI_UUID is not present."
[[ $(blkid -s UUID -o value "$root_dev") == "$ROOT_UUID" ]] || fail 'root device UUID does not match the approved target.'
[[ $(blkid -s UUID -o value "$efi_dev") == "$EFI_UUID" ]] || fail 'EFI device UUID does not match the approved target.'
mounted_source=$(findmnt -n -o SOURCE --mountpoint "$target") || fail 'target path is not an exact mount point.'
[[ $(readlink -f -- "$mounted_source") == "$root_dev" ]] || fail 'mounted target device does not match the approved root UUID.'
[[ $(findmnt -n -o FSTYPE --mountpoint "$target") == ext4 ]] || fail 'target root is not ext4.'
[[ $(readlink -f -- "$(findmnt -n -o SOURCE /)") != "$root_dev" ]] || fail 'target UUID is the development system root.'
[[ $(lsblk -ndo PKNAME "$root_dev") == "$(lsblk -ndo PKNAME "$efi_dev")" ]] || fail 'root and EFI UUIDs are on different disks.'
mapfile -t mounted_targets < <(findmnt -R -n -o TARGET "$target")
[[ ${#mounted_targets[@]} -eq 1 ]] || fail 'target has nested mounts; unmount them before offline repair.'

part_root=${root_dev##*/}; part_efi=${efi_dev##*/}
root_number=${part_root##*[!0-9]}; efi_number=${part_efi##*[!0-9]}
disk_name=$(lsblk -ndo PKNAME "$root_dev")
[[ -n $root_number && -n $efi_number && -n $disk_name ]] || fail 'could not determine target GPT partition numbers.'
disk=/dev/$disk_name
timestamp=$(date +%Y%m%d-%H%M%S)
backup_tmp=$(mktemp -d "/tmp/tmos-target-repair-${timestamp}.XXXXXX")
grub_files=(etc/default/grub boot/grub2/grub.cfg boot/efi/EFI/fedora/grub.cfg)
backup_files=(etc/fstab "${grub_files[@]}" etc/dconf/db/local.d/10-tmos-power-button \
    etc/dconf/db/local.d/locks/10-tmos-power-button)
for file in "${backup_files[@]}"; do
    [[ ! -f $target/$file ]] || cp -a "$target/$file" "$backup_tmp/${file//\//_}.before"
done

cleanup() {
    status=$?
    if ((efi_mounted)); then umount -- "$target/boot/efi" 2>/dev/null || true; fi
    if ((mounted)); then
        sync
        mount -o remount,ro "$target" 2>/dev/null || true
    elif ! findmnt -n --mountpoint "$target" >/dev/null 2>&1; then
        mount -o ro "$root_dev" "$target" 2>/dev/null || true
    fi
    if ((status != 0)); then
        printf 'repair-mounted-system: repair failed; target was returned to read-only mount if possible. Temporary backups: %s\n' "$backup_tmp" >&2
    fi
    exit "$status"
}
trap cleanup EXIT

umount -- "$target"
e2label "$root_dev" "$ROOT_LABEL"
fatlabel "$efi_dev" "$EFI_LABEL"
parted -s "$disk" name "$efi_number" "$EFI_LABEL"
parted -s "$disk" name "$root_number" "$ROOT_LABEL"
mount -o rw "$root_dev" "$target"
mounted=1

mount -o rw "$efi_dev" "$target/boot/efi"
efi_mounted=1
efi_grub="$target/boot/efi/EFI/fedora/grub.cfg"
if [[ -f $efi_grub && ! -f $backup_tmp/boot_efi_EFI_fedora_grub.cfg.before ]]; then
    cp -a "$efi_grub" "$backup_tmp/boot_efi_EFI_fedora_grub.cfg.before"
fi
for file in "${backup_files[@]}"; do
    backup="$backup_tmp/${file//\//_}.before"
    [[ ! -f $backup ]] || install -D -m 0600 "$backup" \
        "$target/var/backups/tmos-repair/$timestamp/${file//\//_}.before"
done

for file in "${grub_files[@]}"; do
    config="$target/$file"
    [[ ! -f $config ]] || sed -i -e 's/TTOS_EFI/TMOS_EFI/g' -e 's/TTOS_ROOT/TMOS/g' "$config"
done

[[ $(grep -F "UUID=$ROOT_UUID" "$target/etc/fstab" | grep -F ' / ' | wc -l) -eq 1 ]] || fail 'fstab must contain the existing root UUID exactly once.'
[[ $(grep -F "UUID=$EFI_UUID" "$target/etc/fstab" | grep -F '/boot/efi' | wc -l) -eq 1 ]] || fail 'fstab must contain the existing EFI UUID exactly once.'
[[ $(blkid -s UUID -o value "$root_dev") == "$ROOT_UUID" && $(blkid -s UUID -o value "$efi_dev") == "$EFI_UUID" ]] || fail 'filesystem UUID changed unexpectedly.'

install -D -m 0644 "$(dirname -- "$0")/../runtime/config/desktop/etc/dconf/db/local.d/10-tmos-power-button" \
    "$target/etc/dconf/db/local.d/10-tmos-power-button"
install -D -m 0644 "$(dirname -- "$0")/../runtime/config/desktop/etc/dconf/db/local.d/locks/10-tmos-power-button" \
    "$target/etc/dconf/db/local.d/locks/10-tmos-power-button"
install -D -m 0644 "$(dirname -- "$0")/../runtime/config/desktop/etc/polkit-1/rules.d/80-tmos-power-auth.rules" \
    "$target/etc/polkit-1/rules.d/80-tmos-power-auth.rules"

version_tmc=$(tar -tzf "$TMC_ARCHIVE" | sed -n '1s|^\([^/]*\)/.*|\1|p')
version_tmb=$(tar -tzf "$TMB_ARCHIVE" | sed -n '1s|^\([^/]*\)/.*|\1|p')
[[ $version_tmc =~ ^tmc-[0-9.]+$ && $version_tmb =~ ^tmb-[0-9.]+$ ]] || fail 'application archive has an unexpected top-level directory.'
stage=$(mktemp -d "$target/var/tmp/tmos-app-repair.XXXXXX")
tar -xzf "$TMC_ARCHIVE" -C "$stage"
tar -xzf "$TMB_ARCHIVE" -C "$stage"
[[ -x $stage/$version_tmc/tmc && -f $stage/$version_tmc/src/app-process.cjs && -x $stage/$version_tmb/tmb ]] || fail 'extracted application bundle failed validation.'

apps=$target/opt/tmos/apps
for app in tmc tmb; do
    old=$apps/$app
    if [[ -e $old ]]; then mv -- "$old" "$old.before-$timestamp"; fi
done
mv -- "$stage/$version_tmc" "$apps/tmc"
mv -- "$stage/$version_tmb" "$apps/tmb"
rm -rf -- "$stage"
chown -R 0:0 "$apps/tmc" "$apps/tmb"

user_record=$(awk -F: '$3 >= 1000 && $3 < 60000 && $6 ~ /^\/home\// { print $3 ":" $4 ":" $6; exit }' "$target/etc/passwd")
IFS=: read -r user_uid user_gid user_home <<<"$user_record"
[[ $user_uid =~ ^[0-9]+$ && $user_gid =~ ^[0-9]+$ && $user_home == /home/* ]] || fail 'could not identify the installed desktop user.'
if [[ -d $target$user_home/.config/tmc ]]; then
    chown -R "$user_uid:$user_gid" "$target$user_home/.config/tmc"
    chroot "$target" restorecon -RF "$user_home/.config/tmc"
    [[ $(stat -c '%u:%g' "$target$user_home/.config/tmc") == "$user_uid:$user_gid" ]] || fail 'TMC configuration directory ownership repair failed.'
fi
chroot "$target" dconf update
chroot "$target" restorecon -RF /etc/dconf/db/local.d /etc/polkit-1/rules.d /opt/tmos/apps

for file in "${grub_files[@]}"; do
    config="$target/$file"
    if [[ -f $config ]] && grep -Eq 'TTOS_(EFI|ROOT)' "$config"; then
        fail "stale TTOS partition reference remains in $file."
    fi
done
umount -- "$target/boot/efi"
efi_mounted=0

[[ $(e2label "$root_dev") == "$ROOT_LABEL" ]] || fail 'root filesystem label verification failed.'
[[ $(fatlabel "$efi_dev") == "$EFI_LABEL" ]] || fail 'EFI filesystem label verification failed.'
[[ $(blkid -s PARTLABEL -o value "$root_dev") == "$ROOT_LABEL" ]] || fail 'root GPT partition name verification failed.'
[[ $(blkid -s PARTLABEL -o value "$efi_dev") == "$EFI_LABEL" ]] || fail 'EFI GPT partition name verification failed.'
[[ $(blkid -s UUID -o value "$root_dev") == "$ROOT_UUID" && $(blkid -s UUID -o value "$efi_dev") == "$EFI_UUID" ]] || fail 'final filesystem UUID verification failed.'
printf 'Repaired target %s (%s). Root=%s, EFI=%s. UUIDs preserved.\n' "$target" "$disk" "$ROOT_LABEL" "$EFI_LABEL"
printf 'Backup of prior app bundles: %s/tmc.before-%s and %s/tmb.before-%s\n' "$apps" "$timestamp" "$apps" "$timestamp"
printf 'Config backups: %s/var/backups/tmos-repair/%s\n' "$target" "$timestamp"
