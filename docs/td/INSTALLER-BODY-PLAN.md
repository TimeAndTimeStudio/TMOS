# แผน: เติม "ตัวติดตั้ง" (partition → format → base → user → plymouth) ที่หายไป

สถานะ: **BLOCKER ที่เจอจาก QEMU install test** — ยังติดตั้งไม่ได้จนกว่าจะเติมส่วนนี้
วันที่: 2026-12-17 · ไฟล์หลัก: `runtime/config/initrd-overlay/usr/libexec/tt-install-target`

## 1) อาการที่เจอ

รัน `tests/qemu/installation-smoke.cjs --profile desktop --gpu amd` กับ image r52
(ตัวติดตั้งใหม่, serial console) แล้วตอบ TUI ครบทุกขั้นจนถึง review:

```
Installation failed during Checking Fedora repositories (exit 127).
```

แต่ขั้นที่ fail จริงคือช่วงหลังตรวจ media: สคริปต์กระโดดไป `chroot "$target" /bin/bash
/var/tmp/tmos-install-desktop.sh` ทั้งที่ **$target ยังไม่ถูก partition/format/mount**
→ `chroot` รัน `/bin/bash` ไม่ได้ → exit 127 (exit 127 = command not found)
และ TUI รายงานผิด stage เพราะ stage header ของ partition/format/base ถูกเรียกไม่ครบ

## 2) หลักฐานว่าโค้ดส่วนติดตั้งหายไป (ไม่ใช่บั๊กเล็ก)

ใน `tt-install-target` (1565 บรรทัด) ปัจจุบัน:

| สิ่งที่ต้องมี | สถานะ |
|---|---|
| `parted`/`sfdisk` สร้าง GPT (ESP + root) | **ไม่มี** (`grep -c 'parted\|mkfs'` = 0) |
| `mkfs.vfat -n TMOS_EFI`, `mkfs.ext4 -L TMOS` | **ไม่มี** |
| `mount` root/ESP, bind `/run/install/media` | **ไม่มี** (มีแต่ `umount` ใน cleanup) |
| `dnf5 --installroot` ติดตั้ง base จาก `installed-system.txt` | **ไม่มี** (มีเฉพาะ `dnf remove openssh` และ desktop) |
| `useradd`/`chpasswd` สร้างบัญชีผู้ใช้ | **ไม่มี** |
| ติดตั้ง Plymouth theme ลง target | **ไม่มี** |
| `esp_uuid=` / `root_uuid=` | **ไม่มี** (ตัวแปรถูกใช้ที่บรรทัด ~1490 แต่ไม่เคยถูกกำหนด) |
| `/run/install/dnf/installroot.conf` | ถูกอ้างที่บรรทัด 827 แต่ **ไม่เคยถูกสร้าง** |

เทียบกับเทสต์เดิมใน git (`50989b5:tests/test-mesa-scripts.cjs`) ที่เคยบังคับสคริงก์
`mkpart TMOS_EFI fat32`, `mkpart TMOS ext4`, `mkfs.vfat -n TMOS_EFI`,
`mkfs.ext4 -L TMOS`, `UUID=${root_uuid}` — แปลว่าส่วนนี้เคยมีในสายงานก่อน
แล้วหลุดไปตอน refactor GNOME → TD

## 3) สิ่งที่ต้องเติม (เรียงตาม plan ids เดิม)

```
fedora-repos     (มีแล้ว: ตรวจ media)
partition        ← เติม
format           ← เติม
base-system      ← เติม
plymouth         ← เติม
user-account     ← เติม
graphics-stack   (มี checks)
graphics-media   ← เติม (ติดตั้ง tmos-<gpu>-mesa, libva, ffmpeg, tms-kms จาก tmos-local)
desktop-profile  (มี: chroot desktop.sh)
... ที่เหลือมีแล้ว
```

### 3.1 partition + format (GPT, ESP 512 MiB + root ext4)

```bash
esp_part="$disk"1; root_part="$disk"2          # nvme: ${disk}p1 / ${disk}p2
parted --script "$disk" -- \
  mklabel gpt \
  mkpart TMOS_EFI fat32 1MiB 513MiB set 1 esp on name 1 TMOS_EFI \
  mkpart TMOS ext4 513MiB 100% name 2 TMOS
udevadm settle
mkfs.vfat -F32 -n TMOS_EFI "$esp_part"
mkfs.ext4 -q -L TMOS "$root_part"
mkdir -p "$target" "$target/boot/efi"
mount "$root_part" "$target"; mounted_root=1
mount "$esp_part" "$target/boot/efi"; mounted_esp=1
root_uuid=$(blkid -s UUID -o value "$root_part")
esp_uuid=$(blkid -s UUID -o value "$esp_part")
mount --bind /run/install/media "$target/run/install/media"; mounted_media=1
```

