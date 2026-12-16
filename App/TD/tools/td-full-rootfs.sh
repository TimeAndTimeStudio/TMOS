#!/usr/bin/env bash
# Owner: Time And Time Studio
# td-full-rootfs.sh — compose a *full Fedora-based, GNOME-free* TD desktop
# root filesystem without root.
#
# Unlike tools/m8-rootfs.sh (which copies a handful of host binaries), this
# builds a real distro root from Fedora RPMs: the M8 desktop profile
# (config/packages/desktop-profile.txt) plus the minimum boot set.  Packages are
# resolved and downloaded with dnf into an empty --installroot (so the host
# rpmdb cannot influence the closure), checked for forbidden GNOME/nodejs
# content, then unpacked with rpm2cpio+cpio.  No dnf transaction, scriptlet or
# chroot is executed, so an unprivileged developer account can build it.
#
# The TD payload (from App/TD/modules/*/build), its systemd units and the
# desktop check are then layered in, and the result is ready for
# tools/m8-image.sh + tools/qemu-m8-desktop.sh --full.
#
# Usage: td-full-rootfs.sh <dest-dir>
# Env:
#   TD_RPM_CACHE      RPM download cache (default /tmp/opencode/td-rpm-cache)
#   TD_RPM_REFRESH=1  re-resolve/re-download even when the cache is populated
#   TD_FEDORA_RELEASE target release (default: host rpm -E %fedora)
#   KVER              kernel to take virtio modules from (default uname -r)
set -euo pipefail

TD_ROOT="${TD_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)}"
DEST="${1:?usage: td-full-rootfs.sh <dest-dir>}"
CACHE="${TD_RPM_CACHE:-/tmp/opencode/td-rpm-cache}"
KVER="${KVER:-$(uname -r)}"
FEDORA_RELEASE="${TD_FEDORA_RELEASE:-$(rpm -E %fedora)}"

die() { printf 'td-full-rootfs: %s\n' "$*" >&2; exit 1; }

APPS=(td-compositor td-shell td-session td-login td-settingsd td-settings
      td-greeter td-lock td-portal td-trayd
      td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml td-tmg)
SERVER_UNITS=(tmos-tmc-server.service tmos-tmgit-server.service
              tmos-tmt-server.service tmos-tmsystem-server.service
              tmos-tmf-server.service tmos-tmv-server.service
              tmos-tms-server.service tmos-tml-server.service
              tmos-tmg-server.service)

for app in "${APPS[@]}"; do
  [[ -x "$TD_ROOT/modules/$app/build/$app" ]] || \
    die "missing $app (run make)"
done

# ---------------------------------------------------------------- packages
# Boot/session minimum + the M8 desktop profile.  Keep this list explicit:
# package-policy forbids groups and accidental Workstation pulls.
BOOT_PACKAGES=(basesystem filesystem setup glibc bash coreutils util-linux
               systemd systemd-libs systemd-pam systemd-udev kmod procps-ng
               gawk grep sed
               findutils tar gzip xz iproute tzdata)
PROFILE="$TD_ROOT/../../config/packages/desktop-profile.txt"
[[ -s "$PROFILE" ]] || die "missing desktop profile: $PROFILE"
mapfile -t PROFILE_PACKAGES < <(sed -e 's/#.*//' -e 's/[[:space:]]//g' "$PROFILE" |
                                  grep -v '^$')
