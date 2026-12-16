#!/usr/bin/env bash
# Owner: Time And Time Studio
# m8-rootfs.sh — assemble a minimal *bootable* TMOS root filesystem tree.
#
# The result is a directory that can be turned into an ext4 image and booted
# with systemd as PID 1 (see m8-image.sh / qemu-m8-boot.sh). It is built
# without root: every file is copied with `cp -a`, ownership stays the caller's
# uid, and only the guest kernel needs to run as root (it always does).
#
# Contents:
#   /opt/tmos/bin, /opt/tmos/lib   the native M0.5 payload (9 apps + td-shell)
#   /usr/lib/systemd/systemd       PID 1, plus journald/executor/manager glue
#   /bin, /sbin, /usr/bin          bash + the tools the test unit calls
#   /etc/fstab, /etc/hostname, /etc/nsswitch.conf, /etc/os-release
#   /usr/lib/systemd/system/tmos-test.service   one-shot boot verification
#   /usr/lib/systemd/system/tmos-m8.target      the boot target under test
#
# The test unit is a dependency of the default target, so "the system booted"
# and "the checks ran inside the installed system" are the same observation.
#
# Usage: m8-rootfs.sh <dest-dir>
# Env:
#   TD_ROOT      repository App/TD directory (default: parent of this script)
#   M8_UNIT      test unit name to install (default: tmos-test.service)
#   M8_MARKER    bootstrap failure marker file (default: /opt/tmos/boot-marker)
set -euo pipefail

TD_ROOT="${TD_ROOT:-$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)}"
DEST="${1:?usage: m8-rootfs.sh <dest-dir>}"
M8_UNIT="${M8_UNIT:-tmos-test.service}"
M8_MARKER="${M8_MARKER:-/opt/tmos/boot-marker}"

APPS=(td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml td-tmg
      td-shell td-compositor)
TOOLS=(/bin/bash /bin/sh /usr/bin/mkdir /usr/bin/cp /usr/bin/mv /usr/bin/rm
       /usr/bin/cat /usr/bin/ln /usr/bin/chmod /usr/bin/touch /usr/bin/mount
       /usr/bin/umount /usr/bin/sleep /usr/bin/uname /usr/bin/tar /usr/bin/gzip
       /usr/bin/zip /usr/bin/unzip /usr/bin/git /usr/bin/ps /usr/bin/awk
       /usr/bin/sed /usr/bin/grep /usr/bin/sort /usr/bin/wc /usr/bin/tr
       /usr/bin/cut /usr/bin/id /usr/bin/printf /usr/bin/env
       /usr/bin/ls /usr/bin/date /usr/bin/find /usr/bin/head /usr/bin/tail /usr/bin/dirname
       /usr/bin/basename /usr/bin/stat /usr/bin/readlink /usr/bin/mkfifo
       /usr/sbin/ip /usr/bin/journalctl /usr/sbin/insmod /usr/bin/sync)

# M8_DESKTOP=1 composes the *desktop* image: the same systemd base plus the
# TD session (compositor driving real KMS with lavapipe + shell panel),
# virtio-gpu/virtio-input modules and the Vulkan ICD.  The default is the
# boot-verification image, which keeps the headless compositor entry point.
M8_DESKTOP="${M8_DESKTOP:-0}"
KVER="${KVER:-$(uname -r)}"
if ((M8_DESKTOP)); then
  APPS+=(td-session)
fi

die() { printf 'm8-rootfs: %s\n' "$*" >&2; exit 1; }

[[ -n "$DEST" ]] || die 'empty destination'
for app in "${APPS[@]}"; do
  [[ -x "$TD_ROOT/modules/$app/build/$app" ]] || \
    die "missing $app (run bash tools/build-all.sh)"
done

