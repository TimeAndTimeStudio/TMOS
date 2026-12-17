#!/usr/bin/env bash
set -euo pipefail
TMOS_REPO_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
source "$TMOS_REPO_ROOT/App/TMA/scripts/tma_ui.sh"
tma_ui_bootstrap 'TMOS BUILD BUILD AMD MEDIA STACK' "$TMOS_REPO_ROOT" "$TMOS_REPO_ROOT/build.log" "$0" "$@"
tma_ui_begin 'TMOS BUILD BUILD AMD MEDIA STACK'
tma_plan_singleton "action-${BASHPID}-build-amd-media-stack" 'TMOS BUILD BUILD AMD MEDIA STACK'

ROOT=$(cd -- "$(dirname -- "$0")/.." && pwd)
FFMPEG_TAG=${TMOS_FFMPEG_TAG:-n9.0}
OUT="$TMOS_WORK_ROOT/TMOS/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/$FFMPEG_TAG"
FFMPEG="$TMOS_CACHE_ROOT/ffmpeg/fedora-${TMOS_FEDORA_RELEASE:-44}/$FFMPEG_TAG"
PAYLOAD="$OUT/payload"
SDK="${TMOS_FFMPEG_SDK_ROOT:-${TMOS_DATA_ROOT:?TMOS_DATA_ROOT is not configured}/sdk/fedora-${TMOS_FEDORA_RELEASE:-44}/ffmpeg/$FFMPEG_TAG}"
source "$ROOT/build/libva-sdk-env.sh"
if ! tmos_prepare_libva_sdk; then
    bash "$ROOT/build/build-libva.sh"
    source "$ROOT/build/libva-sdk-env.sh"
fi
tmos_prepare_libva_sdk

for tool in git make cc c++ nasm pkg-config; do
    command -v "$tool" >/dev/null || { printf 'build-amd-media-stack: missing %s; run build/check-host.sh\n' "$tool" >&2; exit 1; }
done
pkg-config --exists openssl libva libva-drm libdrm sdl2 freetype2 harfbuzz zlib || { echo 'FFmpeg development dependencies are missing; run ./install-dep-ffmpeg.sh.' >&2; exit 1; }
jobs=$(nproc)
mkdir -p "$OUT"
configure_args=(--prefix=/usr --libdir=/usr/lib64 --shlibdir=/usr/lib64
    --disable-static --enable-shared --disable-debug --disable-doc --disable-autodetect
    --enable-gpl --enable-version3 --enable-openssl --enable-libdrm --enable-vaapi
    --enable-decoder=h264 --enable-hwaccel=h264_vaapi --enable-sdl2
    --enable-libfreetype --enable-libharfbuzz --enable-zlib --enable-libmp3lame)

ffmpeg_tag=$FFMPEG_TAG
[[ $ffmpeg_tag =~ ^n[0-9]+[.][0-9]+([.][0-9]+)?$ ]] || { echo 'Invalid selected stable FFmpeg tag.' >&2; exit 1; }
mkdir -p "$(dirname -- "$FFMPEG")"

if [[ -d $FFMPEG/.git ]]; then
    git -C "$FFMPEG" fetch --depth 1 origin "refs/tags/$ffmpeg_tag"
    git -C "$FFMPEG" checkout --force --detach FETCH_HEAD
    git -C "$FFMPEG" clean -fdx
else
    rm -rf -- "$FFMPEG"
    git clone --depth 1 --branch "$ffmpeg_tag" --single-branch https://github.com/FFmpeg/FFmpeg.git "$FFMPEG"
fi
ffmpeg_commit=$(git -C "$FFMPEG" rev-parse HEAD)
[[ $ffmpeg_commit =~ ^[0-9a-f]{40}$ ]] || { echo 'Could not resolve the selected FFmpeg tag commit.' >&2; exit 1; }
[[ -z ${TMOS_FFMPEG_COMMIT:-} || $ffmpeg_commit == "$TMOS_FFMPEG_COMMIT" ]] || {
    echo 'FFmpeg source commit differs from the build selection manifest.' >&2; exit 1;
}

