#!/usr/bin/env bash
# Owner: Time And Time Studio
# qemu-m8-desktop.sh — boot the installed *desktop* image under QEMU and prove
# the session works, not just that the payload is installed.
#
# The image is composed with M8_DESKTOP=1: systemd (PID 1) starts td-session,
# which starts td-compositor --auto (real KMS modeset + page flips through
# Mesa lavapipe) and the td-shell top bar.  QEMU exposes a virtio-gpu and a
# virtio keyboard/tablet; the host injects a pointer click and a key through
# QMP while the guest check is waiting, and the guest verifies that the events
# arrived through /dev/input and that the shell reacted (Overview opened).
#
# Usage: qemu-m8-desktop.sh [--no-run] [--keep] [--negative] [--interactive] [--full]
#   --negative     boot the same image but inject no input; the guest must then
#                  report RESULT FAIL for the input checks.  This proves the gate
#                  is not passing because nothing ran.
#   --full         compose a full Fedora-based GNOME-free rootfs with
#                  tools/td-full-rootfs.sh instead of the host-binary M8 tree.
#   --interactive  boot the image straight to multi-user.target on a visible
#                  QEMU display (TD_QEMU_DISPLAY, default gtk) with no check
#                  unit and no auto poweroff: the desktop is there to use.
# Env:
#   KVER             kernel to boot (default: uname -r)
#   TD_QEMU_OUT      scratch dir (default: /tmp/opencode/qemu-m8-desktop)
#   TD_DESKTOP_TREE  reuse an already assembled tree (skips m8-rootfs.sh)
#   QEMU_TIMEOUT     seconds before QEMU is killed (default: 420; 0 = no limit
#                    in interactive mode)
#   TD_QEMU_DISPLAY  display backend for --interactive (default: gtk)
#   M8_DISK_MB       root image size floor (default: 768)
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
KVER="${KVER:-$(uname -r)}"
OUT="${TD_QEMU_OUT:-/tmp/opencode/qemu-m8-desktop}"
QEMU_TIMEOUT="${QEMU_TIMEOUT:-420}"

RUN=1
KEEP=0
NEGATIVE=0
INTERACTIVE=0
FULL=0
while (($#)); do
  case "$1" in
    --no-run) RUN=0 ;;
    --keep) KEEP=1 ;;
    --negative) NEGATIVE=1 ;;
    --interactive) INTERACTIVE=1 ;;
    --full) FULL=1 ;;
    *) printf 'usage: %s [--no-run] [--keep] [--negative] [--interactive] [--full]\n' \
         "$0" >&2; exit 2 ;;
  esac
  shift
done

die() { printf 'qemu-m8-desktop: %s\n' "$*" >&2; exit 1; }

command -v qemu-system-x86_64 >/dev/null || die 'qemu-system-x86_64 not found'
command -v mke2fs >/dev/null || die 'mke2fs not found'
command -v python3 >/dev/null || die 'python3 not found (QMP input)'
KERNEL="/boot/vmlinuz-$KVER"
[[ -r "$KERNEL" ]] || die "kernel not readable: $KERNEL"

mkdir -p "$OUT"
TREE="$OUT/rootfs"
IMAGE="$OUT/rootfs.img"
SERIAL="$OUT/serial.log"
QMP="$OUT/qmp.sock"

if [[ -n "${TD_DESKTOP_TREE:-}" ]]; then
  TREE="$TD_DESKTOP_TREE"
  printf 'qemu-m8-desktop: reusing tree %s\n' "$TREE"
elif ((FULL)); then
  TD_RPM_CACHE="${TD_RPM_CACHE:-/tmp/opencode/td-rpm-cache}" KVER="$KVER" \
    bash "$TD_ROOT/tools/td-full-rootfs.sh" "$TREE"
else
  M8_DESKTOP=1 KVER="$KVER" bash "$TD_ROOT/tools/m8-rootfs.sh" "$TREE"
fi
if ((FULL)); then
  M8_MIN_SIZE_MB="${M8_DISK_MB:-1536}" \
    bash "$TD_ROOT/tools/m8-image.sh" "$TREE" "$IMAGE"
else
  M8_MIN_SIZE_MB="${M8_DISK_MB:-768}" \
    bash "$TD_ROOT/tools/m8-image.sh" "$TREE" "$IMAGE"
fi

