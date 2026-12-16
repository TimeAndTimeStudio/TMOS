#!/usr/bin/env bash
# Run the production RPM resolver against deterministic download failures.
set -Eeuo pipefail
ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
TEST_ROOT=$(mktemp -d /tmp/tmos-resolve-test-XXXXXX)
trap 'rm -rf -- "$TEST_ROOT"' EXIT
mkdir -p "$TEST_ROOT/bin"
cat > "$TEST_ROOT/bin/dnf5" <<'SH'
#!/usr/bin/env bash
set -Eeuo pipefail
case " $* " in
  *' clean metadata '*) touch "$CASE_ROOT/refreshed"; exit 0 ;;
  *' makecache '*)
    repodata="$TMOS_WORK_ROOT/TMOS/fedora-44/payload/work/cache/updates-fixture/repodata"
    mkdir -p "$repodata"
    cp "$TMOS_SOURCE_ROOT/tests/fixtures/fedora-comps-gnome.xml" "$repodata/fedora-comps.xml"
    exit 0
    ;;
  *' --url '*)
    printf 'https://download.example.test/packages/current-1.0-1.fc44.x86_64.rpm\n'
    printf 'https://download.example.test/packages/remaining-1.0-1.fc44.noarch.rpm\n'
    printf 'https://download.example.test/packages/fedora-gpg-keys-44-1.noarch.rpm\n'
    printf 'https://download.example.test/packages/glib2-devel-1.0-1.fc44.x86_64.rpm\n'
    printf 'https://download.example.test/packages/pkgconf-pkg-config-2.5.1-2.fc44.noarch.rpm\n'
    printf 'https://download.example.test/packages/gpgme-2.0.1-6.fc44.x86_64.rpm\n'
    printf 'https://download.example.test/packages/libgpg-error-1.61-2.fc44.x86_64.rpm\n'
    exit 0
    ;;
  *' download '*)
    count=0
    [[ ! -f $CASE_ROOT/count ]] || read -r count < "$CASE_ROOT/count"
    count=$((count + 1))
    printf '%s\n' "$count" > "$CASE_ROOT/count"
    for arg in "$@"; do
      if [[ $arg == --destdir=* ]]; then dest=${arg#--destdir=}; fi
    done
    [[ -n ${dest:-} ]] || exit 2
    case $SCENARIO in
      cancel) exit 130 ;;
      exhausted) exit 23 ;;
      retry)
        if ((count == 1)); then
          printf 'already downloaded\n' > "$dest/cached.rpm"
          printf 'fixture: HTTP 404\n' >&2
          exit 1
        fi
        [[ ! -e $dest/cached.rpm && -f $CASE_ROOT/refreshed ]]
        mkdir -p "$dest"
        printf 'fresh resolved package\n' > "$dest/current-1.0-1.fc44.x86_64.rpm"
        printf 'remaining package\n' > "$dest/remaining-1.0-1.fc44.noarch.rpm"
        printf 'target signing key package\n' > "$dest/fedora-gpg-keys-44-1.noarch.rpm"
        printf 'glib2 development package\n' > "$dest/glib2-devel-1.0-1.fc44.x86_64.rpm"
        printf 'pkgconf config package\n' > "$dest/pkgconf-pkg-config-2.5.1-2.fc44.noarch.rpm"
        printf 'gpgme package\n' > "$dest/gpgme-2.0.1-6.fc44.x86_64.rpm"
        printf 'libgpg-error package\n' > "$dest/libgpg-error-1.61-2.fc44.x86_64.rpm"
        printf 'Downloading Packages:\n'
        printf ' current-1.0-1.fc44.x86_64 100%% | 1.0 MiB/s | 1.0 MiB | 00m01s\n'
        printf ' remaining-1.0-1.fc44.noarch 100%% | 1.0 MiB/s | 1.0 MiB | 00m01s\n'
        ;;
    esac
    ;;
  *) exit 2 ;;
