#!/usr/bin/env bash
# Owner: Time And Time Studio
# qemu-m05-guest.sh — boot a minimal initramfs with QEMU and exercise the
# native M0.5 application backends inside the guest.
#
# Unlike qemu-m1-guest.sh this guest needs no DRM device: it runs the app
# binaries (td-tmc, td-tmgit, td-tmt, td-tmsystem, td-tmf, td-tmv, td-tms,
# td-tml, td-tmg, td-shell) against a tmpfs and checks their CLI workflows:
#   - version/loader smoke for every app module,
#   - TMF list/search/copy/create+extract (zip and tar.gz) + malicious-tar
#     refusal,
#   - TMT grid/history and a real PTY command,
#   - TMGit create/add/commit/HEAD ls-tree through the guest's git,
#   - the TMC/TMSystem/TMV/TMS/TML/TMG model CLIs,
#   - the TMC JSON HTTP API over guest loopback (bash /dev/tcp).
# After the initramfs checks the guest formats a second virtio disk as ext4,
# installs the payload under /opt/tmos (bin/lib/manifest), and runs a second
# suite from that installed root via chroot, so the binaries are exercised
# from an installed filesystem rather than only the initramfs copy.
#
# The guest prints "[m05] RESULT PASS" only when every check succeeded; the
# host script fails when that marker is missing.
#
# Usage: qemu-m05-guest.sh [--no-run] [--keep]
# Env:
#   KVER         kernel to boot (default: uname -r)
#   TD_QEMU_OUT  scratch dir (default: /tmp/opencode/qemu-m05)
#   QEMU_TIMEOUT seconds before QEMU is killed (default: 240)
set -euo pipefail

TD_ROOT="$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/.." && pwd)"
KVER="${KVER:-$(uname -r)}"
OUT="${TD_QEMU_OUT:-/tmp/opencode/qemu-m05}"
QEMU_TIMEOUT="${QEMU_TIMEOUT:-240}"

RUN=1
KEEP=0
while (($#)); do
  case "$1" in
    --no-run) RUN=0 ;;
    --keep) KEEP=1 ;;
    *) printf 'usage: %s [--no-run] [--keep]\n' "$0" >&2; exit 2 ;;
  esac
  shift
done

die() { printf 'qemu-m05-guest: %s\n' "$*" >&2; exit 1; }

# ---------------------------------------------------------------- sanity
command -v qemu-system-x86_64 >/dev/null || die 'qemu-system-x86_64 not found'
command -v cpio >/dev/null || die 'cpio not found'
command -v gzip >/dev/null || die 'gzip not found'
KERNEL="/boot/vmlinuz-$KVER"
[[ -r "$KERNEL" ]] || die "kernel not readable: $KERNEL"

APPS=(td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml td-tmg
      td-shell)
for app in "${APPS[@]}"; do
  [[ -x "$TD_ROOT/modules/$app/build/$app" ]] || \
    die "missing $app (run bash tools/build-all.sh)"
done

STAGE="$OUT/stage"
rm -rf "$STAGE"
mkdir -p "$STAGE"/{bin,lib64,usr/lib64,td/lib,td/bin,proc,sys,dev,tmp,run}

