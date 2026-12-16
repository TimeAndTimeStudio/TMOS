#!/usr/bin/env bash
# asan-test.sh [module_dir ...] — build and run module tests under
# AddressSanitizer with leak detection enabled.
#
# No packages are installed: an existing ASan runtime must be reachable by the
# chosen compiler.  On hosts where the system clang/gcc lacks the sanitizer
# runtime, point TD_ASAN_RESOURCE_DIR at an existing LLVM resource directory
# (e.g. one shipped with another build) and it will be passed with a matching
# --target.  This is a leak/memory-safety aid, not part of `make verify`.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

CC="${TD_ASAN_CC:-clang}"
CFLAGS=(-std=c17 -O1 -g -Wall -Wextra -Werror -D_GNU_SOURCE -fsanitize=address)
san_opts=()
if [[ -n "${TD_ASAN_RESOURCE_DIR:-}" ]]; then
  san_opts=(--target=x86_64-unknown-linux-gnu -resource-dir "$TD_ASAN_RESOURCE_DIR")
fi

tmp="$(mktemp -d "${TMPDIR:-/tmp}/td-asan.XXXXXX")"
trap 'rm -rf "$tmp"' EXIT

# Probe that the sanitizer runtime links and runs.
printf 'int main(void){return 0;}\n' > "$tmp/probe.c"
if ! "$CC" "${san_opts[@]}" -fsanitize=address "$tmp/probe.c" -o "$tmp/probe" \
    2>"$tmp/probe.err" || ! "$tmp/probe" >/dev/null 2>&1; then
  echo "asan-test: no working ASan runtime for '$CC'." >&2
  sed 's/^/  /' "$tmp/probe.err" >&2 || true
  echo "asan-test: set TD_ASAN_RESOURCE_DIR to an LLVM resource dir." >&2
  exit 2
fi

if [[ $# -gt 0 ]]; then
  dirs=("$@")
else
  dirs=( "$TD_ROOT"/modules/*/ )
fi

runtime_path=""
while IFS= read -r mdir; do
  [[ -d "$mdir/build" ]] && runtime_path+="$mdir/build:"
done < <(td_module_dirs "$TD_ROOT")
runtime_path+="${LD_LIBRARY_PATH:-}"

# Suppress the Vulkan ICD's one-time thread-local init leak (not our code) so
# `make asan` stays green; see tools/lsan.supp.  LSAN_OPTIONS is separate from
# the ASAN_OPTIONS set below (this runtime rejects `leak:` in ASAN_OPTIONS).
if [[ -f "$HERE/lsan.supp" ]]; then
  if [[ -n "${LSAN_OPTIONS:-}" ]]; then
    export LSAN_OPTIONS="$LSAN_OPTIONS:suppressions=$HERE/lsan.supp"
  else
    export LSAN_OPTIONS="suppressions=$HERE/lsan.supp"
  fi
fi

total=0
failed=0
for raw in "${dirs[@]}"; do
  dir="$(cd -- "$raw" && pwd)"
  conf="$dir/module.conf"
  [[ -f "$conf" ]] || continue
  name="$(td_conf_get "$conf" name)"
  kind="$(td_conf_get "$conf" kind)"
  mapfile -t tests < <(find "$dir/tests" -maxdepth 1 -name 'test-*.c' 2>/dev/null | sort)
  [[ ${#tests[@]} -eq 0 ]] && continue

  incs=(-I"$dir/src" -I"$dir/tests" -I"$TD_ROOT/tools")
  [[ -d "$dir/include" ]] && incs+=(-I"$dir/include")
  libs=(-L"$dir/build" -Wl,-rpath,"$dir/build")
  [[ "$kind" == "lib" ]] && libs+=("-l${name#lib}")
  while IFS= read -r dep; do
    [[ -z "$dep" ]] && continue
    depdir="$TD_ROOT/modules/$dep"
    [[ -d "$depdir" ]] || continue
    [[ -d "$depdir/src" ]] && incs+=(-I"$depdir/src")
    [[ -d "$depdir/include" ]] && incs+=(-I"$depdir/include")
    if [[ "$(td_conf_get "$depdir/module.conf" kind)" == "lib" ]]; then
      libs+=(-L"$depdir/build" "-l${dep#lib}")
    fi
  done < <(td_conf_list "$conf" deps)
  # System libs from pkgconfig + test-only test-pkgconfig.
  for key in pkgconfig test-pkgconfig; do
    while IFS= read -r pc; do
      [[ -z "$pc" ]] && continue
      # shellcheck disable=SC2207  # intentional word-splitting of pkg-config output
      incs+=($(pkg-config --cflags "$pc"))
      # shellcheck disable=SC2207
      libs+=($(pkg-config --libs "$pc"))
    done < <(td_conf_list "$conf" "$key")
  done
  while IFS= read -r mdir; do
    [[ -d "$mdir/build" ]] && libs+=(-Wl,-rpath-link,"$mdir/build")
  done < <(td_module_dirs "$TD_ROOT")

  # Mock aux shared objects (tests/aux) for dlopen-based tests.
  auxdir="$tmp/aux"; mkdir -p "$auxdir"
  if [[ -d "$dir/tests/aux" ]]; then
    for a in "$dir/tests/aux"/*.c; do
      [[ -e "$a" ]] || continue
      cc -std=c17 -O1 -g -Wall -Wextra -Werror -fPIC -shared "$a" \
        -o "$auxdir/$(basename "${a%.c}").so"
    done
  fi
  export TD_TEST_AUX_DIR="$auxdir"
  export TD_TEST_MODULE_DIR="$dir"

  # Wayland protocol codegen for tests (client headers + private-code).
  proto_dir="$tmp/protocols-$name"
  td_gen_protocols "$dir" "$proto_dir"
  proto_srcs=()
  if [[ -d "$proto_dir" ]]; then
    incs+=(-I"$proto_dir")
    while IFS= read -r pc; do proto_srcs+=("$pc"); done < <(td_protocol_cfiles "$proto_dir")
  fi

  for t in "${tests[@]}"; do
    bin="$tmp/$(basename "${t%.c}")"
    if ! "$CC" "${san_opts[@]}" "${CFLAGS[@]}" "${incs[@]}" "$t" "${proto_srcs[@]}" -o "$bin" "${libs[@]}" 2>"$tmp/build.err"; then
      echo "asan-test: $name/$(basename "${t%.c}") BUILD FAILED" >&2
      sed 's/^/  /' "$tmp/build.err" >&2
      failed=$((failed + 1)); total=$((total + 1))
      continue
    fi
    total=$((total + 1))
    if LD_LIBRARY_PATH="$runtime_path" \
       ASAN_OPTIONS="${ASAN_OPTIONS:-detect_leaks=1:abort_on_error=0}" \
       "$bin"; then
      printf 'asan: %s/%s PASS\n' "$name" "$(basename "${t%.c}")"
    else
      printf 'asan: %s/%s FAIL\n' "$name" "$(basename "${t%.c}")" >&2
      failed=$((failed + 1))
    fi
  done
done

if [[ $total -eq 0 ]]; then
  echo "asan-test: no tests found" >&2
  exit 2
fi
if [[ $failed -ne 0 ]]; then
  echo "asan-test: $failed/$total FAILED" >&2
  exit 1
fi
printf 'asan-test: OK (%d tests)\n' "$total"