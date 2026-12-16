#!/usr/bin/env bash
# Owner: Time And Time Studio
# td-hw-gate.sh — bare-metal TD desktop gate for one DRM card.
#
# Runs the installed session (td-session --desktop = compositor --auto + panel)
# against real KMS/Vulkan/evdev hardware, then checks the same markers the QEMU
# gate checks: first page flip, composited frame hash, panel geometry, evdev
# devices, and real input (the tester moves the pointer / presses keys while
# the script prompts).
#
# This is intentionally separate from the QEMU images: it must not run while
# GNOME/GDM holds DRM master.  Use --dry-run to see the card, GPU and whether
# the session is currently blocked.
#
# Usage: td-hw-gate.sh [--seconds N] [--card PATH] [--log FILE] [--dry-run]
# Env: TD_HW_ALLOW_MASTER=1 overrides the holder check (only if you know the
#      other display server will not fight over the card).
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
SECONDS_RUN=60
CARD=""
LOG="${TMPDIR:-/tmp}/td-hw-gate.log"
DRY=0
while (($#)); do
  case "$1" in
    --seconds) SECONDS_RUN="${2:?}"; shift 2 ;;
    --card) CARD="${2:?}"; shift 2 ;;
    --log) LOG="${2:?}"; shift 2 ;;
    --dry-run) DRY=1; shift ;;
    -h|--help) sed -n '2,20p' "$0"; exit 0 ;;
    *) printf 'usage: %s [--seconds N] [--card PATH] [--log FILE] [--dry-run]\n' "$0" >&2; exit 2 ;;
  esac
done

export PATH="$TD_ROOT/modules/td-session/build:$TD_ROOT/modules/td-compositor/build:$TD_ROOT/modules/td-shell/build:$PATH"
export LD_LIBRARY_PATH="$(find "$TD_ROOT/modules" -maxdepth 2 -name build -type d | paste -sd: -)"

die() { printf 'td-hw-gate: %s\n' "$*" >&2; exit 2; }

[[ -x "$TD_ROOT/modules/td-session/build/td-session" ]] || die 'build TD first (make)'

if [[ -z "$CARD" ]]; then
  for c in /dev/dri/card*; do
    [[ -e "$c" ]] || continue
    CARD="$c"
    break
  done
fi
[[ -n "$CARD" && -e "$CARD" ]] || die 'no /dev/dri/card* (is the GPU bound?)'

basename_card="$(basename "$CARD")"
dev="/sys/class/drm/$basename_card/device"
vendor="$(cat "$dev/vendor" 2>/dev/null || echo '?')"
device="$(cat "$dev/device" 2>/dev/null || echo '?')"
driver="$(basename "$(readlink -f "$dev/driver")" 2>/dev/null || echo '?')"
printf 'td-hw-gate: card=%s vendor=%s device=%s driver=%s\n' \
  "$CARD" "$vendor" "$device" "$driver"
for conn in /sys/class/drm/"$basename_card"-*/status; do
  [[ -e "$conn" ]] || continue
  printf 'td-hw-gate: %s %s\n' "$(basename "$(dirname "$conn")")" \
    "$(cat "$conn")"
done

# Who holds the card? DRM master can only be taken by one client.
holders=""
command -v fuser >/dev/null 2>&1 && \
  holders="$(fuser "$CARD" 2>/dev/null | tr -s ' ' ' ' || true)"
other=""
for proc in gnome-shell gdm Xwayland mutter weston sway; do
  pgrep -x "$proc" >/dev/null 2>&1 && other+=" $proc"
done
if [[ -n "$holders$other" && "${TD_HW_ALLOW_MASTER:-0}" != 1 ]]; then
  printf 'td-hw-gate: BLOCKED: the card is in use (fuser=[%s] processes=[%s])\n' \
    "${holders# }" "${other# }" >&2
  printf 'td-hw-gate: stop the graphical session (or switch to a text VT and\n' >&2
  printf 'td-hw-gate: stop gdm) before running the hardware gate.\n' >&2
  exit 3
fi
if [[ "${EUID:-$(id -u)}" != 0 ]]; then
  printf 'td-hw-gate: note: not root; DRM master and /dev/input are normally\n' >&2
  printf 'td-hw-gate: root-only for a local session (video/input groups vary).\n' >&2
fi

if ((DRY)); then
  printf 'td-hw-gate: dry-run OK (session not started)\n'
  exit 0
fi

rt="$(mktemp -d "${TMPDIR:-/tmp}/td-hw-rt.XXXXXX")"
chmod 0700 "$rt"
export XDG_RUNTIME_DIR="$rt"
: >"$LOG"
printf 'td-hw-gate: starting td-session --desktop for %ss (log %s)\n' \
  "$SECONDS_RUN" "$LOG"
td-session --desktop --seconds "$SECONDS_RUN" >"$LOG" 2>&1 &
pid=$!

pass=0
fail=0
ok() { printf 'td-hw-gate: PASS %s\n' "$1"; pass=$((pass + 1)); }
bad() { printf 'td-hw-gate: FAIL %s -- %s\n' "$1" "$2"; fail=$((fail + 1)); }

for _ in $(seq 1 400); do
  grep -q 'td-shell: panel up' "$LOG" 2>/dev/null && break
  kill -0 "$pid" 2>/dev/null || break
  sleep 0.1
done
grep -q 'scanout: first page flip' "$LOG" && ok scanout-flip || \
  bad scanout-flip "no page flip (see $LOG)"
if grep -qE 'scanout: frame [0-9]+x[0-9]+ nonblack=[1-9]' "$LOG"; then
  ok scanout-pixels
  grep -oE 'scanout: frame [^ ]* nonblack=[0-9]+ hash=[0-9a-f]+' "$LOG" | head -1
else
  bad scanout-pixels "no non-black frame"
fi
if grep -qE 'td-shell: panel up \([0-9]+x24' "$LOG"; then
  ok panel-up
  grep -oE 'td-shell: panel up \([^)]*\)' "$LOG" | head -1
else
  bad panel-up "panel did not map"
fi
if grep -qE 'input: evdev [1-9][0-9]*/[0-9]+ device' "$LOG"; then
  ok evdev-open
else
  bad evdev-open "no input device opened"
fi

printf 'td-hw-gate: move the pointer and press a key now (15s)\n'
for _ in $(seq 1 150); do
  if grep -q 'input: evdev key' "$LOG" && grep -q 'input: evdev motion' "$LOG"; then
    break
  fi
  sleep 0.1
done
grep -q 'input: evdev motion' "$LOG" && ok input-motion || \
  bad input-motion "no pointer motion reached the compositor"
grep -q 'input: evdev key' "$LOG" && ok input-key || \
  bad input-key "no key reached the compositor"

wait "$pid" 2>/dev/null || true
rm -rf "$rt"
printf 'td-hw-gate: %d passed, %d failed\n' "$pass" "$fail"
grep -oE 'input: evdev totals [^\n]*' "$LOG" | tail -1 || true
((fail == 0))