rm -rf -- "$PAYLOAD"
mkdir -p "$PAYLOAD"
(
    cd "$FFMPEG"
    PKG_CONFIG_PATH="$PKG_CONFIG_PATH" ./configure "${configure_args[@]}"
    make -j"$jobs"
    make DESTDIR="$PAYLOAD" install
    # A FFmpeg without VA-API DRM compiles cleanly but every -vaapi_device
    # render node fails at runtime with "No VA display found", so TMS and TMV
    # refuse to start. Keep the DRM display backend a hard build requirement.
    libavutil_library=$(compgen -G "$PAYLOAD/usr/lib64/libavutil.so.*" | head -n1)
    [[ -n $libavutil_library ]] || {
        printf 'FFmpeg install stage is missing libavutil.\n' >&2; exit 1
    }
    # `grep -q` exits early and closes the pipe, which makes `strings` die on
    # SIGPIPE; under `set -o pipefail` that would fail a healthy library.
    strings -a "$libavutil_library" | grep -F 'libva-drm' >/dev/null || {
        printf 'FFmpeg was built without VA-API DRM support (libva-drm); -vaapi_device cannot open a render node.\n' >&2
        exit 1
    }
    # Keep a matching build-only SDK outside the runtime payload. TMS's native
    # media engine links against these exact FFmpeg headers and libraries.
    rm -rf -- "$SDK"
    install -d "$SDK/usr/include" "$SDK/usr/lib64/pkgconfig" "$SDK/usr/lib64"
    cp -a "$PAYLOAD/usr/include/." "$SDK/usr/include/"
    cp -a "$PAYLOAD/usr/lib64/pkgconfig/"* "$SDK/usr/lib64/pkgconfig/"
    # Keep every FFmpeg shared library named by the pkg-config files. This
    # includes libswscale/libswresample and libavfilter/libavdevice when built;
    # limiting this to libav*.so left the native TMS engine with an incomplete
    # SDK that could not link or reproduce the runtime ABI.
    find "$PAYLOAD/usr/lib64" -maxdepth 1 \( -type f -o -type l \) -name '*.so*' \
        -exec cp -a -t "$SDK/usr/lib64/" -- {} +
    printf 'FFmpeg tag: %s\nFFmpeg commit: %s\nFedora: %s\nlibva: %s\nlibva commit: %s\n' \
        "$ffmpeg_tag" "$ffmpeg_commit" "${TMOS_FEDORA_RELEASE:-44}" \
        "${TMOS_LIBVA_VERSION:-2.23.0}" "${TMOS_LIBVA_COMMIT:-unknown}" >"$SDK/VERSION"
    decoder_check="$OUT/check-ffmpeg-vaapi-h264-$BASHPID"
    cc -std=c17 -O2 -Wall -Wextra -Werror \
        -I"$SDK/usr/include" "$ROOT/build/check-ffmpeg-vaapi-h264.c" \
        -L"$SDK/usr/lib64" -Wl,-rpath,"$SDK/usr/lib64" \
        -lavcodec -lavutil -o "$decoder_check"
    LD_LIBRARY_PATH="$SDK/usr/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" \
        "$decoder_check"
    rm -f -- "$decoder_check"
# Applications use FFmpeg's runtime tools and shared libraries, not its
# development headers, pkg-config metadata, examples, schemas, or presets.
rm -rf "$PAYLOAD/usr/include" "$PAYLOAD/usr/lib64/pkgconfig" \
    "$PAYLOAD/usr/share/ffmpeg" "$PAYLOAD/usr/share/man" \
    "$PAYLOAD/usr/share/doc/ffmpeg"
)
install -d "$PAYLOAD/usr/share/licenses/tmos-ffmpeg"
for license_file in LICENSE.md COPYING.LGPLv2.1 COPYING.GPLv3; do
    if [[ -s $FFMPEG/$license_file ]]; then
        install -m 0644 "$FFMPEG/$license_file" "$PAYLOAD/usr/share/licenses/tmos-ffmpeg/FFmpeg-$license_file"
    fi
done
install -d "$PAYLOAD/usr/share/tmos"
printf 'FFmpeg: FFmpeg/FFmpeg %s (%s)\nFedora: %s\nlibva: %s (%s)\nVideo: VA-API H.264 decode and hardware encoding enabled\n' \
    "$ffmpeg_tag" "$ffmpeg_commit" "${TMOS_FEDORA_RELEASE:-44}" "${TMOS_LIBVA_VERSION:-2.23.0}" "${TMOS_LIBVA_COMMIT:-unknown}" \
    >"$PAYLOAD/usr/share/tmos/media-stack-versions.txt"
{
    printf 'fedora=%s\nffmpeg=%s\nffmpeg_commit=%s\nlibva=%s\nlibva_commit=%s\n' \
        "${TMOS_FEDORA_RELEASE:-44}" "$ffmpeg_tag" "$ffmpeg_commit" \
        "${TMOS_LIBVA_VERSION:-2.23.0}" "${TMOS_LIBVA_COMMIT:-unknown}"
    printf 'configure='; printf '%q ' "${configure_args[@]}"; printf '\n'
    for dependency in openssl libdrm sdl2 freetype2 harfbuzz zlib lame; do
        printf '%s=%s\n' "$dependency" "$(PKG_CONFIG_PATH="$PKG_CONFIG_PATH" pkg-config --modversion "$dependency")"
    done
    cc --version | head -n1
    make --version | head -n1
} >"$PAYLOAD/usr/share/tmos/ffmpeg-build-fingerprint.txt"
sha256sum "$PAYLOAD/usr/share/tmos/ffmpeg-build-fingerprint.txt" | awk '{print $1}' \
    >"$PAYLOAD/usr/share/tmos/ffmpeg-build-fingerprint.sha256"
payload_tool() {
    local tool=$1
    shift
    LD_LIBRARY_PATH="$PAYLOAD/usr/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}" "$PAYLOAD/usr/bin/$tool" "$@"
}
payload_tool ffmpeg -hide_banner -version
payload_tool ffprobe -hide_banner -version
payload_tool ffplay -hide_banner -version
for capability in filters encoders decoders; do
    case "$capability" in
        filters) required=(drawtext eq scale overlay colorchannelmixer) ;;
        encoders) required=(h264_vaapi aac mjpeg png ffv1 libmp3lame) ;;
        decoders) required=(png mjpeg h264) ;;
    esac
    available=$(payload_tool ffmpeg -hide_banner "-$capability" 2>/dev/null)
    for name in "${required[@]}"; do
        grep -Eq "^[[:space:]]*[^[:space:]]+[[:space:]]+$name[[:space:]]" <<<"$available" || {
            printf 'FFmpeg payload is missing required %s entry: %s\n' "$capability" "$name" >&2
            exit 1
        }
    done
done
payload_tool ffmpeg -hide_banner -buildconf 2>&1 | grep -Fq -- '--enable-opencl' && {
    printf 'FFmpeg must be built without OpenCL; ocl-icd is AMD-only and TMS/TMV do not use OpenCL filters.\n' >&2
    exit 1
}
payload_tool ffmpeg -hide_banner -hwaccels 2>&1 | grep -E '^[[:space:]]*vaapi$' >/dev/null
printf 'Built AMD FFmpeg %s with VA-API H.264 and without OpenCL in %s\n' "$ffmpeg_tag" "$PAYLOAD"
printf 'Build-only FFmpeg SDK: %s\n' "$SDK"