# Copy an ELF and its shared-object deps. TD module libraries are skipped here
# (the guest loads them from /td/lib); their system deps are still traversed.
copy_deps() {
  local -a queue=("$@")
  local seen=' ' f
  while ((${#queue[@]})); do
    f="${queue[0]}"; queue=("${queue[@]:1}")
    case "$seen" in *" $f "*) continue ;; esac
    seen="$seen$f "
    if [[ "$f" == /* && -e "$f" && "$f" != "$TD_ROOT"/* ]]; then
      mkdir -p "$STAGE$(dirname "$f")"
      [[ -e "$STAGE$f" ]] || cp -aL "$f" "$STAGE$f"
    fi
    [[ -f "$f" && -x "$f" ]] || continue
    while IFS= read -r lib; do
      [[ -n "$lib" ]] && queue+=("$lib")
    done < <(ldd "$f" 2>/dev/null | grep -oE '/[^ ]+\.so[^ ]*' | sort -u)
  done
}

# A shell plus the tools the init script and the archive/git tests call.
for tool in /bin/bash /usr/bin/mkdir /usr/bin/cp /usr/bin/mv /usr/bin/rm \
            /usr/bin/cat /usr/bin/ln /usr/bin/chmod /usr/bin/touch \
            /usr/bin/mount /usr/bin/sleep /usr/bin/uname /usr/bin/tar \
            /usr/bin/gzip /usr/bin/zip /usr/bin/unzip /usr/bin/git \
            /usr/sbin/ip /usr/bin/mkfs.ext4 /usr/sbin/chroot; do
  [[ -e "$tool" ]] || die "missing host tool: $tool"
  cp -aL "$tool" "$STAGE/bin/$(basename "$tool")"
  copy_deps "$STAGE/bin/$(basename "$tool")"
done
cp -aL /bin/bash "$STAGE/bin/sh"

# TD shared libraries and app binaries.
cp -a "$TD_ROOT"/modules/*/build/libtd-*.so* "$STAGE/td/lib/" 2>/dev/null || true
for app in "${APPS[@]}"; do
  cp -a "$TD_ROOT/modules/$app/build/$app" "$STAGE/td/bin/"
done
copy_deps "$STAGE"/td/bin/*

# ------------------------------------------------------------- guest init
cat >"$STAGE/init" <<'INIT'
#!/bin/bash
export PATH=/td/bin:/bin:/usr/bin:/sbin:/usr/sbin
export LD_LIBRARY_PATH=/td/lib:/lib64:/usr/lib64
export HOME=/tmp
export LC_ALL=C
mount -t proc proc /proc 2>/dev/null || true
mount -t sysfs sys /sys 2>/dev/null || true
mount -t devtmpfs dev /dev 2>/dev/null || true
mkdir -p /dev/pts
mount -t devpts devpts /dev/pts \
  -o newinstance,ptmxmode=0666,mode=0620 2>/dev/null || \
  mount -t devpts devpts /dev/pts 2>/dev/null || true
[[ -e /dev/ptmx ]] || ln -sf pts/ptmx /dev/ptmx
mount -t tmpfs tmpfs /tmp 2>/dev/null || true

fail=0
say() { echo "[m05] $*"; }
check() { # name rc output needle
  local name="$1" rc="$2" out="$3" want="$4"
  if [[ "$rc" -eq 0 && "$out" == *"$want"* ]]; then
    say "PASS $name"
  else
    say "FAIL $name rc=$rc want=[$want]"
    printf '[m05] out[%s]: %s\n' "$name" "$out"
    fail=1
  fi
}
check_fail() { # name rc output needle -- command is expected to fail
  local name="$1" rc="$2" out="$3" want="$4"
  if [[ "$rc" -ne 0 && "$out" == *"$want"* ]]; then
    say "PASS $name"
  else
    say "FAIL $name rc=$rc want=[$want]"
    printf '[m05] out[%s]: %s\n' "$name" "$out"
    fail=1
  fi
}
run_check() { # name needle -- command...
  local name="$1" want="$2"; shift 2
  local out rc
  out=$("$@" 2>&1); rc=$?
  check "$name" "$rc" "$out" "$want"
}

say "M0.5 guest smoke: kernel $(uname -r)"

# 1) every app binary loads in the guest (libtd-* resolve from /td/lib)
for m in td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml \
         td-tmg td-shell; do
  run_check "version-$m" "$m 0.1.0" /td/bin/$m --version
done

# 2) TMF filesystem + archive execution
rm -rf /tmp/t
mkdir -p /tmp/t/src/sub /tmp/t/dest
printf 'hello' >/tmp/t/src/a.txt
printf 'xyz' >/tmp/t/src/sub/b.md
run_check tmf-list "count=2" td-tmf --list /tmp/t/src
run_check tmf-search "count=1" td-tmf --search /tmp/t/src b.md
run_check tmf-copy "(copy).txt" td-tmf --copy /tmp/t/src/a.txt /tmp/t/src
run_check tmf-zip "pack.zip" td-tmf --archive-create /tmp/t/src pack zip \
  /tmp/t/src/a.txt /tmp/t/src/sub
run_check tmf-zip-extract "/dest/pack" td-tmf --archive-extract \
  /tmp/t/src/pack.zip /tmp/t/dest
if [[ "$(cat /tmp/t/dest/pack/sub/b.md 2>/dev/null)" == "xyz" ]]; then
  say "PASS tmf-zip-content"
else
  say "FAIL tmf-zip-content"; fail=1
fi
run_check tmf-tgz "pack2.tar.gz" td-tmf --archive-create /tmp/t/src pack2 \
  tar.gz /tmp/t/src/sub
run_check tmf-tgz-extract "/dest/pack2" td-tmf --archive-extract \
  /tmp/t/src/pack2.tar.gz /tmp/t/dest
if [[ -f /tmp/t/dest/pack2/sub/b.md ]]; then
  say "PASS tmf-tgz-content"
else
  say "FAIL tmf-tgz-content"; fail=1
fi

# a crafted ../evil.txt tar must be refused before extraction
tar -cf /tmp/t/evil.tar -C /tmp/t/src \
  --transform='s|^a.txt$|../evil.txt|' a.txt
out=$(td-tmf --archive-extract /tmp/t/evil.tar /tmp/t/dest 2>&1); rc=$?
if [[ "$rc" -eq 3 && ! -e /tmp/t/evil.txt && ! -e /tmp/t/dest/evil.txt ]]; then
  say "PASS tmf-evil-refused"
else
  say "FAIL tmf-evil-refused rc=$rc out=[$out]"; fail=1
fi

# 3) TMT grid/history/PTY
run_check tmt-grid "row0=hello" td-tmt --vt 10 3 hello
run_check tmt-history "h1=two" td-tmt --vt-history 10 3 \
  $'one\r\ntwo\r\nthree\r\nfour\r\nfive'
run_check tmt-pty "pty-ok" td-tmt --pty-run 5000 - /bin/sh -c 'echo pty-ok'
out=$(td-tmt --pty-run 5000 - /bin/sh -c 'exit 7' 2>&1)
check tmt-pty-exit 0 "$out" "exit=7"
run_check tmt-session "count-final=0" td-tmt --session-demo
run_check tmt-launch "first=f0" td-tmt --launch-demo

# 4) TMGit through the guest's git
rm -rf /tmp/g
mkdir -p /tmp/g
run_check tmgit-create "path=/tmp/g/demo" td-tmgit --repo-create /tmp/g demo
printf 'hi' >/tmp/g/demo/a.txt
run_check tmgit-add "ok=1" td-tmgit --repo-add /tmp/g/demo
run_check tmgit-commit "ok=1" td-tmgit --repo-commit /tmp/g/demo first
run_check tmgit-files "file path=a.txt size=2" td-tmgit --repo-files /tmp/g/demo

# 5) the remaining app model layers must run with the guest loader
run_check tmc-sha256 \
  "sha256=ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" \
  td-tmc --sha256 abc
run_check tmsystem-ssh "ports=22/tcp" td-tmsystem --service-port ssh
# Disk model: system disk hidden, USB disk + partition listed, action guard.
cat >/tmp/lsblk.txt <<'LSBLK'
NAME="nvme0n1" PATH="/dev/nvme0n1" TYPE="disk" SIZE="512110190592" FSTYPE="" MOUNTPOINTS="" PKNAME="" MODEL="System SSD" TRAN="nvme" RM="0"
NAME="nvme0n1p1" PATH="/dev/nvme0n1p1" TYPE="part" SIZE="536870912" FSTYPE="vfat" MOUNTPOINTS="/boot/efi" PKNAME="nvme0n1" UUID="F0CE-1111"
NAME="sda" PATH="/dev/sda" TYPE="disk" SIZE="1000204886016" FSTYPE="" MOUNTPOINTS="" PKNAME="" MODEL="USB Disk" TRAN="usb" RM="1"
NAME="sda1" PATH="/dev/sda1" TYPE="part" SIZE="1000204886016" FSTYPE="exfat" MOUNTPOINTS="/run/media/u/USB" PKNAME="sda" UUID="ABCD-1234"
LSBLK
run_check tmsystem-disks "disks=1" td-tmsystem --disks /tmp/lsblk.txt
run_check tmsystem-disk-hidden "hidden=1" td-tmsystem --disks /tmp/lsblk.txt
run_check tmsystem-disk-part "part0.0.mount=/run/media/u/USB" \
  td-tmsystem --disks /tmp/lsblk.txt
run_check tmsystem-disk-action "valid=1" td-tmsystem --disk-action mount
run_check tmsystem-disk-allowed "allowed=1" td-tmsystem --disk-allowed \
  /tmp/lsblk.txt /dev/sda1
run_check tmsystem-disk-denied "allowed=0" td-tmsystem --disk-allowed \
  /tmp/lsblk.txt /dev/nvme0n1
run_check tmsystem-plan-mount "cmd0.arg2=uid=1000,gid=1000,umask=0022" \
  td-tmsystem --disk-plan mount /dev/sda1 fs=exfat \
  target=/run/media/u/USB uid=1000 gid=1000
run_check tmsystem-plan-format "cmds=2" td-tmsystem --disk-plan format \
  /dev/sda1 fs=ext4 label=Data
run_check tmsystem-plan-reset "cmd0.arg0=/usr/sbin/wipefs" td-tmsystem \
  --disk-plan reset-disk /dev/sda
run_check tmsystem-plan-create "cmd0.arg5=mkpart" td-tmsystem \
  --disk-plan create-partition /dev/sda fs=ext4 new=/dev/sda1
# Execute the plan with recording fake tools (no privileged calls in guest).
rm -rf /tmp/db
mkdir -p /tmp/db/bin /tmp/db/data/usb /tmp/db/etc
for t in mount umount mkfs.ext4 mkfs.vfat mkfs.exfat udevadm parted wipefs \
         systemctl e2label fatlabel exfatlabel; do
  printf '#!/bin/sh\necho "%s $*" >> /tmp/db/log\nexit 0\n' "$t" \
    >/tmp/db/bin/$t
  chmod +x /tmp/db/bin/$t
done
run_check tmsystem-exec-mount "exec=ok" td-tmsystem --disk-exec mount \
  /dev/sda1 fs=ext4 target=/tmp/db/data/usb tool_root=/tmp/db/bin
run_check tmsystem-exec-format "exec=ok" td-tmsystem --disk-exec format \
  /dev/sda1 fs=ext4 label=Data tool_root=/tmp/db/bin
run_check tmsystem-exec-mount-log "mkfs.ext4 -F -L Data /dev/sda1" \
  cat /tmp/db/log
printf '# /etc/fstab\nUUID=root / ext4 defaults 0 1\n' >/tmp/db/etc/fstab
run_check tmsystem-exec-fstab "fstab=enabled" td-tmsystem --disk-exec \
  auto-mount-partition /dev/sda1 fs=exfat uuid=ABCD-1234 enabled=1 \
  target=/tmp/db/data/usb fstab=/tmp/db/etc/fstab data_dir=/tmp/db/data \
  tool_root=/tmp/db/bin
run_check tmsystem-exec-fstab-write "# TMSYSTEM-AUTOMOUNT=ABCD-1234" \
  cat /tmp/db/etc/fstab
# Privileged helper entry point: request on stdin, own lsblk inventory.
printf '#!/bin/sh\nexec cat /tmp/lsblk.txt\n' >/tmp/db/bin/lsblk
chmod +x /tmp/db/bin/lsblk
rm -f /tmp/db/log
printf 'action=mount\ndevice=/dev/sda1\nfs=ext4\ntarget=/tmp/db/data/usb\nuid=1000\ngid=1000\ntool_root=/tmp/db/bin\n' \
  >/tmp/db/req
run_check tmsystem-helper-mount "exec=ok" \
  sh -c 'td-tmsystem --helper < /tmp/db/req'
run_check tmsystem-helper-mount-log "mount /dev/sda1 /tmp/db/data/usb" \
  cat /tmp/db/log
printf 'action=reset-disk\ndevice=/dev/nvme0n1\nuid=1000\ngid=1000\ntool_root=/tmp/db/bin\n' \
  >/tmp/db/req
out=$(sh -c 'td-tmsystem --helper < /tmp/db/req' 2>&1); rc=$?
check_fail tmsystem-helper-denied "$rc" "$out" "device is not a usable disk"
printf 'action=reset-disk\ndevice=/dev/sda1\nbogus=1\ntool_root=/tmp/db/bin\n' \
  >/tmp/db/req
out=$(sh -c 'td-tmsystem --helper < /tmp/db/req' 2>&1); rc=$?
check_fail tmsystem-helper-badkey "$rc" "$out" "unknown request key"
run_check tmsystem-helper-gate "allowed=1" td-tmsystem --helper-gate 0 0 0 ''
out=$(td-tmsystem --helper-gate 1000 0 1 /tmp/db/bin 2>&1); rc=$?
check_fail tmsystem-helper-gate-sudo "$rc" "$out" "allowed=0"
# Files root jail + listing + content, then startup store and tmux run.
mkdir -p /tmp/tsysfs/sub /tmp/tsysdata
printf 'hello-guest\n' >/tmp/tsysfs/hello.txt
ln -sf /etc/passwd /tmp/tsysfs/outside
run_check tmsystem-files-list "entry=hello.txt|file|0|12|" \
  td-tmsystem --files-list /tmp/tsysfs ''
out=$(td-tmsystem --path-clean /tmp/tsysfs '../etc/passwd' 2>&1); rc=$?
check_fail tmsystem-files-escape "$rc" "$out" "clean=0"
run_check tmsystem-files-read "hello-guest" \
  td-tmsystem --files-read /tmp/tsysfs hello.txt
out=$(td-tmsystem --files-read /tmp/tsysfs outside 2>&1); rc=$?
check_fail tmsystem-files-symlink "$rc" "$out" "path escapes the files root"
run_check tmsystem-startup-add "id=" \
  td-tmsystem --startup-add /tmp/tsysdata Build 'make serve' sub
run_check tmsystem-startup-list "Build|make serve|sub|1|" \
  td-tmsystem --startup-list /tmp/tsysdata
cat >/tmp/db/bin/tmux <<'TMEOF'
#!/bin/sh
printf '%s\n' "$@" >>/tmp/tsystmux.log
cmd=""
sess=""
prev=""
for a in "$@"; do
  case "$a" in
    has-session|new-session|kill-session|attach|capture-pane|send-keys) cmd="$a";;
  esac
  if [ "$prev" = "-s" ] || [ "$prev" = "-t" ]; then sess="$a"; fi
  prev="$a"
done
case "$cmd" in
  new-session) : > "/tmp/tsystate.$sess";;
  has-session) [ -f "/tmp/tsystate.$sess" ] || exit 1;;
  kill-session) rm -f "/tmp/tsystate.$sess";;
  capture-pane) printf 'pane:%s\n' "$sess";;
esac
exit 0
TMEOF
chmod +x /tmp/db/bin/tmux
rm -f /tmp/tsystmux.log /tmp/tsystate.*
run_check tmsystem-startup-run "session=tm-st-" \
  sh -c 'line=$(td-tmsystem --startup-list /tmp/tsysdata); id=${line#*entry=}; id=${id%%|*}; td-tmsystem --startup-run /tmp/tsysdata "$id" /tmp/tsysfs /tmp/db/bin'
run_check tmsystem-startup-run-argv "-L" cat /tmp/tsystmux.log
run_check tmsystem-startup-output "pane:tm-st-" sh -c \
  'line=$(td-tmsystem --startup-list /tmp/tsysdata); id=${line#*entry=}; id=${id%%|*}; td-tmsystem --startup-output /tmp/tsysdata "$id" /tmp/db/bin'
run_check tmsystem-startup-boot "skipped=1" \
  td-tmsystem --startup-boot /tmp/tsysdata /tmp/tsysfs /tmp/db/bin
out=$(sh -c 'line=$(td-tmsystem --startup-list /tmp/tsysdata); id=${line#*entry=}; id=${id%%|*}; td-tmsystem --startup-run /tmp/tsysdata "$id" /tmp/tsysfs /tmp/db/bin' 2>&1); rc=$?
check_fail tmsystem-startup-running "$rc" "$out" "already running"
run_check tmsystem-startup-disable "enabled=0" sh -c \
  'line=$(td-tmsystem --startup-list /tmp/tsysdata); id=${line#*entry=}; id=${id%%|*}; td-tmsystem --startup-enable /tmp/tsysdata "$id" 0'
run_check tmsystem-startup-disabled "|sub|0|" td-tmsystem --startup-list /tmp/tsysdata
run_check tmsystem-startup-boot-disabled "disabled=1" \
  td-tmsystem --startup-boot /tmp/tsysdata /tmp/tsysfs /tmp/db/bin

# TMSystem loopback API: files listing + traversal guard.
ip link set lo up 2>/dev/null || true
td-tmsystem --serve 0 /tmp/tsysdata /tmp/tsysfs /tmp/db/bin \
  >/tmp/tsysserve.log 2>&1 &
tsys_pid=$!
tsys_port=''
for _ in {1..50}; do
  while IFS= read -r line; do
    case "$line" in port=*) tsys_port="${line#port=}" ;; esac
  done </tmp/tsysserve.log
  [[ -n "$tsys_port" ]] && break
  sleep 0.05 2>/dev/null || sleep 1
done
if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
  printf 'GET /api/files HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
  resp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$resp" == *'"name":"hello.txt"'* ]]; then
    say "PASS tmsystem-http-files"
  else
    say "FAIL tmsystem-http-files resp=[$resp]"
    fail=1
  fi
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'GET /api/files?path=../etc HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'400 Bad Request'* ]]; then
      say "PASS tmsystem-http-traversal"
    else
      say "FAIL tmsystem-http-traversal resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'GET /api/files/content?path=outside HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'400 Bad Request'* ]]; then
      say "PASS tmsystem-http-symlink"
    else
      say "FAIL tmsystem-http-symlink resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  body='{"path":"ops/deep.txt","content":"one"}'
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/create HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
      "${#body}" "$body" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'201 Created'* ]]; then
      say "PASS tmsystem-http-create"
    else
      say "FAIL tmsystem-http-create resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  body='{"path":"ops/deep.txt","content":"two"}'
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/save HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
      "${#body}" "$body" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'"saved":true'* ]]; then
      say "PASS tmsystem-http-save"
    else
      say "FAIL tmsystem-http-save resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  body='{"path":"ops/made"}'
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/mkdir HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
      "${#body}" "$body" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'201 Created'* ]]; then
      say "PASS tmsystem-http-mkdir"
    else
      say "FAIL tmsystem-http-mkdir resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  body='{"path":"ops/deep.txt","newName":"renamed.txt"}'
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/rename HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
      "${#body}" "$body" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'"path":"ops/renamed.txt"'* ]]; then
      say "PASS tmsystem-http-rename"
    else
      say "FAIL tmsystem-http-rename resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'DELETE /api/files?path=ops/renamed.txt HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'"deleted":true'* ]]; then
      say "PASS tmsystem-http-delete"
    else
      say "FAIL tmsystem-http-delete resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  bnd='tdguestbnd'
  mp=$(printf -- '--%s\r\nContent-Disposition: form-data; name="file"; filename="up.bin"\r\nContent-Type: application/octet-stream\r\n\r\nPAYLOAD\r\n--%s--\r\n' "$bnd" "$bnd")
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/upload?path=ops HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Type: multipart/form-data; boundary=%s\r\nContent-Length: %d\r\n\r\n%s' \
      "$bnd" "${#mp}" "$mp" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'"name":"up.bin"'* ]]; then
      say "PASS tmsystem-http-upload"
    else
      say "FAIL tmsystem-http-upload resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'POST /api/files/upload?path=../etc HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Type: multipart/form-data; boundary=%s\r\nContent-Length: %d\r\n\r\n%s' \
      "$bnd" "${#mp}" "$mp" >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'400 Bad Request'* ]]; then
      say "PASS tmsystem-http-upload-escape"
    else
      say "FAIL tmsystem-http-upload-escape resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
    printf 'GET /api/files/content?path=ops/up.bin HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
    resp=$(cat <&3)
    exec 3<&- 3>&-
    if [[ "$resp" == *'"content":"PAYLOAD"'* ]]; then
      say "PASS tmsystem-http-upload-body"
    else
      say "FAIL tmsystem-http-upload-body resp=[$resp]"
      fail=1
    fi
  else
    say "FAIL tmsystem-http-connect"
    fail=1
  fi
  # Startup state: live probe, enable/disable, stop.
  tsys_req() { # method path [json-body]
    local m="$1" p="$2" b="${3-}"
    if { exec 3<>"/dev/tcp/127.0.0.1/$tsys_port"; } 2>/dev/null; then
      if [[ -n "$b" ]]; then
        printf '%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
          "$m" "$p" "${#b}" "$b" >&3
      else
        printf '%s %s HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' "$m" "$p" >&3
      fi
      resp=$(cat <&3)
      exec 3<&- 3>&-
      return 0
    fi
    return 1
  }
  tsys_req GET /api/startup
  if [[ "$resp" == *'"running":true'* ]]; then
    say "PASS tmsystem-http-startup-running"
  else
    say "FAIL tmsystem-http-startup-running resp=[$resp]"
    fail=1
  fi
  tsys_id=''
  if [[ "$resp" =~ \"id\":\"([0-9a-f]{8})\" ]]; then
    tsys_id="${BASH_REMATCH[1]}"
  fi
  if [[ -n "$tsys_id" ]] && \
     tsys_req GET "/api/startup/$tsys_id/output" && \
     [[ "$resp" == *'"text":"pane:tm-st-'* ]]; then
    say "PASS tmsystem-http-startup-output"
  else
    say "FAIL tmsystem-http-startup-output id=[$tsys_id] resp=[$resp]"
    fail=1
  fi
  if [[ -n "$tsys_id" ]] && tsys_req PATCH "/api/startup/$tsys_id" '{"enabled":false}' && \
     [[ "$resp" == *'"enabled":false'* ]]; then
    say "PASS tmsystem-http-startup-disable"
  else
    say "FAIL tmsystem-http-startup-disable id=[$tsys_id] resp=[$resp]"
    fail=1
  fi
  if [[ -n "$tsys_id" ]] && tsys_req POST "/api/startup/$tsys_id/stop" && \
     [[ "$resp" == *'"stopped":true'* ]]; then
    say "PASS tmsystem-http-startup-stop"
  else
    say "FAIL tmsystem-http-startup-stop id=[$tsys_id] resp=[$resp]"
    fail=1
  fi
  if [[ -n "$tsys_id" ]] && tsys_req POST "/api/startup/$tsys_id/stop" && \
     [[ "$resp" == *'409 Conflict'* ]]; then
    say "PASS tmsystem-http-startup-stop-twice"
  else
    say "FAIL tmsystem-http-startup-stop-twice id=[$tsys_id] resp=[$resp]"
    fail=1
  fi
  if tsys_req GET /api/startup && [[ "$resp" == *'"running":false'* ]]; then
    say "PASS tmsystem-http-startup-stopped"
  else
    say "FAIL tmsystem-http-startup-stopped resp=[$resp]"
    fail=1
  fi
  if [[ -n "$tsys_id" ]] && tsys_req DELETE "/api/startup/$tsys_id" && \
     [[ "$resp" == *'"deleted":true'* ]]; then
    say "PASS tmsystem-http-startup-delete"
  else
    say "FAIL tmsystem-http-startup-delete id=[$tsys_id] resp=[$resp]"
    fail=1
  fi
else
  say "FAIL tmsystem-http-connect port=[$tsys_port] log=[$(cat /tmp/tsysserve.log 2>&1)]"
  fail=1
fi
kill "$tsys_pid" 2>/dev/null || true
wait "$tsys_pid" 2>/dev/null || true
run_check tmv-duration "duration=14" td-tmv --duration '0,0,5;10,0,4;3,1,2'
run_check tml-name "name=My World" td-tml --instance-name '  My World  '
run_check tms-rtmp "rtmp=rtmp://a/live/key" td-tms --rtmp \
  '  rtmp://a/live/key  '
run_check tmg-name "name=My Game" td-tmg --project-name \
  '/home/u/games/My Game/'

# 5) TMG build execution through a fake project TME CLI
rm -rf /tmp/tmgp
mkdir -p /tmp/tmgp/TME/tme/bin
cat >/tmp/tmgp/TME/tme/bin/tme <<'TMEOF'
#!/bin/sh
echo "cwd=$(pwd) args=$*"
echo "warn: guest" >&2
exit 0
TMEOF
chmod +x /tmp/tmgp/TME/tme/bin/tme
run_check tmg-tme-find "cli=/tmp/tmgp/TME/tme/bin/tme" \
  td-tmg --tme-find /tmp/tmgp
run_check tmg-build-run "success=1" td-tmg --build-run /tmp/tmgp
run_check tmg-build-cwd "cwd=/tmp/tmgp args=build" \
  td-tmg --build-run /tmp/tmgp
run_check tmg-build-stderr "warn: guest" td-tmg --build-run /tmp/tmgp
printf '#!/bin/sh\necho nope >&2\nexit 4\n' >/tmp/tmgp/TME/tme/bin/tme
chmod +x /tmp/tmgp/TME/tme/bin/tme
out=$(td-tmg --build-run /tmp/tmgp 2>&1); rc=$?
check_fail tmg-build-fail "$rc" "$out" "exit=4"
out=$(td-tmg --build-run /tmp/none 2>&1); rc=$?
check_fail tmg-build-nodir "$rc" "$out" "not a directory"

# 6) TMC HTTP API on guest loopback (no NIC needed; bash /dev/tcp)
ip link set lo up 2>/dev/null || true
mkdir -p /tmp/apps /tmp/state
td-tmc --serve /tmp/apps /tmp/state 0 >/tmp/serve.log 2>&1 &
serve_pid=$!
port=''
for _ in {1..50}; do
  while IFS= read -r line; do
    case "$line" in listening=*) port="${line#listening=}" ;; esac
  done </tmp/serve.log
  [[ -n "$port" ]] && break
  sleep 0.1
done
if [[ -z "$port" ]]; then
  say "FAIL tmc-http-bind"
  fail=1
elif { exec 3<>"/dev/tcp/127.0.0.1/$port"; } 2>/dev/null; then
  printf 'GET /api/health HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
  resp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$resp" == *'{"ok":true}'* ]]; then
    say "PASS tmc-http-health"
  else
    say "FAIL tmc-http-health resp=[$resp]"
    fail=1
  fi
else
  say "FAIL tmc-http-connect"
  fail=1
fi
kill "$serve_pid" 2>/dev/null || true
wait "$serve_pid" 2>/dev/null || true

# 7) TMT JSON API on guest loopback
td-tmt --serve 0 >/tmp/tmtserve.log 2>&1 &
tmt_pid=$!
tport=''
for _ in {1..50}; do
  while IFS= read -r line; do
    case "$line" in listening=*) tport="${line#listening=}" ;; esac
  done </tmp/tmtserve.log
  [[ -n "$tport" ]] && break
  sleep 0.1
done
if [[ -z "$tport" ]]; then
  say "FAIL tmt-http-bind"
  fail=1
elif { exec 3<>"/dev/tcp/127.0.0.1/$tport"; } 2>/dev/null; then
  printf 'GET /api/health HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
  tresp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$tresp" == *'"pty":true'* ]]; then
    say "PASS tmt-http-health"
  else
    say "FAIL tmt-http-health resp=[$tresp]"
    fail=1
  fi
else
  say "FAIL tmt-http-connect"
  fail=1
fi

# SSE: spawn a quick command, then replay its journal + exit event.
sse_body='{"cols":80,"rows":24,"command":"echo sse-ok"}'
if { exec 3<>"/dev/tcp/127.0.0.1/$tport"; } 2>/dev/null; then
  printf 'POST /api/terminal HTTP/1.0\r\nHost: 127.0.0.1\r\nContent-Length: %d\r\n\r\n%s' \
    "${#sse_body}" "$sse_body" >&3
  spawn_resp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$spawn_resp" == *'"id":"t1"'* ]]; then
    say "PASS tmt-http-spawn"
  else
    say "FAIL tmt-http-spawn resp=[$spawn_resp]"
    fail=1
  fi
else
  say "FAIL tmt-http-spawn-connect"
  fail=1
fi
if { exec 3<>"/dev/tcp/127.0.0.1/$tport"; } 2>/dev/null; then
  printf 'GET /api/terminal/t1/stream HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
  sse_resp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$sse_resp" == *'data: c3NlLW9rDQo='* && \
        "$sse_resp" == *'event: exit'* ]]; then
    say "PASS tmt-http-sse"
  else
    say "FAIL tmt-http-sse resp=[$sse_resp]"
    fail=1
  fi
else
  say "FAIL tmt-http-sse-connect"
  fail=1
fi

kill "$tmt_pid" 2>/dev/null || true
wait "$tmt_pid" 2>/dev/null || true

# 7) install the payload onto an ext4 disk, then test it from that root
if [[ -b /dev/vda ]]; then
  say "install: mkfs.ext4 /dev/vda"
  if mkfs.ext4 -q -F /dev/vda && mkdir -p /mnt && mount -t ext4 /dev/vda /mnt; then
    mkdir -p /mnt/opt/tmos/bin /mnt/opt/tmos/lib /mnt/bin /mnt/lib64 \
             /mnt/usr/lib64 /mnt/proc /mnt/sys /mnt/dev /mnt/tmp /mnt/etc
    cp -a /td/bin/. /mnt/opt/tmos/bin/
    cp -a /td/lib/. /mnt/opt/tmos/lib/
    cp -a /bin/. /mnt/bin/
    cp -a /lib64/. /mnt/lib64/ 2>/dev/null || true
    cp -a /usr/lib64/. /mnt/usr/lib64/ 2>/dev/null || true
    [[ -e /mnt/bin/sh ]] || ln -sf bash /mnt/bin/sh
    : >/mnt/opt/tmos/install-manifest.txt
    for m in td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml \
             td-tmg td-shell; do
      v=$(LD_LIBRARY_PATH=/mnt/opt/tmos/lib "/mnt/opt/tmos/bin/$m" --version \
          2>/dev/null)
      [[ -n "$v" ]] && echo "$m $v" >>/mnt/opt/tmos/install-manifest.txt
    done
    mapfile -t manifest_lines </mnt/opt/tmos/install-manifest.txt
    if [[ "${#manifest_lines[@]}" -eq 10 ]]; then
      say "PASS install-manifest"
    else
      say "FAIL install-manifest lines=${#manifest_lines[@]}"
      fail=1
    fi
    if [[ -e /mnt/opt/tmos/lib/libtd-core.so.1 ]]; then
      say "PASS install-libs"
    else
      say "FAIL install-libs"
      fail=1
    fi
    mkdir -p /mnt/dev/pts
    if mount -t proc proc /mnt/proc && mount -t sysfs sys /mnt/sys && \
       mount -t devtmpfs dev /mnt/dev; then
      mount -t devpts devpts /mnt/dev/pts \
        -o newinstance,ptmxmode=0666,mode=0620 2>/dev/null || true
      [[ -e /mnt/dev/ptmx ]] || ln -sf pts/ptmx /mnt/dev/ptmx
      cat >/mnt/opt/tmos/install-check.sh <<'CHK'
#!/bin/bash
export PATH=/opt/tmos/bin:/bin:/usr/bin:/sbin:/usr/sbin
export LD_LIBRARY_PATH=/opt/tmos/lib
export HOME=/tmp LC_ALL=C
fail=0
say() { echo "[m05][installed] $*"; }
for m in td-tmc td-tmgit td-tmt td-tmsystem td-tmf td-tmv td-tms td-tml \
         td-tmg td-shell; do
  out=$("$m" --version 2>&1); rc=$?
  if [[ $rc -eq 0 && "$out" == "$m 0.1.0" ]]; then
    say "PASS installed-version-$m"
  else
    say "FAIL installed-version-$m rc=$rc out=[$out]"
    fail=1
  fi
done
if [[ -f /opt/tmos/lib/libtd-core.so.1 ]]; then
  say "PASS lib-layout"
else
  say "FAIL lib-layout"
  fail=1
fi
rm -rf /tmp/it
mkdir -p /tmp/it/src/sub
echo hello >/tmp/it/src/a.txt
echo sub >/tmp/it/src/sub/b.txt
out=$(td-tmf --list /tmp/it/src 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"count=2"* ]]; then
  say "PASS tmf-list"
else
  say "FAIL tmf-list rc=$rc out=[$out]"
  fail=1
fi
out=$(td-tmt --vt 10 3 hello 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"row0=hello"* ]]; then
  say "PASS tmt-vt"
else
  say "FAIL tmt-vt rc=$rc out=[$out]"
  fail=1
fi
mkdir -p /tmp/it/game/TME/tme/bin
printf '#!/bin/sh\necho "cwd=$(pwd)"\n' >/tmp/it/game/TME/tme/bin/tme
chmod +x /tmp/it/game/TME/tme/bin/tme
out=$(td-tmg --build-run /tmp/it/game 2>&1); rc=$?
if [[ $rc -eq 0 && "$out" == *"success=1"* && \
      "$out" == *"cwd=/tmp/it/game"* ]]; then
  say "PASS tmg-build"
else
  say "FAIL tmg-build rc=$rc out=[$out]"
  fail=1
fi
mkdir -p /tmp/it/apps /tmp/it/state
td-tmc --serve /tmp/it/apps /tmp/it/state 0 >/tmp/it/tmc.log 2>&1 &
pid=$!
port=''
for _ in {1..50}; do
  while IFS= read -r line; do
    case "$line" in listening=*) port="${line#listening=}" ;; esac
  done </tmp/it/tmc.log
  [[ -n "$port" ]] && break
  sleep 0.1
done
if [[ -n "$port" ]] && exec 3<>"/dev/tcp/127.0.0.1/$port"; then
  printf 'GET /api/health HTTP/1.0\r\nHost: 127.0.0.1\r\n\r\n' >&3
  resp=$(cat <&3)
  exec 3<&- 3>&-
  if [[ "$resp" == *'{"ok":true}'* ]]; then
    say "PASS tmc-http"
  else
    say "FAIL tmc-http resp=[$resp]"
    fail=1
  fi
else
  say "FAIL tmc-http-bind port=[$port] log=[$(cat /tmp/it/tmc.log 2>&1)]"
  fail=1
fi
kill "$pid" 2>/dev/null || true
wait "$pid" 2>/dev/null || true
exit $fail
CHK
      chmod +x /mnt/opt/tmos/install-check.sh
      if chroot /mnt /bin/bash /opt/tmos/install-check.sh; then
        say "PASS installed-suite"
      else
        say "FAIL installed-suite"
        fail=1
      fi
    else
      say "FAIL install-mounts"
      fail=1
    fi
    umount /mnt/dev/pts /mnt/dev /mnt/sys /mnt/proc 2>/dev/null || true
    umount /mnt 2>/dev/null || true
  else
    say "FAIL install-mkfs"
    fail=1
  fi
else
  say "FAIL install-disk-missing"
  fail=1
fi

if [[ "$fail" -eq 0 ]]; then
  say "RESULT PASS"
else
  say "RESULT FAIL"
fi

echo 1 > /proc/sys/kernel/sysrq 2>/dev/null || true
echo o > /proc/sysrq-trigger 2>/dev/null || true
sleep 3
exec sleep 3600
INIT
chmod 0755 "$STAGE/init"

# ----------------------------------------------------------------- disk
DISK="$OUT/rootfs.img"
rm -f "$DISK"
truncate -s 1G "$DISK"

# ----------------------------------------------------------------- pack
( cd "$STAGE" && find . | cpio -o -H newc --quiet | gzip -1 ) \
  >"$OUT/initramfs.cpio.gz"
printf 'qemu-m05-guest: initramfs %s (%s)\n' "$OUT/initramfs.cpio.gz" \
  "$(du -h "$OUT/initramfs.cpio.gz" | cut -f1)"

if ((RUN == 0)); then
  printf 'qemu-m05-guest: --no-run; staged tree kept at %s\n' "$STAGE"
  exit 0
fi

# ------------------------------------------------------------------ run
printf 'qemu-m05-guest: starting QEMU (serial on stdout, %ss timeout)\n' \
  "$QEMU_TIMEOUT"
set +e
timeout --foreground "$QEMU_TIMEOUT" qemu-system-x86_64 \
  -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 2048 \
  -kernel "$KERNEL" \
  -initrd "$OUT/initramfs.cpio.gz" \
  -drive if=virtio,format=raw,file="$DISK" \
  -append "console=ttyS0 rdinit=/init loglevel=4 panic=-1" \
  -display none -serial stdio -monitor none -no-reboot -net none \
  2>&1 | tee "$OUT/serial.log"
rc=${PIPESTATUS[0]}
set -e
printf 'qemu-m05-guest: QEMU exited rc=%s (log: %s)\n' "$rc" \
  "$OUT/serial.log"

status=0
if ! grep -q '^\[m05\] RESULT PASS' "$OUT/serial.log"; then
  printf 'qemu-m05-guest: guest smoke FAILED (no RESULT PASS)\n' >&2
  grep '^\[m05\]' "$OUT/serial.log" | tail -40 >&2 || true
  status=1
fi
((KEEP)) || rm -rf "$STAGE"
exit "$status"
