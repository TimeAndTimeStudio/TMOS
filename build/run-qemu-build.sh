#!/usr/bin/env bash
set -Eeuo pipefail

ROOT=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)
source "$ROOT/config/release.conf"
source "$ROOT/App/TMA/scripts/tma_ui.sh"
source "$ROOT/build/mirror-config.sh"

manifest=''
while (($#)); do
  case $1 in
    --manifest) (($# >= 2)) || { echo 'run-qemu-build: --manifest needs a path.' >&2; exit 2; }; manifest=$2; shift 2 ;;
    *) echo "run-qemu-build: unknown argument: $1" >&2; exit 2 ;;
  esac
done
[[ -s $manifest ]] || { echo 'run-qemu-build: selected version manifest is missing.' >&2; exit 2; }
target_fedora=$(node -e 'process.stdout.write(String(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).fedora||""))' "$manifest")
[[ $target_fedora =~ ^[0-9]+$ ]] || { echo 'run-qemu-build: invalid Fedora release in manifest.' >&2; exit 2; }
run_id=$(node -e 'process.stdout.write(String(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).runId||""))' "$manifest")
[[ $run_id =~ ^[0-9]{8}T[0-9]{6}Z-[0-9]+$ ]] || { echo 'run-qemu-build: invalid run ID in manifest.' >&2; exit 2; }

tma_ui_begin 'TMOS Fedora QEMU build'
stage_ids=(qemu-apps qemu-tools qemu-cloud qemu-bootstrap qemu-transfer)
stage_labels=('Update all TMOS apps' 'Prepare host QEMU tools' 'Verify Fedora Cloud image' 'Prepare KVM build VM' 'Copy build inputs')
guest_labels=('Build environment preflight' 'Run pre-build checks' 'Build DRM libva' 'Intel VA drivers' 'FFmpeg dependencies' 'AMD Mesa' 'Intel Mesa' 'Resolve installer RPMs' 'RPM checksums' 'Build Plymouth script plugin' 'Build initramfs' 'Compress live root' 'Assemble USB image' 'Verify USB image')
for i in "${!stage_ids[@]}"; do tma_plan_register "${stage_ids[i]}" "$((i + 1))/21 ${stage_labels[i]}"; done
for i in "${!guest_labels[@]}"; do tma_plan_register "guest-$((i + 1))" "$((i + 6))/21 ${guest_labels[i]}"; done
tma_plan_register qemu-return '20/21 Verify returned image'
tma_plan_register qemu-publish '21/21 Publish release image'
tma_plan_lock
stage_start() { tma_plan_start "$1" "$2"; }
stage_done() { tma_plan_done "$1"; }
die() { printf 'QEMU build: %s\n' "$*" >&2; exit 1; }
require_cmd() { command -v "$1" >/dev/null 2>&1 || die "missing host command '$1'; install QEMU build-host tools and retry."; }
# Per-step progress: register a weighted phase on a stage and push live
# completed/total counters so the CLI box shows a detailed running percentage
# for that step instead of only a final 0%/100% flip.
phase() { tma_progress_phase "$1" "$2" "$3" "${4:-1}"; }
pct() { tma_progress_update "$1" "$2" "$3" "$4" "${5:-items}"; }
# Host-side audit log: the unit verdict and its raw systemd evidence are
# written here so a lost controller connection is never misread as success.
host_log() { printf '%s\n' "$*" >>"$HOST_CTRL_LOG"; }
stage_start qemu-apps '1/21 Update all TMOS apps'
phase qemu-apps refresh-apps 'Update bundled TMOS apps' 7
app_done=0
for app_name in TMC TMF TMG TML TMT TMV; do
  app_update="$ROOT/App/$app_name/update.sh"
  app_lower=$(printf '%s' "$app_name" | tr '[:upper:]' '[:lower:]')
  app_ver=$(cat "$ROOT/App/$app_name/APP_VERSION" 2>/dev/null || true)
  if [[ -x $app_update && -n $app_ver && -d "$TMOS_OUTPUT_ROOT/apps/$app_name/$app_lower-$app_ver" ]]; then
    TMOS_CLI_NO_PAUSE=1 bash "$app_update" >/dev/null || die "failed to update $app_name bundle"
  fi
  app_done=$((app_done + 1))
  pct qemu-apps refresh-apps "$app_done" 7 apps
done
if [[ -f "$ROOT/App/TMS/APP_VERSION" ]]; then
  tms_ver=$(cat "$ROOT/App/TMS/APP_VERSION")
  if [[ -d "$TMOS_OUTPUT_ROOT/apps/TMS/tms-$tms_ver" ]]; then
    cp -a "$ROOT/App/TMS/web/." "$TMOS_OUTPUT_ROOT/apps/TMS/tms-$tms_ver/web/"
    tar -C "$TMOS_OUTPUT_ROOT/apps/TMS" -czf "$TMOS_OUTPUT_ROOT/apps/TMS/tms-$tms_ver.tar.gz" "tms-$tms_ver"
  fi
fi
pct qemu-apps refresh-apps 7 7 apps
stage_done qemu-apps

stage_start qemu-tools '2/21 Prepare host QEMU tools'
phase qemu-tools host-tools 'Verify QEMU host tools' 2
missing_host_tools=()
for tool in qemu-system-x86_64 qemu-img cloud-localds genisoimage ssh ssh-keygen ssh-keyscan scp gpgv curl node tar sha256sum; do
  command -v "$tool" >/dev/null 2>&1 || missing_host_tools+=("$tool")
done
pct qemu-tools host-tools 1 2 steps
if command -v qemu-system-x86_64 >/dev/null 2>&1 && ! qemu-system-x86_64 -display help 2>&1 | grep -Eq '(^|[[:space:]])gtk([[:space:]]|$)'; then
  missing_host_tools+=(qemu-ui-gtk)
fi
if ((${#missing_host_tools[@]})); then
  command -v gnome-terminal >/dev/null 2>&1 || die "missing host commands: ${missing_host_tools[*]}; GNOME Terminal is required to install QEMU build tools."
  gnome-terminal --wait --title='TMOS QEMU build tools' -- bash -lc \
    'sudo dnf install -y cloud-utils genisoimage qemu-system-x86-core qemu-ui-gtk qemu-img openssh-clients gnupg2; status=$?; printf "\\nHost tool installation exit: %s\\n" "$status"; read -r -p "Press Enter to close this terminal..." _; exit "$status"' \
    || die 'host QEMU tool installation failed.'
fi
for tool in qemu-system-x86_64 qemu-img cloud-localds genisoimage ssh ssh-keygen ssh-keyscan scp gpgv curl node tar sha256sum; do require_cmd "$tool"; done
qemu-system-x86_64 -display help 2>&1 | grep -Eq '(^|[[:space:]])gtk([[:space:]]|$)' || die 'QEMU is installed without its GTK display; install qemu-ui-gtk in GNOME Terminal.'
pct qemu-tools host-tools 2 2 steps
stage_done qemu-tools
[[ -e /dev/kvm && -r /dev/kvm && -w /dev/kvm ]] || die 'KVM is unavailable to this user; refusing to fall back to TCG.'
[[ -n ${DISPLAY:-}${WAYLAND_DISPLAY:-} ]] || die 'a graphical session is required so the Fedora VM console remains visible.'

cpus=${TMOS_VM_CPUS:-8}; memory_gib=${TMOS_VM_MEMORY_GIB:-16}; disk_gib=${TMOS_VM_DISK_GIB:-120}
[[ $cpus =~ ^[1-9][0-9]*$ && $memory_gib =~ ^[1-9][0-9]*$ && $disk_gib =~ ^[1-9][0-9]*$ ]] || die 'VM CPU, memory, and disk sizes must be positive whole numbers.'
mem_kib=$(awk '/MemAvailable:/ {print $2}' /proc/meminfo)
need_kib=$((memory_gib * 1024 * 1024 + 2 * 1024 * 1024))
((mem_kib >= need_kib)) || die "not enough available memory: need ${memory_gib} GiB plus 2 GiB for the host."
free_kib=$(df -Pk "$TMOS_DATA_ROOT" | awk 'NR==2 {print $4}')
((free_kib >= disk_gib * 1024 * 1024 + 5 * 1024 * 1024)) || die "not enough free space for a sparse ${disk_gib} GiB VM disk and build outputs (need the disk size plus 5 GiB)."

VM_ROOT="$TMOS_WORK_ROOT/TMOS/qemu-build/$run_id"
DISK_ROOT="$TMOS_WORK_ROOT/TMOS/qemu-build/fedora-$target_fedora"
mkdir -p "$VM_ROOT" "$DISK_ROOT"
HOST_CTRL_LOG="$VM_ROOT/host-controller.log"
# Build policy: exactly one fresh disk per build round. The disk lives under
# work/TMOS/qemu-build (excluded from the guest data copy and return) so it is
# never shipped to the Fedora build VM or clobbered by the cache import.
BUILD_DISK="$DISK_ROOT/build-disk.qcow2"; SEED="$VM_ROOT/cloud-init.iso"
KEY="$VM_ROOT/ssh_ed25519"; HOST_KEY="$VM_ROOT/ssh_host_ed25519_key"; KNOWN_HOSTS="$VM_ROOT/known_hosts"
QEMU_LOG="$VM_ROOT/qemu.log"; QEMU_PID=''; TAIL_PID=''; port=$(shuf -i 20000-45000 -n 1)
ssh_opts=(-p "$port" -i "$KEY" -o BatchMode=yes -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=$KNOWN_HOSTS" -o ConnectTimeout=5 -o ServerAliveInterval=10 -o ServerAliveCountMax=3)
scp_opts=(-P "$port" -i "$KEY" -o BatchMode=yes -o IdentitiesOnly=yes -o StrictHostKeyChecking=yes -o "UserKnownHostsFile=$KNOWN_HOSTS")
# Short guest commands occasionally lose the SSH transport right after dnf
# installs system packages (observed after the Node.js install: the install
# completed, then the next SSH returned 255). Retry only transport failures;
# a real remote command failure still aborts immediately.
guest_ssh() {
  local attempt=0 status=0
  while (( attempt < 6 )); do
    if ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "$@"; then
      return 0
    else
      status=$?
    fi
    (( status == 255 )) || return "$status"
    attempt=$((attempt + 1))
    sleep 2
  done
  return 255
}
stop_vm() {
  local status=$?
  trap - EXIT INT TERM HUP
  [[ -z $TAIL_PID ]] || { kill "$TAIL_PID" 2>/dev/null || true; wait "$TAIL_PID" 2>/dev/null || true; }
  if [[ -n $QEMU_PID ]] && kill -0 "$QEMU_PID" 2>/dev/null; then
    kill -TERM "$QEMU_PID" 2>/dev/null || true
    for _ in {1..30}; do kill -0 "$QEMU_PID" 2>/dev/null || break; sleep 0.2; done
    kill -KILL "$QEMU_PID" 2>/dev/null || true; wait "$QEMU_PID" 2>/dev/null || true
  fi
  # The build disk is recreated from the verified Cloud image every round.
  # Never leave a multi-GiB qcow2 behind after a failed or finished round.
  if [[ -n ${BUILD_DISK:-} ]]; then
    rm -f -- "$BUILD_DISK" "$BUILD_DISK.sha256"
  fi
  exit "$status"
}
trap stop_vm EXIT; trap 'exit 130' INT; trap 'exit 143' TERM HUP

# Resolve the single user-chosen build mirror: the manifest's recorded preset id
# is used. Everything the build downloads — the Cloud image, the guest
# repositories, and RPM resolution — uses this one server. There is no
# automatic timeout/mirror fallback: if the mirror is unusable for the release,
# the user re-runs ./build.sh and picks a different (preset) mirror.
build_mirror_id=$(node -e 'process.stdout.write(String(JSON.parse(require("fs").readFileSync(process.argv[1],"utf8")).buildMirror||"official"))' "$manifest")
tmos_mirror_apply_preset "$build_mirror_id" || die "manifest names an unknown build mirror preset: $build_mirror_id"
TMOS_FEDORA_RELEASES_BASE_URL=${TMOS_FEDORA_RELEASES_BASE_URL:-$TMOS_BUILD_MIRROR_RELEASES}
TMOS_FEDORA_CLOUD_IMAGES_URL=${TMOS_FEDORA_CLOUD_IMAGES_URL:-$TMOS_BUILD_MIRROR_CLOUD}
export TMOS_BUILD_MIRROR_ID TMOS_BUILD_MIRROR_LABEL TMOS_BUILD_MIRROR_RELEASES TMOS_BUILD_MIRROR_UPDATES TMOS_BUILD_MIRROR_CLOUD
printf 'Build mirror: %s\n' "${TMOS_BUILD_MIRROR_LABEL:-$TMOS_BUILD_MIRROR_ID}" >&2

# The Cloud VM image is downloaded from the single user-chosen build mirror
# (preset base from config/mirrors.json plus the /Cloud/x86_64/images path).
# Every mirror here is listed by Fedora's MirrorManager
# (mirrors.fedoraproject.org) for the target release/arch, so only
# Fedora-verified servers are used. Downloaded files must pass the GPG-signed
# CHECKSUM below, so a tampered or stale mirror is rejected regardless of host.
cloud_hosts=("$TMOS_BUILD_MIRROR_CLOUD/$target_fedora/Cloud/x86_64/images")
stage_start qemu-cloud '3/21 Verify Fedora Cloud image'
phase qemu-cloud cloud-meta 'Select mirror + signed CHECKSUM' 1
phase qemu-cloud cloud-download 'Download Cloud qcow2' 8
phase qemu-cloud cloud-verify 'Verify SHA256 + boot disk' 1
# Every build round deletes the previous disk and downloads the current
# Fedora Cloud image again. It is verified against the GPG-signed CHECKSUM
# and then booted directly (no cached base, no backing overlay).
rm -f -- "$BUILD_DISK" "$BUILD_DISK.sha256"
listing="$VM_ROOT/index.html"
repo="${cloud_hosts[0]}"
curl --fail --silent --show-error --location --max-time 90 "$repo/" --output "$listing" \
  || die "Fedora $target_fedora Cloud image directory is unavailable from the build mirror (${TMOS_BUILD_MIRROR_LABEL:-$TMOS_BUILD_MIRROR_ID}); re-run ./build.sh and pick a different mirror."
pct qemu-cloud cloud-meta 1 2 steps
image_name=$(node -e 'const fs=require("fs"),s=fs.readFileSync(process.argv[1],"utf8"),r=process.argv[2],a=[...s.matchAll(/href="([^"]+\.x86_64\.qcow2)"/g)].map(x=>x[1].split("/").pop()).filter(x=>x.startsWith(`Fedora-Cloud-Base-Generic-${r}-`)).sort((a,b)=>a.localeCompare(b,undefined,{numeric:true}));process.stdout.write(a.at(-1)||"")' "$listing" "$target_fedora")
[[ -n $image_name ]] || die "no stable Fedora $target_fedora x86_64 Cloud qcow2 image was listed."
checksum_name=${image_name#Fedora-Cloud-Base-Generic-}; checksum_name="Fedora-Cloud-${checksum_name%.x86_64.qcow2}-x86_64-CHECKSUM"
image_tmp="$DISK_ROOT/$image_name.part"; checksum="$DISK_ROOT/$checksum_name"; signature="$DISK_ROOT/fedora.gpg"; signed="$DISK_ROOT/verified-checksum.txt"
# The signed CHECKSUM and OpenPGP key always come from Fedora's own servers.
curl --fail --silent --show-error --location --max-time 90 "$repo/$checksum_name" --output "$checksum" || die 'Fedora Cloud signed CHECKSUM download failed.'
curl --fail --silent --show-error --location --max-time 90 https://fedoraproject.org/fedora.gpg --output "$signature" || die 'Fedora OpenPGP key download failed.'
gpgv --keyring "$signature" --output "$signed" "$checksum" || die 'Fedora Cloud CHECKSUM signature is invalid.'
expected=$(awk -v f="$image_name" '$1=="SHA256" && $2=="("f")" && $3=="=" {print $4; exit}' "$signed")
[[ $expected =~ ^[0-9a-fA-F]{64}$ ]] || die 'signed Fedora CHECKSUM does not list selected qcow2 image.'
# The signed CHECKSUM comments each file as "# <name>: <bytes> bytes"; use that
# exact size as the download denominator so the CLI box can show a live %.
expected_size=$(awk -v f="$image_name" '$1 == "#" { gsub(":$", "", $2); if ($2 == f) { print $3; exit } }' "$signed")
[[ $expected_size =~ ^[0-9]+$ ]] || expected_size=0
pct qemu-cloud cloud-meta 2 2 steps
# Download the image from the single chosen mirror (no fallback loop, no
# artificial timeout: the Cloud image can be a few hundred MiB, so let curl run
# to completion). The download runs in the background so the CLI box receives a
# live percentage from the .part byte count; a truncated or tampered download
# is rejected by the signed CHECKSUM below.
rm -f -- "$image_tmp"
curl --fail --silent --show-error --location "$repo/$image_name" --output "$image_tmp" 2>/dev/null &
download_pid=$!
while kill -0 "$download_pid" 2>/dev/null; do
  bytes=$(stat -c %s "$image_tmp" 2>/dev/null || echo 0)
  pct qemu-cloud cloud-download "$bytes" "$expected_size" bytes
  sleep 1
done
pct qemu-cloud cloud-download "$expected_size" "$expected_size" bytes
if ! wait "$download_pid" \
  || ! printf '%s  %s\n' "$expected" "$image_tmp" | sha256sum --check --status 2>/dev/null; then
  die "Fedora Cloud image download failed from the build mirror (${TMOS_BUILD_MIRROR_LABEL:-$TMOS_BUILD_MIRROR_ID}); re-run ./build.sh and pick a different mirror."
fi
mv -- "$image_tmp" "$BUILD_DISK"; printf '%s\n' "$expected" >"$BUILD_DISK.sha256"
# The boot disk must stay writable by the build user: qemu-img resize below and
# the live QEMU guest both open it read-write. A read-only (0444) disk breaks
# both with "Permission denied".
chmod 0644 "$BUILD_DISK" "$BUILD_DISK.sha256"
pct qemu-cloud cloud-verify 1 1 steps
stage_done qemu-cloud

stage_start qemu-bootstrap '4/21 Prepare KVM build VM'
phase qemu-bootstrap boot-prep 'Disk, SSH keys, cloud-init seed' 2
phase qemu-bootstrap guest-boot 'Boot VM (kernel/systemd/sshd) + SSH' 5
phase qemu-bootstrap repo-write 'Point guest repos at the mirror' 1
phase qemu-bootstrap repo-cache 'Refresh repo metadata (dnf makecache)' 3
phase qemu-bootstrap node-install 'Ensure Node.js in guest' 1
# The build VM boots the fresh disk directly (no backing overlay). Grow it to
# the requested virtual size; cloud-init growroot expands the root filesystem
# into the added space on first boot.
qemu-img resize -f qcow2 "$BUILD_DISK" "${disk_gib}G" >/dev/null
pct qemu-bootstrap boot-prep 1 3 steps
# Regenerate the throwaway VM keys every run: a leftover key makes ssh-keygen
# prompt for overwrite on stdin-less hosts and aborts the build.
rm -f -- "$KEY" "$KEY.pub" "$HOST_KEY" "$HOST_KEY.pub"
ssh-keygen -q -t ed25519 -N '' -f "$KEY"; ssh-keygen -q -t ed25519 -N '' -f "$HOST_KEY"
host_pub=$(cat "$HOST_KEY.pub"); auth_pub=$(cat "$KEY.pub"); host_key_block=$(sed 's/^/      /' "$HOST_KEY")
pct qemu-bootstrap boot-prep 2 3 steps
user_data="$VM_ROOT/user-data"
cat >"$user_data" <<EOF
#cloud-config
hostname: tmos-build-$target_fedora
ssh_deletekeys: false
users:
  - default
  - name: tmosbuild
    gecos: TMOS build guest
    groups: [wheel]
    shell: /bin/bash
    lock_passwd: true
    sudo: ["ALL=(ALL) NOPASSWD:ALL"]
    ssh_authorized_keys:
      - $auth_pub
write_files:
  - path: /etc/ssh/ssh_host_ed25519_key
    owner: root:root
    permissions: '0600'
    content: |
$host_key_block
  - path: /etc/ssh/ssh_host_ed25519_key.pub
    owner: root:root
    permissions: '0644'
    content: |
      $host_pub
runcmd:
  - [systemctl, enable, --now, sshd.service]
EOF
cat >"$VM_ROOT/meta-data" <<EOF
instance-id: tmos-build-$run_id
local-hostname: tmos-build-$target_fedora
EOF
cat >"$VM_ROOT/network-config" <<'EOF'
version: 2
ethernets:
  enp1s0:
    dhcp4: true
EOF
cloud-localds --network-config="$VM_ROOT/network-config" "$SEED" "$user_data" "$VM_ROOT/meta-data"
pct qemu-bootstrap boot-prep 3 3 steps
expected_host_fp=$(ssh-keygen -lf "$HOST_KEY.pub" -E sha256 | awk '{print $2}')
printf '[127.0.0.1]:%s %s\n' "$port" "$host_pub" >"$KNOWN_HOSTS"; chmod 0600 "$KEY" "$KNOWN_HOSTS"
QEMU_BIN=${QEMU_BIN:-$(command -v qemu-system-x86_64)}
"$QEMU_BIN" -name "TMOS Fedora $target_fedora build ($run_id)" \
  -machine q35,accel=kvm -cpu host -smp "$cpus" -m "${memory_gib}G" \
  -display gtk,gl=off -serial "file:$VM_ROOT/serial.log" -monitor none \
  -drive "if=virtio,format=qcow2,file=$BUILD_DISK" -drive "if=virtio,format=raw,readonly=on,file=$SEED" \
  -netdev "user,id=net0,hostfwd=tcp:127.0.0.1:$port-:22" -device virtio-net-pci,netdev=net0 \
  >"$QEMU_LOG" 2>&1 &
QEMU_PID=$!
# Real boot milestones read from the guest serial console: 1 QEMU up,
# 2 kernel boot, 3 systemd/cloud-init user space, 4 sshd listening (host key
# fingerprint seen), 5 SSH login works. Reporting these instead of a raw
# attempt/180 timeout counter gives a live, meaningful percentage while the
# VM first-boots (cloud-init grows the disk and enables sshd).
ready=0
boot_milestone=1
for _ in {1..180}; do
  kill -0 "$QEMU_PID" 2>/dev/null || { cat "$QEMU_LOG" >&2; die 'QEMU exited before the guest became ready.'; }
  scanned="$VM_ROOT/ssh-keyscan"
  ssh-keyscan -T 2 -p "$port" 127.0.0.1 2>/dev/null >"$scanned" || true
  if [[ -s $scanned ]] && ssh-keygen -lf "$scanned" -E sha256 2>/dev/null | awk '{print $2}' | grep -Fxq "$expected_host_fp"; then
    ((boot_milestone < 4)) && boot_milestone=4
    if ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 'true' >/dev/null 2>&1; then ready=1; boot_milestone=5; break; fi
  fi
  if [[ $boot_milestone == 4 ]]; then :;
  else
    if ((boot_milestone < 2)) && grep -Eq 'Booting.*Fedora|Linux version' "$VM_ROOT/serial.log" 2>/dev/null; then boot_milestone=2; fi
    if ((boot_milestone < 3)) && grep -Eq 'Reached target|cloud-init|Started OpenSSH|Listening on OpenSSH' "$VM_ROOT/serial.log" 2>/dev/null; then boot_milestone=3; fi
  fi
  pct qemu-bootstrap guest-boot "$boot_milestone" 5 milestones
  sleep 2
done
((ready == 1)) || { cat "$VM_ROOT/serial.log" >&2; die 'Fedora Cloud guest did not finish cloud-init and SSH bootstrap within six minutes.'; }
pct qemu-bootstrap guest-boot 5 5 milestones
guest_fedora=$(guest_ssh "rpm -E '%{fedora}'")
[[ $guest_fedora == "$target_fedora" ]] || die "booted Fedora $guest_fedora, expected Fedora $target_fedora."
# The build guest uses the single user-chosen mirror: the Fedora Cloud image
# keeps its default repos (metalinks dropped) but every baseurl is pointed at
# TMOS_BUILD_MIRROR_RELEASES/UPDATES instead of a multi-mirror failover list.
# The canonical dl.fedoraproject.org paths remain in the fallback template and
# are swapped for the selected mirror at runtime. The non-Fedora OpenH264 repo
# (mirror-backed, unused by TMOS) and updates-testing are disabled.
repo_config=$(cat <<'TMOS_REPO'
for d in /usr/share/dnf5/repos.d /usr/lib/yum.repos.d /etc/yum.repos.d; do
  [ -d "$d" ] || continue
  for f in "$d/fedora.repo" "$d/fedora-updates.repo" "$d/fedora-modular.repo"; do
    [ -f "$f" ] || continue
    sudo -n sed -i \
      -e '/^metalink=/d' \
      -e 's|^#baseurl=http://download.example/pub/fedora/linux/releases/|baseurl=https://dl.fedoraproject.org/pub/fedora/linux/releases/|' \
      -e 's|^#baseurl=http://download.example/pub/fedora/linux/updates/|baseurl=https://dl.fedoraproject.org/pub/fedora/linux/updates/|' \
      "$f"
  done
done
for f in /usr/share/dnf5/repos.d/fedora-cisco-openh264.repo /usr/share/dnf5/repos.d/fedora-updates-testing.repo; do
  [ -f "$f" ] && sudo sed -i 's|^enabled=1|enabled=0|' "$f"
done
TMOS_REPO
)
# Single chosen mirror: the template above keeps the canonical
# dl.fedoraproject.org paths; swap the releases/updates bases for the
# user-selected mirror so every guest package download uses that one server.
repo_config=$(sed \
  -e 's|https://dl.fedoraproject.org/pub/fedora/linux/releases|@@TMOS_RELEASES@@|g' \
  -e 's|https://dl.fedoraproject.org/pub/fedora/linux/updates|@@TMOS_UPDATES@@|g' <<<"$repo_config")
repo_config=${repo_config//@@TMOS_RELEASES@@/${TMOS_BUILD_MIRROR_RELEASES%/}}
repo_config=${repo_config//@@TMOS_UPDATES@@/${TMOS_BUILD_MIRROR_UPDATES%/}}
# repo-write: rewrite the guest's repo files to the single chosen mirror only
# (no network yet, so this is quick). The file edits then the live makecache
# download are reported as separate phases instead of one opaque step.
if ! guest_ssh "$repo_config"; then
  # Print guest-side facts once so a failed bootstrap is actionable.
  guest_ssh 'echo "guest: $(id -un) $(uname -m)"; echo "sudo: $(sudo -n true 2>&1 && echo ok)"; ls -1 /usr/share/dnf5/repos.d /usr/lib/yum.repos.d /etc/yum.repos.d 2>&1 | head -20' || true
  die 'Fedora build guest could not point its repositories at the chosen mirror.'
fi
pct qemu-bootstrap repo-write 1 1 steps
# repo-cache: refresh metadata under the mirror. This is the network-heavy part
# of bootstrap, so stream the guest's dnf output and parse the live percentage
# (\r progress frames split to lines) to keep the bar moving while metadata
# downloads, instead of sitting at 0% for minutes.
pct qemu-bootstrap repo-cache 0 100 percent
max_cache_pct=0
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 'sudo dnf makecache --refresh' 2>&1 \
  | tr '\r' '\n' \
  | while IFS= read -r line; do
      if [[ $line =~ ([0-9]{1,3})% ]]; then
        v=${BASH_REMATCH[1]}
        ((v > max_cache_pct)) && max_cache_pct=$v
        pct qemu-bootstrap repo-cache "$max_cache_pct" 100 percent
      fi
    done \
  || die 'Fedora build guest could not refresh its repository metadata (dnf makecache).'
pct qemu-bootstrap repo-cache 100 100 percent
# node-install: ensure the build guest has Node.js (needed by the TMOS build).
if ! guest_ssh 'node --version' >/dev/null 2>&1; then
  guest_ssh 'sudo dnf --setopt=install_weak_deps=False install -y nodejs' \
    || die 'could not install Node.js in the Fedora build guest.'
fi
guest_ssh 'node --version' >/dev/null \
  || die 'Node.js is unavailable in the Fedora build guest after bootstrap.'
# Upgrade all installed packages in the disposable build VM before building so
# base-image binaries (e.g. zstd) never mismatch newly pulled shared libraries.
guest_ssh 'sudo dnf --setopt=install_weak_deps=False upgrade -y' \
  || die 'could not upgrade packages in the Fedora build guest.'
pct qemu-bootstrap node-install 1 1 steps
stage_done qemu-bootstrap

# Host media cache: when every locked component is present, hand the RPMs to
# the guest and let it skip the Mesa/Intel/FFmpeg compile phases.
if bash "$ROOT/build/media-prepare.sh" >/dev/null 2>&1; then
  export TMOS_MEDIA_FROM_CACHE=1
else
  export TMOS_MEDIA_FROM_CACHE=0
fi

stage_start qemu-transfer '5/21 Copy build inputs'
phase qemu-transfer src-tar 'Archive source snapshot' 1
phase qemu-transfer scp-source 'Copy sources to VM' 2
phase qemu-transfer stream-data 'Stream TMOS-data to VM' 2
phase qemu-transfer manifest 'Record builder metadata' 1
guest_source=/home/tmosbuild/TMOS; guest_data=/home/tmosbuild/TMOS-data
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "mkdir -p '$guest_source' '$guest_data'"
source_archive="$VM_ROOT/source-snapshot.tar"
tar -C "$TMOS_SOURCE_ROOT" --exclude='./TMOS-data' --exclude='./.git' -cf "$source_archive" .
pct qemu-transfer src-tar 1 1 steps
source_sha=$(sha256sum "$source_archive" | awk '{print $1}')
node - "$manifest" "$source_sha" "$expected" "$cpus" "$memory_gib" "$disk_gib" "$target_fedora" "$repo/$image_name" <<'NODE'
const fs=require('fs'),p=process.argv[2],m=JSON.parse(fs.readFileSync(p,'utf8'));
m.sourceSnapshotSha256=process.argv[3];
m.builder={type:'qemu-kvm',hostFedora:m.hostFedora,targetFedora:process.argv[8],cloudImageUrl:process.argv[9],cloudImageSha256:process.argv[4],vcpus:Number(process.argv[5]),memoryGiB:Number(process.argv[6]),diskGiB:Number(process.argv[7])};
fs.writeFileSync(p+'.tmp',JSON.stringify(m,null,2)+'\n');fs.renameSync(p+'.tmp',p);
NODE
scp "${scp_opts[@]}" "$source_archive" "tmosbuild@127.0.0.1:/home/tmosbuild/source-snapshot.tar"
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "printf '%s  %s\\n' '$source_sha' '/home/tmosbuild/source-snapshot.tar' | sha256sum --check --status && tar -C '$guest_source' -xf '/home/tmosbuild/source-snapshot.tar' && rm -f '/home/tmosbuild/source-snapshot.tar'"
rm -f -- "$source_archive"
pct qemu-transfer scp-source 1 1 steps
tar -C "$TMOS_DATA_ROOT" \
  --exclude='./output/TMOS' \
  --exclude='./log' \
  --exclude='./cache' \
  --exclude='./sdk' \
  --exclude='./work/TMOS/qemu-build' \
  --exclude='./work/TMOS/fedora-*' \
  --exclude='./work/TMOS/image-build.lock' \
  -cf - . \
  | ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "tar -C '$guest_data' -xf -"
if [[ ${TMOS_MEDIA_FROM_CACHE:-0} == 1 ]]; then
  tar -C "$TMOS_DATA_ROOT/output/TMOS" -cf - packages \
    | ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
        "mkdir -p '$guest_data/output/TMOS' && tar -C '$guest_data/output/TMOS' -xf -"
fi
pct qemu-transfer stream-data 1 1 steps
node "$TMOS_SOURCE_ROOT/build/audit-chromium-shells.cjs" snapshot "$manifest" "$TMOS_APP_OUTPUT_ROOT"
scp "${scp_opts[@]}" "$manifest" "tmosbuild@127.0.0.1:$guest_data/work/TMOS/build-selection/$run_id/manifest.json"
pct qemu-transfer manifest 1 1 steps
stage_done qemu-transfer

guest_unit="tmos-build-${run_id//[^a-zA-Z0-9_.-]/-}.service"
progress_file="$guest_data/work/TMOS/build-selection/$run_id/progress.tsv"
guest_log="$VM_ROOT/guest-build.log"; : >"$guest_log"
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "mkdir -p '$(dirname -- "$progress_file")'; : > '$progress_file'"
# `systemd-run --pipe` resets the guest's system bus connection on Fedora 44
# when invoked through this SSH session. Let systemd capture the service output
# in journald and follow that journal into our log.
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
  "sudo journalctl --follow --unit='$guest_unit' --output=cat --no-pager" \
  >"$guest_log" 2>&1 &
TAIL_PID=$!
sleep 0.2
# Start the unit without --wait. A long-lived `systemd-run --wait` SSH session
# is torn down by guest D-Bus/journald restarts while the unit keeps running;
# poll the unit state over short-lived SSH sessions instead.
start_status=0
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
  "sudo systemd-run --unit='$guest_unit' --uid=tmosbuild --property=KillMode=control-group --property=RemainAfterExit=yes /usr/bin/env TMOS_BUILD_GUEST=1 TMOS_SOURCE_ROOT='$guest_source' TMOS_DATA_ROOT='$guest_data' TMOS_BUILD_MANIFEST='$guest_data/work/TMOS/build-selection/$run_id/manifest.json' TMOS_GUEST_PROGRESS_FILE='$progress_file' TMOS_BUILD_MIRROR_ID='${TMOS_BUILD_MIRROR_ID}' TMOS_MEDIA_FROM_CACHE='${TMOS_MEDIA_FROM_CACHE:-0}' bash '$guest_source/build.sh' --non-interactive" \
  >"$VM_ROOT/systemd-run.log" 2>&1 || start_status=$?
if ((start_status != 0)); then
  # The controller SSH can drop after systemd has already registered the unit;
  # only fail when the unit really is absent.
  unit_state=$(timeout 10 ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
    "systemctl show -p LoadState '$guest_unit' 2>/dev/null" 2>/dev/null || true)
  if [[ $unit_state != *'LoadState=loaded'* ]]; then
    cat "$VM_ROOT/systemd-run.log" >&2
    die 'Fedora guest build unit could not be started.'
  fi
fi
progress_lines=0; guest_failed=0; unit_poll_at=0; unit_missing=0; unit_seen=0; unit_stale=0; unit_done=0
# Guest steps announce weighted phases and live completed/total through the
# same progress.tsv (PHASE/PROGRESS records added by tma_ui.sh's relay). Track
# what we already forwarded so each phase registers once and drops after DONE.
declare -A guest_phase_seen=()
declare -A guest_done=()
while (( !unit_done )); do
  # A closed QEMU window or an externally terminated VM must fail fast with
  # the real cause instead of waiting on a socket that can never deliver.
  if ! kill -0 "$QEMU_PID" 2>/dev/null; then
    die 'QEMU exited while the guest build was running (window closed or VM terminated); the image was not returned.'
  fi
  now_epoch=$(date +%s)
  if (( now_epoch - unit_poll_at >= 5 )); then
    unit_poll_at=$now_epoch
    unit_state=$(timeout 10 ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
      "systemctl show -p LoadState -p ActiveState -p SubState '$guest_unit' 2>/dev/null" 2>/dev/null || true)
    unit_load=$(sed -n 's/^LoadState=//p' <<<"$unit_state")
    unit_active=$(sed -n 's/^ActiveState=//p' <<<"$unit_state")
    unit_sub=$(sed -n 's/^SubState=//p' <<<"$unit_state")
    if [[ -z $unit_load || $unit_load == 'not-found' ]]; then
      # Before the unit is first seen, a slow registration is fatal after
      # ~2 minutes. After it has been seen loaded, transient SSH failures must
      # not abort a healthy build.
      if (( unit_seen == 0 )); then
        unit_missing=$((unit_missing + 1))
        (( unit_missing >= 24 )) && die 'Fedora guest build unit never registered with systemd.'
      else
        # A multi-minute loss of the control connection after the unit was
        # seen means the guest is unreachable; stop instead of hanging.
        unit_stale=$((unit_stale + 1))
        (( unit_stale >= 60 )) && die 'Lost the control connection to the Fedora guest build unit for 5 minutes.'
      fi
    else
      unit_seen=1
      unit_missing=0
      unit_stale=0
      case $unit_active in
        active|activating|reloading|deactivating)
          # RemainAfterExit keeps a finished unit active with SubState=exited.
          case $unit_sub in
            exited|dead) unit_done=1 ;;
          esac
          ;;
        *) unit_done=1 ;;
      esac
    fi
  fi
  progress=$(ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "tail -n +$((progress_lines + 1)) '$progress_file' 2>/dev/null || true" 2>/dev/null || true)
  if [[ -n $progress ]]; then
    new_lines=$(wc -l <<<"$progress")
    progress_lines=$((progress_lines + new_lines))
    while IFS=$'\t' read -r guest_id guest_state guest_detail guest_extra1 guest_extra2 guest_extra3; do
      [[ -n $guest_id ]] || continue
      if [[ $guest_id =~ ^tmos-([0-9]+)$ ]]; then
        guest_index=${BASH_REMATCH[1]}
        if ((guest_index >= 1 && guest_index <= ${#guest_labels[@]})); then
          host_stage="guest-$guest_index"; host_label="$((guest_index + 5))/21 ${guest_labels[guest_index-1]}"
          case $guest_state in
            RUN) stage_start "$host_stage" "$host_label" ;;
            DONE) stage_done "$host_stage"; guest_done[$host_stage]=1 ;;
            FAIL) tma_stage_fail "$host_stage" "$guest_detail"; guest_failed=1 ;;
            PHASE) # guest declared a weighted phase: <step> PHASE <phase> <label> <weight>
              [[ ${guest_done[$host_stage]:-0} == 1 || -n ${guest_phase_seen[$host_stage/$guest_detail]:-} ]] && continue
              phase "$host_stage" "$guest_detail" "$guest_extra1" "${guest_extra2:-1}"
              guest_phase_seen[$host_stage/$guest_detail]=1
              ;;
            PROGRESS) # live delta: <step> PROGRESS <phase> <completed> <total> <unit>
              [[ ${guest_done[$host_stage]:-0} == 1 || \
                 -z ${guest_phase_seen[$host_stage/$guest_detail]:-} ]] && continue
              pct "$host_stage" "$guest_detail" "$guest_extra1" "$guest_extra2" "${guest_extra3:-items}"
              ;;
          esac
        fi
      fi
    done <<<"$progress"
  fi
  sleep 2
done
kill "$TAIL_PID" 2>/dev/null || true; wait "$TAIL_PID" 2>/dev/null || true; TAIL_PID=''
# The unit has left the running states. Its recorded Result/ExecMainStatus is
# authoritative; check ActiveState too because Result=success/ExecMainStatus=0
# are defaults while a unit is still running.
final_state=''; final_attempt=0
while (( final_attempt < 5 )); do
  final_attempt=$((final_attempt + 1))
  final_state=$(ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 \
    "systemctl show -p LoadState -p ActiveState -p SubState -p Result -p ExecMainStatus '$guest_unit' 2>/dev/null || true" 2>/dev/null || true)
  [[ -n $final_state ]] && break
  sleep 2
done
final_load=$(sed -n 's/^LoadState=//p' <<<"$final_state")
final_active=$(sed -n 's/^ActiveState=//p' <<<"$final_state")
final_sub=$(sed -n 's/^SubState=//p' <<<"$final_state")
final_result=$(sed -n 's/^Result=//p' <<<"$final_state")
final_code=$(sed -n 's/^ExecMainStatus=//p' <<<"$final_state")
host_log "host-controller: round=$run_id unit=$guest_unit LoadState=${final_load:-n/a} ActiveState=${final_active:-n/a} SubState=${final_sub:-n/a} Result=${final_result:-n/a} ExecMainStatus=${final_code:-n/a}"
if [[ $final_load != loaded || $final_result != success || $final_code != 0 ]]; then
  tail -n 80 "$guest_log" >&2
  die "Fedora guest build failed (ActiveState=${final_active:-unknown} SubState=${final_sub:-unknown} Result=${final_result:-unknown} ExecMainStatus=${final_code:-unknown})."
fi
if ((guest_failed)); then
  tail -n 80 "$guest_log" >&2
  die 'Fedora guest build failed (the guest reported a FAIL step during the run).'
fi
ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 "sudo systemctl reset-failed '$guest_unit' >/dev/null 2>&1 || true" >/dev/null 2>&1 || true

# Cache warm-up: the guest just compiled media for the *target* release. Import
# those RPMs so the next run can skip the compile. The host's own root may be a
# different release, which is exactly why host-built artifacts are not reused.
if [[ ${TMOS_MEDIA_FROM_CACHE:-0} != 1 ]]; then
  import_dir="$TMOS_DATA_ROOT/work/TMOS/qemu-build/$run_id/media-import"
  rm -rf "$import_dir"; mkdir -p "$import_dir"
  if scp "${scp_opts[@]}" -q \
      "tmosbuild@127.0.0.1:$guest_data/output/TMOS/packages/tmos-libva.rpm" \
      "tmosbuild@127.0.0.1:$guest_data/output/TMOS/packages/tmos-amd-mesa.rpm" \
      "tmosbuild@127.0.0.1:$guest_data/output/TMOS/packages/tmos-intel-mesa.rpm" \
      "tmosbuild@127.0.0.1:$guest_data/output/TMOS/packages/tmos-intel-media.rpm" \
      "tmosbuild@127.0.0.1:$guest_data/output/TMOS/packages/tmos-ffmpeg.rpm" \
      "$import_dir/" 2>/dev/null; then
    (
      export TMOS_MEDIA_BUILD_FEDORA=$target_fedora
      # shellcheck source=build/media-cache.sh
      . "$ROOT/build/media-cache.sh"
      record_component() { # component rpm want-version
        [[ -s $import_dir/$2 ]] || return 1
        local got
        got=$(rpm -qp --qf '%{VERSION}' "$import_dir/$2" 2>/dev/null || true)
        [[ $got == "$3" ]] || return 1
        media_cache_record "$1" "$import_dir/$2"
      }
      record_component libva tmos-libva.rpm "$TMOS_LOCK_LIBVA" &&
      record_component amd-mesa tmos-amd-mesa.rpm "${TMOS_LOCK_MESA#mesa-}" &&
      record_component intel-mesa tmos-intel-mesa.rpm "${TMOS_LOCK_MESA#mesa-}" &&
      record_component intel-media tmos-intel-media.rpm "${TMOS_LOCK_INTEL_MEDIA#intel-media-}" &&
      record_component ffmpeg tmos-ffmpeg.rpm "${TMOS_LOCK_FFMPEG#n}" ||
        printf 'host-controller: skipped media cache import (version mismatch)\n' >&2
    ) || printf 'host-controller: media cache import failed\n' >&2
  else
    printf 'host-controller: guest media RPMs unavailable; cache not updated\n' >&2
  fi
  rm -rf "$import_dir"
fi

stage_start qemu-return '20/21 Verify returned image'
phase qemu-return image-return 'Copy image + manifest' 3
phase qemu-return verify-return 'Verify SHA256 + status' 3
guest_image="$guest_data/output/TMOS/usb/tmos-$DISTRO_VERSION-x86_64.img"; guest_manifest="$guest_data/output/TMOS/build-manifest.json"
mkdir -p "$TMOS_TMOS_OUTPUT_ROOT/usb" "$VM_ROOT/returned"
scp "${scp_opts[@]}" "tmosbuild@127.0.0.1:$guest_image" "$VM_ROOT/returned/release.img"
pct qemu-return image-return 1 3 steps
scp "${scp_opts[@]}" "tmosbuild@127.0.0.1:$guest_image.sha256" "$VM_ROOT/returned/release.img.sha256"
pct qemu-return image-return 2 3 steps
scp "${scp_opts[@]}" "tmosbuild@127.0.0.1:$guest_manifest" "$VM_ROOT/returned/build-manifest.json"
pct qemu-return image-return 3 3 steps
expected_image_sha=$(awk '{print $1}' "$VM_ROOT/returned/release.img.sha256")
[[ $expected_image_sha =~ ^[0-9a-f]{64}$ ]] || die 'guest image checksum file is malformed.'
pct qemu-return verify-return 1 3 steps
printf '%s  %s\n' "$expected_image_sha" "$VM_ROOT/returned/release.img" | sha256sum --check --status || die 'image checksum changed while copying from Fedora VM.'
pct qemu-return verify-return 2 3 steps
node -e 'const m=JSON.parse(require("fs").readFileSync(process.argv[1],"utf8"));if(m.status!=="success"||m.fedora!==process.argv[2])process.exit(1)' "$VM_ROOT/returned/build-manifest.json" "$target_fedora" || die 'guest manifest is not successful or has a different Fedora target.'
pct qemu-return verify-return 3 3 steps
stage_done qemu-return

stage_start qemu-publish '21/21 Publish release image'
phase qemu-publish stage-file 'Stage release image' 2
phase qemu-publish promote 'Promote release paths' 3
release="$TMOS_TMOS_OUTPUT_ROOT/usb/tmos-$DISTRO_VERSION-x86_64.img"; release_tmp="$TMOS_TMOS_OUTPUT_ROOT/usb/.tmos-$DISTRO_VERSION-x86_64.img.$run_id.tmp"
cp --reflink=auto "$VM_ROOT/returned/release.img" "$release_tmp"
printf '%s  %s\n' "$expected_image_sha" "$release_tmp" | sha256sum --check --status || die 'staged image failed its checksum check.'
pct qemu-publish stage-file 1 1 steps
mv -f -- "$release_tmp" "$release"; printf '%s  %s\n' "$expected_image_sha" "$release" >"$release.sha256"
mv -f -- "$VM_ROOT/returned/build-manifest.json" "$TMOS_TMOS_OUTPUT_ROOT/build-manifest.json.tmp"
mv -f -- "$TMOS_TMOS_OUTPUT_ROOT/build-manifest.json.tmp" "$TMOS_TMOS_OUTPUT_ROOT/build-manifest.json"
for old in "$TMOS_TMOS_OUTPUT_ROOT"/usb/*.img; do [[ $old == "$release" ]] || rm -f -- "$old" "$old.sha256"; done
pct qemu-publish promote 1 1 steps
tma_artifact "$release"; stage_done qemu-publish

# Caches are never carried between rounds: the guest's cache/ and sdk/ are
# excluded from the data copy and discarded with the VM, and nothing imports
# them back. Sweep the stale host build caches the old import/return flow used
# to seed so they cannot accumulate between rounds.
rm -rf -- "$TMOS_CACHE_ROOT"/ffmpeg "$TMOS_CACHE_ROOT"/mesa "$TMOS_CACHE_ROOT"/libva \
  "$TMOS_CACHE_ROOT"/intel-media "$TMOS_CACHE_ROOT"/qemu 2>/dev/null || true

ssh "${ssh_opts[@]}" tmosbuild@127.0.0.1 'sudo systemctl poweroff' >/dev/null 2>&1 || true
for _ in {1..30}; do kill -0 "$QEMU_PID" 2>/dev/null || break; sleep 1; done
if kill -0 "$QEMU_PID" 2>/dev/null; then kill -TERM "$QEMU_PID" 2>/dev/null || true; fi
wait "$QEMU_PID" 2>/dev/null || true; QEMU_PID=''
printf 'Published Fedora %s image: %s\n' "$target_fedora" "$release"
