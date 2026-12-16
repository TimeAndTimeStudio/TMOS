#!/usr/bin/env bash
# Owner: Time And Time Studio
# run-tool-tests.sh — negative tests for the M0 tooling.
#
# Proves the DoD claims with real runs:
#   * validate-module-conf.sh rejects a missing dependency
#   * validate-module-conf.sh rejects a dependency cycle
#   * check-deps.sh rejects an artifact that links a forbidden library
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
T="${TMPDIR:-/tmp}/td-tools.XXXXXX"
T="$(mktemp -d "$T")"
trap 'rm -rf "$T"' EXIT

fails=0
note() { printf 'tool-test: %s\n' "$*"; }

mk_module() { # <root> <name> <deps>
  local root="$1" name="$2" deps="$3"
  mkdir -p "$root/$name/src" "$root/$name/tests"
  printf '0.1.0\n' > "$root/$name/Version"
  for s in build pack update; do printf '#!/bin/sh\n' > "$root/$name/$s.sh"; done
  {
    printf 'name = %s\nkind = prog\nversion = 0.1.0\n' "$name"
    printf 'provides = %s\ndeps = %s\nservices =\n' "$name" "$deps"
    printf 'degrade-note = test fixture\n'
  } > "$root/$name/module.conf"
}

# 1) real modules validate cleanly
if bash "$TD_ROOT/tools/validate-module-conf.sh" >/dev/null 2>&1; then
  note "PASS real modules validate"
else
  note "FAIL real modules validate"; fails=$((fails+1))
fi

# 2) missing dependency is rejected
r="$T/missing"; mk_module "$r" "td-a" ""; mk_module "$r" "td-b" "td-ghost"
if TD_MODULES_ROOT="$r" bash "$TD_ROOT/tools/validate-module-conf.sh" >"$T/missing.log" 2>&1; then
  note "FAIL missing dep was accepted"; fails=$((fails+1))
else
  grep -q "which no module provides" "$T/missing.log" \
    && note "PASS missing dep rejected" \
    || { note "FAIL wrong error: $(cat "$T/missing.log")"; fails=$((fails+1)); }
fi

# 3) dependency cycle is rejected
r="$T/cycle"; mk_module "$r" "td-a" "td-b"; mk_module "$r" "td-b" "td-a"
if TD_MODULES_ROOT="$r" bash "$TD_ROOT/tools/validate-module-conf.sh" >"$T/cycle.log" 2>&1; then
  note "FAIL cycle was accepted"; fails=$((fails+1))
else
  grep -qi "cycle" "$T/cycle.log" \
    && note "PASS cycle rejected" \
    || { note "FAIL wrong error: $(cat "$T/cycle.log")"; fails=$((fails+1)); }
fi

# 3b) an unresolvable pkgconfig module is rejected
if command -v pkg-config >/dev/null 2>&1; then
  r="$T/pkgconf"; mk_module "$r" "td-pc" ""
  printf 'pkgconfig = td-no-such-pkg-config-xyz\n' >> "$r/td-pc/module.conf"
  if TD_MODULES_ROOT="$r" bash "$TD_ROOT/tools/validate-module-conf.sh" >"$T/pc.log" 2>&1; then
    note "FAIL bad pkgconfig was accepted"; fails=$((fails+1))
  else
    grep -q "not found" "$T/pc.log" \
      && note "PASS bad pkgconfig rejected" \
      || { note "FAIL wrong error: $(cat "$T/pc.log")"; fails=$((fails+1)); }
  fi
else
  note "SKIP pkgconfig test (pkg-config not present)"
fi

# 4) check-deps rejects a forbidden library (libcairo)
r="$T/deps"; mk_module "$r" "td-bad" ""
mkdir -p "$r/td-bad/build"
cairo="$(ldconfig -p 2>/dev/null | awk '/libcairo\.so\.2 /{print $NF; exit}' || true)"
if [[ -n "$cairo" && -e "$cairo" ]]; then
  printf 'int td_bad_selftest(void){return 0;}\n' > "$T/bad.c"
  cc -shared -fPIC -Wl,-soname,libtd-bad.so.1 "$T/bad.c" -o "$r/td-bad/build/libtd-bad.so.1" "$cairo"
  if TD_MODULES_ROOT="$r" bash "$TD_ROOT/tools/check-deps.sh" >"$T/deps.log" 2>&1; then
    note "FAIL forbidden lib was accepted"; fails=$((fails+1))
  else
    grep -q "forbidden library libcairo" "$T/deps.log" \
      && note "PASS forbidden lib rejected" \
      || { note "FAIL wrong error: $(cat "$T/deps.log")"; fails=$((fails+1)); }
  fi
else
  note "SKIP forbidden-lib test (libcairo not present)"
fi

# 5) check-deps accepts the real build (if present)
if ls "$TD_ROOT"/modules/*/build >/dev/null 2>&1; then
  if bash "$TD_ROOT/tools/check-deps.sh" >/dev/null 2>&1; then
    note "PASS real build allow-ABI clean"
  else
    note "FAIL real build has violations"; fails=$((fails+1))
  fi
fi

# 6) pack/update round trip + pinned-version guard (needs a built module)
if [[ -d "$TD_ROOT/modules/libtd-core/build" ]]; then
  D="$T/dest"; mkdir -p "$D"
  if DESTDIR="$D" bash "$TD_ROOT/tools/module-update.sh" "$TD_ROOT/modules/libtd-core" >/dev/null 2>&1 \
     && [[ -f "$D/usr/lib/td/libtd-core.so.1" ]] && [[ ! -f "$D/usr/lib/td/exports.map" ]]; then
    note "PASS update installs artifacts, excludes exports.map"
  else
    note "FAIL update install"; fails=$((fails+1))
  fi
  printf '{\n  "libtd-core": "9.9.9"\n}\n' > "$T/bad.json"
  if DESTDIR="$D" TD_VERSIONS="$T/bad.json" bash "$TD_ROOT/tools/module-update.sh" "$TD_ROOT/modules/libtd-core" >/dev/null 2>&1; then
    note "FAIL version pin mismatch accepted"; fails=$((fails+1))
  else
    note "PASS update rejects version pin mismatch"
  fi
fi

if [[ $fails -gt 0 ]]; then
  printf 'tool-test: FAILED (%d)\n' "$fails" >&2
  exit 1
fi
printf 'tool-test: OK\n'