APPEND="root=/dev/vda rootfstype=ext4 rootwait rw console=ttyS0 loglevel=5 selinux=0"
APPEND+=" panic=-1 systemd.show_status=1 systemd.journald.forward_to_console=1"
if ((INTERACTIVE)); then
  if ((FULL)); then
    # Full image: boot the real desktop target but mask the boot-check unit so
    # the machine stays up for manual clicking.
    APPEND+=" systemd.unit=tmos-m8.target systemd.mask=tmos-test.service"
  else
    # Minimal image: no tmos-m8.target, so the check unit/poweroff stays out.
    APPEND+=" systemd.unit=multi-user.target"
  fi
else
  APPEND+=" systemd.unit=tmos-m8.target"
fi

if ((RUN == 0)); then
  printf 'qemu-m8-desktop: --no-run; image at %s\n' "$IMAGE"
  printf 'qemu-m8-desktop: append: %s\n' "$APPEND"
  exit 0
fi

if ((INTERACTIVE)); then
  DISP="${TD_QEMU_DISPLAY:-gtk}"
  printf 'qemu-m8-desktop: interactive desktop on display %s\n' "$DISP"
  printf 'qemu-m8-desktop: close the QEMU window to end (serial on stdin/stdout)\n'
  set +e
  if [[ "${QEMU_TIMEOUT:-420}" == "0" ]]; then
    qemu-system-x86_64 \
      -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 3072 \
      -kernel "$KERNEL" \
      -drive if=virtio,format=raw,file="$IMAGE" \
      -append "$APPEND" \
      -device virtio-vga \
      -device virtio-keyboard-pci \
      -device virtio-tablet-pci \
      -device AC97,audiodev=snd0 \
      -audiodev none,id=snd0 \
      -display "$DISP" -serial stdio -monitor none -no-reboot -net none
  else
    timeout --foreground "$QEMU_TIMEOUT" qemu-system-x86_64 \
      -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 3072 \
      -kernel "$KERNEL" \
      -drive if=virtio,format=raw,file="$IMAGE" \
      -append "$APPEND" \
      -device virtio-vga \
      -device virtio-keyboard-pci \
      -device virtio-tablet-pci \
      -device AC97,audiodev=snd0 \
      -audiodev none,id=snd0 \
      -display "$DISP" -serial stdio -monitor none -no-reboot -net none
  fi
  rc=$?
  set -e
  printf 'qemu-m8-desktop: interactive run ended rc=%s\n' "$rc"
  ((KEEP)) || rm -rf "$TREE"
  ((rc == 124)) && exit 0
  exit "$rc"
fi

rm -f "$SERIAL" "$QMP"
printf 'qemu-m8-desktop: booting desktop image (%ss timeout%s)\n' \
  "$QEMU_TIMEOUT" "$( ((NEGATIVE)) && echo ', negative control' || true)"
set +e
timeout --foreground "$QEMU_TIMEOUT" qemu-system-x86_64 \
  -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 3072 \
  -kernel "$KERNEL" \
  -drive if=virtio,format=raw,file="$IMAGE" \
  -append "$APPEND" \
  -device virtio-gpu-pci \
  -device virtio-keyboard-pci \
  -device virtio-tablet-pci \
  -device AC97,audiodev=snd0 \
  -audiodev none,id=snd0 \
  -display none -serial "file:$SERIAL" \
  -qmp "unix:$QMP,server=on,wait=off" -no-reboot -net none \
  >"$OUT/qemu.log" 2>&1 &
QEMU_PID=$!
set -e

# Wait for the guest's input window, then inject through QMP.  The check script
# sleeps 20 s after this marker, which is far longer than the injection needs.
# The negative control deliberately skips this block.
logins_done=0
logout_sent=0
shortcut_sent=0
search_sent=0
settings_open_sent=0
settings_toggle_sent=0
tray_sent=0
portal_sent=0
portal_multi_sent=0
tray_menu_sent=0
portal_dir_sent=0
portal_filter_sent=0
media_sent=0
mpris_sent=0
clipboard_sent=0
polkit_sent=0
workspace_sent=0
if ((NEGATIVE)); then
  printf 'qemu-m8-desktop: negative control — desktop input will not be injected\n'
