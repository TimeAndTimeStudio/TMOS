#!/usr/bin/env bash

# This check is called inside the Fedora build VM. The development host release
# is recorded separately and is deliberately allowed to differ from target.
tmos_assert_host_target_fedora() {
    local host_fedora=${1:-} target_fedora=${2:-} arch=${3:-}
    [[ $host_fedora =~ ^[0-9]+$ ]] || {
        printf 'Fedora build host release is not numeric: %s\n' "${host_fedora:-<empty>}" >&2
        return 1
    }
    [[ $target_fedora =~ ^[0-9]+$ ]] || {
        printf 'Fedora image target release is not numeric: %s\n' "${target_fedora:-<empty>}" >&2
        return 1
    }
    ((host_fedora >= 44)) || {
        printf 'TMOS build guests require Fedora 44 or newer; found Fedora %s.\n' "$host_fedora" >&2
        return 1
    }
    ((target_fedora >= 44)) || {
        printf 'TMOS Fedora targets must be 44 or newer; found Fedora %s.\n' "$target_fedora" >&2
        return 1
    }
    [[ $arch == x86_64 ]] || {
        printf 'TMOS image builds require an x86_64 host; found %s.\n' "${arch:-<empty>}" >&2
        return 1
    }
    [[ $target_fedora == "$host_fedora" ]] || {
        printf 'Build guest Fedora %s does not match selected target Fedora %s.\n' \
            "$host_fedora" "$target_fedora" >&2
        return 1
    }
}
