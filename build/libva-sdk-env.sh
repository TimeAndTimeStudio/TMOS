#!/usr/bin/env bash

tmos_prepare_libva_sdk() {
    local version=${TMOS_LIBVA_VERSION:-2.23.0} fedora=${TMOS_FEDORA_RELEASE:-44}
    TMOS_LIBVA_SDK_ROOT="${TMOS_DATA_ROOT:?TMOS_DATA_ROOT is not configured}/sdk/fedora-$fedora/libva/$version"
    [[ -s "$TMOS_LIBVA_SDK_ROOT/usr/lib64/pkgconfig/libva.pc" && \
       -s "$TMOS_LIBVA_SDK_ROOT/usr/lib64/pkgconfig/libva-drm.pc" && \
       -s "$TMOS_LIBVA_SDK_ROOT/usr/include/va/va.h" && \
       -s "$TMOS_LIBVA_SDK_ROOT/usr/include/va/va_drm.h" && \
       -s "$TMOS_LIBVA_SDK_ROOT/usr/lib64/libva.so.2" && \
       -s "$TMOS_LIBVA_SDK_ROOT/usr/lib64/libva-drm.so.2" ]] || {
        printf 'libva SDK is missing for version %s; run build/build-libva.sh first.\n' "$version" >&2
        return 1
    }
    export TMOS_LIBVA_SDK_ROOT
    export PKG_CONFIG_PATH="$TMOS_LIBVA_SDK_ROOT/usr/lib64/pkgconfig${PKG_CONFIG_PATH:+:$PKG_CONFIG_PATH}"
    export LD_LIBRARY_PATH="$TMOS_LIBVA_SDK_ROOT/usr/lib64${LD_LIBRARY_PATH:+:$LD_LIBRARY_PATH}"
    pkg-config --exists libva libva-drm || {
        printf 'libva SDK pkg-config metadata is invalid: %s\n' "$TMOS_LIBVA_SDK_ROOT/usr/lib64/pkgconfig" >&2
        return 1
    }
}
