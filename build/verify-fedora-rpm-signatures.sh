#!/usr/bin/env bash
set -euo pipefail

key=${1:?usage: verify-fedora-rpm-signatures.sh FEDORA-KEY RPM...}
shift
[[ -s $key && $# -gt 0 ]] || { echo 'Fedora key and at least one RPM are required.' >&2; exit 2; }
for tool in gpg rpm rpmkeys; do
    command -v "$tool" >/dev/null || { printf 'RPM signature verification requires %s.\n' "$tool" >&2; exit 1; }
done
# Build hosts must match the target Fedora release. Confirm that the target's
# primary key shipped in the resolved fedora-gpg-keys RPM is already trusted
# by the host RPM database, then verify every package with that database.
# A private transient RPM DB is unsuitable inside the CLI runner: rpm's lock
# file may be created by a differently scoped child process.
key_fingerprint=$(gpg --batch --show-keys --with-colons "$key" 2>/dev/null |
    awk -F: '$1 == "fpr" { print tolower($10); exit }')
[[ $key_fingerprint =~ ^[0-9a-f]{40}$ ]] || {
    printf 'Could not read the Fedora primary key fingerprint from %s.\n' "$key" >&2
    exit 1
}
trusted_fingerprints=$(rpm -q gpg-pubkey --qf '%{VERSION}\n' 2>/dev/null | tr '[:upper:]' '[:lower:]' || true)
grep -Fxq -- "$key_fingerprint" <<<"$trusted_fingerprints" || {
    printf 'Fedora primary key %s is not trusted by the host RPM database.\n' "$key_fingerprint" >&2
    exit 1
}
for package in "$@"; do
    rpmkeys --checksig "$package"
done