# Compose pins (M8): the payload must be exactly what versions.json pins.  The
# binary reports its own version, so a stale build cannot slip into the image.
if [[ -f "$TD_ROOT/versions.json" ]]; then
  libpath="$(printf '%s:' "$TD_ROOT"/modules/*/build)"
  for app in "${APPS[@]}"; do
    pinned="$(grep -o "\"$app\"[[:space:]]*:[[:space:]]*\"[^\"]*\"" \
      "$TD_ROOT/versions.json" | head -1 | sed -E 's/.*"([^"]+)"$/\1/')"
    [[ -n "$pinned" ]] || die "versions.json has no pin for $app"
    got="$(LD_LIBRARY_PATH="$libpath" "$TD_ROOT/modules/$app/build/$app" \
      --version 2>/dev/null | awk '{print $2}' | head -1)"
    [[ "$got" == "$pinned" ]] || \
      die "$app reports version '$got' but versions.json pins '$pinned'"
  done
  printf 'm8-rootfs: payload matches versions.json (%d apps)\n' \
    "${#APPS[@]}"
fi
[[ -x /usr/lib/systemd/systemd ]] || die 'host systemd is not installed'
[[ -d /usr/lib/systemd/system ]] || die 'host systemd units are not installed'

rm -rf "$DEST"
for dir in bin sbin usr/bin usr/sbin usr/lib usr/lib64 lib lib64 etc opt \
           proc sys dev tmp run var var/lib var/log var/tmp root home boot \
           run/lock usr/lib/systemd/system usr/lib/systemd/user usr/lib/tmos; do
  mkdir -p "$DEST/$dir"
done

# ------------------------------------------------------------ payload
mkdir -p "$DEST/opt/tmos/bin" "$DEST/opt/tmos/lib"
for app in "${APPS[@]}"; do
  cp -a "$TD_ROOT/modules/$app/build/$app" "$DEST/opt/tmos/bin/"
