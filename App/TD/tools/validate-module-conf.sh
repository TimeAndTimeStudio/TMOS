#!/usr/bin/env bash
# Owner: Time And Time Studio
# validate-module-conf.sh — check every TD module.conf:
#   * required files present
#   * required keys present and well-formed
#   * every dep resolves to a module that `provides` it
#   * no dependency cycles
#
# Exit 0 = valid, non-zero = rejected (with a reason on stderr).
set -euo pipefail

HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
TD_ROOT="$(cd -- "$HERE/.." && pwd)"
# shellcheck source=tools/td-module.sh
. "$HERE/td-module.sh"

errors=0
warn() { printf 'validate: error: %s\n' "$*" >&2; errors=$((errors + 1)); }

MODULES_ROOT="${TD_MODULES_ROOT:-$TD_ROOT/modules}"

declare -A PROVIDES_TO_DIR   # provides name -> module dir
declare -A DIR_TO_NAME       # module dir name -> provides name
declare -A DEPS_OF           # provides name -> space separated deps

# Desktop-session modules name a unit in `services=` that does not exist yet.
# They are not installed into the image by tools/m8-rootfs.sh (APPS lists the
# app modules only), and the desktop session itself is still a stub, so a unit
# here would be a file nothing starts and nothing reads.  Kept as an explicit
# list rather than a silent ignore: any module not named here must ship every
# unit it declares, and this list shrinks as each desktop service lands.
declare -A PENDING_UNITS=(
  ["td-compositor"]=1 ["td-greeter"]=1 ["td-lock"]=1 ["td-portal"]=1
  ["td-session"]=1 ["td-settingsd"]=1 ["td-shell"]=1 ["td-trayd"]=1
)

required_files=(Version module.conf build.sh pack.sh update.sh src tests)

mods=()
for d in "$MODULES_ROOT"/*/; do
  [[ -d "$d" ]] && mods+=("${d%/}")
done

if [[ ${#mods[@]} -eq 0 ]]; then
  warn "no modules found under $MODULES_ROOT"
fi

for dir in "${mods[@]}"; do
  dname="$(basename "$dir")"
  for f in "${required_files[@]}"; do
    [[ -e "$dir/$f" ]] || warn "$dname: missing required entry '$f'"
  done
  conf="$dir/module.conf"
  [[ -f "$conf" ]] || { warn "$dname: missing module.conf"; continue; }

  name="$(td_conf_get "$conf" name)"
  kind="$(td_conf_get "$conf" kind)"
  version="$(td_conf_get "$conf" version)"
  provides="$(td_conf_get "$conf" provides)"

  [[ -n "$name" ]]     || warn "$dname: module.conf missing 'name'"
  [[ -n "$version" ]]  || warn "$dname: module.conf missing 'version'"
  [[ "$kind" == "lib" || "$kind" == "prog" ]] \
    || warn "$dname: module.conf 'kind' must be lib|prog (got '$kind')"

  if [[ "$name" != "$dname" ]]; then
    warn "$dname: module.conf name '$name' does not match directory"
  fi

  prov="${provides:-$name}"
  if [[ -n "${PROVIDES_TO_DIR[$prov]:-}" ]]; then
    warn "$dname: provides '$prov' already provided by '${PROVIDES_TO_DIR[$prov]}'"
  fi
  PROVIDES_TO_DIR["$prov"]="$dir"
  DIR_TO_NAME["$dname"]="$prov"

  deps=""
  while IFS= read -r dep; do
    [[ -z "$dep" ]] && continue
    deps+="$dep "
  done < <(td_conf_list "$conf" deps)
  DEPS_OF["$prov"]="$deps"

  # System pkg-config dependencies, if declared, must resolve.
  while IFS= read -r pc; do
    [[ -z "$pc" ]] && continue
    if command -v pkg-config >/dev/null 2>&1; then
      pkg-config --exists "$pc" || warn "$dname: pkgconfig '$pc' not found"
    fi
  done < <( { td_conf_list "$conf" pkgconfig; td_conf_list "$conf" test-pkgconfig; } )

  # Every PID 1 unit a module declares must exist, because module-unit.sh
  # installs exactly these files and errors on a missing one.  Desktop entries
  # belong to the launcher rather than to systemd, so they are not checked here.
  while IFS= read -r entry; do
    case "$entry" in
      default|*.desktop) continue ;;
      *.service) ;;
      *) warn "$dname: services entry '$entry' is neither *.service nor *.desktop" ; continue ;;
    esac
    if [[ ! -f "$dir/systemd/$entry" ]]; then
      if [[ -n "${PENDING_UNITS[$dname]:-}" ]]; then
        printf 'validate: pending: %s declares %s (no unit yet, desktop phase)\n' \
          "$dname" "$entry" >&2
      else
        warn "$dname: declares $entry but systemd/$entry is missing"
      fi
    fi
  done < <(td_conf_list "$conf" services)
done

# dep resolution
for prov in "${!DEPS_OF[@]}"; do
  for dep in ${DEPS_OF[$prov]}; do
    if [[ -z "${PROVIDES_TO_DIR[$dep]:-}" ]]; then
      warn "'$prov' depends on '$dep' which no module provides"
    fi
  done
done

# cycle detection (DFS over provides graph)
declare -A STATE   # prov -> 0=unseen 1=visiting 2=done
for p in "${!DEPS_OF[@]}"; do STATE["$p"]=0; done

visit() {
  local node="$1" chain="$2"
  STATE["$node"]=1
  local dep
  for dep in ${DEPS_OF[$node]:-}; do
    [[ -z "${PROVIDES_TO_DIR[$dep]:-}" ]] && continue
    local st="${STATE[$dep]:-0}"
    if [[ "$st" == 1 ]]; then
      warn "dependency cycle: $chain -> $node -> $dep"
      return
    elif [[ "$st" == 0 ]]; then
      visit "$dep" "$chain -> $node"
    fi
  done
  STATE["$node"]=2
}

for p in "${!DEPS_OF[@]}"; do
  [[ "${STATE[$p]}" == 0 ]] && visit "$p" ""
done

if [[ $errors -gt 0 ]]; then
  printf 'validate: FAILED (%d problem(s))\n' "$errors" >&2
  exit 1
fi

printf 'validate: OK (%d modules)\n' "${#mods[@]}"