### 3.2 base system

สร้าง `/run/install/dnf/installroot.conf` (แบบเดียวกับ dnf.conf แต่ `reposdir` ชี้
local repos) แล้ว:

```bash
run_tool dnf5 --refresh --assumeyes --installroot="$target" --releasever="$fedora_release" \
  --forcearch=x86_64 --config=/run/install/dnf/installroot.conf \
  --repo=fedora-local --repo=tmos-local \
  install $(grep -v '^#' config/packages/installed-system.txt | tr '\n' ' ') tmos-logos
```

### 3.3 plymouth + user

```bash
install -d "$target/usr/share/plymouth/themes/tmos" "$target/usr/share/plymouth/themes/tmos-server"
cp -a /run/install/media/repo/plymouth/tmos/.        "$target/usr/share/plymouth/themes/tmos/"
cp -a /run/install/media/repo/plymouth/tmos-server/. "$target/usr/share/plymouth/themes/tmos-server/"
chroot "$target" plymouth-set-default-theme tmos
chroot "$target" useradd -m -G wheel -c "$full_name" "$username"
printf '%s:%s\n' "$username" "$password" | chroot "$target" chpasswd
```

### 3.4 graphics media

```bash
run_tool dnf5 ... --repo=tmos-local install "$mesa_package" tmos-libva tmos-ffmpeg tmos-tms-kms
# intel: + tmos-intel-media
```

### 3.5 repo config ใน chroot (ให้ desktop.sh ใช้ dnf ได้)

เขียน `/etc/yum.repos.d/tmos-local.repo` + `fedora-local.repo` ใน target
ชี้ `file:///run/install/media/repo/...` (bind mount มีอยู่แล้ว)

## 4) การเชื่อม stage/progress

- เพิ่ม `step_header` ของ partition/format/base-system/plymouth/user-account/
  graphics-media ให้ครบ (ปัจจุบันมีแค่ 9 จาก 19 stage → TUI รายงาน stage ผิด)
- `set_step_plan` ให้ตรงจำนวนงานจริง

## 5) การทดสอบรับรอง

1. `node tests/qemu/installation-smoke.cjs --profile desktop --gpu amd --reuse-image \
   --test-image <image> --keep-disk`
   - ต้องผ่าน "Partitioning" → "Formatting" → "Installing the base system" →
     "Creating the initial user account" → "Installation complete"
2. `node tests/qemu/installed-system-smoke.cjs` (มีแล้ว) — บูต disk ที่ติดตั้ง
   แล้วตรวจ `systemd --failed`, TD session, ports, `/api/health`
3. ตรวจซ้ำกับ profile `server` (TMSystem/TMGit) และ `minimal`
4. Hardware (RX 6600/N100) = NOT RUN

## 6) ความเสี่ยง

- ลำดับ dnf/`installroot.conf` ต้องตรงกับ offline repo (signed) — ถ้า gpgkey ไม่ถูก
  จะ fail แบบ transaction
- `parted`/`blkid`/`udevadm` มีใน live root แล้ว (ตรวจแล้ว) แต่ `sgdisk` ไม่มี —
  ใช้ parted ตามแผน
- desktop.sh รัน `dnf` ใน chroot; ต้องมี repo config + network ปิด (file:// เท่านั้น)
- การติดตั้งซ้ำต้อง unmount/wipe ของเดิมให้สะอาด (มี cleanup อยู่แล้ว)
- ต้องรักษา `tmos-verify-desktop` ให้ผ่านหลังติดตั้ง (มีอยู่แล้ว)

## 7) ลำดับงาน

| Phase | งาน | เกณฑ์ผ่าน |
|---|---|---|
| I1 | partition/format/mount + uuid vars | TUI ผ่าน stage partition/format, ดิสก์มี 2 partition |
| I2 | base dnf + repo config + plymouth + user | ติดตั้ง base สำเร็จ, login ได้ |
| I3 | graphics-media + desktop | TD session ขึ้น, tmos-verify-desktop ผ่าน |
| I4 | boot config/initramfs (มีโค้ดเดิม) | บูตจาก disk ได้ |
| I5 | installed-system-smoke ผ่านทุก checks | รายงานผลครบ |

## 8) สถานะปัจจุบัน

- build (cache), verify-usb, boot ถึง installer, TUI ใหม่ (TD Desktop) = ผ่าน
- install จริง = **ติดที่ส่วนที่หายไปข้างบน** (exit 127)
- ยังไม่ได้แตะ Steam (แผนแยกที่ `docs/td/STEAM-BUNDLE-PLAN.md`)