done
cp -a "$TD_ROOT"/modules/*/build/libtd-*.so* "$DEST/opt/tmos/lib/" 2>/dev/null \
  || die 'no libtd-*.so built'
cat >"$DEST/opt/tmos/profile.sh" <<'PROFILE'
# Sourced by the test unit and any interactive shell: the payload is not in
# the default library path, so every launch goes through this environment.
export PATH=/opt/tmos/bin:/usr/bin:/bin:/usr/sbin:/sbin
export LD_LIBRARY_PATH=/opt/tmos/lib
export HOME=/root
export LC_ALL=C
PROFILE

# ------------------------------------------------------------ userland
copy_elf() {
  # Copy one ELF plus its shared-object dependencies (resolved on the host).
  local src="$1" dst="$DEST$1" lib
  [[ -e "$DEST$src" ]] && return 0
  mkdir -p "$DEST$(dirname "$src")"
  cp -aL "$src" "$dst"
  while IFS= read -r lib; do
    [[ -n "$lib" && -e "$lib" ]] || continue
    if [[ ! -e "$DEST$lib" ]]; then
      mkdir -p "$DEST$(dirname "$lib")"
      cp -aL "$lib" "$DEST$lib"
    fi
  done < <(ldd "$src" 2>/dev/null | grep -oE '/[^ ]+\.so[^ ]*' | sort -u)
}

for tool in "${TOOLS[@]}"; do
  [[ -e "$tool" ]] || die "missing host tool: $tool"
  copy_elf "$tool"
done
# The symlinks come last: copy_elf() skips existing paths, so linking /bin/sh
# to bash before bash itself is copied would hide the real binary.
[[ -e "$DEST/bin/sh" ]] || ln -sf bash "$DEST/bin/sh"
for tool in "${TOOLS[@]}"; do
  [[ -e "$DEST$tool" ]] || die "tool did not land in the tree: $tool"
done
[[ -x "$DEST/bin/bash" ]] || die 'bash missing from the image tree'

# systemd: PID 1, journald, the per-service executor and the manager helpers
# that service units need (sd_notify is a library, so nothing else is pulled).
for bin in /usr/lib/systemd/systemd /usr/lib/systemd/systemd-journald \
           /usr/lib/systemd/systemd-executor /usr/bin/systemctl \
           /usr/bin/journalctl; do
  copy_elf "$bin"
done
copy_elf /lib64/ld-linux-x86-64.so.2 2>/dev/null || true

# Payload binaries link system libraries too (libwayland-server, libffi, libm).
# libtd-* already came from the module builds above; everything else is resolved
# from the host under the same LD_LIBRARY_PATH the tests used, so the image runs
# with the library set that was actually tested rather than a guess.
td_libpath="$(printf '%s:' "$TD_ROOT"/modules/*/build)"
for app in "${APPS[@]}"; do
  while IFS= read -r lib; do
    [[ -n "$lib" ]] || continue
    case "$lib" in
      "$TD_ROOT"/*) continue ;; # shipped to /opt/tmos/lib already
    esac
    copy_elf "$lib"
  done < <(LD_LIBRARY_PATH="$td_libpath" ldd "$TD_ROOT/modules/$app/build/$app" \
             2>/dev/null | awk '/=>/ { print $3 } /^\// { print $1 }')
done

# ------------------------------------------------------------ desktop payload
# The desktop image needs three things the boot-verification image does not: a
# Vulkan ICD that works without a physical GPU (Mesa lavapipe), the
# virtio-gpu/virtio-input kernel modules for the QEMU machine, and the session
# units.  The headless image keeps none of this.
if ((M8_DESKTOP)); then
  # libtd-render dlopen()s libvulkan.so.1, so the loader must be on the default
  # library path; lvp_icd.x86_64.json points at the absolute ICD path.
  for f in /usr/lib64/libvulkan.so.1 /usr/lib64/libvulkan_lvp.so; do
    [[ -e "$f" ]] || die "Vulkan file missing on the host: $f"
    copy_elf "$f"
  done
  mkdir -p "$DEST/usr/share/vulkan/icd.d"
  cp -a /usr/share/vulkan/icd.d/lvp_icd.x86_64.json \
    "$DEST/usr/share/vulkan/icd.d/"

  # virtio-gpu gives /dev/dri/card0; virtio-input gives real evdev nodes.
  # Modules are decompressed and numbered so insmod loads dependencies first,
  # which keeps the image free of libkmod/depmod.
  moddir="$DEST/lib/modules/$KVER/tmos"
  mkdir -p "$moddir"
  mapfile -t kmods < <(modprobe --show-depends virtio_gpu 2>/dev/null |
                         awk '$1=="insmod"{print $2}')
  mapfile -t kmods_in < <(modprobe --show-depends virtio_input 2>/dev/null |
                            awk '$1=="insmod"{print $2}')
  kmods+=("${kmods_in[@]}")
  ((${#kmods[@]})) || die 'no virtio-gpu/virtio-input modules for this kernel'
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
ExecStart=/bin/sh -c 'for m in /lib/modules/$KVER/tmos/*.ko; do /usr/sbin/insmod "\$m" || echo "gpu-load: insmod \$m failed"; done'
StandardOutput=file:/dev/console
StandardError=file:/dev/console
[Install]
WantedBy=multi-user.target
UNIT
  printf 'm8-rootfs: desktop payload (lavapipe ICD + %d kernel modules)\n' \
    "${#kmods[@]}"
fi

for alias in /sbin/init /usr/sbin/init; do
  [[ -e "$DEST$alias" ]] || ln -sf ../usr/lib/systemd/systemd "$DEST$alias"
done
ln -sf ../usr/lib/systemd/systemd-journald "$DEST/usr/sbin/systemd-journald"

# Only the target/unit graph the boot needs; leaving out the host's 400+ units
# keeps the image small and makes a unit typo fail loudly instead of silently.
for unit in sysinit.target basic.target multi-user.target local-fs.target \
            local-fs-pre.target sockets.target paths.target timers.target \
            slices.target swap.target shutdown.target umount.target \
            systemd-journald.service systemd-journald.socket \
            systemd-journald-dev-log.socket systemd-user-sessions.service; do
  if [[ -f "/usr/lib/systemd/system/$unit" ]]; then
    cp -a "/usr/lib/systemd/system/$unit" \
      "$DEST/usr/lib/systemd/system/$unit"
  fi
done
# Target aliases the default target and emergency paths resolve through.
for link in rpcbind.target remote-fs.target nss-lookup.target network.target \
            network-online.target time-set.target time-sync.target; do
  ln -sf /dev/null "$DEST/usr/lib/systemd/system/$link"
done

# Module systemd units, straight from each module's systemd/ directory.  The
# image and a per-module update go through the same installer, so the units in
# the image cannot drift from the ones the module ships.
unit_modules=()
for app in "${APPS[@]}"; do
  [[ -d "$TD_ROOT/modules/$app/systemd" ]] && unit_modules+=("$TD_ROOT/modules/$app")
done
((${#unit_modules[@]})) && DESTDIR="$DEST" \
  bash "$TD_ROOT/tools/module-unit.sh" "${unit_modules[@]}"

mkdir -p "$DEST/etc/systemd/system"
ln -sf /usr/lib/systemd/system/multi-user.target \
  "$DEST/etc/systemd/system/default.target"

cat >"$DEST/usr/lib/systemd/system/tmos-m8.target" <<'TARGET'
[Unit]
Description=TMOS M8 boot verification
Requires=multi-user.target
After=multi-user.target
AllowIsolate=yes
TARGET

# ------------------------------------------------------------ test unit
if ((M8_DESKTOP)); then
  CHECK_SCRIPT=/usr/lib/tmos/desktop-check.sh
else
  CHECK_SCRIPT=/usr/lib/tmos/m8-check.sh
fi
cat >"$DEST/usr/lib/systemd/system/$M8_UNIT" <<UNIT
[Unit]
Description=TMOS M8 installed-system checks
Requires=tmos-m8.target
After=tmos-m8.target
# A failing check must be visible, not start an emergency shell that would
# also swallow the serial console: the script itself reports and halts.
OnFailure=tmos-test-failed.service

[Service]
Type=oneshot
Environment=LD_LIBRARY_PATH=/opt/tmos/lib
Environment=PATH=/opt/tmos/bin:/usr/bin:/bin:/usr/sbin:/sbin
ExecStart=/bin/bash $CHECK_SCRIPT
# Straight to the serial console: the harness reads [m8] lines from there and
# must not depend on journald having started.
StandardOutput=file:/dev/console
StandardError=file:/dev/console
TimeoutStartSec=900

[Install]
WantedBy=tmos-m8.target
UNIT

cat >"$DEST/usr/lib/systemd/system/tmos-test-failed.service" <<'FAILED'
[Unit]
Description=TMOS M8 checks failed

[Service]
Type=oneshot
ExecStart=/bin/bash -c 'echo "[m8] RESULT FAIL (OnFailure)" >/dev/console; sync; exec /usr/bin/systemctl --no-block poweroff'
FAILED

# The target's own .wants directory, linked to the unit file (systemd resolves
# the link relative to the directory that contains it, not relative to /etc).
mkdir -p "$DEST/usr/lib/systemd/system/tmos-m8.target.wants"
ln -sf "../$M8_UNIT" "$DEST/usr/lib/systemd/system/tmos-m8.target.wants/$M8_UNIT"
# "Installed and enabled": `systemctl enable` writes its links under /etc (that
# is what makes is-enabled report "enabled"), so the image does the same rather
# than dropping the links into the vendor directory.
mkdir -p "$DEST/etc/systemd/system/multi-user.target.wants"
enable_units=(tmos-tmc-server.service tmos-tmgit-server.service
              tmos-tmt-server.service tmos-tmsystem-server.service
              tmos-tmf-server.service tmos-tmv-server.service
              tmos-tms-server.service tmos-tml-server.service
              tmos-tmg-server.service td-compositor.service)
if ((M8_DESKTOP)); then
  # The desktop session is one supervisor (compositor + panel); the headless
  # compositor unit is mutually exclusive with it and stays disabled.
  enable_units=(tmos-tmc-server.service tmos-tmgit-server.service
                tmos-tmt-server.service tmos-tmsystem-server.service
                tmos-tmf-server.service tmos-tmv-server.service
                tmos-tms-server.service tmos-tml-server.service
                tmos-tmg-server.service tmos-gpu-load.service
                td-session.service)
fi
for unit in "${enable_units[@]}"; do
  ln -sf "/usr/lib/systemd/system/$unit" \
    "$DEST/etc/systemd/system/multi-user.target.wants/$unit"
done
# A populated machine-id lets systemd boot even when /etc is mounted ro; the
# unit still needs a writable root for its scratch space and the marker.
printf '9d3bc0d5d0f14f39a5a24f6a1b7e9c22\n' >"$DEST/etc/machine-id"
cp -a "$DEST/etc/machine-id" "$DEST/var/lib/dbus/machine-id" 2>/dev/null || true

# ------------------------------------------------------------ /etc
cat >"$DEST/etc/os-release" <<OSR
NAME="TMOS"
PRETTY_NAME="TMOS (M8 $([[ $M8_DESKTOP -eq 1 ]] && echo desktop || echo boot-verification) image)"
ID=tmos
VERSION_ID=0.1
OSR

cat >"$DEST/etc/fstab" <<'FSTAB'
# <file system> <mount point> <type> <options> <dump> <pass>
devtmpfs        /dev        devtmpfs  mode=0755,nosuid      0 0
proc            /proc       proc      nosuid,nodev,noexec   0 0
sysfs           /sys        sysfs     nosuid,nodev,noexec   0 0
tmpfs           /run        tmpfs     mode=0755,nosuid      0 0
tmpfs           /tmp        tmpfs     mode=1777,nosuid      0 0
tmpfs           /dev/shm    tmpfs     mode=1777,nosuid,nodev 0 0
FSTAB

cat >"$DEST/etc/hostname" <<'HOST'
tmos-m8
HOST
cat >"$DEST/etc/hosts" <<'HOSTS'
127.0.0.1 localhost tmos-m8
::1       localhost
HOSTS
cat >"$DEST/etc/nsswitch.conf" <<'NSS'
passwd: files
group: files
hosts: files
NSS
cat >"$DEST/etc/passwd" <<'PASSWD'
root:x:0:0:root:/root:/bin/bash
PASSWD
cat >"$DEST/etc/group" <<'GROUP'
root:x:0:
GROUP
cat >"$DEST/etc/shells" <<'SHELLS'
/bin/sh
/bin/bash
SHELLS

# systemd refuses to start without these being writable; /var is on the root
# filesystem here, so seed the directories it expects to find.
mkdir -p "$DEST/var/lib/systemd" "$DEST/var/lib/systemd/catalog" \
         "$DEST/var/log/journal" "$DEST/run/systemd/system"

# The script the unit runs: a minimal, installed-system copy of the M0.5
# checks (payload versions, TMF list, TMT VT, TMG build, TMC HTTP + TMGit UI).
cat >"$DEST/usr/lib/tmos/m8-check.sh" <<'CHECK'
#!/bin/bash
# Runs as root inside the installed system, started by systemd.
set -u
. /opt/tmos/profile.sh
. /etc/os-release

fail=0
say() { echo "[m8] $*"; }
pass() { say "PASS $1"; }
bad() { say "FAIL $1 -- $2"; fail=1; }

say "booted $(uname -r) as PID 1 $(ps -o comm= -p 1 2>/dev/null)"

# 1) the boot itself happened under systemd, from the installed root
if [[ "$(ps -o comm= -p 1 2>/dev/null)" == "systemd" ]]; then
  pass systemd-pid1
else
  bad systemd-pid1 "pid1 is not systemd"
fi
if [[ "$(cat /proc/1/comm)" == "systemd" ]]; then
  pass proc1-systemd
else
  bad proc1-systemd "/proc/1/comm=$(cat /proc/1/comm)"
fi
if grep -q ' / ' /proc/mounts; then
  pass root-mounted
else
  bad root-mounted "no / in /proc/mounts"
fi
if [[ "$(stat -f -c %T /)" == "ext2/ext3" || "$(stat -f -c %T /)" == "ext4" ]]; then
  pass root-ext4
else
  bad root-ext4 "fstype=$(stat -f -c %T /)"
fi
if [[ "$PRETTY_NAME" == "TMOS (M8 boot-verification image)" ]]; then
  pass os-release
else
  bad os-release "PRETTY_NAME=$PRETTY_NAME"
fi
if [[ "$(systemctl is-system-running 2>/dev/null)" != "offline" ]]; then
  pass systemd-running
else
  bad systemd-running "systemctl cannot reach PID 1"
fi

# 2) every unit on the boot path actually reached its target
for target in local-fs.target sysinit.target basic.target multi-user.target; do
  state=$(systemctl is-active "$target" 2>/dev/null)
  if [[ "$state" == "active" ]]; then
    pass "target-$target"
  else
    bad "target-$target" "state=[$state]"
  fi
done

# 3) the M0.5 payload, from /opt/tmos, inside the booted system
mapfile -t manifest < <(for m in td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml td-tmg td-shell td-compositor; do
  out=$("$m" --version 2>&1); rc=$?
  if [[ $rc -eq 0 && "$out" == "$m 0.1.0" ]]; then
    echo "$m $out"
  else
    echo "BAD $m rc=$rc out=[$out]"
  fi
done)
printf '%s\n' "${manifest[@]}" >/opt/tmos/install-manifest.txt
if [[ "${#manifest[@]}" -eq 11 && "${manifest[*]}" != *BAD* ]]; then
  pass payload-versions
else
  bad payload-versions "${manifest[*]}"
fi
if [[ -f /opt/tmos/lib/libtd-core.so.1 ]]; then
  pass payload-libs
else
  bad payload-libs "libtd-core.so.1 missing"
fi

rm -rf /tmp/m8
mkdir -p /tmp/m8/src/sub
echo hello >/tmp/m8/src/a.txt
echo sub >/tmp/m8/src/sub/b.txt
out=$(td-tmf --list /tmp/m8/src 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"count=2"* ]]; then
  pass tmf-list
else
  bad tmf-list "rc=$rc out=[$out]"
fi
out=$(td-tmt --vt 10 3 hello 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"row0=hello"* ]]; then
  pass tmt-vt
else
  bad tmt-vt "rc=$rc out=[$out]"
fi

mkdir -p /tmp/m8/game/TME/tme/bin
printf '#!/bin/sh\necho "cwd=$(pwd)"\n' >/tmp/m8/game/TME/tme/bin/tme
chmod +x /tmp/m8/game/TME/tme/bin/tme
out=$(td-tmg --build-run /tmp/m8/game 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"success=1"* && "$out" == *"cwd=/tmp/m8/game"* ]]; then
  pass tmg-build
else
  bad tmg-build "rc=$rc out=[$out]"
fi

# 4) the app servers as systemd services, on their installed ports
http_get() { # port path
  exec 7<>"/dev/tcp/127.0.0.1/$1" || return 1
  printf 'GET %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' "$2" >&7
  cat <&7
  exec 7<&- 7>&-
}

wait_active() { # unit
  local i
  for i in {1..150}; do
    [[ "$(systemctl is-active "$1" 2>/dev/null)" == "active" ]] && return 0
    sleep 0.1
  done
  return 1
}

# `is-active` flips as soon as the process is exec'd, which is before it has
# bound its port; a single probe straight after therefore races the listener.
wait_http() { # port path needle
  local i resp
  for i in {1..100}; do
    resp=$(http_get "$1" "$2" 2>/dev/null)
    if [[ "$resp" == *"$3"* ]]; then
      return 0
    fi
    sleep 0.1
  done
  return 1
}

svc() { # unit port path needle label
  local unit="$1" port="$2" path="$3" needle="$4" label="$5" resp state
  if ! wait_active "$unit"; then
    state=$(systemctl is-active "$unit" 2>/dev/null)
    bad "$label" "$unit state=[$state] $(journalctl -u "$unit" -n 3 --no-pager 2>/dev/null | tr '\n' ' ')"
    return
  fi
  for _ in {1..100}; do
    resp=$(http_get "$port" "$path") && [[ "$resp" == *"$needle"* ]] && {
      pass "$label"; return; }
    sleep 0.1
  done
  bad "$label" "port=$port resp=[${resp:0:200}]"
}

# Enabled at boot, not spawned by this script: if the unit graph is wrong the
# check fails even though the binary itself works.
for unit in tmos-tmc-server.service tmos-tmgit-server.service \
            tmos-tmt-server.service tmos-tmsystem-server.service \
            tmos-tmf-server.service tmos-tmv-server.service \
            tmos-tms-server.service tmos-tml-server.service \
            tmos-tmg-server.service td-compositor.service; do
  if systemctl is-enabled "$unit" >/dev/null 2>&1; then
    pass "enabled-$unit"
  else
    bad "enabled-$unit" "not enabled"
  fi
done

svc tmos-tmc-server.service      8250 /api/health '{"ok":true}'  svc-tmc-health
svc tmos-tmgit-server.service    8251 /            '<title>TMGit</title>' svc-tmgit-ui
svc tmos-tmgit-server.service    8251 /assets/app.css '--accent: #ff4d00;' svc-tmgit-css
svc tmos-tmt-server.service      8252 /api/health  'ok'          svc-tmt-health
svc tmos-tmsystem-server.service 8253 /api/health  '"files":true' svc-tmsystem-health
# 8254 answers only if TMF created its runtime root; an empty listing still
# counts, because a fresh boot legitimately has no files in it yet.
svc tmos-tmf-server.service      8254 /api/health  '"files":true' svc-tmf-health
svc tmos-tmf-server.service      8254 /api/list    '"entries":[]'  svc-tmf-list
# 8255 must report encode:false: the image has no FFmpeg, and a server that
# claimed otherwise would make the UI offer a button that cannot work.
svc tmos-tmv-server.service      8255 /api/health  '"encode":false' svc-tmv-health
svc tmos-tmv-server.service      8255 /api/limits  '"textSize":[8,512]' svc-tmv-limits
# 8256 must report encode:false and scrcpy:false for the same reason: the image
# has neither binary, so the UI must not offer a Start button for them.
svc tmos-tms-server.service      8256 /api/health  '"encode":false' svc-tms-health
svc tmos-tms-server.service      8256 /api/limits  '"streamBitrateKbps":4500' svc-tms-limits
# The plan route proves the argv builders are reachable through the daemon, not
# just through the CLI: a real 70-argument capture command line comes back.
svc tmos-tms-server.service      8256 /api/phone   '"width":360' svc-tms-phone
# 8257 is the launcher: it must refuse to advertise a JDK, a downloader or a
# token exchange it does not have, and its limits must come from the C models.
svc tmos-tml-server.service      8257 /api/health  '"download":false' svc-tml-health
svc tmos-tml-server.service      8257 /api/limits  '"defaultPort":25565' svc-tml-limits
svc tmos-tml-server.service      8257 '/api/memory?value=4g' '"canonical":"4G"' svc-tml-memory
# 8258 is the game IDE: it must admit there is no TME/TSL, and the path rule
# must still refuse to escape the project root inside the booted system.
svc tmos-tmg-server.service      8258 /api/health  '"tme":false' svc-tmg-health
svc tmos-tmg-server.service      8258 '/api/resolve-safe?root=/opt/tmos/projects/demo&rel=src/main.tsl' '"valid":true' svc-tmg-resolve
svc tmos-tmg-server.service      8258 /api/tool?value=pixel '"valid":true' svc-tmg-tool

# The compositor's proof is the socket, not the unit state: is-active flips at
# exec, long before wl_display_add_socket has a listener. The runtime dir is
# 0700 under ProtectSystem=strict, so a passing check also proves the unit could
# create it.
if wait_active td-compositor.service; then
  comp_sock=""
  for _ in {1..100}; do
    # No external command here: a missing tool must not look like a missing
    # socket (the first version used `ls`, which was not staged).
    for f in /run/tmos/run/wayland/wayland-td; do
      if [[ -S "$f" ]]; then
        comp_sock="$f"
      fi
    done
    [[ -n "$comp_sock" ]] && break
    sleep 0.1
  done
  if [[ -n "$comp_sock" && -S "$comp_sock" ]]; then
    pass svc-compositor-socket
  else
    bad svc-compositor-socket "no wayland socket; dir=$(find /run/tmos/run/wayland -maxdepth 1 2>&1 | tr '\n' ' ') log=$(cat /run/tmos/run/wayland/compositor.log 2>&1 | tail -3 | tr '\n' ' ')"
  fi
else
  bad svc-compositor-socket "unit not active: $(systemctl is-active td-compositor.service 2>/dev/null) $(journalctl -u td-compositor.service -n 3 --no-pager 2>/dev/null | tr '\n' ' ')"
fi

# A restart must come back on the same port: proves the unit, not the script,
# is what keeps the service alive.
if systemctl restart tmos-tmgit-server.service >/dev/null 2>&1 && \
   wait_http 8251 /api/health '"ok":true'; then
  pass svc-tmgit-restart
else
  bad svc-tmgit-restart "did not come back after restart"
fi

# 5) the shell binary and the unit's own environment
if td-shell --version >/dev/null 2>&1; then
  pass td-shell
else
  bad td-shell "td-shell --version failed"
fi
if [[ "$(ps -o ppid= -p $$ | tr -d ' ')" != "0" ]] ; then
  pass service-parent
else
  bad service-parent "check script is PID 1 itself"
fi

if [[ "$fail" -eq 0 ]]; then
# M8: no GNOME/nodejs anywhere in the image (glob only: no tool dependency).
leftovers=""
for pat in gdm gnome-shell mutter gnome-session gnome-settings-daemon \
           gnome-control-center xdg-desktop-portal-gnome node nodejs; do
  for base in /usr/bin /usr/sbin /usr/lib/systemd/system /etc/systemd/system \
              /usr/lib64 /opt/tmos/bin; do
    for hit in "$base"/*"$pat"*; do
      [[ -e "$hit" ]] && leftovers="$leftovers $hit"
    done
  done
done
if [[ -z "$leftovers" ]]; then
  pass no-desktop-leftovers
else
  bad no-desktop-leftovers "found:$leftovers"
fi

  say "RESULT PASS"
else
  say "RESULT FAIL"
fi
sync
# The harness watches for the marker; halt so QEMU stops by itself.
printf '%s\n' "$fail" >/opt/tmos/boot-marker.tmp
mv /opt/tmos/boot-marker.tmp /opt/tmos/boot-marker
systemctl --no-block poweroff
# The minimal image ships no poweroff.target; the sysrq path powers the kernel
# off directly so the harness does not have to wait for its timeout.
echo o >/proc/sysrq-trigger 2>/dev/null || true
exit "$fail"
CHECK
chmod 0755 "$DEST/usr/lib/tmos/m8-check.sh"
sed -i "s|/opt/tmos/boot-marker|$M8_MARKER|g" "$DEST/usr/lib/tmos/m8-check.sh"

# ------------------------------------------------------ desktop check script
# The desktop image verifies the *session*, not only the payload: systemd
# started td-session, the compositor drove a real KMS output through lavapipe,
# the panel mapped at the real screen width, /dev/input was opened, and input
# the host injected through QEMU reached the shell (click -> Overview).
if ((M8_DESKTOP)); then
install -m 0755 "$TD_ROOT/tools/td-desktop-check.sh" \
  "$DEST/usr/lib/tmos/desktop-check.sh"
sed -i "s|/opt/tmos/boot-marker|$M8_MARKER|g" "$DEST/usr/lib/tmos/desktop-check.sh"
fi

if [[ -x "$TD_ROOT/tools/check-desktop-clean.sh" ]]; then
  if ! bash "$TD_ROOT/tools/check-desktop-clean.sh" --tree "$DEST" \
       --packages "$TD_ROOT/../../config/packages/desktop-profile.txt" \
       >/dev/null; then
    die 'desktop leftovers in the composed tree (GNOME/nodejs)'
  fi
  printf 'm8-rootfs: no GNOME/nodejs in the tree (desktop profile enforced)\n'
fi
printf 'm8-rootfs: tree at %s (%s files, %s)\n' "$DEST" \
  "$(find "$DEST" -type f | wc -l)" "$(du -sh "$DEST" | cut -f1)"
