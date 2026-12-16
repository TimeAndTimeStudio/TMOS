#!/usr/bin/env bash

tmos_acquire_image_build_lock() {
    [[ ${TMOS_IMAGE_BUILD_LOCKED:-0} == 1 ]] && return 0
    mkdir -p "${TMOS_WORK_ROOT:?TMOS_WORK_ROOT is not configured}/TMOS"
    exec {TMOS_IMAGE_BUILD_LOCK_FD}>"$TMOS_WORK_ROOT/TMOS/image-build.lock"
    if ! flock -n "$TMOS_IMAGE_BUILD_LOCK_FD"; then
        printf 'TMOS image build is already using shared output and RPM directories.\n' >&2
        return 75
    fi
    export TMOS_IMAGE_BUILD_LOCKED=1
}
