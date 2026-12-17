#!/usr/bin/env bash
# Owner: Time And Time Studio
# host-media-build.sh — build the locked media stack on the host, once.
#
# Components are keyed by the lock file hash: when the cache manifest matches,
# the build is skipped. This is the host-side replacement for the guest Mesa /
# Intel / FFmpeg compile phases (see docs/td/HOST-MEDIA-BUILD-PLAN.md).
set -Eeuo pipefail
HERE="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)"
ROOT="$(cd -- "$HERE/.." && pwd)"
. "$HERE/media-cache.sh"

mode=${1:-status}
case $mode in
  status)
    printf 'lock: %s (fedora %s, sha256 %.12s…)\n' "$TMOS_MEDIA_LOCK" "$TMOS_LOCK_FEDORA" "$TMOS_MEDIA_LOCK_SHA256"
    printf 'mesa %s · intel-media %s · gmmlib %s · libva %s · ffmpeg %s\n' \
      "$TMOS_LOCK_MESA" "$TMOS_LOCK_INTEL_MEDIA" "$TMOS_LOCK_GMMLIB" "$TMOS_LOCK_LIBVA" "$TMOS_LOCK_FFMPEG"
    media_cache_status
    ;;
  build)
    # Target-release artifacts need a matching build root. A newer image target
    # cannot reuse an older host's LLVM/glibc ABI, and dnf only enforces the
    # host release inside the builders anyway.
    if [[ $TMOS_MEDIA_BUILD_RELEASE != "${TMOS_LOCK_FEDORA:-0}" ]]; then
      echo "host-media-build: host Fedora $TMOS_MEDIA_BUILD_RELEASE cannot produce Fedora ${TMOS_LOCK_FEDORA} media;" \
           'build inside a matching Fedora root (or let the guest compile once and import that cache).' >&2
      exit 1
    fi
    export TMOS_TMOS_OUTPUT_ROOT="${TMOS_TMOS_OUTPUT_ROOT:-$ROOT/../TMOS-data/output/TMOS}"
    # Host cache builds run unprivileged; only an explicit opt-in asks for sudo.
    export TMOS_CLI_SUDO_POLICY="${TMOS_MEDIA_SUDO_POLICY:-none}"
    # The lock is the only source of versions: map it onto the variable names
    # the individual builders read, so a host build can never pick "latest".
    export TMOS_MESA_RESOLVED_TAG=$TMOS_LOCK_MESA
    export TMOS_INTEL_MEDIA_TAG=$TMOS_LOCK_INTEL_MEDIA
    export TMOS_GMMLIB_TAG=$TMOS_LOCK_GMMLIB
    export TMOS_GMMLIB_VERSION=${TMOS_LOCK_GMMLIB#intel-gmmlib-}
    export TMOS_LIBVA_VERSION=$TMOS_LOCK_LIBVA
    export TMOS_FFMPEG_TAG=$TMOS_LOCK_FFMPEG
    # Builders verify the *build root* release, which is the host release even
    # when the image target (lock "fedora") is newer.
    export TMOS_FEDORA_RELEASE=$TMOS_MEDIA_BUILD_RELEASE
    TMOS_DATA_ROOT=${TMOS_DATA_ROOT:-$ROOT/../TMOS-data}

    lock_repo() { # lock object name -> upstream repository
      python3 - "$TMOS_MEDIA_LOCK" "$1" <<'PY'
import json, sys
print(json.load(open(sys.argv[1]))[sys.argv[2]]["repo"])
PY
    }
    lock_commit() { # repo tag -> commit the tag resolves to
      local repo=$1 tag=$2 peeled plain
      peeled=$(git ls-remote --tags "$repo" "refs/tags/$tag^{}" 2>/dev/null | awk 'NR==1{print $1}')
      plain=$(git ls-remote --tags "$repo" "refs/tags/$tag" 2>/dev/null | awk 'NR==1{print $1}')
      printf '%s\n' "${peeled:-$plain}"
    }
    require_commit() { # env-name repo tag -> export resolved commit
      local var=$1 repo=$2 tag=$3 value
      value=$(lock_commit "$repo" "$tag")
      [[ $value =~ ^[0-9a-f]{40,64}$ ]] || {
        echo "host-media-build: cannot resolve $tag in $repo" >&2; return 1; }
      export "$var=$value"
    }

    require_commit TMOS_INTEL_MEDIA_COMMIT "$(lock_repo intelMediaDriver)" "$TMOS_LOCK_INTEL_MEDIA"
    require_commit TMOS_GMMLIB_COMMIT "$(lock_repo gmmlib)" "$TMOS_LOCK_GMMLIB"
    require_commit TMOS_LIBVA_COMMIT "$(lock_repo libva)" "$TMOS_LOCK_LIBVA"

    libva_manifest="$TMOS_DATA_ROOT/sdk/fedora-$TMOS_FEDORA_RELEASE/libva/$TMOS_LOCK_LIBVA/usr/share/tmos/libva-build-manifest.json"
    [[ -s $libva_manifest ]] || {
      echo "host-media-build: missing libva SDK manifest $libva_manifest (build libva first)" >&2
      exit 1
    }
    export TMOS_BUILD_MANIFEST=$libva_manifest

    rm -rf "${TMOS_TMOS_OUTPUT_ROOT:?}/packages" >/dev/null 2>&1 || true
    mkdir -p "$TMOS_TMOS_OUTPUT_ROOT/packages"
    expect_rpm_version() { # rpm version -> fail when the artifact is not the lock
      local rpm=$1 want=$2 got
      [[ -s $rpm ]] || { echo "host-media-build: $rpm was not produced" >&2; return 1; }
      got=$(rpm -qp --qf '%{VERSION}' "$rpm" 2>/dev/null || true)
      [[ $got == "$want" ]] || {
        echo "host-media-build: $rpm is version '$got', lock requires '$want'" >&2
        return 1
      }
    }
    build_libva() {
      media_cache_ok libva && { echo 'host-media-build: libva cached'; return 0; }
      echo "host-media-build: libva $TMOS_LOCK_LIBVA"
      bash "$ROOT/build/build-libva.sh"
      expect_rpm_version "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-libva.rpm" "$TMOS_LOCK_LIBVA"
      media_cache_record libva "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-libva.rpm"
    }
    build_amd_mesa() {
      media_cache_ok amd-mesa && { echo 'host-media-build: amd-mesa cached'; return 0; }
      echo "host-media-build: amd-mesa $TMOS_LOCK_MESA"
      bash "$ROOT/build/build-amd-mesa.sh"
      bash "$ROOT/build/build-amd-mesa-rpm.sh"
      expect_rpm_version "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-amd-mesa.rpm" "${TMOS_LOCK_MESA#mesa-}"
      media_cache_record amd-mesa "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-amd-mesa.rpm"
    }
    build_intel_media() {
      media_cache_ok intel-media && { echo 'host-media-build: intel-media cached'; return 0; }
      echo "host-media-build: intel-media $TMOS_LOCK_INTEL_MEDIA (gmmlib $TMOS_LOCK_GMMLIB)"
      bash "$ROOT/build/build-intel-media-stack.sh"
      bash "$ROOT/build/build-intel-media-rpm.sh"
      expect_rpm_version "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-media.rpm" "${TMOS_LOCK_INTEL_MEDIA#intel-media-}"
      media_cache_record intel-media "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-media.rpm"
    }
    build_intel_mesa() {
      media_cache_ok intel-mesa && { echo 'host-media-build: intel-mesa cached'; return 0; }
      echo "host-media-build: intel-mesa $TMOS_LOCK_MESA"
      bash "$ROOT/build/build-intel-mesa.sh"
      bash "$ROOT/build/build-intel-mesa-rpm.sh"
      expect_rpm_version "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-mesa.rpm" "${TMOS_LOCK_MESA#mesa-}"
      media_cache_record intel-mesa "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-intel-mesa.rpm"
    }
    build_ffmpeg() {
      media_cache_ok ffmpeg && { echo 'host-media-build: ffmpeg cached'; return 0; }
      echo "host-media-build: ffmpeg $TMOS_LOCK_FFMPEG"
      bash "$ROOT/build/build-amd-media-stack.sh"
      bash "$ROOT/build/build-ffmpeg-rpm.sh"
      expect_rpm_version "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-ffmpeg.rpm" "${TMOS_LOCK_FFMPEG#n}"
      media_cache_record ffmpeg "$TMOS_TMOS_OUTPUT_ROOT/packages/tmos-ffmpeg.rpm"
    }
    build_libva
    build_amd_mesa
    build_intel_media
    build_intel_mesa
    build_ffmpeg
    media_cache_status
    ;;
  *)
    echo "usage: $0 [status|build]" >&2
    exit 2
    ;;
esac
