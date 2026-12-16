#!/usr/bin/env bash
set -Eeuo pipefail

TARGET_ROOT=${TMOS_REPAIR_ROOT:-/home/timeandtime/Mounts/TTOS_ROOT}
ROOT_UUID=06952941-9f98-4e97-a203-cc1a642fd89a
ROOT_DEVICE=/dev/disk/by-uuid/$ROOT_UUID

fail() { printf 'repair-mounted-tmc-config-owner: %s\n' "$*" >&2; exit 1; }
[[ $EUID -eq 0 ]] || fail 'run through sudo from a terminal.'
for tool in blkid findmnt mount chroot restorecon; do
    command -v "$tool" >/dev/null || fail "required command is missing: $tool"
done

target=$(realpath -e -- "$TARGET_ROOT") || fail "target root is not mounted: $TARGET_ROOT"
[[ $target != / ]] || fail 'refusing to change the development system root.'
root_dev=$(readlink -f -- "$ROOT_DEVICE") || fail "root UUID $ROOT_UUID is not present."
[[ $(blkid -s UUID -o value "$root_dev") == "$ROOT_UUID" ]] || fail 'target UUID does not match the approved system.'
mounted_source=$(findmnt -n -o SOURCE --mountpoint "$target") || fail 'target path is not an exact mount point.'
[[ $(readlink -f -- "$mounted_source") == "$root_dev" ]] || fail 'mounted target does not match the approved UUID.'
[[ $(readlink -f -- "$(findmnt -n -o SOURCE /)") != "$root_dev" ]] || fail 'target UUID is the development system root.'
[[ $(findmnt -n -o FSTYPE --mountpoint "$target") == ext4 ]] || fail 'target root is not ext4.'
mapfile -t mounted_targets < <(findmnt -R -n -o TARGET "$target")
[[ ${#mounted_targets[@]} -eq 1 ]] || fail 'target has nested mounts; unmount them before repair.'
findmnt -n -o OPTIONS --mountpoint "$target" | grep -qw ro || fail 'target must be mounted read-only before repair.'

user_record=$(awk -F: '$3 >= 1000 && $3 < 60000 && $6 ~ /^\/home\// { print $3 ":" $4 ":" $6; exit }' "$target/etc/passwd")
IFS=: read -r user_uid user_gid user_home <<<"$user_record"
[[ $user_uid =~ ^[0-9]+$ && $user_gid =~ ^[0-9]+$ && $user_home == /home/* ]] || fail 'could not identify the installed desktop user.'
config_dir=$target$user_home/.config/tmc
[[ -d $target$user_home/.config ]] || fail 'installed user .config directory is missing.'

remounted_rw=0
cleanup() {
    status=$?
    if ((remounted_rw)); then
        sync
        mount -o remount,ro "$target" 2>/dev/null || true
    fi
    if ((status != 0)); then
        printf 'repair-mounted-tmc-config-owner: failed; root returned to read-only if possible.\n' >&2
    fi
    exit "$status"
}
trap cleanup EXIT

mount -o remount,rw "$target"
remounted_rw=1
install -d -m 0755 -o "$user_uid" -g "$user_gid" "$config_dir"
chmod 0755 "$config_dir"
chown -R "$user_uid:$user_gid" "$config_dir"
chroot "$target" restorecon -RF "$user_home/.config/tmc"
[[ $(stat -c '%u:%g' "$config_dir") == "$user_uid:$user_gid" ]] || fail 'TMC config directory has the wrong owner after repair.'
sync
mount -o remount,ro "$target"
remounted_rw=0
printf 'Repaired %s owner to %s:%s; target root is read-only again.\n' "$user_home/.config/tmc" "$user_uid" "$user_gid"
stat -c '%u:%g %A %n' "$config_dir"