fi
# One loop drives the whole boot.  Each action waits for a guest marker (or the
# Overview console marker), so keys are never sent before the layer owns the
# keyboard: login x2, Overview search, Settings, logout.
for _ in $(seq 1 5400); do
  logins="$(grep -c '\[desk\] login ready' "$SERIAL" 2>/dev/null || true)"
  if ((logins > logins_done)); then
    printf 'qemu-m8-desktop: typing login password through QMP (%s)\n' "$logins"
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --login; then
      logins_done=$logins
    fi
  fi
  if ((NEGATIVE == 0 && shortcut_sent == 0)) &&
     grep -q '\[desk\] shortcuts ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: sending shortcut keys through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --shortcuts; then
      shortcut_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && search_sent == 0)) &&
     grep -q '\[desk\] input window ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: searching and launching through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --search; then
      search_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && tray_sent == 0)) &&
     grep -q '\[desk\] tray ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: clicking the tray tile through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --tray; then
      tray_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && portal_sent == 0)) &&
     grep -q '\[desk\] portal ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: accepting the portal dialog through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --portal-dialog; then
      portal_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && portal_multi_sent == 0)) &&
     grep -q '\[desk\] portal multi ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: selecting two portal rows through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --portal-multi; then
      portal_multi_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && workspace_sent == 0)) &&
     grep -q '\[desk\] workspace ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: switching workspace through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --workspace; then
      workspace_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && polkit_sent == 0)) &&
     grep -q '\[desk\] polkit ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: typing the polkit password through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --polkit; then
      polkit_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && clipboard_sent == 0)) &&
     grep -q '\[desk\] clipboard ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: opening clipboard history through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --clipboard; then
      clipboard_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && mpris_sent == 0)) &&
     grep -q '\[desk\] mpris ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: clicking the MPRIS area through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --mpris; then
      mpris_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && media_sent == 0)) &&
     grep -q '\[desk\] audio ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: sending media keys through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --media; then
      media_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && portal_filter_sent == 0)) &&
     grep -q '\[desk\] portal filter ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: accepting the filtered portal row through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --portal-filter; then
      portal_filter_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && portal_dir_sent == 0)) &&
     grep -q '\[desk\] portal dir ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: browsing the portal subdirectory through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --portal-dir; then
      portal_dir_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && tray_menu_sent == 0)) &&
     grep -q '\[desk\] tray menu ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: opening the tray menu through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --tray-menu; then
      tray_menu_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && settings_open_sent == 0)) &&
     grep -q '\[desk\] settings ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: opening Settings search through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --settings-open; then
      settings_open_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && settings_open_sent == 1 && settings_toggle_sent == 0)) &&
     grep -q 'td-settings: window up' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: toggling Settings row through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --settings-toggle; then
      settings_toggle_sent=1
    fi
  fi
  if ((NEGATIVE == 0 && logout_sent == 0)) &&
     grep -q '\[desk\] logout ready' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: logging out through QMP\n'
    if python3 "$TD_ROOT/tools/qmp-input.py" "$QMP" --logout; then
      logout_sent=1
    fi
  fi
  if ! kill -0 "$QEMU_PID" 2>/dev/null; then
    break
  fi
  sleep 0.1
done

set +e
wait "$QEMU_PID"
rc=$?
set -e
printf 'qemu-m8-desktop: QEMU exited rc=%s (serial: %s)\n' "$rc" "$SERIAL"

status=0
if ((NEGATIVE)); then
  if grep -q '\[desk\] RESULT PASS' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: NEGATIVE CONTROL FAILED — guest passed without input\n' >&2
    status=1
  elif grep -q '\[desk\] FAIL input-motion' "$SERIAL" 2>/dev/null; then
    printf 'qemu-m8-desktop: negative control failed as designed (no input -> input checks FAIL)\n'
    grep -E '\[desk\] (FAIL|RESULT)' "$SERIAL" || true
  else
    printf 'qemu-m8-desktop: negative control produced no input-motion FAIL\n' >&2
    status=1
  fi
elif ! grep -q '\[desk\] RESULT PASS' "$SERIAL" 2>/dev/null; then
  printf 'qemu-m8-desktop: desktop checks FAILED\n' >&2
  grep -E '\[desk\]|systemd\[1\]: (Failed|Timed out)|td-session|td-compositor' \
    "$SERIAL" | tail -80 >&2 || true
  status=1
else
  checks=$(grep -c '\[desk\] PASS' "$SERIAL" || true)
  printf 'qemu-m8-desktop: %s desktop checks passed on the booted system\n' \
    "$checks"
  grep -E '\[desk\] (PASS (scanout|panel|evdev|input|overview|app)|frame:|input:)' \
    "$SERIAL" || true
fi
((KEEP)) || rm -rf "$TREE"
exit "$status"