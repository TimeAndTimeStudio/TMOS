#!/usr/bin/env bash
# Owner: Time And Time Studio
# qemu-m1-guest.sh — boot the host kernel in QEMU with a virtio-gpu and run TD's
# M1 bring-up (td-render-probe + td-compositor) inside a purpose-built initramfs.
#
# This is the M1 "ทดสอบ QEMU (llvmpipe)" gate.  It needs no root: the kernel,
# modules, lavapipe ICD and TD libraries are read from the host and staged under
# the caller's own scratch directory, then packed into a cpio initramfs and handed
# to qemu-system-x86_64.  The guest runs as PID 1 (rdinit=/init), loads virtio-gpu,
# lets it register /dev/dri/card0, then drives the KMS modeset + page-flip path
# through libtd-render with Mesa's llvmpipe (lavapipe) Vulkan ICD — the same
# software rasteriser the VM target ships.
#
# Usage: qemu-m1-guest.sh [--no-run] [--keep]
#   --no-run   build the initramfs but do not start QEMU
#   --keep     keep the staged tree even on success
# Env:
#   KVER         kernel to boot (default: uname -r)
#   TD_QEMU_OUT  scratch dir (default: /tmp/opencode/qemu-m1)
#   QEMU_TIMEOUT seconds before QEMU is killed (default: 180)
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
KVER="${KVER:-$(uname -r)}"
OUT="${TD_QEMU_OUT:-/tmp/opencode/qemu-m1}"
QEMU_TIMEOUT="${QEMU_TIMEOUT:-180}"
TMB_DIR="${TMB_DIR:-/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0}"

RUN=1
KEEP=0
while (($#)); do
  case "$1" in
    --no-run) RUN=0 ;;
    --keep) KEEP=1 ;;
    *) printf 'usage: %s [--no-run] [--keep]\n' "$0" >&2; exit 2 ;;
  esac
  shift
done

die() { printf 'qemu-m1-guest: %s\n' "$*" >&2; exit 1; }

# ---------------------------------------------------------------- sanity
command -v qemu-system-x86_64 >/dev/null || die 'qemu-system-x86_64 not found'
command -v cpio >/dev/null || die 'cpio not found'
command -v gzip >/dev/null || die 'gzip not found'
command -v xz >/dev/null || die 'xz not found'
KERNEL="/boot/vmlinuz-$KVER"
[[ -r "$KERNEL" ]] || die "kernel not readable: $KERNEL"
MODDIR="/lib/modules/$KVER"
[[ -d "$MODDIR" ]] || die "modules not found: $MODDIR"
TDBIN="$TD_ROOT/modules/libtd-render/build"
[[ -x "$TD_ROOT/modules/td-compositor/build/td-compositor" ]] || \
  die 'build the TD modules first (bash tools/build-all.sh)'

# Library search path used to resolve the TD modules while staging deps.
TD_LIBPATH="$(find "$TD_ROOT/modules" -maxdepth 2 -name build -type d | paste -sd: -)"

STAGE="$OUT/stage"
rm -rf "$STAGE"
mkdir -p "$STAGE"/{bin,lib64,usr/lib64,usr/share/vulkan/icd.d,modules,td/lib,td/bin,proc,sys,dev,tmp,run}

