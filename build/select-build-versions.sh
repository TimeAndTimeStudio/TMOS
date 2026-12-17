#!/usr/bin/env bash
# Resolve and lock the upstream source versions used by one TMOS image build.
set -Eeuo pipefail

TMOS_VERSION_ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$TMOS_VERSION_ROOT/App/TMA/scripts/tma_ui.sh"
source "$TMOS_VERSION_ROOT/build/host-target-policy.sh"
source "$TMOS_VERSION_ROOT/build/mirror-config.sh"

_tmos_version_die() { printf 'build versions: %s\n' "$*" >&2; exit 2; }

tmos_version_usage() {
  cat <<'EOF'
Usage: ./build.sh [--fedora VERSION] [--mesa VERSION] [--ffmpeg VERSION]
                  [--libva VERSION] [--gmmlib VERSION] [--mirror ID]
                  [--non-interactive]
EOF
}

tmos_resolve_tag_commit() {
  local repo=$1 tag=$2 commit
  commit=$(timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags "$repo" "refs/tags/$tag" "refs/tags/$tag^{}" \
    | awk -v peeled="refs/tags/$tag^{}" '$2==peeled {print $1; found=1} END {if(!found) exit 1}') || \
    commit=$(timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags --refs "$repo" "refs/tags/$tag" | awk 'NR==1 {print $1}') || return 1
  [[ $commit =~ ^[0-9a-f]{40}$ ]] || return 1
  printf '%s' "$commit"
}