((${#PROFILE_PACKAGES[@]})) || die 'empty desktop profile'
# libwayland-server is a link dependency of td-compositor; the profile names
# both client and server, but keep it explicit if the profile is edited.
PACKAGES=("${BOOT_PACKAGES[@]}" "${PROFILE_PACKAGES[@]}" libwayland-server)

FORBIDDEN='^(gdm|gnome-shell|gnome-session|gnome-settings-daemon|gnome-control-center|xdg-desktop-portal-gnome|nodejs|nodejs-[a-z]|pipewire|steam|gtk[0-9]?|gtk[0-9]?-[a-z]|dconf|mutter|xorg-x11-server.*)$'

# ------------------------------------------------------------------ download
mkdir -p "$CACHE"
shopt -s nullglob
have=("$CACHE"/*.rpm)
# The cache is only valid for the package-root list that produced it; a new
# root (e.g. systemd-pam) must trigger a re-resolve instead of being skipped.
roots_hash="$(printf '%s\n' "${PACKAGES[@]}" | sha256sum | cut -d' ' -f1)"
cached_hash="$(cat "$CACHE/package-roots.sha256" 2>/dev/null || true)"
if ((${#have[@]} == 0)) || [[ "${TD_RPM_REFRESH:-0}" == 1 ]] ||
   [[ "$roots_hash" != "$cached_hash" ]]; then
  printf 'td-full-rootfs: resolving %d package roots for Fedora %s\n' \
    "${#PACKAGES[@]}" "$FEDORA_RELEASE"
  rm -rf "$CACHE"/*.rpm "$CACHE"/empty-root
  mkdir -p "$CACHE/empty-root"
  # The empty installroot gives dnf an empty rpmdb, so only repo metadata
  # decides the closure (the host's installed i686 mesa would otherwise
  # conflict).  --exclude drops multilib; the image is x86_64 only.
  dnf --installroot="$CACHE/empty-root" --releasever="$FEDORA_RELEASE" \
    --setopt=reposdir=/etc/yum.repos.d --forcearch=x86_64 \
    --setopt=install_weak_deps=False --setopt=multilib_policy=best \
    --exclude='*.i686' --nogpgcheck download --resolve \
    --destdir="$CACHE" "${PACKAGES[@]}"
  printf '%s\n' "$roots_hash" >"$CACHE/package-roots.sha256"
else
  printf 'td-full-rootfs: reusing %d cached RPMs\n' "${#have[@]}"
fi

# Closure gate: no GNOME/nodejs/pipewire/steam/GTK/dconf/X server may enter.
bad=""
for rpm in "$CACHE"/*.rpm; do
  name="$(basename "$rpm")"
  pkg="$(printf '%s' "$name" | sed -E 's/-[0-9]+:?[0-9][^-]*-[^-]+\.fc[0-9]+.*$//')"
  if [[ "$pkg" =~ $FORBIDDEN ]]; then
    bad+=" $pkg"
  fi
done
[[ -z "$bad" ]] || die "forbidden package(s) in closure:$bad"

# ------------------------------------------------------------------ extract
printf 'td-full-rootfs: extracting %d RPMs into %s\n' \
  "$(ls "$CACHE"/*.rpm | wc -l)" "$DEST"
# A previous tree contains RPM modes (0444 files, 0555 dirs); restore owner
# write before removing, or an unprivileged rm cannot unlink them.
if [[ -d "$DEST" ]]; then
  chmod -R u+w "$DEST" 2>/dev/null || true
  rm -rf "$DEST"
fi
mkdir -p "$DEST"
# rpm-extract.py (not cpio) keeps package directories owner-writable, so an
# unprivileged account can extract filesystem packages that ship /usr/lib64 as
# 0555.  Modes and symlinks are still preserved.
for rpm in "$CACHE"/*.rpm; do
  rpm2cpio "$rpm" | python3 "$TD_ROOT/tools/rpm-extract.py" "$DEST" || \
    die "extract failed: $rpm"
done

# --------------------------------------------------------------- base /etc
for dir in proc sys dev tmp run var/log var/lib/systemd var/lib/dbus \
           var/lib/systemd/catalog var/tmp root home boot etc/systemd/system \
           opt/tmos/bin opt/tmos/lib usr/lib/tmos; do
  mkdir -p "$DEST/$dir"
done

cat >"$DEST/etc/fstab" <<'FSTAB'
# <file system> <mount point> <type> <options> <dump> <pass>
devtmpfs        /dev        devtmpfs  mode=0755,nosuid      0 0
proc            /proc       proc      nosuid,nodev,noexec   0 0
sysfs           /sys        sysfs     nosuid,nodev,noexec   0 0
tmpfs           /run        tmpfs     mode=0755,nosuid      0 0
tmpfs           /tmp        tmpfs     mode=1777,nosuid      0 0
tmpfs           /dev/shm    tmpfs     mode=1777,nosuid,nodev 0 0
FSTAB

cat >"$DEST/etc/passwd" <<'PASSWD'
root:x:0:0:root:/root:/bin/bash
PASSWD
cat >"$DEST/etc/group" <<'GROUP'
root:x:0:
GROUP
cat >"$DEST/etc/shadow" <<'SHADOW'
root:*:19000:0:99999:7:::
SHADOW
chmod 0640 "$DEST/etc/shadow"
cat >"$DEST/etc/nsswitch.conf" <<'NSS'
passwd: files
group: files
hosts: files
NSS
cat >"$DEST/etc/hostname" <<'HOST'
tmos-td
HOST
cat >"$DEST/etc/hosts" <<'HOSTS'
127.0.0.1 localhost tmos-td
::1       localhost
HOSTS
cat >"$DEST/etc/os-release" <<OSR
NAME="TMOS"
PRETTY_NAME="TMOS TD desktop (Fedora ${FEDORA_RELEASE} base, GNOME-free)"
ID=tmos
ID_LIKE=fedora
VERSION_ID=0.1
OSR
printf 'LANG=C.UTF-8\n' >"$DEST/etc/locale.conf"
printf '9d3bc0d5d0f14f39a5a24f6a1b7e9c23\n' >"$DEST/etc/machine-id"
cp -a "$DEST/etc/machine-id" "$DEST/var/lib/dbus/machine-id"
[[ -e "$DEST/etc/localtime" ]] || \
  cp -a /usr/share/zoneinfo/UTC "$DEST/etc/localtime" 2>/dev/null || true

mkdir -p "$DEST/etc/systemd/system" "$DEST/usr/lib/systemd/system/sockets.target.wants"
ln -sf /usr/lib/systemd/system/multi-user.target \
  "$DEST/etc/systemd/system/default.target"
# journald is socket-activated; the preset would do this on a normal install.
for sock in systemd-journald.socket systemd-journald-dev-log.socket \
            dbus.socket; do
  [[ -f "$DEST/usr/lib/systemd/system/$sock" ]] && \
    ln -sf "/usr/lib/systemd/system/$sock" \
      "$DEST/usr/lib/systemd/system/sockets.target.wants/$sock"
done
# dbus.socket's Service=dbus.service is an Alias created by enabling the
# broker unit; create it explicitly (we do not run systemctl enable).
mkdir -p "$DEST/etc/systemd/system"
ln -sf /usr/lib/systemd/system/dbus-broker.service \
  "$DEST/etc/systemd/system/dbus.service"
# D-Bus runtime dir for the broker (systemd-tmpfiles also creates it).
mkdir -p "$DEST/run/dbus" "$DEST/etc/dbus-1/system.d" "$DEST/etc/dbus-1/session.d"
# The system bus default policy denies arbitrary name ownership.  The TD
# session runs as root and owns its own interfaces, so allow exactly those.
cat >"$DEST/etc/dbus-1/system.d/th.tmos.TD.conf" <<'DBUSPOL'
<!DOCTYPE busconfig PUBLIC "-//freedesktop//DTD D-Bus Bus Configuration 1.0//EN"
 "http://www.freedesktop.org/standards/dbus/1.0/busconfig.dtd">
<busconfig>
  <policy user="root">
    <allow own="th.tmos.TD.Settings1"/>
    <allow own="th.tmos.TD.Portal1"/>
    <allow own="org.freedesktop.portal.Desktop"/>
    <allow own="org.kde.StatusNotifierWatcher"/>
    <allow send_destination="*"/>
    <allow receive_sender="*"/>
  </policy>
  <policy context="default">
    <allow send_destination="th.tmos.TD.Settings1"/>
    <allow send_destination="th.tmos.TD.Portal1"/>
    <allow send_destination="org.freedesktop.portal.Desktop"/>
    <allow send_destination="org.kde.StatusNotifierWatcher"/>
  </policy>
</busconfig>
DBUSPOL

# Single desktop account (plan D12): the browser runs as this user so
# Chromium never sees root, while the session supervisor stays root.
if ! grep -q '^td:' "$DEST/etc/passwd"; then
  printf 'td:x:1000:1000:TMOS Desktop:/home/td:/bin/bash\n' >>"$DEST/etc/passwd"
  printf 'td:x:1000:\n' >>"$DEST/etc/group"
  printf 'td:!:20000:0:99999:7:::\n' >>"$DEST/etc/shadow"
  mkdir -p "$DEST/home/td"
  chown 1000:1000 "$DEST/home/td"
  chmod 0700 "$DEST/home/td"
fi

# -------------------------------------------------------------- TD payload
for app in "${APPS[@]}"; do
  cp -a "$TD_ROOT/modules/$app/build/$app" "$DEST/opt/tmos/bin/"
done
cp -a "$TD_ROOT"/modules/*/build/libtd-*.so* "$DEST/opt/tmos/lib/"
# Native web engine probe: renders a real app page through libtd-web.
if [[ -x "$TD_ROOT/modules/libtd-web/build/td-web-page" ]]; then
  cp -a "$TD_ROOT/modules/libtd-web/build/td-web-page" "$DEST/opt/tmos/bin/"
fi
install -m 0755 "$TD_ROOT/tools/td-desktop-login.sh" \
  "$DEST/opt/tmos/bin/td-desktop-login"
# Open the native TMC web UI (td-tmc serves it) in the shipped TMB browser.
cat >"$DEST/opt/tmos/bin/app-run" <<'APPRUN'
#!/bin/sh
# Run a TMA-based app as the desktop account (Chromium refuses root).
SOCK_DIR=
for d in "${XDG_RUNTIME_DIR:-}" /run/user/0 /run/tmos/session /tmp; do
  [ -n "$d" ] || continue
  if [ -S "$d/wayland-td" ]; then SOCK_DIR=$d; break; fi
done
if [ -z "$SOCK_DIR" ]; then
  echo "app-run: no wayland-td socket (checked XDG_RUNTIME_DIR, /run/user/0, /run/tmos/session)" >/dev/console
  SOCK_DIR=/run/tmos/session
fi
TD_RUN=/run/td-runtime
mkdir -p "$TD_RUN"
chown 1000:1000 "$TD_RUN" 2>/dev/null || true
chmod 0755 "$SOCK_DIR" 2>/dev/null || true
chmod 0666 "$SOCK_DIR/wayland-td" 2>/dev/null || true
ln -sfn "$SOCK_DIR/wayland-td" "$TD_RUN/wayland-td" 2>/dev/null || true
chown -h 1000:1000 "$TD_RUN/wayland-td" 2>/dev/null || true
exec setpriv --reuid=1000 --regid=1000 --init-groups \
  env HOME=/home/td XDG_RUNTIME_DIR="$TD_RUN" WAYLAND_DISPLAY=wayland-td \
  LD_LIBRARY_PATH=/opt/tmos/apps/tmb \
  "$@"
APPRUN
chmod 0755 "$DEST/opt/tmos/bin/app-run"
# TMC UI: the bundle keeps its TMA runtime under a nested version directory;
# find it either way and run it as the desktop account.
cat >"$DEST/opt/tmos/bin/tmc-ui" <<'TMCUI'
#!/bin/sh
RUNTIME=/opt/tmos/apps/tmc/tmc-1.0.0/tmc
[ -x "$RUNTIME" ] || RUNTIME=/opt/tmos/apps/tmc/tmc
exec /opt/tmos/bin/app-run "$RUNTIME"
TMCUI
chmod 0755 "$DEST/opt/tmos/bin/tmc-ui"
# PAM service for the session helper: only the session stack is needed because
# the greeter already authenticated the account.
mkdir -p "$DEST/etc/pam.d"
cat >"$DEST/etc/pam.d/tmos-session" <<'PAM'
session required pam_systemd.so
PAM
# TMS DRM/KMS broker + client (built by tools/td-tms-kms.sh).  The broker runs
# as a hardened root service with CAP_SYS_ADMIN so it can export the active
# scanout as DMA-BUFs while the TD compositor keeps DRM master.
if [[ -x "$TD_ROOT/build/tms-kms/tms-kms-broker" ]]; then
  mkdir -p "$DEST/usr/libexec/tmos" "$DEST/usr/lib/systemd/system" \
    "$DEST/usr/share/polkit-1/actions" \
    "$DEST/etc/systemd/system/multi-user.target.wants"
  install -m 0755 "$TD_ROOT/build/tms-kms/tms-kms-broker" \
    "$DEST/usr/libexec/tmos/tms-kms-broker"
  install -m 0755 "$TD_ROOT/build/tms-kms/tms-kms-client" \
    "$DEST/usr/bin/tms-kms-client"
  install -m 0644 "$TD_ROOT/../../runtime/config/tms-kms/tms-kms-broker.service" \
    "$DEST/usr/lib/systemd/system/tms-kms-broker.service"
  install -m 0644 \
    "$TD_ROOT/../../runtime/config/tms-kms/com.tmos.tms.capture-screen.policy" \
    "$DEST/usr/share/polkit-1/actions/com.tmos.tms.capture-screen.policy"
  ln -sf /usr/lib/systemd/system/tms-kms-broker.service \
    "$DEST/etc/systemd/system/multi-user.target.wants/tms-kms-broker.service"
fi
# Packed apps: only TMB is shipped from the official packed bundle (it is the
# Chromium build).  Every other TM* app in this image is the native C binary
# from App/TD/modules (installed under /opt/tmos/bin and packaged with
# tools/module-pack.sh), so the node app tarballs are intentionally not used.
DATA_ROOT="${TMOS_DATA_ROOT:-$TD_ROOT/../../../TMOS-data}"
VERSIONS_FILE="$TD_ROOT/../../config/app-versions.json"
if [[ -s "$VERSIONS_FILE" ]] && command -v node >/dev/null 2>&1; then
  while read -r app ver; do
    [[ -n "$app" && -n "$ver" ]] || continue
    if [[ "$app" == tmb ]]; then
      archive="$DATA_ROOT/output/apps/TMB/browser/tmb-$ver.tar.gz"
      dest="$DEST/opt/tmos/apps/tmb"
    else
      upper=$(printf '%s' "$app" | tr '[:lower:]' '[:upper:]')
      archive="$DATA_ROOT/output/apps/$upper/$app-$ver.tar.gz"
      dest="$DEST/opt/tmos/apps/$app"
    fi
    if [[ ! -s "$archive" ]]; then
      printf 'td-full-rootfs: app archive missing, skipped: %s\n' "$archive" >&2
      continue
    fi
    rm -rf "$dest"
    mkdir -p "$dest"
    tar -xzf "$archive" -C "$dest" --strip-components=1
    if [[ "$app" == tmb ]]; then
      # Run as the desktop user with software rendering, and carry the
      # browser's shared-library closure (NSS/NSPR, D-Bus, ATK, …) because
      # the GNOME-free image does not ship them.
      cat >"$dest/tmb" <<'TMBWRAP'
#!/bin/sh
HERE="$(cd "$(dirname "$0")" && pwd)"
export FONTCONFIG_FILE="$HERE/fonts.conf"
export LD_LIBRARY_PATH="$HERE${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
exec "$HERE/tmb-bin" --no-sandbox --disable-gpu --disable-dev-shm-usage \
  --lang=en-US "$@"
TMBWRAP
      chmod 0755 "$dest/tmb"
      ldd "$dest/tmb-bin" 2>/dev/null | awk '/=> \//{print $3}' |
        while IFS= read -r lib; do
          base=$(basename "$lib")
          case "$base" in
            libc.so.*|libm.so.*|libpthread.so.*|libdl.so.*|librt.so.*|libresolv.so.*|ld-linux*) continue ;;
          esac
          [[ -e "$dest/$base" ]] || cp -L "$lib" "$dest/$base"
        done
    fi
    printf 'td-full-rootfs: app %s %s (from output/apps)\n' "$app" "$ver"
  done < <(node -e 'const v=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));for(const [k,val] of Object.entries(v))console.log(k+" "+val)' "$VERSIONS_FILE")
fi

# Mesa GBM/DRI for the packed browser: the TD image carries only the Vulkan
# lavapipe ICD, but Chromium's EGL loader needs libgbm + dri_gbm and a driver.
# Prefer the newest staged Mesa build (work/mesa-*/fedora-*/mesa-*), fall back
# to the legacy stage.
MESA_DATA="${TMOS_DATA_ROOT:-$TD_ROOT/../../../TMOS-data}"
MESA_STAGE=""
newest=""
for cand in "$MESA_DATA"/work/mesa-*/fedora-*/mesa-*/stage; do
  [[ -d "$cand/usr/lib64" ]] || continue
  if [[ -z "$newest" || "$cand" > "$newest" ]]; then newest="$cand"; fi
done
if [[ -n "$newest" ]]; then
  MESA_STAGE="$newest"
elif [[ -d "$MESA_DATA/legacy/mesa-legacy-20261028" ]]; then
  MESA_STAGE="$MESA_DATA/legacy/mesa-legacy-20261028"
fi
if [[ -n "$MESA_STAGE" ]]; then
  mkdir -p "$DEST/usr/lib64/gbm" "$DEST/usr/lib64/dri"
  cp -L "$MESA_STAGE/usr/lib64/gbm/dri_gbm.so" "$DEST/usr/lib64/gbm/" 2>/dev/null || true
  for lib in "$MESA_STAGE"/usr/lib64/libgbm.so*; do
    [[ -e "$lib" ]] && cp -L "$lib" "$DEST/usr/lib64/"
  done
  for drv in "$MESA_STAGE"/usr/lib64/dri/*.so; do
    [[ -e "$drv" ]] && cp -L "$drv" "$DEST/usr/lib64/dri/"
  done
  printf 'td-full-rootfs: mesa stage %s\n' "$MESA_STAGE"
fi

# Vendored desktop overlay: wallpaper PPM, Kanit fonts, polkit/dbus data.
if [[ -d "$TD_ROOT/../../runtime/config/desktop" ]]; then
  cp -a "$TD_ROOT/../../runtime/config/desktop/." "$DEST/"
fi
cat >"$DEST/opt/tmos/profile.sh" <<'PROFILE'
export PATH=/opt/tmos/bin:/usr/bin:/bin:/usr/sbin:/sbin
export LD_LIBRARY_PATH=/opt/tmos/lib
export HOME=/root
export LC_ALL=C
PROFILE

# Units straight from the modules (services= is the contract).
unit_modules=()
for app in "${APPS[@]}"; do
  [[ -d "$TD_ROOT/modules/$app/systemd" ]] && \
    unit_modules+=("$TD_ROOT/modules/$app")
done
DESTDIR="$DEST" bash "$TD_ROOT/tools/module-unit.sh" "${unit_modules[@]}" \
  >/dev/null

# virtio-gpu/input + HDA audio modules for the QEMU machine (host kernel
# modules).  snd-pcm is pulled in through an `install` rule, so add it by hand
# in the right place or the HDA controller has no PCM devices.
moddir="$DEST/lib/modules/$KVER/tmos"
mkdir -p "$moddir"
kmods=()
add_deps() {
  local m
  while IFS= read -r m; do
    [[ -n "$m" ]] || continue
    local seen=0 e
    for e in "${kmods[@]}"; do
      [[ "$e" == "$m" ]] && seen=1 && break
    done
    ((seen)) || kmods+=("$m")
  done < <(modprobe --show-depends "$1" 2>/dev/null |
             awk '$1=="insmod"{print $2}')
}
add_deps virtio_gpu
add_deps virtio_input
add_deps snd_intel8x0
pcm_mod="$(ls /lib/modules/"$KVER"/kernel/sound/core/snd-pcm.ko* 2>/dev/null |
             head -1 || true)"
if [[ -n "$pcm_mod" ]]; then
  ordered=()
  for m in "${kmods[@]}"; do
    ordered+=("$m")
    [[ "$m" == *snd-timer* ]] && ordered+=("$pcm_mod")
  done
  kmods=("${ordered[@]}")
fi
((${#kmods[@]})) || die 'no virtio-gpu/virtio-input/sound modules for this kernel'
# This image stages a sound codec (QEMU AC97), so the desktop gate must prove
# real ALSA playback instead of skipping it.
mkdir -p "$DEST/etc/tmos"
: >"$DEST/etc/tmos/expect-audio"
mi=0
for m in "${kmods[@]}"; do
  [[ -e "$m" ]] || die "module missing: $m"
  mi=$((mi + 1))
  base="$(basename "$m")"; base="${base%.xz}"
  xz -dc "$m" >"$moddir/$(printf '%02d' "$mi")-$base"
done
cat >"$DEST/usr/lib/systemd/system/tmos-gpu-load.service" <<UNIT
[Unit]
Description=Load virtio-gpu and virtio-input modules
DefaultDependencies=no
After=local-fs.target
Before=td-session.service
[Service]
Type=oneshot
RemainAfterExit=yes
ExecStart=/bin/sh -c 'for m in /lib/modules/$KVER/tmos/*.ko; do /usr/bin/insmod "\$m" || echo "gpu-load: insmod \$m failed"; done'
StandardOutput=file:/dev/console
StandardError=file:/dev/console
[Install]
WantedBy=multi-user.target
UNIT

# ------------------------------------------------------------ boot check
cat >"$DEST/usr/lib/systemd/system/tmos-m8.target" <<'TARGET'
[Unit]
Description=TMOS TD installed-desktop verification
Requires=multi-user.target
After=multi-user.target
AllowIsolate=yes
TARGET
cat >"$DEST/usr/lib/systemd/system/tmos-test.service" <<'UNIT'
[Unit]
Description=TMOS TD installed-desktop checks
Requires=tmos-m8.target
After=tmos-m8.target
OnFailure=tmos-test-failed.service
[Service]
Type=oneshot
Environment=LD_LIBRARY_PATH=/opt/tmos/lib
Environment=PATH=/opt/tmos/bin:/usr/bin:/bin:/usr/sbin:/sbin
ExecStart=/bin/bash /usr/lib/tmos/desktop-check.sh
StandardOutput=file:/dev/console
StandardError=file:/dev/console
TimeoutStartSec=900
[Install]
WantedBy=tmos-m8.target
UNIT
cat >"$DEST/usr/lib/systemd/system/tmos-test-failed.service" <<'FAILED'
[Unit]
Description=TMOS TD desktop checks failed
[Service]
Type=oneshot
ExecStart=/bin/bash -c 'echo "[desk] RESULT FAIL (OnFailure)" >/dev/console; sync; echo o >/proc/sysrq-trigger'
FAILED
install -m 0755 "$TD_ROOT/tools/td-desktop-check.sh" \
  "$DEST/usr/lib/tmos/desktop-check.sh"

mkdir -p "$DEST/usr/lib/systemd/system/tmos-m8.target.wants" \
         "$DEST/etc/systemd/system/multi-user.target.wants"
ln -sf ../tmos-test.service \
  "$DEST/usr/lib/systemd/system/tmos-m8.target.wants/tmos-test.service"
# td-greeter owns the boot display and execs the session after login; enabling
# td-session directly would bypass the login screen.
for unit in "${SERVER_UNITS[@]}" tmos-gpu-load.service td-greeter.service; do
  ln -sf "/usr/lib/systemd/system/$unit" \
    "$DEST/etc/systemd/system/multi-user.target.wants/$unit"
done

# ------------------------------------------------------------------ gates
[[ -x "$DEST/usr/lib/systemd/systemd" ]] || die 'systemd missing from image'
[[ -s "$DEST/usr/lib64/libvulkan_lvp.so" ]] || die 'lavapipe ICD missing'
[[ -x "$DEST/opt/tmos/bin/td-session" ]] || die 'td-session missing'
[[ -f "$DEST/usr/lib/systemd/system/td-session.service" ]] || \
  die 'td-session.service missing'
[[ -x "$DEST/opt/tmos/bin/td-desktop-login" ]] || die 'login wrapper missing'
[[ -f "$DEST/usr/share/tmos/wallpaper/default.ppm" ]] || \
  die 'wallpaper asset missing'

# Auditable package manifest: the image has no rpmdb (extraction is rootless),
# so this file is the installed-package list for verification and for the
# post-boot check.
mkdir -p "$DEST/usr/lib/tmos"
: >"$DEST/usr/lib/tmos/package-manifest.txt"
: >"$DEST/usr/lib/tmos/rpm-manifest.txt"
for rpm in "$CACHE"/*.rpm; do
  rpm -qp --qf '%{NAME}\n' "$rpm" >>"$DEST/usr/lib/tmos/package-manifest.txt"
  rpm -qp --qf '%{NAME}-%{VERSION}-%{RELEASE}.%{ARCH}\n' "$rpm" \
    >>"$DEST/usr/lib/tmos/rpm-manifest.txt"
done
sort -u -o "$DEST/usr/lib/tmos/package-manifest.txt" \
  "$DEST/usr/lib/tmos/package-manifest.txt"
sort -u -o "$DEST/usr/lib/tmos/rpm-manifest.txt" \
  "$DEST/usr/lib/tmos/rpm-manifest.txt"

if [[ -x "$TD_ROOT/tools/check-desktop-clean.sh" ]]; then
  bash "$TD_ROOT/tools/check-desktop-clean.sh" --tree "$DEST" \
    --packages "$DEST/usr/lib/tmos/package-manifest.txt" >/dev/null || \
    die 'GNOME/nodejs leftovers in the composed root tree'
fi

printf 'td-full-rootfs: %s (%s files, %s)\n' "$DEST" \
  "$(find "$DEST" -type f | wc -l)" "$(du -sh "$DEST" | cut -f1)"
printf 'td-full-rootfs: GNOME-free Fedora %s base + TD desktop payload\n' \
  "$FEDORA_RELEASE"