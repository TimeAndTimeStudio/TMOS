# TMOS — นโยบายแพ็กเกจ (Package Policy)

วันที่: 2026-11-18
สถานะ: ใช้บังคับกับทุกการแก้ไข installer/GNOME profile

## 1) หลักการ

1. **ติดตั้งน้อยที่สุด (minimal)** — ต้องมีเหตุผลว่าจำเป็นจริงก่อนเพิ่มแพ็กเกจใด ๆ
2. **ใช้ explicit list เท่านั้น** — ห้ามใช้ comps group
   (`dnf group install …`) เพราะ Fedora ดึง `default` ทั้งชุดโดยอัตโนมัติ
   (รอบ 2026-11-17 ทำให้แอป Workstation 25 ตัวหลุดเข้ามา)
3. **ห้ามเพิ่ม/เปลี่ยน/ลบแพ็กเกจเองโดยไม่ถามผู้ใช้ก่อน**
   ต้องเสนอและรออนุมัติเป็นรายตัว รวมถึงห้ามเปลี่ยนพฤติกรรม installer
   นอกขอบเขตที่ผู้ใช้สั่ง
4. **ห้ามติดตั้งแอปเพิ่ม** — `.desktop` ที่มองเห็นได้ต้องมีเฉพาะแอป TMOS
   (`App/`) + `org.gnome.Settings`
5. ทุกแพ็กเกจที่เพิ่มต้องบันทึกในตารางอนุมัติ (ข้อ 3) พร้อมเหตุผลและผลกระทบ

## 2) กระบวนการขออนุมัติ

1. เสนอชื่อแพ็กเกจ + เหตุผลว่าจำเป็นเพราะอะไร
2. ระบุขนาดโดยประมาณ และ dependency ที่จะถูกลากมาด้วย
3. ระบุว่าจะเสียอะไรถ้าไม่ติดตั้ง (function ที่หายไป)
4. เสนอทางเลือกที่เล็กกว่า ถ้ามี
5. รอผู้ใช้อนุมัติ → บันทึกสถานะในตาราง แล้วจึงแก้ `gnome.sh` + เพิ่มเทสต์

## 3) ตารางอนุมัติ (2026-11-18)

| package | สถานะ | เหตุผล | ถ้าไม่ติดตั้ง |
|---|---|---|---|
| `gdm` | อนุมัติ | core ของ GNOME; ลาก `gnome-shell` → `gnome-control-center` (Settings) ให้เอง | ไม่มี desktop |
| `tar`, `zip`, `unzip` | อนุมัติ (มีอยู่เดิม) | ใช้ในสคริปต์ติดตั้งและแอป | แตกไฟล์/บีบอัดไม่ได้ |
| `pipewire-pulseaudio`, `pulseaudio-utils` | อนุมัติ (มีอยู่เดิม) | เสียงใน session | ไม่มีเสียง |
| `nodejs` | อนุมัติ (มีอยู่เดิม) | TML/TMSSH ใช้ node | แอปสองตัวรันไม่ได้ |
| `systemd-pam`, `glibc.i686`, `libdrm.i686`, `libnsl.i686` | อนุมัติ (มีอยู่เดิม) | Steam 32-bit / PAM | Steam 32-bit ไม่ทำงาน |
| `iwlbluetooth-firmware` | อนุมัติ | เฉพาะเมื่อผู้ใช้เลือก Bluetooth = on ตอนติดตั้ง Intel; ให้ `intel/ibt-*` | Intel Bluetooth ใช้ไม่ได้ (สภาพปัจจุบัน) |
| `tmux` | อนุมัติ (2026-11-18) | ตัวรัน startup ของ TMSystem (session `tm-st-*`) ใน server profile | TMSystem ตั้ง startup ไม่ได้ (ฟีเจอร์หลักหาย) |
| `nodejs` (server profile) | อนุมัติ (2026-11-18) | TMSystem และ TMGit รันด้วย node | แอปทั้งสองรันไม่ได้ |
| `git` (server profile) | อนุมัติ (2026-11-18) | TMGit เรียก `git` CLI โดยตรง (`assertGitAvailable`) | TMGit ใช้งานไม่ได้เมื่อเลือกติดตั้ง |
| `wireplumber` | **ไม่ใส่** (ไม่อยู่ในลิสต์ผู้ใช้) | session manager ของ PipeWire | ไม่มี audio device ใน session แม้ลง pipewire แล้ว |
| `upower` | **ไม่ใส่** (ไม่อยู่ในลิสต์ผู้ใช้) | daemon สำหรับแบตเตอรี่/Settings → Power | Power panel/แบตไม่ทำงาน |
| `gvfs` | **ตัดออก** (ผู้ใช้ยืนยัน 2026-11-18) | ถังขยะ/Recent/เครือข่าย ใน file dialog | file dialog เห็นเฉพาะไฟล์ในเครื่อง |
| `gvfs-fuse` | **ตัดออก** (ผู้ใช้ยืนยัน 2026-11-18) | expose เมานต์ gvfs เป็น path ให้แอป non-GLib | แอป non-GLib เปิดไฟล์บนเมานต์ไม่ได้ |
| `glib-networking` | **ไม่ใส่** (ไม่อยู่ในลิสต์ผู้ใช้) | TLS backend ของ GLib | ไดอะล็อกที่ใช้ TLS บางตัวล้ม |
| `systemd-oomd-defaults` | **ไม่ใส่** (ไม่อยู่ในลิสต์ผู้ใช้) | ค่าเริ่มต้น OOM protection | ไม่มี OOM protection (ระบบยังบูตได้) |

