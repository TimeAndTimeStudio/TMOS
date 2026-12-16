#!/usr/bin/env bash
# Owner: Time And Time Studio
# m9-acceptance.sh — M9 acceptance summary for the QEMU evidence we have.
#
# Reads a qemu-m1-guest.sh log (the in-memory desktop stack) and, when given
# --desktop-log, a qemu-m8-desktop.sh log (the installed systemd image).  It
# checks that every gate line is PASS, then prints a machine-readable summary.
# Hardware gates (AMD RX 6600, Intel N100, DRM content, soak) are reported as
# NOT RUN: this tool never turns QEMU output into a hardware claim.
#
# Usage: m9-acceptance.sh [--log FILE] [--desktop-log FILE] [--json FILE]
# Env: QEMU_LOG (default: most recent /tmp/qemu-*.log)
set -euo pipefail

LOG=""
DLOG=""
JSON=""
while (($#)); do
  case "$1" in
    --log)
      LOG="$2"
      shift 2
      ;;
    --desktop-log)
      DLOG="$2"
      shift 2
      ;;
    --json)
      JSON="$2"
      shift 2
      ;;
    *)
      printf 'usage: %s [--log FILE] [--desktop-log FILE] [--json FILE]\n' "$0" >&2
      exit 2
      ;;
  esac
done
if [[ -z "$LOG" ]]; then
  if [[ -n "${QEMU_LOG:-}" ]]; then
    LOG="$QEMU_LOG"
  else
    LOG="$(ls -t /tmp/qemu-*.log 2>/dev/null | head -1 || true)"
  fi
fi
[[ -n "$LOG" && -f "$LOG" ]] || {
  printf 'm9-acceptance: no QEMU log (pass --log FILE)\n' >&2
  exit 2
}

# Gate ids must appear as "<id> gate: PASS".
GATES=(hotplug egl chromium latency lock session portal greeter tray audio
       integration)
pass=0
fail=0
declare -a missing=()
for g in "${GATES[@]}"; do
  if grep -q "^\[m1\] ${g} gate: PASS" "$LOG"; then
    pass=$((pass + 1))
  else
    fail=$((fail + 1))
    missing+=("$g")
  fi
done

# The installed-image desktop gate runs inside systemd, not the initramfs, and
# ends with a RESULT marker instead of a "<name> gate:" line.
desktop_state="not-run"
if [[ -n "$DLOG" ]]; then
  [[ -f "$DLOG" ]] || { printf 'm9-acceptance: missing desktop log %s\n' \
    "$DLOG" >&2; exit 2; }
  if grep -q '\[desk\] RESULT PASS' "$DLOG"; then
    desktop_state="pass"
    pass=$((pass + 1))
  else
    desktop_state="fail"
    fail=$((fail + 1))
    missing+=("installed-desktop")
  fi
fi

tests=""
if [[ -f "$LOG" ]]; then
  tests="$(grep -c 'test: .* PASS' "$LOG" 2>/dev/null || true)"
fi

printf 'acceptance: qemu log=%s gates=%d/%d\n' "$LOG" "$pass" \
  "$(( ${#GATES[@]} + (${#DLOG} > 0 ? 1 : 0) ))"
if ((fail > 0)); then
  printf 'acceptance: missing gates: %s\n' "${missing[*]}" >&2
fi
printf 'acceptance: installed-desktop (systemd image) = %s\n' "$desktop_state"
printf 'acceptance: fixture = module tests via `make verify` (separate)\n'
printf 'acceptance: hardware = NOT RUN (AMD RX 6600 / Intel N100, DRM content, soak)\n'
printf 'acceptance: qemu = %s\n' "$((fail == 0 ? 1 : 0))"

if [[ -n "$JSON" ]]; then
  {
    printf '{\n  "log": "%s",\n  "gates": [\n' "$LOG"
    first=1
    for g in "${GATES[@]}"; do
      if grep -q "^\[m1\] ${g} gate: PASS" "$LOG"; then st=true; else st=false; fi
      ((first)) || printf ',\n'
      first=0
      printf '    {"id": "%s", "pass": %s}' "$g" "$st"
    done
    if [[ -n "$DLOG" ]]; then
      printf ',\n    {"id": "installed-desktop", "pass": %s}' \
        "$([[ $desktop_state == pass ]] && echo true || echo false)"
    fi
    printf '\n  ],\n  "qemu_pass": %s,\n  "hardware_pass": false\n}\n' \
      "$((fail == 0 ? 1 : 0))"
  } >"$JSON"
  printf 'acceptance: json=%s\n' "$JSON"
fi

((fail == 0))