#!/usr/bin/env bash
set -euo pipefail

usage() {
  printf 'Usage: with-cli-box.sh --title TITLE --root REPO [--sudo=none|required] -- COMMAND [ARG ...]\n' >&2
}

title='TMOS BUILD'
repo_root=''
legacy_log=''
sudo_policy=none
while (($#)); do
  case "$1" in
    --title)  (($# >= 2)) || { usage; exit 2; }; title=$2; shift 2 ;;
    --root)   (($# >= 2)) || { usage; exit 2; }; repo_root=$2; shift 2 ;;
    --legacy) (($# >= 2)) || { usage; exit 2; }; legacy_log=$2; shift 2 ;;
    --sudo) (($# >= 2)) || { usage; exit 2; }; sudo_policy=$2; shift 2 ;;
    --sudo=*) sudo_policy=${1#--sudo=}; shift ;;
    --) shift; break ;;
    *) usage; exit 2 ;;
  esac
done
(($#)) || { usage; exit 2; }
[[ -n $repo_root ]] || { usage; exit 2; }
[[ $sudo_policy == none || $sudo_policy == required ]] || { usage; exit 2; }
repo_root="$(cd -- "$repo_root" && pwd)"
ui_root="$(cd -- "$(dirname -- "$0")/.." && pwd)"

if [[ ${TMOS_CLI_SESSION:-} == 1 ]]; then exec "$@"; fi
for arg in "$@"; do [[ $arg == -h || $arg == --help ]] && exec "$@"; done

if "$ui_root/build/tmos-cli.sh" ensure >/dev/null 2>&1; then
  run_args=(run --title "$title" --root "$repo_root" --sudo "$sudo_policy")
  [[ -z $legacy_log ]] || run_args+=(--legacy "$legacy_log")
  run_args+=(-- "$@")
  exec "$ui_root/build/tmos-cli.sh" "${run_args[@]}"
fi

# Compiler-free hosts can still run dependency checks; keep output in the
# normal log files and print only the run result.
stamp="$(date +%Y%m%d-%H%M%S)-$$"
owner=${TMOS_CLI_OWNER:-TMOS}
operation=${TMOS_CLI_OPERATION:-build}
data_root=${TMOS_DATA_ROOT:-$(dirname -- "$repo_root")/TMOS-data}
run_dir="$data_root/log/$owner/$operation/$stamp"
mkdir -p -- "$run_dir"
log_file="$run_dir/output.log"
meta_file="$run_dir/metadata.json"
started_at="$(date --iso-8601=seconds)"
started_epoch="$(date +%s)"
entrypoint=$1
shift
export TMOS_CLI_SESSION=1 TMOS_CLI_MODE_EFFECTIVE=plain TMOS_CLI_LOG_FILE="$log_file" TMOS_CLI_RUN_DIR="$run_dir"
export TMOS_CLI_SUDO_POLICY=$sudo_policy
if [[ $sudo_policy == required && $EUID -ne 0 ]]; then
  command -v sudo >/dev/null 2>&1 || { printf 'error: sudo is required for this workflow\n' >&2; exit 1; }
  if ! command sudo -n -v >/dev/null 2>&1; then
    printf '\nAdministrator authentication is required before the workflow starts.\n'
    command sudo -v || exit $?
  fi
  export TMOS_CLI_KEEP_SUDO=1
fi
printf '%s: started (plain fallback)\n' "$title"
sudo_keeper=''
stop_sudo_keeper() {
  if [[ -n $sudo_keeper ]]; then
    kill "$sudo_keeper" 2>/dev/null || true
    wait "$sudo_keeper" 2>/dev/null || true
    sudo_keeper=''
  fi
}
trap stop_sudo_keeper EXIT
if [[ ${TMOS_CLI_KEEP_SUDO:-} == 1 ]]; then
  (
    sleeper=''
    validator=''
    stop_renewal() {
      if [[ -n $validator ]]; then
        kill "$validator" 2>/dev/null || true
        wait "$validator" 2>/dev/null || true
      fi
      if [[ -n $sleeper ]]; then
        kill "$sleeper" 2>/dev/null || true
        wait "$sleeper" 2>/dev/null || true
      fi
      exit 0
    }
    trap stop_renewal TERM INT HUP
    while :; do
      command sudo -n -v </dev/null >/dev/null 2>&1 &
      validator=$!
      wait "$validator" || true
      validator=''
      sleep 30 &
      sleeper=$!
      wait "$sleeper" || true
      sleeper=''
    done
  ) &
  sudo_keeper=$!
fi
set +e
"$entrypoint" "$@" 2>&1 | tee -a -- "$log_file" >/dev/null
status=${PIPESTATUS[0]}
set -e
stop_sudo_keeper
finished_at="$(date --iso-8601=seconds)"
duration=$(($(date +%s) - started_epoch))
run_status=complete
if [[ $status == 130 ]]; then run_status=interrupted
elif [[ $status != 0 ]]; then run_status=failed
fi
cat >"$meta_file" <<EOF
{"owner":"$owner","operation":"$operation","run_id":"$stamp","title":"$title","entrypoint":"$entrypoint","started_at":"$started_at","finished_at":"$finished_at","duration_seconds":$duration,"status":"$run_status","exit_code":$status,"log":"$log_file","artifacts":[],"stages":[]}
EOF
printf '\n%s: %s (%ss), exit %s\n' "$title" "$run_status" "$duration" "$status"
if [[ $run_status == failed ]]; then printf 'Failed step: %s\n' "$entrypoint"; fi
if [[ $status == 0 && $operation == build ]]; then
  image_path=$(grep -Eo '/[^[:space:]]+\.img' "$log_file" | tail -n 1 || true)
  [[ -z $image_path ]] || printf 'Image: %s\n' "$image_path"
fi
printf 'Full log: %s\n' "$log_file"
if [[ -t 0 && -t 1 && -r /dev/tty ]]; then
  printf '\nPress Enter to close this screen.\n'
  IFS= read -r _tmos_cli_close < /dev/tty || true
fi
exit "$status"