tmos_latest_mesa_tag() {
  timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags --refs https://gitlab.freedesktop.org/mesa/mesa.git 'refs/tags/mesa-*' \
    | awk -F/ '$3 ~ /^mesa-[0-9]+\.[0-9]+\.[0-9]+$/ {print $3}' | sort -V | tail -n 1
}
tmos_latest_ffmpeg_tag() {
  timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags --refs https://github.com/FFmpeg/FFmpeg.git 'refs/tags/n*' \
    | awk -F/ '$3 ~ /^n[0-9]+\.[0-9]+(\.[0-9]+)?$/ {print $3}' | sort -V | tail -n 1
}
tmos_latest_libva_tag() {
  timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags --refs https://github.com/intel/libva.git '[0-9]*' \
    | awk -F/ '$3 ~ /^[0-9]+\.[0-9]+\.[0-9]+$/ {print $3}' | sort -V | tail -n 1
}
tmos_latest_gmmlib_tag() {
  timeout --foreground "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}s" git -c http.version=HTTP/1.1 ls-remote --tags --refs https://github.com/intel/gmmlib.git 'refs/tags/intel-gmmlib-*' \
    | awk -F/ '$3 ~ /^intel-gmmlib-[0-9]+\.[0-9]+\.[0-9]+$/ {sub(/^intel-gmmlib-/, "", $3); print $3}' | sort -V | tail -n 1
}
tmos_fedora_cloud_available() {
  local release=$1 url file
  url="${TMOS_FEDORA_CLOUD_IMAGES_URL:-https://download.fedoraproject.org/pub/fedora/linux/releases}/$release/Cloud/x86_64/images/"
  file=$(mktemp)
  if ! curl --fail --silent --show-error --location --retry 3 --retry-delay 2 --retry-all-errors --max-time "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}" "$url" --output "$file" 2>/dev/null; then
    rm -f -- "$file"; return 1
  fi
  node -e 'const fs=require("fs"),s=fs.readFileSync(process.argv[1],"utf8"),r=process.argv[2];process.exit([...s.matchAll(/href="([^"]+\.x86_64\.qcow2)"/g)].some(x=>x[1].startsWith(`Fedora-Cloud-Base-Generic-${r}-`))?0:1)' "$file" "$release"
  local status=$?
  rm -f -- "$file"
  return "$status"
}
tmos_supported_fedora_releases() {
  local releases_json release repo_base timeout_sec
  timeout_sec=${TMOS_UPSTREAM_TIMEOUT_SEC:-30}
  if [[ -n ${TMOS_FEDORA_RELEASES_JSON:-} ]]; then
    # Explicit list override (tests/CI): no network probing of the mirror.
    releases_json=$(node -e '
      const fs=require("fs");
      const data=JSON.parse(fs.readFileSync(process.argv[1],"utf8"));
      const rows=Array.isArray(data)?data:(data.releases||[]);
      const names=rows.filter(r=>!r.state||r.state==="current")
        .map(r=>String(r.name||r.id||""))
        .map(n=>/^F([0-9]+)$/.exec(n))
        .filter(m=>m&&Number(m[1])>=44)
        .map(m=>Number(m[1]))
        .filter((n,i,a)=>a.indexOf(n)===i)
        .sort((a,b)=>b-a);
      process.stdout.write(names.join("\n"));
    ' "$TMOS_FEDORA_RELEASES_JSON" 2>/dev/null) || return 1
    [[ -n $releases_json ]] || return 1
    if [[ ${TMOS_FEDORA_SKIP_REPO_CHECK:-0} == 1 ]]; then
      printf '%s\n' "$releases_json"
      return 0
    fi
  else
    # The chosen mirror is the sole source of available releases: enumerate its
    # releases directory and keep only versions it actually carries. There is no
    # external release-list dependency (Bodhi removed).
    releases_json=$(tmos_mirror_release_dirs) || return 1
    [[ -n $releases_json ]] || return 1
  fi
  while IFS= read -r release; do
    [[ $release =~ ^[0-9]+$ ]] && ((release >= 44)) || continue
    repo_base="${TMOS_FEDORA_RELEASES_BASE_URL:-https://dl.fedoraproject.org/pub/fedora/linux/releases}/$release/Everything/x86_64/os/repodata/repomd.xml"
    if curl --fail --silent --show-error --location --retry 3 --retry-delay 2 --retry-all-errors --max-time "$timeout_sec" "$repo_base" --output /dev/null 2>/dev/null && tmos_fedora_cloud_available "$release"; then
      printf '%s\n' "$release"
    fi
  done <<<"$releases_json"
}

# Enumerate numeric Fedora release directories under the chosen mirror's releases
# index (latest first). This is the sole source of available releases.
tmos_mirror_release_dirs() {
  local base html
  base="${TMOS_FEDORA_RELEASES_BASE_URL:-https://dl.fedoraproject.org/pub/fedora/linux/releases}"
  # The release index is the mirror's only availability proof; a transient
  # upstream error must not look like "Fedora N is unsupported".
  html=$(curl --fail --silent --show-error --location --retry 3 --retry-delay 2 \
    --retry-all-errors --max-time "${TMOS_UPSTREAM_TIMEOUT_SEC:-30}" "$base/" --output - 2>/dev/null) || return 1
  grep -oE '(href|HREF)=["'"'"']?[0-9]{2,}/' <<<"$html" | grep -oE '[0-9]{2,}' | sort -rn -u | head -n 12
}

tmos_latest_fedora_release() {
  tmos_supported_fedora_releases | sed -n '1p'
}

tmos_fedora_release_supported() {
  local wanted=$1 releases
  [[ $wanted =~ ^[0-9]+$ ]] && ((wanted >= 44)) || return 1
  releases=$(tmos_supported_fedora_releases) || return 1
  grep -Fxq -- "$wanted" <<<"$releases"
}

tmos_prompt_fedora_release() {
  local resolver=$2 answer releases latest
  while :; do
    releases=$($resolver 2>/dev/null) || releases=''
    if [[ -z $releases ]]; then
      printf '\nCould not load supported Fedora releases. Retry (r) or cancel (q): ' >/dev/tty
      IFS= read -r answer </dev/tty || return 130
      case $answer in r|R) continue ;; *) return 1 ;; esac
    fi
    latest=$(head -n1 <<<"$releases")
    printf '\nFedora release\n  1) Latest stable: Fedora %s\n  2) Enter release number\nChoice [1]: ' "$latest" >/dev/tty
    IFS= read -r answer </dev/tty || return 130
    answer=${answer:-1}
    case $answer in
      1)
        [[ $latest =~ ^[0-9]+$ ]] || { printf 'Latest release %s is not a valid Fedora number; try again.\n' "$latest" >/dev/tty; continue; }
        TMOS_FEDORA_RELEASE=$latest
        return 0 ;;
      2)
        printf 'Fedora release: ' >/dev/tty
        IFS= read -r answer </dev/tty || return 130
        if tmos_fedora_release_supported "$answer"; then TMOS_FEDORA_RELEASE=$answer; return 0; fi
        printf 'Fedora %s is not a currently supported stable release (44 or newer with an x86_64 repository).\n' "$answer" >/dev/tty
        continue ;;
      *) printf 'Enter 1 or 2.\n' >/dev/tty ;;
    esac
  done
}

tmos_prompt_choice() {
  local label=$1 current=$2 latest=$3 variable=$4 resolver=$5 answer
  while :; do
    printf '\n%s\n  1) Latest stable: %s\n  2) Enter version\nChoice [1]: ' "$label" "${latest:-unavailable}" >/dev/tty
    IFS= read -r answer </dev/tty || return 130
    answer=${answer:-1}
    case $answer in
      1)
        [[ -n $latest ]] || { printf 'Could not resolve latest stable release; retry (r) or cancel (q): ' >/dev/tty; IFS= read -r answer </dev/tty || return 130; if [[ $answer == r || $answer == R ]]; then latest=$($resolver 2>/dev/null || true); continue; fi; return 1; }
        printf -v "$variable" '%s' "$latest"; return 0 ;;
      2)
        printf 'Version: ' >/dev/tty
        IFS= read -r answer </dev/tty || return 130
        [[ -n $answer ]] || continue
        printf -v "$variable" '%s' "$answer"; return 0 ;;
      *) printf 'Enter 1 or 2.\n' >/dev/tty ;;
    esac
  done
}