esac
SH
cat > "$TEST_ROOT/bin/rpm" <<'SH'
#!/usr/bin/env bash
if [[ $1 == -q && $2 == gpg-pubkey ]]; then printf '36f612dcf27f7d1a48a835e4dbfcf71c6d9f90a6\n'; exit 0; fi
case "$*" in
  '-E %{fedora}') printf '44\n' ;;
  '-E %{_arch}') printf 'x86_64\n' ;;
  *'--initdb') mkdir -p "$2" ;;
  '-qp --qf %{ARCH}'*) printf 'x86_64' ;;
  '-qp --qf %{NAME}'*) printf 'glib2-devel' ;;
  '-qp --qf '*FILEMODES*)
    case "${@: -1}" in
      *libgpg-error-*) printf -- '-rw-r--r--\t/usr/lib64/libgpg-error.so.0\n' ;;
      *gpgme-*) printf -- '-rw-r--r--\t/usr/lib64/libgpgme.so.45\n' ;;
      *pkgconf-pkg-config-*) printf -- '-rwxr-xr-x\t/usr/bin/pkg-config\n' ;;
      *) printf -- '-rwxr-xr-x\t/usr/bin/gresource\n' ;;
    esac
    ;;
  '-qpl '*libgpg-error-*) printf '/usr/lib64/libgpg-error.so.0\n/usr/lib64/libgpg-error.so.0.42.1\n' ;;
  '-qpl '*gpgme-*) printf '/usr/lib64/libgpgme.so.45\n/usr/lib64/libgpgme.so.45.0.1\n' ;;
  '-qpl '*pkgconf-pkg-config-*) printf '/usr/bin/pkg-config\n/usr/share/pkgconfig\n' ;;
  '-qpl '*) printf '/usr/bin/gresource\n' ;;
  '-qp --qf %{NEVRA}'*) basename "${@: -1}" .rpm ;;
  *) exit 2 ;;
esac
SH
printf '#!/usr/bin/env bash\nexit 0\n' > "$TEST_ROOT/bin/rpmkeys"
cat > "$TEST_ROOT/bin/gpg" <<'SH'
#!/usr/bin/env bash
printf 'fpr:::::::::36F612DCF27F7D1A48A835E4DBFCF71C6D9F90A6:\n'
SH
cat > "$TEST_ROOT/bin/rpm2cpio" <<'SH'
#!/usr/bin/env bash
printf 'fixture archive\n'
SH
cat > "$TEST_ROOT/bin/cpio" <<'SH'
#!/usr/bin/env bash
mkdir -p etc/pki/rpm-gpg
printf 'fixture key\n' >etc/pki/rpm-gpg/RPM-GPG-KEY-fedora-44-primary
SH
printf '#!/usr/bin/env bash\nexit 0\n' > "$TEST_ROOT/bin/sleep"
chmod +x "$TEST_ROOT/bin/"*
for scenario in retry cancel exhausted; do
  case_root="$TEST_ROOT/$scenario"
  mkdir -p "$case_root"
  status=0
  env PATH="$TEST_ROOT/bin:$PATH" SCENARIO="$scenario" CASE_ROOT="$case_root" \
    TMOS_SOURCE_ROOT="$ROOT" TMOS_DATA_ROOT="$case_root/data" TMOS_FEDORA_RELEASE=44 \
    TMOS_WORK_ROOT="$case_root/work" TMOS_CLI_SESSION=1 TMOS_CLI_EVENT_FILE= \
    bash "$ROOT/build/resolve-packages.sh" > "$case_root/output.log" 2>&1 || status=$?
  if ((status != 0)) && [[ $scenario != cancel && $scenario != exhausted ]]; then
    cat "$case_root/output.log" >&2
  fi
  case $scenario in
    retry)
      [[ $status == 0 && $(cat "$case_root/count") == 2 ]]
      grep -F 'profile RPMs' "$case_root/output.log" >/dev/null
      grep -F 'Fedora 44' "$case_root/output.log" >/dev/null
      rpm_root="$case_root/work/TMOS/fedora-44/payload/rpms"
      live_root="$case_root/work/TMOS/fedora-44/payload/live-rpms"
      [[ -s $rpm_root/.resolved-url-set.sha256 ]]
      [[ $rpm_root/current-1.0-1.fc44.x86_64.rpm -ef $live_root/current-1.0-1.fc44.x86_64.rpm ]]
      [[ $rpm_root/remaining-1.0-1.fc44.noarch.rpm -ef $live_root/remaining-1.0-1.fc44.noarch.rpm ]]
      ;;
    cancel)
      [[ $status == 130 && $(cat "$case_root/count") == 1 && ! -e $case_root/refreshed ]]
      ;;
    exhausted)
      [[ $status == 23 && $(cat "$case_root/count") == 3 ]]
      grep -F 'failed after 3 attempts (exit 23)' "$case_root/output.log" >/dev/null
      ;;
  esac
  printf 'PASS: resolve-packages %s\n' "$scenario"
done
