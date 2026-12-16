#!/usr/bin/env bash
# Owner: Time And Time Studio
# build-all.sh — build every TD module in dependency order.
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

# Collect deps per module dir name.
declare -A DEPS
order_in=()
while IFS= read -r dir; do
  m="$(basename "$dir")"
  d=""
  while IFS= read -r dep; do [[ -n "$dep" ]] && d+="$dep "; done < <(td_conf_list "$dir/module.conf" deps)
  DEPS["$m"]="$d"
  order_in+=("$m")
done < <(td_module_dirs "$TD_ROOT")

# Kahn topological sort.
built=" "
emit_order=()
remaining=("${order_in[@]}")
while [[ ${#remaining[@]} -gt 0 ]]; do
  progressed=0
  next=()
  for m in "${remaining[@]}"; do
    ready=1
    for dep in ${DEPS[$m]:-}; do
      [[ "$built" == *" $dep "* ]] || { ready=0; break; }
    done
    if [[ $ready -eq 1 ]]; then
      emit_order+=("$m"); built+="$m "; progressed=1
    else
      next+=("$m")
    fi
  done
  [[ $progressed -eq 1 ]] || { echo "build-all: dependency cycle or missing dep" >&2; exit 1; }
  remaining=("${next[@]}")
done

for m in "${emit_order[@]}"; do
  bash "$HERE/module-build.sh" "$TD_ROOT/modules/$m"
done
printf 'build-all: built %d modules\n' "${#emit_order[@]}"