# Prompt the user for a single build mirror before any version selection. The
# chosen server is used for every download, the guest repositories, and RPM
# resolution. No automatic timeout/mirror fallback: if it is unusable, the
# user re-runs ./build.sh and picks a different mirror.
tmos_prompt_mirror() {
  local default_id=$1 answer lines id label line i
  while :; do
    printf '\nFedora build mirror (downloads, guest repos, and RPM resolution all use this server):\n' >/dev/tty
    i=0
    lines=$(tmos_mirror_presets) || lines=''
    if [[ -z $lines ]]; then
      printf 'Could not load mirror presets; cancel (q): ' >/dev/tty
      IFS= read -r answer </dev/tty || return 130
      case $answer in q|Q) return 1 ;; *) continue ;; esac
    fi
    while IFS=$'\t' read -r id label; do
      [[ -n $id ]] || continue
      i=$((i + 1))
      printf '  %s) %s%s\n' "$i" "$label" "$([[ $id == "$default_id" ]] && printf ' [default]')" >/dev/tty
    done <<<"$lines"
    printf 'Choice [%s]: ' "$default_id" >/dev/tty
    IFS= read -r answer </dev/tty || return 130
    if [[ -z $answer ]]; then
      tmos_mirror_apply_preset "$default_id" || continue
      return 0
    fi
    if [[ $answer =~ ^[0-9]+$ ]] && ((answer >= 1)); then
      line=$(sed -n "${answer}p" <<<"$lines")
      if [[ -n $line ]]; then
        IFS=$'\t' read -r id label <<<"$line"
        tmos_mirror_apply_preset "$id" && return 0
      fi
    fi
    printf 'Select a listed number or press Enter for %s.\n' "$default_id" >/dev/tty
  done
}

# Resolve TMOS_BUILD_MIRROR_* from an explicit --mirror preset id, from the
# surrounding environment, or (interactively) by prompting. The resolver is
# also used by run-qemu-build.sh via the environment that this exporter sets.
# There is no free-form custom URL anywhere: the build is preset-select-only.
tmos_resolve_build_mirror() {
  local arg=$1 interactive=$2
  if [[ -n $arg ]]; then
    tmos_mirror_apply_preset "$arg" || _tmos_version_die "unknown --mirror preset: $arg"
    return 0
  fi
  if [[ -n ${TMOS_BUILD_MIRROR_ID:-} ]]; then
    tmos_mirror_apply_preset "$TMOS_BUILD_MIRROR_ID" || _tmos_version_die "unknown TMOS_BUILD_MIRROR_ID preset: $TMOS_BUILD_MIRROR_ID"
    return 0
  fi
  if ((interactive)); then
    local default_id
    default_id=$(tmos_mirror_default_id) || default_id=official
    tmos_prompt_mirror "$default_id" || return $?
    return 0
  fi
  tmos_mirror_apply_preset official || _tmos_version_die 'no Fedora mirror preset is available.'
}