# copy_deps <elf>... — recursively stage an ELF and every shared object it needs,
# preserving absolute paths so the dynamic loader finds them.
copy_deps() {
  local -a queue=("$@")
  local seen=' ' f
  while ((${#queue[@]})); do
    f="${queue[0]}"; queue=("${queue[@]:1}")
    case "$seen" in *" $f "*) continue ;; esac
    seen="$seen$f "
    if [[ "$f" == /* && -e "$f" ]]; then
      mkdir -p "$STAGE$(dirname "$f")"
      # -L so a versioned soname symlink (libfoo.so.1 -> libfoo.so.1.2.3) is
      # staged as a real file; the initramfs carries no target otherwise.
      [[ -e "$STAGE$f" ]] || cp -aL "$f" "$STAGE$f"
    fi
    [[ -f "$f" && -x "$f" ]] || continue
    while IFS= read -r lib; do
      [[ -n "$lib" ]] && queue+=("$lib")
    done < <(LD_LIBRARY_PATH="$TD_LIBPATH" ldd "$f" 2>/dev/null | grep -oE '/[^ ]+\.so[^ ]*' | sort -u)
  done
}

printf 'qemu-m1-guest: staging into %s\n' "$STAGE"

# A shell + the few tools the init script calls.
for tool in /bin/bash /bin/sh /usr/bin/insmod /usr/bin/mount /usr/bin/sleep /usr/bin/mkdir /usr/bin/uname /usr/bin/chmod; do
  [[ -e "$tool" ]] || die "missing host tool: $tool"
  cp -aL "$tool" "$STAGE/bin/$(basename "$tool")"
done
copy_deps /bin/bash /usr/bin/insmod /usr/bin/mount /usr/bin/sleep

# TD libraries + the two bring-up binaries.
cp -a "$TD_ROOT"/modules/*/build/libtd-*.so* "$STAGE/td/lib/"
cp -a "$TD_ROOT/modules/td-shell/build/td-shell" "$STAGE/td/bin/"
copy_deps "$STAGE/td/bin/td-shell"
cp -a "$TD_ROOT/modules/libtd-render/build/td-render-probe" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/libtd-render/build/td-scanout-probe" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/td-compositor/build/td-compositor" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/td-session/build/td-session" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/td-greeter/build/td-greeter" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/td-portal/build/td-portal" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/td-trayd/build/td-trayd" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/libtd-audio/build/td-audio-probe" "$STAGE/td/bin/"
cp -a "$TD_ROOT/modules/libtd-wayland/build/td-wayland-probe" "$STAGE/td/bin/"
copy_deps "$STAGE/td/bin/td-render-probe" "$STAGE/td/bin/td-scanout-probe" \
  "$STAGE/td/bin/td-compositor" "$STAGE/td/bin/td-wayland-probe" \
  "$STAGE/td/bin/td-session" "$STAGE/td/bin/td-greeter" \
  "$STAGE/td/bin/td-portal" "$STAGE/td/bin/td-trayd" \
  "$STAGE/td/bin/td-audio-probe"

# Real EGL/Wayland client (weston-simple-egl style) for the on-screen gate.
# Built here from tools/qemu-egl-client.c; never linked into a TD module.
EGL_CLIENT_OK=0
if pkg-config --exists egl wayland-egl glesv2 wayland-client; then
  mkdir -p "$STAGE/egl-build"
  wayland-scanner client-header \
    "$TD_ROOT/modules/libtd-wayland/protocols/xdg-shell.xml" \
    "$STAGE/egl-build/xdg-shell-client-protocol.h"
  wayland-scanner private-code \
    "$TD_ROOT/modules/libtd-wayland/protocols/xdg-shell.xml" \
    "$STAGE/egl-build/xdg-shell-protocol.c"
  wayland-scanner client-header \
    "$TD_ROOT/modules/libtd-wayland/protocols/presentation-time.xml" \
    "$STAGE/egl-build/presentation-time-client-protocol.h"
  wayland-scanner private-code \
    "$TD_ROOT/modules/libtd-wayland/protocols/presentation-time.xml" \
    "$STAGE/egl-build/presentation-time-protocol.c"
  cc -std=c17 -O2 -Wall -Wextra -D_GNU_SOURCE -I"$STAGE/egl-build" \
    "$TD_ROOT/tools/qemu-egl-client.c" "$STAGE/egl-build/xdg-shell-protocol.c" \
    "$STAGE/egl-build/presentation-time-protocol.c" \
    -o "$STAGE/td/bin/td-egl-client" \
    $(pkg-config --cflags --libs egl wayland-egl glesv2 wayland-client)
  copy_deps "$STAGE/td/bin/td-egl-client"
  mkdir -p "$STAGE/usr/lib64/dri" "$STAGE/usr/share/glvnd/egl_vendor.d"
  cp -aL /usr/lib64/dri/swrast_dri.so "$STAGE/usr/lib64/dri/"
  mkdir -p "$STAGE/usr/lib64/gbm"
  cp -aL /usr/lib64/gbm/dri_gbm.so "$STAGE/usr/lib64/gbm/" 2>/dev/null || true
  cp -a /usr/lib64/libgallium-*.so "$STAGE/lib64/" 2>/dev/null || true
  cp -a /usr/share/glvnd/egl_vendor.d/50_mesa.json \
    "$STAGE/usr/share/glvnd/egl_vendor.d/"
  cp -aL /usr/lib64/libEGL_mesa.so.0 "$STAGE/lib64/" 2>/dev/null || true
  copy_deps /usr/lib64/libEGL_mesa.so.0
  EGL_CLIENT_OK=1
  printf 'qemu-m1-guest: staged td-egl-client (Mesa llvmpipe)\n'
else
  printf 'qemu-m1-guest: EGL/GLES dev files missing; EGL client skipped\n'
fi

# Tiny setuid helper so the Chromium gate can run as a non-root user.
cc -std=c17 -O2 -Wall -Wextra -D_GNU_SOURCE "$TD_ROOT/tools/qemu-runas.c" \
  -o "$STAGE/td/bin/td-runas"
copy_deps "$STAGE/td/bin/td-runas"

# TMB Chromium closure (minimal runtime set) for the ozone/Wayland gate.
# Staged only when the packaged bundle exists; env TMB_DIR overrides the path.
TMB_OK=0
if [[ -x "$TMB_DIR/tmb-bin" ]]; then
  mkdir -p "$STAGE/tmb/locales"
  cp -a "$TMB_DIR/tmb-bin" "$TMB_DIR"/*.pak "$TMB_DIR/icudtl.dat" \
    "$TMB_DIR/snapshot_blob.bin" "$TMB_DIR/v8_context_snapshot.bin" \
    "$TMB_DIR/libEGL.so" "$TMB_DIR/libGLESv2.so" \
    "$TMB_DIR/libvk_swiftshader.so" "$TMB_DIR/vk_swiftshader_icd.json" \
    "$TMB_DIR/fonts.conf" "$TMB_DIR/chrome_crashpad_handler" "$STAGE/tmb/"
  cp -a "$TMB_DIR/fonts" "$TMB_DIR/angledata" "$STAGE/tmb/"
  cp -a "$TMB_DIR/locales/en-US.pak" "$TMB_DIR/locales/en-US.pak.info" \
    "$STAGE/tmb/locales/" 2>/dev/null || true
  copy_deps "$TMB_DIR/tmb-bin" "$TMB_DIR/libEGL.so" "$TMB_DIR/libGLESv2.so" \
    "$TMB_DIR/libvk_swiftshader.so"
  chmod 0755 "$STAGE/tmb/tmb-bin"
  TMB_OK=1
  printf 'qemu-m1-guest: staged TMB Chromium (%s)\n' "$TMB_DIR"
else
  printf 'qemu-m1-guest: TMB bundle not found; Chromium gate skipped\n'
fi

# Minimal user database for the unprivileged Chromium gate.
mkdir -p "$STAGE/etc"
printf 'root:x:0:0:root:/root:/bin/bash\ntmb:x:1000:1000:TD TMB:/tmp/tmbrt:/bin/bash\n' >"$STAGE/etc/passwd"
printf 'root:x:0:\ntmb:x:1000:\n' >"$STAGE/etc/group"
printf '0123456789abcdef0123456789abcdef\n' >"$STAGE/etc/machine-id"

# Kernel modules: virtio-gpu and its declared dependencies, decompressed.
mapfile -t mods < <(modprobe --show-depends virtio_gpu 2>/dev/null | awk '$1=="insmod"{print $2}')
[[ ${#mods[@]} -gt 0 ]] || mods=("$MODDIR/kernel/drivers/virtio/virtio_dma_buf.ko.xz"
                                "$MODDIR/kernel/drivers/gpu/drm/virtio/virtio-gpu.ko.xz")
for m in "${mods[@]}"; do
  [[ -e "$m" ]] || die "module missing: $m"
  base="$(basename "$m")"; base="${base%.xz}"
  xz -dc "$m" >"$STAGE/modules/$base"
  printf 'qemu-m1-guest: module %s\n' "$base"
done

# Mesa llvmpipe (lavapipe) Vulkan ICD — dlopen'd by soname, so it must sit on the
# default library path; its DT_NEEDED deps are staged by copy_deps.
IVP=/usr/lib64/libvulkan_lvp.so
[[ -e "$IVP" ]] || die "lavapipe ICD not found: $IVP"
cp -a "$IVP" "$STAGE/lib64/"
copy_deps "$IVP"

# ------------------------------------------------------------- guest init
cat >"$STAGE/init" <<'INIT'
#!/bin/bash
export PATH=/td/bin:/bin:/sbin:/usr/bin:/usr/sbin
export LD_LIBRARY_PATH=/td/lib:/lib64:/usr/lib64
echo "[m1] init: kernel $(uname -r)"
mount -t proc proc /proc 2>/dev/null || true
mount -t sysfs sys /sys 2>/dev/null || true
mount -t devtmpfs dev /dev 2>/dev/null || true
mkdir -p /dev/dri /dev/shm /tmp /run
mount -t tmpfs tmpfs /dev/shm 2>/dev/null || true
mount -t tmpfs tmpfs /tmp 2>/dev/null || true

echo "[m1] loading kernel modules"
for m in virtio_dma_buf virtio-gpu; do
  if insmod "/modules/$m.ko"; then echo "[m1] insmod $m ok"; else echo "[m1] insmod $m FAILED"; fi
done

echo "[m1] waiting for a DRM card node"
for ((i = 0; i < 50; i++)); do
  compgen -G '/dev/dri/card*' >/dev/null && break
  sleep 0.1
done
echo "[m1] /dev/dri:"
for f in /dev/dri/*; do echo "    $f"; done

echo "[m1] ===== td-render-probe --list ====="
td-render-probe --list; echo "[m1] (rc=$?)"
echo "[m1] ===== td-render-probe --icd ====="
td-render-probe --icd; echo "[m1] (rc=$?)"
echo "[m1] ===== td-render-probe --scanout ====="
td-render-probe --scanout; echo "[m1] (rc=$?)"
echo "[m1] ===== td-scanout-probe (composited-frame path, 3 flips) ====="
td-scanout-probe --card /dev/dri/card0 --flips 3; echo "[m1] (rc=$?)"
echo "[m1] ===== td-compositor ====="
td-compositor; echo "[m1] (rc=$?)"
echo "[m1] ===== td-compositor --serve --scanout (composited frame -> KMS) ====="
export XDG_RUNTIME_DIR=/tmp
td-compositor --serve --socket wayland-td-scanout --scanout --card /dev/dri/card0 > /tmp/scanout.log 2>&1 &
SCANOUT_PID=$!
sleep 3
kill -TERM "$SCANOUT_PID" 2>/dev/null || true
wait "$SCANOUT_PID"; echo "[m1] (rc=$?)"
echo "[m1] hotplug log:"
HOT=0
mapfile -t SLO < /tmp/scanout.log 2>/dev/null
for ((i = 0; i < ${#SLO[@]}; i++)); do
  case "${SLO[$i]}" in
    hotplug:* | scanout:* | output:* | outputs:*) echo "[m1]   ${SLO[$i]}" ;;
  esac
  case "${SLO[$i]}" in
    "hotplug: initial "[1-9]*) HOT=1 ;;
  esac
done
if [ "$HOT" -eq 1 ]; then
  echo "[m1] hotplug gate: PASS (DRM connector poll advertised outputs)"
else
  echo "[m1] hotplug gate: FAIL"
fi
echo "[m1] ===== EGL/Wayland client vs td-compositor --serve --scanout ====="
export LIBGL_DRIVERS_PATH=/usr/lib64/dri
export MESA_LOADER_DRIVER_OVERRIDE=llvmpipe
td-compositor --serve --socket wayland-td-egl --scanout --card /dev/dri/card0 &
EGL_PID=$!
sleep 1
td-egl-client --socket wayland-td-egl --frames 30; EGL_RC=$?
echo "[m1] egl-client rc=$EGL_RC"
sleep 1
kill -TERM "$EGL_PID" 2>/dev/null || true
wait "$EGL_PID"; echo "[m1] egl compositor rc=$?"
[ $EGL_RC -eq 0 ] && echo "[m1] egl gate: PASS" || echo "[m1] egl gate: FAIL"

echo "[m1] ===== TMB Chromium --ozone-platform=wayland vs td-compositor ====="
umask 000
mkdir -p /tmp/tmbrt /tmp/tmb-profile
export XDG_RUNTIME_DIR=/tmp/tmbrt
export WAYLAND_DISPLAY=wayland-td-tmb
td-compositor --serve --socket wayland-td-tmb --scanout --card /dev/dri/card0 \
  --inject-input >/tmp/tmb-server.log 2>&1 &
TMB_SRV_PID=$!
mkdir -p /etc/tmos/apps
printf '#!/bin/sh\nprintf launched > /tmp/td-launched\n' >/tmp/td-launch.sh
chmod 0755 /tmp/td-launch.sh
# BETA's Exec is a bare name: exercise the PATH lookup in td_apps_spawn().
printf '#!/bin/sh\nprintf launched > /tmp/td-launched-beta\n' >/tmp/beta
chmod 0755 /tmp/beta
export PATH="/tmp:$PATH"
printf '[Desktop Entry]\nType=Application\nName=ALPHA\nExec=/tmp/td-launch.sh\n' >/etc/tmos/apps/alpha.desktop
printf '[Desktop Entry]\nType=Application\nName=BETA\nExec=beta\n' >/etc/tmos/apps/beta.desktop
printf 'mode = all\n' >/etc/tmos/app-grid.conf
mkdir -p /etc/tmos
printf 'theme.panel-color = #101820\nanimations = true\nclock.24h = true\nclock.utc-offset-min = 420\n' >/etc/tmos/td-shell.conf
export TD_APP_DIR=/etc/tmos/apps
export TD_APPGRID_CONF=/etc/tmos/app-grid.conf
sleep 1
td-shell --panel --socket wayland-td-tmb --height 24 --color 0xFF1E1E28 --open-calendar --open-cc --open-overview --launch-first >/tmp/panel.log 2>&1 &
TMB_PANEL_PID=$!
sleep 1
# Live config reload: rewrite the store under the running panel.
printf 'theme.panel-color = #203040\nanimations = true\nclock.24h = true\nclock.utc-offset-min = 420\n' >/etc/tmos/td-shell.conf
export FONTCONFIG_FILE=/tmb/fonts.conf
export HOME=/tmp/tmbrt
for f in /tmb/tmb-bin /tmb/icudtl.dat /tmb/resources.pak /tmb/locales/en-US.pak /tmb/fonts.conf /tmb/libvk_swiftshader.so; do
  [ -e "$f" ] && echo "[m1] ok $f" || echo "[m1] MISSING $f"
done
/td/bin/td-runas 1000 1000 /tmb/tmb-bin --ozone-platform=wayland --no-sandbox \
  --disable-gpu --user-data-dir=/tmp/tmb-profile --no-first-run \
  --no-default-browser-check --disable-dev-shm-usage --disable-gpu-sandbox \
  --disable-breakpad --disable-crashpad-for-testing --enable-logging=stderr --v=1 --lang=en-US about:blank >/tmp/tmb.log 2>&1 &
TMB_PID=$!
sleep 15
if kill -0 "$TMB_PID" 2>/dev/null; then echo "[m1] tmb still running (mapped)"; TMB_ALIVE=1; else echo "[m1] tmb exited early"; TMB_ALIVE=0; fi
kill -TERM "$TMB_PID" 2>/dev/null || true
sleep 2
kill -KILL "$TMB_PID" 2>/dev/null || true
wait "$TMB_PID" 2>/dev/null
echo "[m1] tmb log (tail):"
mapfile -t TMB_LINES < /tmp/tmb.log 2>/dev/null
TMB_N=${#TMB_LINES[@]}
for ((i = (TMB_N > 20 ? TMB_N - 20 : 0); i < TMB_N; i++)); do echo "[m1]   ${TMB_LINES[$i]}"; done
sleep 1
kill -TERM "$TMB_PANEL_PID" 2>/dev/null || true
sleep 1
kill -KILL "$TMB_PANEL_PID" 2>/dev/null || true
wait "$TMB_PANEL_PID" 2>/dev/null
kill -TERM "$TMB_SRV_PID" 2>/dev/null || true
for ((wi = 0; wi < 50; wi++)); do
  kill -0 "$TMB_SRV_PID" 2>/dev/null || break
  sleep 0.1
done
kill -KILL "$TMB_SRV_PID" 2>/dev/null || true
wait "$TMB_SRV_PID"; echo "[m1] tmb compositor rc=$?"
mapfile -t TMB_SRV_LINES < /tmp/tmb-server.log 2>/dev/null
TMB_WINDOW=0
TMB_INPUT=0
TMB_INJECTED=0
TMB_LATENCY=0
TMB_WORK=0
TMB_CAL=0
TMB_APPS=0
TMB_LAUNCH=0
TMB_WM_MOVE=0
TMB_WM_RESIZE=0
TMB_WM_FOCUS=0
TMB_STATUS=0
TMB_EXEC=0
TMB_CONFIG=0
TMB_RELOAD=0
for ((i = 0; i < ${#TMB_SRV_LINES[@]}; i++)); do
  case "${TMB_SRV_LINES[$i]}" in
    *"1 window(s)"*) TMB_WINDOW=1 ;;
    *"inject: motion="*) TMB_INJECTED=1 ;;
    *"window gone after Ctrl+W"*) TMB_INPUT=1 ;;
    *"latency: input->present"*) TMB_LATENCY=1 ;;
    *"work area: top=24"*) TMB_WORK=1 ;;
     *"visible=5"*) TMB_CAL=1 ;;
    *"apps: loaded=2 visible=2"*) TMB_APPS=1 ;;
    *"launch:"*) TMB_LAUNCH=1 ;;
    *"wm: move window"*) TMB_WM_MOVE=1 ;;
    *"wm: resize window"*) TMB_WM_RESIZE=1 ;;
    *"wm: work area"*) TMB_WM_FOCUS=1 ;;
  esac
done
echo "[m1] chromium compositor log:"
for ((i = 0; i < ${#TMB_SRV_LINES[@]}; i++)); do echo "[m1]   ${TMB_SRV_LINES[$i]}"; done
echo "[m1] panel log:"
mapfile -t PLINES < /tmp/panel.log 2>/dev/null
for ((i = 0; i < ${#PLINES[@]}; i++)); do echo "[m1]   ${PLINES[$i]}"; done
for ((i = 0; i < ${#PLINES[@]}; i++)); do
  case "${PLINES[$i]}" in
    *"apps: loaded=2 visible=2"*) TMB_APPS=1 ;;
    *"launch:"*) TMB_LAUNCH=1 ;;
    *"status: opened"*) TMB_STATUS=1 ;;
    *"panel-color=#101820"*) TMB_CONFIG=1 ;;
    *"config: reload changed="*) TMB_RELOAD=1 ;;
    *"wm: move window"*) TMB_WM_MOVE=1 ;;
    *"wm: resize window"*) TMB_WM_RESIZE=1 ;;
    *"wm: work area"*) TMB_WM_FOCUS=1 ;;
  esac
done
[ -f /tmp/td-launched ] && TMB_LAUNCH=1
if [ -f /tmp/td-launched ] || [ -f /tmp/td-launched-beta ]; then
  TMB_LAUNCH=1
  TMB_EXEC=1
fi
if [ "$TMB_WINDOW" -eq 1 ] && [ "$TMB_INJECTED" -eq 1 ] && [ "$TMB_INPUT" -eq 1 ] && [ "$TMB_WORK" -eq 1 ] && [ "$TMB_CAL" -eq 1 ] && [ "$TMB_APPS" -eq 1 ] && [ "$TMB_LAUNCH" -eq 1 ] && [ "$TMB_WM_MOVE" -eq 1 ] && [ "$TMB_WM_RESIZE" -eq 1 ] && [ "$TMB_WM_FOCUS" -eq 1 ] && [ "$TMB_STATUS" -eq 1 ] && [ "$TMB_EXEC" -eq 1 ] && [ "$TMB_CONFIG" -eq 1 ] && [ "$TMB_RELOAD" -eq 1 ]; then
  echo "[m1] chromium gate: PASS (mapped window, commits+flips, Ctrl+W input, panel work area, calendar + control center + overview, real .desktop apps, launched app, interactive WM move/resize/focus, launch status, spawned app ran, shell config store + live reload)"
else
  echo "[m1] gate flags: window=$TMB_WINDOW injected=$TMB_INJECTED input=$TMB_INPUT work=$TMB_WORK cal=$TMB_CAL apps=$TMB_APPS launch=$TMB_LAUNCH wm=$TMB_WM_MOVE/$TMB_WM_RESIZE/$TMB_WM_FOCUS status=$TMB_STATUS exec=$TMB_EXEC config=$TMB_CONFIG reload=$TMB_RELOAD"
  echo "[m1] chromium gate: FAIL"
fi
[ "$TMB_LATENCY" -eq 1 ] && echo "[m1] latency gate: PASS" || echo "[m1] latency gate: FAIL"

echo "[m1] ===== lock screen (Super+L, password, idle relock) ====="
printf 'lock.password = td\nlock.user = TDTEST\nanimations = true\nlock.idle-seconds = 2\nlock.backend = auto\n' >/etc/tmos/td-shell.conf
td-compositor --serve --socket wayland-td-lock --scanout --card /dev/dri/card0 \
  --inject-lock --inject-super-l >/tmp/lock-server.log 2>&1 &
LOCK_SRV_PID=$!
sleep 1
td-shell --panel --socket wayland-td-lock --height 24 --color 0xFF1E1E28 \
  >/tmp/lock-panel.log 2>&1 &
LOCK_PANEL_PID=$!
sleep 9
kill -TERM "$LOCK_PANEL_PID" 2>/dev/null || true
wait "$LOCK_PANEL_PID" 2>/dev/null
kill -TERM "$LOCK_SRV_PID" 2>/dev/null || true
for ((wi = 0; wi < 50; wi++)); do
  kill -0 "$LOCK_SRV_PID" 2>/dev/null || break
  sleep 0.1
done
kill -KILL "$LOCK_SRV_PID" 2>/dev/null || true
wait "$LOCK_SRV_PID" 2>/dev/null
echo "[m1] lock server log (tail):"
mapfile -t LSL < /tmp/lock-server.log 2>/dev/null
LSN=${#LSL[@]}
for ((i = (LSN > 14 ? LSN - 14 : 0); i < LSN; i++)); do echo "[m1]   ${LSL[$i]}"; done
echo "[m1] lock panel log:"
mapfile -t LLP < /tmp/lock-panel.log 2>/dev/null
for ((i = 0; i < ${#LLP[@]}; i++)); do echo "[m1]   ${LLP[$i]}"; done
LOCKED=0
UNLOCKED=0
IDLE=0
for ((i = 0; i < ${#LLP[@]}; i++)); do
  case "${LLP[$i]}" in
    *"lock: locked via super+l"*) LOCKED=1 ;;
    *"lock: unlock ok"*) UNLOCKED=1 ;;
    *"lock: locked via idle"*) IDLE=1 ;;
  esac
done
if [ "$LOCKED" -eq 1 ] && [ "$UNLOCKED" -eq 1 ] && [ "$IDLE" -eq 1 ]; then
  echo "[m1] lock gate: PASS (Super+L lock, password unlock, idle relock)"
else
  echo "[m1] lock gate: FAIL (super+l=$LOCKED unlock=$UNLOCKED idle=$IDLE)"
fi

echo "[m1] ===== td-session --run (start order, env, teardown) ====="
printf '#!/bin/sh\nprintf "%%s" "$XDG_CURRENT_DESKTOP" > /tmp/td-sess-env\ntrap "printf stopped > /tmp/td-sess-fake" TERM\nwhile :; do sleep 0.05; done\n' >/tmp/td-sess-fake.sh
chmod 0755 /tmp/td-sess-fake.sh
export XDG_RUNTIME_DIR=/tmp
td-session --run --seconds 3 \
  --add 'compositor=td-compositor --serve --socket wayland-td-sess' \
  --add 'shell=td-shell --panel --socket wayland-td-sess --height 24' \
  --add 'fake=/tmp/td-sess-fake.sh' \
  --wait-path /tmp/wayland-td-sess >/tmp/session.log 2>&1
echo "[m1] session log:"
mapfile -t SL < /tmp/session.log 2>/dev/null
for ((i = 0; i < ${#SL[@]}; i++)); do echo "[m1]   ${SL[$i]}"; done
SESS_ORDER=0
SESS_ENV=0
SESS_STOP=0
for ((i = 0; i < ${#SL[@]}; i++)); do
  case "${SL[$i]}" in
    *"session: start[0] compositor"*) SESS_ORDER=$((SESS_ORDER + 1)) ;;
    *"session: start[1] shell"*) SESS_ORDER=$((SESS_ORDER + 1)) ;;
    *"session: start[2] fake"*) SESS_ORDER=$((SESS_ORDER + 1)) ;;
    *"session: env XDG_CURRENT_DESKTOP=TD"*) SESS_ENV=1 ;;
    *"session: stopped 3"*) SESS_STOP=1 ;;
  esac
done
[ -f /tmp/td-sess-fake ] && SESS_STOP=$((SESS_STOP + 1))
if [ "$SESS_ORDER" -eq 3 ] && [ "$SESS_ENV" -eq 1 ] && [ "$SESS_STOP" -eq 2 ]; then
  echo "[m1] session gate: PASS (compositor->shell->fake, XDG_CURRENT_DESKTOP=TD, reverse teardown)"
else
  echo "[m1] session gate: FAIL (order=$SESS_ORDER env=$SESS_ENV stop=$SESS_STOP)"
fi

echo "[m1] ===== td-trayd --dump (StatusNotifier + MPRIS) ====="
td-trayd --dump --item 'app1/icon.png/Terminal/active' \
  --player org.mpris.MediaPlayer2.tmb \
  --active org.mpris.MediaPlayer2.tmb >/tmp/tray.log 2>&1
TRAY_RC=$?
echo "[m1] tray log:"
mapfile -t TL < /tmp/tray.log 2>/dev/null
for ((i = 0; i < ${#TL[@]}; i++)); do echo "[m1]   ${TL[$i]}"; done
TRAY_ITEMS=0
TRAY_PLAYER=0
TRAY_MENU=0
for ((i = 0; i < ${#TL[@]}; i++)); do
  case "${TL[$i]}" in
    *"item[0] id=app1"*) TRAY_ITEMS=1 ;;
    *"menu[0] | Close app"*) TRAY_MENU=1 ;;
    *"player[0] name=org.mpris.MediaPlayer2.tmb"*) TRAY_PLAYER=1 ;;
  esac
done
if [ "$TRAY_RC" -eq 0 ] && [ "$TRAY_ITEMS" -eq 1 ] && [ "$TRAY_MENU" -eq 1 ] && [ "$TRAY_PLAYER" -eq 1 ]; then
  echo "[m1] tray gate: PASS (item + menu + MPRIS player model)"
else
  echo "[m1] tray gate: FAIL (rc=$TRAY_RC items=$TRAY_ITEMS menu=$TRAY_MENU player=$TRAY_PLAYER)"
fi

echo "[m1] ===== td-audio-probe --dump (ALSA model) ====="
td-audio-probe --dump >/tmp/audio.log 2>&1
AUDIO_RC=$?
echo "[m1] audio log:"
mapfile -t AL < /tmp/audio.log 2>/dev/null
for ((i = 0; i < ${#AL[@]}; i++)); do echo "[m1]   ${AL[$i]}"; done
AUDIO_SCAN=0
AUDIO_TONE=0
for ((i = 0; i < ${#AL[@]}; i++)); do
  case "${AL[$i]}" in
    *"audio: pcm-scan "*|"audio: mixer-load "*) AUDIO_SCAN=1 ;;
    *"audio: tone rc=0 "*"energy="*) AUDIO_TONE=1 ;;
  esac
done
if [ "$AUDIO_RC" -eq 0 ] && [ "$AUDIO_SCAN" -eq 1 ] && [ "$AUDIO_TONE" -eq 1 ]; then
  echo "[m1] audio gate: PASS (PCM scan + mixer model + generated tone)"
else
  echo "[m1] audio gate: FAIL (rc=$AUDIO_RC scan=$AUDIO_SCAN tone=$AUDIO_TONE)"
fi

echo "[m1] ===== td-portal --dump (portal D-Bus surface) ====="
td-portal --dump >/tmp/portal.log 2>&1
PORTAL_RC=$?
echo "[m1] portal log (tail):"
mapfile -t PL < /tmp/portal.log 2>/dev/null
PLN=${#PL[@]}
for ((i = (PLN > 8 ? PLN - 8 : 0); i < PLN; i++)); do echo "[m1]   ${PL[i]}"; done
PORTAL_SURFACE=0
for ((i = 0; i < ${#PL[@]}; i++)); do
  case "${PL[$i]}" in
    *"surface: Properties.Get "*) PORTAL_SURFACE=1 ;;
    *"surface: queue push=1 close-cancelled=1"*) PORTAL_SURFACE=$((PORTAL_SURFACE + 1)) ;;
  esac
done
if [ "$PORTAL_RC" -eq 0 ] && [ "$PORTAL_SURFACE" -ge 2 ]; then
  echo "[m1] portal gate: PASS (version properties + request queue/close)"
else
  echo "[m1] portal gate: FAIL (rc=$PORTAL_RC surface=$PORTAL_SURFACE)"
fi

echo "[m1] ===== greeter --ui (layer-shell login screen) ====="
td-compositor --serve --socket wayland-td-greeter --scanout --card /dev/dri/card0 \
  --inject-lock >/tmp/greeter-server.log 2>&1 &
GR_SRV_PID=$!
sleep 1
td-greeter --ui --socket wayland-td-greeter --user TDTEST --password td \
  --session "td-session --run --seconds 3 --add 'compositor=td-compositor --serve --socket wayland-td-gsess' --add 'shell=td-shell --panel --socket wayland-td-gsess --height 24' --add 'fake=/tmp/td-sess-fake.sh' --wait-path /tmp/wayland-td-gsess" \
  >/tmp/greeter.log 2>&1 &
GR_PID=$!
GR_RC=1
for ((wi = 0; wi < 60; wi++)); do
  kill -0 "$GR_PID" 2>/dev/null || break
  sleep 0.1
done
if kill -0 "$GR_PID" 2>/dev/null; then
  GR_RC=124
else
  wait "$GR_PID"
  GR_RC=$?
fi
kill -KILL "$GR_PID" 2>/dev/null || true
kill -TERM "$GR_SRV_PID" 2>/dev/null || true
for ((wi = 0; wi < 50; wi++)); do
  kill -0 "$GR_SRV_PID" 2>/dev/null || break
  sleep 0.1
done
kill -KILL "$GR_SRV_PID" 2>/dev/null || true
wait "$GR_SRV_PID" 2>/dev/null
sleep 4
echo "[m1] greeter log:"
mapfile -t GL < /tmp/greeter.log 2>/dev/null
for ((i = 0; i < ${#GL[@]}; i++)); do echo "[m1]   ${GL[$i]}"; done
GR_LOGIN=0
GR_SPAWN=0
GR_SESS=0
for ((i = 0; i < ${#GL[@]}; i++)); do
  case "${GL[$i]}" in
    *"greeter: login ok user=TDTEST"*) GR_LOGIN=1 ;;
    *"greeter: session spawn user=TDTEST"*) GR_SPAWN=1 ;;
    *"session: start[0] compositor"*) GR_SESS=1 ;;
  esac
done
if [ "$GR_LOGIN" -eq 1 ] && [ "$GR_SPAWN" -eq 1 ] && [ "$GR_SESS" -eq 1 ] && [ "$GR_RC" -eq 0 ]; then
  echo "[m1] greeter gate: PASS (overlay login -> td-session handoff, session components started)"
else
  echo "[m1] greeter gate: FAIL (login=$GR_LOGIN spawn=$GR_SPAWN session=$GR_SESS rc=$GR_RC)"
fi

echo "[m1] ===== client end-to-end + FD-leak gate (3 clients) ====="
td-compositor --serve --socket wayland-td-it --scanout --card /dev/dri/card0 \
  >/tmp/it-server.log 2>&1 &
IT_PID=$!
sleep 1
shopt -s nullglob
fds_before=(/proc/$IT_PID/fd/*)
echo "[m1] compositor fds before clients: ${#fds_before[@]}"
IT_OK=0
for i in 1 2 3; do
  td-wayland-probe --socket wayland-td-it; rc=$?
  echo "[m1] probe $i rc=$rc"
  [ $rc -eq 0 ] || IT_OK=1
done
td-wayland-probe --socket wayland-td-it --panel; IT_PANEL_RC=$?
echo "[m1] panel probe rc=$IT_PANEL_RC"
sleep 1
fds_after=(/proc/$IT_PID/fd/*)
echo "[m1] compositor fds after clients: ${#fds_after[@]}"
if [ "${#fds_before[@]}" -ne "${#fds_after[@]}" ]; then
  echo "[m1] FD LEAK DETECTED"
  IT_OK=1
fi
kill -TERM "$IT_PID" 2>/dev/null || true
wait "$IT_PID"; echo "[m1] compositor rc=$?"
IT_LAYER=0
mapfile -t IT_LINES < /tmp/it-server.log 2>/dev/null
for ((i = 0; i < ${#IT_LINES[@]}; i++)); do
  case "${IT_LINES[$i]}" in
    *"layer:"*)
      echo "[m1]   ${IT_LINES[$i]}"
      case "${IT_LINES[$i]}" in
        *"exclusive top=24"*) IT_LAYER=1 ;;
      esac
      ;;
  esac
done
if [ $IT_OK -eq 0 ] && [ "$IT_LAYER" -eq 1 ] && [ $IT_PANEL_RC -eq 0 ]; then
  echo "[m1] integration gate: PASS (fds stable, layer exclusive top=24)"
else
  echo "[m1] integration gate: FAIL"
fi
echo "[m1] ===== done ====="

echo 1 > /proc/sys/kernel/sysrq 2>/dev/null || true
echo o > /proc/sysrq-trigger 2>/dev/null || true
sleep 5
exec sleep 3600
INIT
chmod 0755 "$STAGE/init"

# ----------------------------------------------------------------- pack
( cd "$STAGE" && find . | cpio -o -H newc --quiet | gzip -1 ) >"$OUT/initramfs.cpio.gz"
printf 'qemu-m1-guest: initramfs %s (%s)\n' "$OUT/initramfs.cpio.gz" \
  "$(du -h "$OUT/initramfs.cpio.gz" | cut -f1)"

((KEEP)) || true
if ((RUN == 0)); then
  printf 'qemu-m1-guest: --no-run; staged tree kept at %s\n' "$STAGE"
  exit 0
fi

# ------------------------------------------------------------------ run
printf 'qemu-m1-guest: starting QEMU (serial on stdout, %ss timeout)\n' "$QEMU_TIMEOUT"
set +e
timeout --foreground "$QEMU_TIMEOUT" qemu-system-x86_64 \
  -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 4096 \
  -kernel "$KERNEL" \
  -initrd "$OUT/initramfs.cpio.gz" \
  -append "console=ttyS0 rdinit=/init loglevel=5 panic=-1" \
  -device virtio-gpu-pci \
  -display none -serial stdio -monitor none -no-reboot -net none \
  2>&1 | tee "$OUT/serial.log"
rc=${PIPESTATUS[0]}
set -e
printf 'qemu-m1-guest: QEMU exited rc=%s (log: %s)\n' "$rc" "$OUT/serial.log"
((KEEP)) || rm -rf "$STAGE"