> รายการ "ไม่ใส่/ตัดออก" จะไม่ถูกเพิ่มใน `gnome.sh` จนกว่าผู้ใช้จะสั่งเป็นรายตัว

## 4) รายการที่ห้ามติดตั้ง (แอป)

`nautilus`, `ptyxis`, `yelp`, `gnome-text-editor`, `gnome-software`,
`gnome-boxes`, `gnome-calculator`, `gnome-calendar`, `gnome-characters`,
`gnome-clocks`, `gnome-connections`, `gnome-contacts`, `gnome-maps`,
`gnome-weather`, `gnome-disk-utility`, `gnome-logs`, `gnome-system-monitor`,
`baobab`, `gnome-font-viewer`, `loupe`, `papers`, `simple-scan`, `snapshot`,
`showtime`, `decibels`, `rygel`, `gnome-classic-session`,
`gnome-shell-extension-apps-menu` (และ classic extensions อื่น),
`gnome-initial-setup`, `gnome-remote-desktop`, `gnome-user-share`,
`gnome-color-manager`, `gnome-tour`, `malcontent-control`, `gnome-terminal`

หมายเหตุ: `gnome-bluetooth` เป็นแอป `bluetooth-sendto` + pin-code DB ไม่ใช่
Bluetooth stack — Settings ใช้ `gnome-bluetooth-libs` (ซึ่ง
`gnome-control-center` require อยู่แล้ว) + `bluez` จึงไม่ต้องติดตั้ง

## 5) ประวัติ

- 2026-11-18: ตั้งนโยบายนี้หลังพบว่า `group install gnome-desktop` ดึงแอป
  Workstation 25 ตัวเข้ามาใน image; เปลี่ยนกลับไปใช้ explicit list
  และกำหนดให้ทุกการเพิ่มแพ็กเกจต้องขออนุมัติก่อน

## 3b) ตารางอนุมัติ — TD desktop profile (M8, 2026-12-15)

ผู้ใช้สั่งให้ทำ full image ที่ถอด GNOME แล้วบูตเข้า TD desktop ตามแผน M8
(ข้อความ 2026-12-15) รายการนี้คือ `config/packages/desktop-profile.txt`
ที่ใช้ compose full image และจะใช้กับ release image

| package | สถานะ | เหตุผล | ถ้าไม่ติดตั้ง | ขนาดโดยประมาณ |
|---|---|---|---|---|
| `mesa-vulkan-drivers` | อนุมัติ (2026-12-15) | RADV/ANV/lavapipe ICD ที่ `libtd-render` dlopen | ไม่มี GPU rendering เลย (ทั้ง AMD/Intel/QEMU) | 174 MiB |
| `vulkan-loader` | อนุมัติ (2026-12-15) | โหลด ICD ตาม `vk_icdGetInstanceProcAddr` | compositor เปิด Vulkan ไม่ได้ | 0.6 MiB |
| `libwayland-client`, `libwayland-server` | อนุมัติ (2026-12-15) | link dependency เดียวของ td-*/libtd-* | td-compositor/td-shell รันไม่ได้ | 0.2 MiB |
| `pam` | อนุมัติ (2026-12-15) | td-lock/td-greeter dlopen `libpam.so.0` | ปลดล็อกด้วย PAM ไม่ได้ (fallback เท่านั้น) | 1.6 MiB |
| `alsa-sof-firmware` | อนุมัติ (2026-12-15) | firmware เครื่อง Intel N100 class | ลำโพง/ไมค์บน N100 อาจไม่ขึ้น | ~10 MiB |
| `parted`, `e2fsprogs`, `dosfstools`, `exfatprogs` | อนุมัติ (2026-12-15) | TMSystem จัดการดิสก์/ฟอร์แมต | TMSystem disk actions ใช้ไม่ได้ | ~7.5 MiB |
| `tar`, `zip`, `unzip` | อนุมัติ (2026-12-15) | TMF/TMGit เก็บ/แตก archive | ฟีเจอร์ archive หาย | ~4 MiB |
| `fontconfig`, `default-fonts-core-sans` | อนุมัติ (2026-12-15) | fontconfig rules ของ Kanit + fallback sans (TD ยังใช้ bitmap font) | ฟอนต์ระบบ/แอปที่พึ่ง fontconfig ผิดเพี้ยน | ~1 MiB |
| `dbus-broker` (+`dbus-common`) | อนุมัติ (2026-12-15, ผู้ใช้สั่ง "dbus-broker เอาเลย") | system/session D-Bus สำหรับ logind, polkit, settingsd/trayd/portal (M7) | ไม่มี D-Bus: logind/polkit/portal/tray ใช้งานไม่ได้ | ~0.4 MiB (+configs ใน dbus-common) |

หมายเหตุ: `basesystem`, `systemd`, `systemd-udev`, `bash`, `coreutils`,
`util-linux`, `kmod`, `procps-ng`, `gawk`, `grep`, `sed`, `findutils`, `gzip`,
`xz`, `iproute`, `tzdata` เป็น boot/runtime ขั้นต่ำของ Fedora (ไม่ใช่แอปเพิ่ม)
— ใช้ทั้งใน QEMU full image และเป็นฐานของ release image