tmos_select_build_versions() {
  local arg_fedora='' arg_mesa='' arg_ffmpeg='' arg_libva='' arg_gmmlib='' arg_mirror='' non_interactive=0 arg
  local env_mesa=${TMOS_MESA_RESOLVED_TAG+x}
  local env_ffmpeg=${TMOS_FFMPEG_TAG+x} env_libva=${TMOS_LIBVA_VERSION+x}
  local env_gmmlib=${TMOS_GMMLIB_TAG+x} paired_gmmlib_tag=''
  while (($#)); do
    arg=$1; shift
    case $arg in
      --fedora) (($#)) || _tmos_version_die '--fedora requires a value'; arg_fedora=$1; shift ;;
      --mesa) (($#)) || _tmos_version_die '--mesa requires a value'; arg_mesa=$1; shift ;;
      --ffmpeg) (($#)) || _tmos_version_die '--ffmpeg requires a value'; arg_ffmpeg=$1; shift ;;
      --libva) (($#)) || _tmos_version_die '--libva requires a value'; arg_libva=$1; shift ;;
      --gmmlib) (($#)) || _tmos_version_die '--gmmlib requires a value'; arg_gmmlib=$1; shift ;;
      --mirror) (($#)) || _tmos_version_die '--mirror requires a value'; arg_mirror=$1; shift ;;
      --non-interactive) non_interactive=1 ;;
      -h|--help) tmos_version_usage; exit 0 ;;
      *) _tmos_version_die "unknown argument: $arg" ;;
    esac
  done

  # Guest invocations consume the immutable selection manifest copied from
  # the development host. Never resolve "latest" or create a second manifest
  # after the VM starts.
  if [[ ${TMOS_BUILD_GUEST:-0} == 1 ]]; then
    [[ -s ${TMOS_BUILD_MANIFEST:-} ]] || _tmos_version_die 'guest build requires the host selection manifest.'
    local -a locked
    mapfile -t locked < <(node -e 'const m=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));process.stdout.write([m.runId,m.fedora,m.mesaTag,m.mesaCommit,m.ffmpegTag,m.ffmpegCommit,m.libvaVersion,m.libvaCommit,m.intelMediaTag,m.intelMediaCommit,m.gmmlibTag,m.gmmlibCommit,m.intelVaapiTag,m.intelVaapiCommit,m.buildMirror||""].join("\n"))' "$TMOS_BUILD_MANIFEST") || _tmos_version_die 'could not read the locked guest manifest.'
    ((${#locked[@]} == 14 || ${#locked[@]} == 15)) || _tmos_version_die 'guest manifest is incomplete.'
    TMOS_BUILD_RUN_ID=${locked[0]}; TMOS_FEDORA_RELEASE=${locked[1]}; TMOS_MESA_RESOLVED_TAG=${locked[2]}; TMOS_MESA_COMMIT=${locked[3]}
    TMOS_FFMPEG_TAG=${locked[4]}; TMOS_FFMPEG_COMMIT=${locked[5]}; TMOS_LIBVA_VERSION=${locked[6]}; TMOS_LIBVA_COMMIT=${locked[7]}
    TMOS_INTEL_MEDIA_TAG=${locked[8]}; TMOS_INTEL_MEDIA_COMMIT=${locked[9]}; TMOS_GMMLIB_TAG=${locked[10]}; TMOS_GMMLIB_COMMIT=${locked[11]}
    TMOS_GMMLIB_VERSION=${TMOS_GMMLIB_TAG#intel-gmmlib-}; TMOS_INTEL_VAAPI_TAG=${locked[12]}; TMOS_INTEL_VAAPI_COMMIT=${locked[13]}
    TMOS_BUILD_MIRROR_ID=${locked[14]:-official}
    [[ $TMOS_FEDORA_RELEASE =~ ^[0-9]+$ && $TMOS_MESA_RESOLVED_TAG =~ ^mesa-[0-9]+\.[0-9]+\.[0-9]+$ && $TMOS_FFMPEG_TAG =~ ^n[0-9]+\.[0-9]+(\.[0-9]+)?$ && $TMOS_LIBVA_VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ && $TMOS_GMMLIB_TAG =~ ^intel-gmmlib-[0-9]+\.[0-9]+\.[0-9]+$ ]] || _tmos_version_die 'guest manifest contains invalid locked versions.'
    [[ $(rpm -E '%{fedora}') == "$TMOS_FEDORA_RELEASE" ]] || _tmos_version_die "guest Fedora $(rpm -E '%{fedora}') does not match selected Fedora $TMOS_FEDORA_RELEASE."
    tmos_mirror_apply_preset "$TMOS_BUILD_MIRROR_ID" || _tmos_version_die "guest manifest names an unknown build mirror: $TMOS_BUILD_MIRROR_ID"
    TMOS_FEDORA_RELEASES_BASE_URL=$TMOS_BUILD_MIRROR_RELEASES; TMOS_FEDORA_CLOUD_IMAGES_URL=$TMOS_BUILD_MIRROR_CLOUD
    TMOS_FFMPEG_PAYLOAD_ROOT="$TMOS_WORK_ROOT/TMOS/fedora-$TMOS_FEDORA_RELEASE/ffmpeg/$TMOS_FFMPEG_TAG/payload"
    TMOS_FFMPEG_SDK_ROOT="$TMOS_DATA_ROOT/sdk/fedora-$TMOS_FEDORA_RELEASE/ffmpeg/$TMOS_FFMPEG_TAG"
    export TMOS_BUILD_RUN_ID TMOS_FEDORA_RELEASE TMOS_MESA_RESOLVED_TAG TMOS_MESA_COMMIT TMOS_FFMPEG_TAG TMOS_FFMPEG_COMMIT TMOS_LIBVA_VERSION TMOS_LIBVA_COMMIT TMOS_INTEL_MEDIA_TAG TMOS_INTEL_MEDIA_COMMIT TMOS_GMMLIB_TAG TMOS_GMMLIB_VERSION TMOS_GMMLIB_COMMIT TMOS_INTEL_VAAPI_TAG TMOS_INTEL_VAAPI_COMMIT TMOS_BUILD_MANIFEST TMOS_FFMPEG_PAYLOAD_ROOT TMOS_FFMPEG_SDK_ROOT
    export TMOS_BUILD_MIRROR_ID TMOS_BUILD_MIRROR_LABEL TMOS_BUILD_MIRROR_RELEASES TMOS_BUILD_MIRROR_UPDATES TMOS_BUILD_MIRROR_CLOUD TMOS_FEDORA_RELEASES_BASE_URL TMOS_FEDORA_CLOUD_IMAGES_URL
    return 0
  fi

  local previous="$TMOS_TMOS_OUTPUT_ROOT/build-manifest.json"
  local env_fedora=${TMOS_FEDORA_RELEASE+x}
  local host_fedora host_arch
  host_fedora=$(rpm -E '%{fedora}')
  host_arch=$(rpm -E '%{_arch}')
  [[ $host_fedora =~ ^[0-9]+$ ]] || _tmos_version_die "could not determine Fedora release from the build host (rpm returned '$host_fedora')."
  [[ $host_arch == x86_64 ]] || _tmos_version_die "x86_64 build host required; found $host_arch."
  ((host_fedora >= 44)) || _tmos_version_die "Fedora $host_fedora is too old; TMOS builds require Fedora 44 or newer."
  local default_fedora=$host_fedora default_mesa='' default_ffmpeg='' default_libva=2.23.0 default_gmmlib=''
  if [[ -s $previous ]] && node -e 'const m=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));if(m.status!=="success")process.exit(1)' "$previous" >/dev/null 2>&1; then
    # The successful manifest is pretty-printed JSON, so tolerate whitespace
    # around colons as well as the compact selection manifest format.
    default_mesa=$(sed -nE 's/.*"mesaTag"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/p' "$previous" | head -n1)
    default_ffmpeg=$(sed -nE 's/.*"ffmpegTag"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/p' "$previous" | head -n1)
    default_libva=$(sed -nE 's/.*"libvaVersion"[[:space:]]*:[[:space:]]*"([^"]+)".*/\1/p' "$previous" | head -n1)
    default_gmmlib=$(sed -nE 's/.*"gmmlibTag"[[:space:]]*:[[:space:]]*"intel-gmmlib-([^"]+)".*/\1/p' "$previous" | head -n1)
    # Fedora defaults to the current development host; the guest carries the
    # selected target release for the whole build.
    [[ $default_mesa =~ ^mesa-[0-9]+\.[0-9]+\.[0-9]+$ ]] || default_mesa=''
    [[ $default_ffmpeg =~ ^n[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || default_ffmpeg=''
    [[ $default_libva =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || default_libva=2.23.0
    [[ $default_gmmlib =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || default_gmmlib=''
  fi
  [[ -n $default_mesa ]] || default_mesa=${TMOS_MESA_RESOLVED_TAG:-mesa-26.1.5}
  [[ -n $default_ffmpeg ]] || default_ffmpeg=${TMOS_FFMPEG_TAG:-n9.0}

  TMOS_FEDORA_RELEASE=${arg_fedora:-${TMOS_FEDORA_RELEASE:-$default_fedora}}
  TMOS_MESA_RESOLVED_TAG=${arg_mesa:-${TMOS_MESA_RESOLVED_TAG:-$default_mesa}}
  TMOS_FFMPEG_TAG=${arg_ffmpeg:-${TMOS_FFMPEG_TAG:-$default_ffmpeg}}
  TMOS_LIBVA_VERSION=${arg_libva:-${TMOS_LIBVA_VERSION:-$default_libva}}
  TMOS_GMMLIB_VERSION=${arg_gmmlib:-${TMOS_GMMLIB_VERSION:-$default_gmmlib}}
  [[ $TMOS_FEDORA_RELEASE =~ ^[0-9]+$ ]] && ((TMOS_FEDORA_RELEASE >= 44)) || _tmos_version_die 'Fedora targets must be 44 or newer.'

  if ((non_interactive)); then
    [[ -n $arg_fedora || -n $env_fedora ]] || _tmos_version_die '--non-interactive requires --fedora or TMOS_FEDORA_RELEASE.'
    [[ -n $arg_mesa || -n $env_mesa ]] || _tmos_version_die '--non-interactive requires --mesa or TMOS_MESA_RESOLVED_TAG.'
    [[ -n $arg_ffmpeg || -n $env_ffmpeg ]] || _tmos_version_die '--non-interactive requires --ffmpeg or TMOS_FFMPEG_TAG.'
    [[ -n $arg_libva || -n $env_libva ]] || _tmos_version_die '--non-interactive requires --libva or TMOS_LIBVA_VERSION.'
    [[ -n $arg_gmmlib || -n $env_gmmlib ]] || _tmos_version_die '--non-interactive requires --gmmlib or TMOS_GMMLIB_TAG.'
  fi

  [[ $host_arch == x86_64 ]] || _tmos_version_die "x86_64 development host required; found $host_arch."
  ((host_fedora >= 44)) || _tmos_version_die "Fedora 44 or newer development host required; found Fedora $host_fedora."

  local interactive=0
  [[ $non_interactive == 0 && -t 0 && -t 1 && -r /dev/tty ]] && interactive=1
  # Choose the Fedora mirror first: release availability checks, every download,
  # the guest repositories, and RPM resolution all use this single server.
  tmos_resolve_build_mirror "$arg_mirror" "$interactive" || return $?
  export TMOS_BUILD_MIRROR_ID TMOS_BUILD_MIRROR_LABEL TMOS_BUILD_MIRROR_RELEASES TMOS_BUILD_MIRROR_UPDATES TMOS_BUILD_MIRROR_CLOUD
  TMOS_FEDORA_RELEASES_BASE_URL=${TMOS_FEDORA_RELEASES_BASE_URL:-$TMOS_BUILD_MIRROR_RELEASES}
  TMOS_FEDORA_CLOUD_IMAGES_URL=${TMOS_FEDORA_CLOUD_IMAGES_URL:-$TMOS_BUILD_MIRROR_CLOUD}
  export TMOS_FEDORA_RELEASES_BASE_URL TMOS_FEDORA_CLOUD_IMAGES_URL
  # All target versions are selected on the development host before VM setup.
  if ((interactive)); then
    local choice latest
    if [[ -z $arg_fedora && -z $env_fedora ]]; then
      tmos_prompt_fedora_release "$TMOS_FEDORA_RELEASE" tmos_supported_fedora_releases || return $?
    fi
    if [[ -z $arg_mesa && -z $env_mesa ]]; then
      latest=$(tmos_latest_mesa_tag 2>/dev/null || true)
      tmos_prompt_choice 'Mesa release' "$TMOS_MESA_RESOLVED_TAG" "$latest" TMOS_MESA_RESOLVED_TAG tmos_latest_mesa_tag || return $?
    fi
    if [[ -z $arg_ffmpeg && -z $env_ffmpeg ]]; then
      latest=$(tmos_latest_ffmpeg_tag 2>/dev/null || true)
      tmos_prompt_choice 'FFmpeg release' "$TMOS_FFMPEG_TAG" "$latest" TMOS_FFMPEG_TAG tmos_latest_ffmpeg_tag || return $?
    fi
    if [[ -z $arg_libva && -z $env_libva ]]; then
      latest=$(tmos_latest_libva_tag 2>/dev/null || true)
      tmos_prompt_choice 'libva release' "$TMOS_LIBVA_VERSION" "$latest" TMOS_LIBVA_VERSION tmos_latest_libva_tag || return $?
    fi
    case $TMOS_LIBVA_VERSION in
      2.23.0) TMOS_INTEL_MEDIA_TAG=intel-media-26.2.4; paired_gmmlib_tag=intel-gmmlib-22.10.0 ;;
      2.24.1) TMOS_INTEL_MEDIA_TAG=intel-media-26.3.5; paired_gmmlib_tag=intel-gmmlib-22.10.2 ;;
      *) _tmos_version_die "No verified Intel media-driver/GmmLib pairing exists for libva $TMOS_LIBVA_VERSION." ;;
    esac
    local paired_gmmlib_version=${paired_gmmlib_tag#intel-gmmlib-}
    if [[ -z $TMOS_GMMLIB_VERSION ]]; then
      if [[ -n ${TMOS_GMMLIB_TAG:-} ]]; then TMOS_GMMLIB_VERSION=${TMOS_GMMLIB_TAG#intel-gmmlib-};
      else TMOS_GMMLIB_VERSION=$paired_gmmlib_version; fi
    fi
    if [[ -z $arg_gmmlib && -z $env_gmmlib ]]; then
      latest=$(tmos_latest_gmmlib_tag 2>/dev/null || true)
      tmos_prompt_choice 'GmmLib release' "$TMOS_GMMLIB_VERSION" "$latest" TMOS_GMMLIB_VERSION tmos_latest_gmmlib_tag || return $?
    fi
  else
    case $TMOS_LIBVA_VERSION in
      2.23.0) TMOS_INTEL_MEDIA_TAG=intel-media-26.2.4; paired_gmmlib_tag=intel-gmmlib-22.10.0 ;;
      2.24.1) TMOS_INTEL_MEDIA_TAG=intel-media-26.3.5; paired_gmmlib_tag=intel-gmmlib-22.10.2 ;;
      *) paired_gmmlib_tag='' ;;
    esac
    if [[ -z $TMOS_GMMLIB_VERSION ]]; then
      if [[ -n ${TMOS_GMMLIB_TAG:-} ]]; then TMOS_GMMLIB_VERSION=${TMOS_GMMLIB_TAG#intel-gmmlib-};
      else TMOS_GMMLIB_VERSION=${paired_gmmlib_tag#intel-gmmlib-}; fi
    fi
  fi

  # The owner lock is authoritative for the GPU/media stack. Interactive
  # prompts, environment overrides and the previous success manifest may pick a
  # different tag, but a build may never drift from the locked versions.
  local media_lock="${TMOS_MEDIA_LOCK:-$TMOS_VERSION_ROOT/config/media-versions.lock.json}"
  if [[ -s $media_lock ]]; then
    local lock_mesa lock_ffmpeg lock_libva lock_gmmlib lock_intel_media
    lock_mesa=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(mesa-[0-9][^"]*)".*/\1/p' "$media_lock" | head -n1)
    lock_ffmpeg=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(n[0-9][^"]*)".*/\1/p' "$media_lock" | head -n1)
    lock_libva=$(sed -nE 's/.*"version"[[:space:]]*:[[:space:]]*"([0-9]+[.][0-9]+[.][0-9]+)".*/\1/p' "$media_lock" | head -n1)
    lock_gmmlib=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-gmmlib-[0-9][^"]*)".*/\1/p' "$media_lock" | head -n1)
    lock_intel_media=$(sed -nE 's/.*"tag"[[:space:]]*:[[:space:]]*"(intel-media-[0-9][^"]*)".*/\1/p' "$media_lock" | head -n1)
    [[ -n $lock_mesa && -n $lock_ffmpeg && -n $lock_libva && -n $lock_gmmlib && -n $lock_intel_media ]] \
      || _tmos_version_die "media lock is incomplete: $media_lock"
    [[ -z $arg_mesa || $arg_mesa == "$lock_mesa" ]] \
      || _tmos_version_die "--mesa $arg_mesa conflicts with the owner lock ($lock_mesa)."
    [[ -z $arg_ffmpeg || $arg_ffmpeg == "$lock_ffmpeg" ]] \
      || _tmos_version_die "--ffmpeg $arg_ffmpeg conflicts with the owner lock ($lock_ffmpeg)."
    [[ -z $arg_libva || $arg_libva == "$lock_libva" ]] \
      || _tmos_version_die "--libva $arg_libva conflicts with the owner lock ($lock_libva)."
    [[ -z $arg_gmmlib || "intel-gmmlib-$arg_gmmlib" == "$lock_gmmlib" || $arg_gmmlib == "${lock_gmmlib#intel-gmmlib-}" ]] \
      || _tmos_version_die "--gmmlib $arg_gmmlib conflicts with the owner lock ($lock_gmmlib)."
    TMOS_MESA_RESOLVED_TAG=$lock_mesa
    TMOS_FFMPEG_TAG=$lock_ffmpeg
    TMOS_LIBVA_VERSION=$lock_libva
    TMOS_GMMLIB_VERSION=${lock_gmmlib#intel-gmmlib-}
    TMOS_INTEL_MEDIA_TAG=$lock_intel_media
    # Recompute the verified libva pairing for the locked versions.
    case $TMOS_LIBVA_VERSION in
      2.23.0) paired_gmmlib_tag=intel-gmmlib-22.10.0 ;;
      2.24.1) paired_gmmlib_tag=intel-gmmlib-22.10.2 ;;
      *) paired_gmmlib_tag='' ;;
    esac
  fi

  if ! tmos_fedora_release_supported "$TMOS_FEDORA_RELEASE"; then
    {
      printf 'version-check: mirror releases base=%s cloud=%s\n' \
        "${TMOS_FEDORA_RELEASES_BASE_URL:-}" "${TMOS_FEDORA_CLOUD_IMAGES_URL:-}"
      curl -s -o /dev/null -w 'version-check: Everything repomd HTTP %{http_code}\n' -L --max-time 20 \
        "${TMOS_FEDORA_RELEASES_BASE_URL:-https://dl.fedoraproject.org/pub/fedora/linux/releases}/$TMOS_FEDORA_RELEASE/Everything/x86_64/os/repodata/repomd.xml" || true
      curl -s -o /dev/null -w 'version-check: Cloud images HTTP %{http_code}\n' -L --max-time 20 \
        "${TMOS_FEDORA_CLOUD_IMAGES_URL:-https://download.fedoraproject.org/pub/fedora/linux/releases}/$TMOS_FEDORA_RELEASE/Cloud/x86_64/images/" || true
    } >&2
    _tmos_version_die "Fedora $TMOS_FEDORA_RELEASE is not a supported stable release with an official x86_64 Everything repository."
  fi
  [[ $TMOS_MESA_RESOLVED_TAG =~ ^mesa-[0-9]+\.[0-9]+\.[0-9]+$ ]] || _tmos_version_die 'Mesa must be a stable mesa-X.Y.Z release tag.'
  [[ $TMOS_FFMPEG_TAG =~ ^n[0-9]+\.[0-9]+(\.[0-9]+)?$ ]] || _tmos_version_die 'FFmpeg must be a stable nX.Y[.Z] release tag.'
  [[ $TMOS_LIBVA_VERSION =~ ^[0-9]+\.[0-9]+\.[0-9]+$ ]] || _tmos_version_die 'libva must be a stable X.Y.Z release tag.'

  local mesa_repo=${TMOS_MESA_GIT_URL:-https://gitlab.freedesktop.org/mesa/mesa.git}
  TMOS_MESA_COMMIT=$(tmos_resolve_tag_commit "$mesa_repo" "$TMOS_MESA_RESOLVED_TAG") || _tmos_version_die "Mesa tag not found upstream: $TMOS_MESA_RESOLVED_TAG"
  TMOS_FFMPEG_COMMIT=$(tmos_resolve_tag_commit https://github.com/FFmpeg/FFmpeg.git "$TMOS_FFMPEG_TAG") || _tmos_version_die "FFmpeg tag not found upstream: $TMOS_FFMPEG_TAG"
  TMOS_LIBVA_COMMIT=$(tmos_resolve_tag_commit https://github.com/intel/libva.git "$TMOS_LIBVA_VERSION") || _tmos_version_die "libva tag not found upstream: $TMOS_LIBVA_VERSION"

  # Intel publishes quarterly media-driver releases with an explicitly paired
  # GmmLib/libva ABI. Do not guess combinations for arbitrary libva tags.
  [[ -n $paired_gmmlib_tag ]] || _tmos_version_die "No verified Intel media-driver/GmmLib pairing exists for libva $TMOS_LIBVA_VERSION."
  TMOS_GMMLIB_TAG="intel-gmmlib-${TMOS_GMMLIB_VERSION}"
  [[ $TMOS_GMMLIB_TAG =~ ^intel-gmmlib-[0-9]+\.[0-9]+\.[0-9]+$ ]] || _tmos_version_die 'GmmLib must be a stable X.Y.Z release tag.'
  [[ $TMOS_GMMLIB_TAG == "$paired_gmmlib_tag" ]] || _tmos_version_die "GmmLib $TMOS_GMMLIB_TAG is not the verified pairing for libva $TMOS_LIBVA_VERSION (requires $paired_gmmlib_tag)."
  TMOS_INTEL_VAAPI_TAG=2.4.1
  TMOS_INTEL_MEDIA_COMMIT=$(tmos_resolve_tag_commit https://github.com/intel/media-driver.git "$TMOS_INTEL_MEDIA_TAG") || _tmos_version_die "Intel media-driver tag not found upstream: $TMOS_INTEL_MEDIA_TAG"
  TMOS_GMMLIB_COMMIT=$(tmos_resolve_tag_commit https://github.com/intel/gmmlib.git "$TMOS_GMMLIB_TAG") || _tmos_version_die "GmmLib tag not found upstream: $TMOS_GMMLIB_TAG"
  TMOS_INTEL_VAAPI_COMMIT=$(tmos_resolve_tag_commit https://github.com/intel/intel-vaapi-driver.git "$TMOS_INTEL_VAAPI_TAG") || _tmos_version_die "Legacy Intel VA-API tag not found upstream: $TMOS_INTEL_VAAPI_TAG"

  local selection_dir="$TMOS_WORK_ROOT/TMOS/build-selection"
  mkdir -p "$selection_dir"
  TMOS_BUILD_RUN_ID="$(date -u +%Y%m%dT%H%M%SZ)-${BASHPID}"
  TMOS_BUILD_MANIFEST="$selection_dir/$TMOS_BUILD_RUN_ID/manifest.json"
  mkdir -p "$(dirname -- "$TMOS_BUILD_MANIFEST")"
  TMOS_FFMPEG_PAYLOAD_ROOT="$TMOS_WORK_ROOT/TMOS/fedora-$TMOS_FEDORA_RELEASE/ffmpeg/$TMOS_FFMPEG_TAG/payload"
  TMOS_FFMPEG_SDK_ROOT="$TMOS_DATA_ROOT/sdk/fedora-$TMOS_FEDORA_RELEASE/ffmpeg/$TMOS_FFMPEG_TAG"
  local manifest_tmp="$TMOS_BUILD_MANIFEST.tmp"
  cat >"$manifest_tmp" <<EOF
{"schema":1,"runId":"$TMOS_BUILD_RUN_ID","status":"selected","fedora":"$TMOS_FEDORA_RELEASE","hostFedora":"$host_fedora","hostArchitecture":"$host_arch","targetArchitecture":"x86_64","mesaTag":"$TMOS_MESA_RESOLVED_TAG","mesaCommit":"$TMOS_MESA_COMMIT","ffmpegTag":"$TMOS_FFMPEG_TAG","ffmpegCommit":"$TMOS_FFMPEG_COMMIT","libvaVersion":"$TMOS_LIBVA_VERSION","libvaCommit":"$TMOS_LIBVA_COMMIT","intelMediaTag":"$TMOS_INTEL_MEDIA_TAG","intelMediaCommit":"$TMOS_INTEL_MEDIA_COMMIT","gmmlibTag":"$TMOS_GMMLIB_TAG","gmmlibCommit":"$TMOS_GMMLIB_COMMIT","intelVaapiTag":"$TMOS_INTEL_VAAPI_TAG","intelVaapiCommit":"$TMOS_INTEL_VAAPI_COMMIT","buildMirror":"$TMOS_BUILD_MIRROR_ID","gpuTargets":["amd","intel"],"buildFlags":{"x11":false,"glx":false,"wayland":true}}
EOF
  mv -f -- "$manifest_tmp" "$TMOS_BUILD_MANIFEST"
  export TMOS_BUILD_RUN_ID TMOS_FEDORA_RELEASE TMOS_MESA_RESOLVED_TAG TMOS_MESA_COMMIT TMOS_FFMPEG_TAG TMOS_FFMPEG_COMMIT TMOS_LIBVA_VERSION TMOS_LIBVA_COMMIT TMOS_INTEL_MEDIA_TAG TMOS_INTEL_MEDIA_COMMIT TMOS_GMMLIB_TAG TMOS_GMMLIB_VERSION TMOS_GMMLIB_COMMIT TMOS_INTEL_VAAPI_TAG TMOS_INTEL_VAAPI_COMMIT TMOS_BUILD_MANIFEST TMOS_FFMPEG_PAYLOAD_ROOT TMOS_FFMPEG_SDK_ROOT
  printf 'Selected build versions: Fedora %s, Mesa %s, FFmpeg %s, libva %s, GmmLib %s\n' \
    "$TMOS_FEDORA_RELEASE" "$TMOS_MESA_RESOLVED_TAG" "$TMOS_FFMPEG_TAG" "$TMOS_LIBVA_VERSION" "$TMOS_GMMLIB_TAG"
}
