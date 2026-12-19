# แผนแก้: แอป Workstation เกิน / Extension / Plymouth จอดำ / Bluetooth / TMC / TMF

วันที่: 2026-11-18
ที่มา: ผู้ใช้ติดตั้ง image `4877e7d2…` ลงดิสก์จริง `/dev/sda` (GIGABYTE SATA SSD 111.8G)
แล้วพบว่า (1) มีแอป workstation ติดมาทั้งชุด (2) extension ไม่ทำงาน (3) ช่วง handoff
จาก UEFI เป็นจอดำ (4) ตรวจ log ใน `/var` ที่รันตอนเปิดเครื่องครั้งแรก
(5) TMC กด Super+C แล้วหน้าต่างถูกทับ (6) TMF เปิด symlink ไม่ได้และไฟล์ไม่มีสิทธิขึ้น 500
(7) ต้องเพิ่ม TMSystem/TMGit เข้า server profile พร้อม autostart

สถานะโค้ด: **แก้ครบทุกข้อแล้ว (2026-11-18)** — เทสต์/preflight ผ่านทั้งหมด
ยังไม่ได้ build/verify image และยังไม่ได้ทดสอบติดตั้งจริง

> **สถานะการลงมือ: แก้โค้ดเสร็จ รอคำสั่ง build**
> ผู้ใช้สั่ง "ทำต่อตามแผนให้เสร็จ" แต่ห้าม build จนกว่าจะสั่ง

นโยบายแพ็กเกจ: `docs/package-policy.md` — ต้องน้อยที่สุด ใช้ explicit list,
ห้ามเพิ่ม/เปลี่ยนแพ็กเกจเองโดยไม่ถามผู้ใช้ก่อน

## สารบัญงานในแผนนี้

| # | งาน | ไฟล์หลัก | เทสต์/เกณฑ์ |
|---|---|---|---|
| 0 | นโยบายแพ็กเกจ | `docs/package-policy.md`, `docs/memory.md` | – |
| 1 | ตัดแอป Workstation + ติดตั้งแบบ explicit | `runtime/config/install/gnome.sh`, `build/verify-usb.sh` | `tests/test-installed-app-allowlist.cjs` |
| 2 | Extension ไม่โหลดบน GNOME 51 | `Extension/topbar-appgrid@local/gnome-compat.js` | `tests/test-offline-fedora-gnome-compat.cjs` |
| 3 | Plymouth จอดำ | `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | QEMU screendump ก่อน/หลัง |
| 4 | first-boot WARN (SELinux) | `runtime/config/first-boot-test/usr/libexec/tmos-first-boot-test` | `tests/test-first-boot-diagnostics.cjs` |
| 8 | Bluetooth Intel-only + ตัวเลือกตอนติดตั้ง | `installer/src/main.c`, `tt-install-target`, `build/prune-firmware.sh` | `tests/test-prune-firmware.sh` |
| 9 | TMC: กด Super+C แล้วหน้าต่างไปอยู่ข้างหลัง | `App/TMC/run-tmc.sh`, `App/TMB/scripts/managed_app_lifecycle.sh`, TMA C++ | ทดสอบซ้ำ 3 ครั้งบน Wayland + unit ของ socket |
| 10 | TMF: เปิด symlink ไม่ได้ + permission ขึ้น 500 | `App/TMF/src/files/list.js`, `App/TMF/src/core/errors.js` | `App/TMF/tests/files/list.test.js`, `App/TMF/tests/server/server.test.js` |
| 11 | Server profile: TMSystem (บังคับ) + TMGit (เลือก) + autostart | `Server App/*`, `installer/src/main.c`, `tt-install-target` | `Server App/*/test`, QEMU server profile |

---

## 0) ขอบเขตที่ตรวจ

- ต้นทาง: `/home/timeandtime/Mounts/TMOS` (ext4 `/dev/sda2`, mount rw, อ่านได้บางส่วน)
- RPM DB ของ target: `rpm --root=/home/timeandtime/Mounts/TMOS` (998 packages)
- journal ของเครื่องจริง: `journalctl --directory=…/var/log/journal -b`
- log first boot: `/var/test/log/tmos-first-boot-20261117T233359Z.log`,
  `/var/log/tmos-installer.log`, `/var/log/tmos-gnome-install.log`
- ยังไม่ได้อ่าน (ต้อง sudo): `/boot/grub2/grub.cfg` (0600), `initramfs-*.img` (0600)

---

## 1) แอป workstation ติดมาทั้งชุด

### อาการที่ยืนยัน
`.desktop` ที่มองเห็นใน App Grid มี 35 รายการ เป็นของ TMOS 9 รายการ + Settings 1 รายการ
นอกนั้นเป็นแอป Fedora Workstation 25 รายการ:

```
Boxes, Calculator, Calendar, Characters, Color Profile Viewer, Connections,
Contacts, Audio Player (decibels), Disks, Logs, Image Viewer (loupe), Maps,
Files (nautilus), Document Viewer (papers), Terminal (ptyxis), Video Player
(showtime), Document Scanner (simple-scan), Camera (snapshot), Software,
System Monitor (x2 entries), Text Editor, Weather, Help (yelp),
Disk Usage Analyzer (baobab), Clocks, Fonts, Rygel Preferences
```

### สาเหตุ (ยืนยันแล้ว)
- `gnome.sh` ตั้งแค่ `install_weak_deps=False` — ค่านี้คุมแค่ weak dependency
  (Recommends) **ไม่คุม comps group**
- dnf5 ค่าเริ่มต้นคือ `group_package_types = mandatory,default,conditional`
  (ตรวจจาก `dnf5 --dump-main-config` บน host)
- ทั้ง repo ไม่มีที่ไหนตั้ง `group_package_types` → `group install gnome-desktop`
  จึงติดตั้ง `default` ~60 ตัว รวมแอปทั้งหมด
- หลักฐาน: `/etc/dnf/dnf.conf` ของเครื่องที่ติดตั้งมีแค่ `install_weak_deps`
  กับ `excludepkgs`; `guest-build.log` ตั้งแต่ 15 พ.ย. มี `gnome-boxes` ทุก build

แปลว่าเจตนา "โหลดแค่ pack จำเป็น / ให้น้อยที่สุด" ถูกทำครึ่งเดียว
(ตัด weak deps แต่ไม่ได้ตัด comps default)

**จุดที่เปลี่ยนไปจากแนวทางเดิม:** แนวทางเดิมของ TMOS คือ explicit install list
แบบตัวอย่างที่ผู้ใช้ส่งมา (`dnf install gdm …` + remove list) ซึ่งคุมได้ตรง
แต่ภายหลังเปลี่ยนมาใช้ `group install gnome-desktop` (มีอ้างถึงใน docs ว่าเป็น
"ขั้นตอนที่ 140") ทำให้ Fedora comps `default` ~60 ตัวหลุดเข้ามาทั้งชุด
แผนนี้จึงกลับไปใช้ explicit list ตามเดิม

### ทำไมเมื่อก่อนเห็นแค่แอปใน App/
แอปไม่ได้เพิ่งติดมา แต่เพิ่ง **มองเห็น**:
- extension `topbar-appgrid@local` ซ่อนปุ่ม Show Apps (`this._appsButton.hide()`)
- dconf ล้างและล็อก `toggle-application-view` (Super+A)
- รอบนี้ extension โหลดไม่ขึ้น (SyntaxError `config.js`) → GNOME กลับไปใช้ App Grid ปกติ

### แนวทางที่เลือก: ติดตั้งแค่ `gdm` (ตามที่ผู้ใช้กำหนด)

ตรวจ dependency จริงจาก rpmdb ของเครื่องที่ติดตั้ง:

```
gdm          Requires: gnome-session, gnome-session-wayland-session,
                      gnome-settings-daemon, gnome-shell, dconf, python3-pam
gnome-shell  Requires: gnome-control-center, xdg-desktop-portal-gnome,
                      xdg-desktop-portal-gtk, xdg-user-dirs-gtk, librsvg2,
                      pipewire-gstreamer, gjs, gtk4, libadwaita
```

→ `dnf install -y gdm` ให้ GNOME + GDM + Settings ครบ และ **ไม่มีแอปเพิ่ม**
(nautilus, ptyxis, yelp, gnome-text-editor, gnome-software, boxes, maps, weather,
clocks, calculator, calendar, characters, contacts, connections, disks, logs,
system-monitor, baobab, font-viewer, loupe, papers, simple-scan, snapshot,
showtime, decibels, rygel, classic-session, initial-setup, remote-desktop,
user-share, color-manager **ไม่ถูกดึงมาเลย**)

### รูปแบบคำสั่ง (ตามตัวอย่างที่ผู้ใช้ให้)

ใช้ explicit install list + remove list แบบเดียวกัน ไม่ใช้ comps group:

```
run_dnf install -y \
    gdm \
    tar \
    zip \
    unzip \
    pipewire-pulseaudio \
    pulseaudio-utils \
    nodejs
...
run_dnf remove -y \
    gnome-tour \
    malcontent-control \
    gnome-remote-desktop \
    vim-minimal \
    glib2-devel
```

(รายการที่มีอยู่แล้วใน `desktop_packages` เดิม ได้แก่ `gdm`, `systemd-pam`,
`glib2-devel`, `glibc.i686`, `libdrm.i686`, `libnsl.i686`, `tar`, `zip`, `unzip`,
`pipewire-pulseaudio`, `pulseaudio-utils`, `nodejs` — รวมเป็นลิสต์เดียวได้เลย)

**ไม่มีรายการอื่น** — `gvfs`/`gvfs-fuse` ตัดออกตามคำสั่งผู้ใช้ (2026-11-18)
และ `wireplumber`, `upower`, `glib-networking`, `systemd-oomd-defaults`
ไม่ใส่เช่นกัน เพราะไม่อยู่ในลิสต์ที่ผู้ใช้ส่งมา (ดู `docs/package-policy.md`)

### เทียบกับตัวอย่าง: อะไรใช้ / ไม่ใช้ และเพราะอะไร

| ตัวอย่าง | TMOS | เหตุผล |
|---|---|---|
| `gdm` | ใช้ | ลาก `gnome-shell` → `gnome-control-center` ให้เอง |
| `wget` | ไม่ใช้ | นโยบายออฟไลน์ ไม่มีขั้นตอนติดตั้งที่โหลดจากเน็ต (มี `curl` อยู่แล้ว) |
| `gnome-terminal` | ไม่ใช้ | ขัดข้อกำหนด "เหลือเฉพาะแอปใน App/ + Settings"; TMT ใช้แทน |
| `nautilus` | ไม่ใช้ | เช่นเดียวกัน (ไม่มี file manager ในเครื่อง) |
| `google-noto-sans-thai-fonts`, `-serif-thai` | ไม่ใช้ | ขัด font policy: ไทยใช้ Kanit เท่านั้น |
| `google-noto-sans-cjk-fonts`, `-serif-cjk` | ไม่ใช้ package | TMOS vendor `Noto Sans SC/TC` (Regular+Bold, OFL) เองแล้วใน `runtime/config/gnome/usr/share/fonts/tmos/cjk` |
| `tar` | ใช้ (มีอยู่แล้ว) | ใช้ในสคริปต์ติดตั้ง/แอป |
| `pipewire-pulseaudio` | ใช้ (มีอยู่แล้ว) | เสียงใน session |
| `nodejs` | ใช้ (มีอยู่แล้ว) | TML/TMSSH ใช้ node |
| `npm` | ไม่ใช้ | ไม่มีขั้นตอนติดตั้งที่ต้อง npm (ถ้าต้องการ debug เพิ่มได้) |
| `libayatana-appindicator-gtk3` | ไม่ใช้ | extension มี appindicator/SNI ของตัวเองอยู่แล้ว |
| `gnome-bluetooth` (ถ้าจะเพิ่ม) | ไม่ใช้ | เป็นแค่แอป `bluetooth-sendto` + pin-code DB; Settings ใช้ `gnome-bluetooth-libs` ที่ `gnome-control-center` require อยู่แล้ว + `bluez` |

**ยืนยันแล้ว: ไม่เอา `gnome-terminal` และ `nautilus`** — เครื่องจะมีเฉพาะแอปใน
`App/` + Settings (10 รายการ) ตามข้อกำหนดเดิม

### guard หลังติดตั้ง (แทนการลบ)

- ต้องมี `gdm`, `gnome-shell`, `gnome-control-center`, `gnome-settings-daemon`,
  `fontconfig`
- ตรวจ `/usr/share/applications/*.desktop` ที่ไม่ใช่ `NoDisplay`/`Hidden`
  ต้องมีแค่ `TM*.desktop` + `org.gnome.Settings.desktop` เท่านั้น
  (ถ้ามีอย่างอื่น = fail ทันที)
- คง cleanup เดิม (`gnome-tour`, `malcontent-control`, `gnome-remote-desktop`,
  `vim-minimal`, `glib2-devel`) — `dnf5 remove` ของที่ไม่มีคืน exit 0

เก็บไว้: `gnome-control-center` (Settings), `gdm`, `gnome-shell`,
`gnome-session`, `gnome-settings-daemon`, `topbar-appgrid@local`
และแอป TMOS ทั้ง 9 ตัว

### ผลลัพธ์ที่คาด
App Grid เหลือ 10 รายการ: TMB TMC TMF TMG TML TMS TMSSH TMT TMV + Settings
ตรงกับแอปใน `App/` ของ repo (ติดตั้งจริงที่ `/opt/tmos/apps/`; TMA เป็น build tooling
ไม่ใช่แอปที่ติดตั้ง) — **ยืนยันแล้ว: ลบให้หมด ไม่เก็บ Files/Terminal/Help/Software**
(TMT ใช้เป็น terminal แทน ptyxis)

### ไฟล์ที่แก้
- `runtime/config/install/gnome.sh` — รวม `desktop_packages` + ลิสต์ที่อนุมัติแล้ว
  เป็นคำสั่งเดียว `run_dnf install -y gdm tar zip unzip pipewire-pulseaudio
  pulseaudio-utils nodejs` (ไม่ใช้ comps group; รายการที่ไม่อนุมัติห้ามใส่)
  + remove list เดิม (`gnome-tour`, `malcontent-control`, `gnome-remote-desktop`,
  `vim-minimal`, `glib2-devel`)
  + guard: ต้องมี `gdm`, `gnome-shell`, `gnome-control-center`,
  `gnome-settings-daemon`, `fontconfig`
  + guard desktop entries: อนุญาตเฉพาะ `TM*.desktop` และ `org.gnome.Settings.desktop`
- `build/verify-usb.sh` — เปลี่ยน grep จาก `group install gnome-desktop`
  เป็น `install -y gdm` + รายการ infra
- `tests/test-installed-app-allowlist.cjs` (ใหม่) — ตรวจว่าไม่มี
  `group-install`/`group_package_types`, มี `gdm` + infra ครบ,
  และ guard desktop-entry allowlist

---

## 2) Shell extension ไม่ทำงาน

### หลักฐาน (journal ของเครื่องจริง)
```
Nov 18 06:34:24 test gnome-shell[3326]: Extension topbar-appgrid@local:
SyntaxError: The requested module 'resource:///org/gnome/shell/misc/config.js'
doesn't provide an export named: 'default'
@ file:///usr/share/gnome-shell/extensions/topbar-appgrid@local/gnome-compat.js:1:8
```

### สาเหตุ
`gnome-compat.js` บรรทัด 1 ใช้ default import แต่ GNOME 51 เปลี่ยน
`misc/config.js` เป็น named export อย่างเดียว (ตรวจจาก gresource ของ
`libshell-51.so` แล้ว: `export const PACKAGE_VERSION = '51.1';` ไม่มี default)
ทำให้ extension โหลดไม่ขึ้นทั้งตัว → topbar/overview UI ทั้งชุดไม่ทำงาน

### แนวทางแก้
```diff
-import Config from 'resource:///org/gnome/shell/misc/config.js';
+import * as Config from 'resource:///org/gnome/shell/misc/config.js';
```
(`appindicator/util.js` ใช้ `import * as Config` อยู่แล้ว จึงไม่ต้องแก้)

### ตรวจสัญญา GNOME 51 เพิ่มเติมแล้ว (ผ่านหมด)
ตรวจจาก gresource ของ target: `_stateAdjustment`, `_searchEntryBin`,
`_workspacesDisplay`, `_thumbnailsBox`, `_searchController`,
`_updateThumbnailsBox`, `_addBackgroundMenu`, `_updateVisibility`,
`WorkspaceBackground`, `_updateBorderRadius`, `_updateRoundedClipBounds`,
unlockDialog `_createBackground` — มีครบ จึงคาดว่าหลังแก้ import แล้วไม่มี blocker อื่น

### ไฟล์ที่แก้
- `Extension/topbar-appgrid@local/gnome-compat.js`
- `tests/test-offline-fedora-gnome-compat.cjs` — เพิ่มassert ว่าใช้ `import * as Config`
  และไม่มี `import Config from`

---

## 3) Plymouth: จอดำช่วง handoff จาก UEFI

### ข้อมูลที่วัดได้ (boot จริงบน AMD RX 6600)
| เหตุการณ์ | monotonic (journal) |
|---|---|
| simpledrm ลงทะเบียน fb0 | 4.237s |
| `plymouth-start.service` | 4.834s |
| amdgpu เริ่ม KMS (ยึด framebuffer) | 7.163s |
| switch-root เข้า installed system | 10.44s |
| `plymouth-quit-wait` จบ (ปล่อยให้ GDM วาด) | 06:34:03 |

- ไม่มี plymouth crash / theme error ใน journal (`script.so` ที่ติดตั้งตรงกับ
  patched `58c712e1…` แล้ว)
- theme `tmos` = พื้นดำ + `watermark.png` 112×112 px เท่านั้น
- `initramfs-7.3.4-300.fc45.x86_64.img` = **96,941,555 bytes (92 MiB)**
  เพราะตอนวัดผล (2026-11-18) `tt-install-target` เรียก dracut ด้วย
  `--force --no-hostonly`; ตั้งแต่ 2026-11-19 เปลี่ยนเป็น `--hostonly`
  ให้ตรงกับ initramfs ที่ kernel update สร้าง
- GRUB: `GRUB_TIMEOUT=0`, `GRUB_TIMEOUT_STYLE=hidden`,
  `GRUB_TERMINAL_OUTPUT=gfxterm`, `GRUB_GFXPAYLOAD_LINUX=keep`
- dmesg: `simpledrm … on minor 0` (card0) และ `amdgpu … on minor 1` (card1)
  ตรงกับ pattern Ubuntu bug 2142087 แต่ mutter เลือก card1 สำเร็จ
  (`Boot VGA GPU /dev/dri/card1 selected as primary`) ไม่มี GDM crash
  → GRUB ตั้ง graphics mode แล้วเคลียร์จอเป็นดำก่อนโหลด kernel

### สรุปสาเหตุที่เป็นไปได้ (เรียงตามน้ำหนัก)
1. ช่วง firmware logo → GRUB → kernel → plymouth paint: GRUB เคลียร์จอ และ
   initramfs 92 MiB ทำให้กว่าจะถึง `plymouth-start` ใช้เวลาหลายวินาที
2. ตอน amdgpu ยึด framebuffer จาก simpledrm (~7.16s) มี mode switch
   ทำให้ภาพ splash หายชั่วขณะก่อน plymouth กลับมาวาดใหม่
3. ตัว theme เองเป็นพื้นดำสนิท + โลโก้เล็ก ถ้า splash ขึ้นก็ยังดูเหมือน "จอดำ"

### แนวทางแก้ (สรุปจากการศึกษา Fedora/Ubuntu/Mint — รายละเอียดข้อ 7)

**แก้หลัก: เพิ่ม `vt.handoff=7` ใน kernel cmdline**
- Ubuntu/Mint ใช้คู่กับ `gfxpayload=keep` เพื่อให้ kernel ไม่ reset/เคลียร์ VT
  ภาพจาก firmware/GRUB จึงอยู่ต่อจน plymouth วาดทับ
- TMOS มี `GRUB_GFXPAYLOAD_LINUX=keep` อยู่แล้ว แต่ขาด `vt.handoff=7`
  → เติมใน `GRUB_CMDLINE_LINUX` ต่อจาก `rhgb quiet`
- ไม่แตะ simpledrm (คงค่าเริ่มต้นของ plymouth ตาม Fedora/Arch)

**เสริม (ถ้ายังมีช่องว่าง):** ใส่ `GRUB_BACKGROUND` เป็นภาพ TMOS ชุดเดียวกับ
plymouth เพื่อไม่ให้ช่วง GRUB เป็นดำ

**แยกเป็นงานต่างหาก (ไม่ใช่ตัวแก้จอดำ):** ลด initramfs 92 MiB
(`--hostonly-mode sloppy` + `--omit-drivers` ของ GPU ที่ไม่ใช้) เพื่อลดเวลาโหลด;
2026-11-19 เปลี่ยน `tt-install-target` เป็น `--hostonly` แล้ว

**ไม่แนะนำในรอบนี้:** เปลี่ยน boot path เป็น EFI stub / systemd-boot
(กระทบ Secure Boot chain และ installer)

**ห้ามทำ:** `initcall_blacklist=simpledrm_platform_driver_init` (workaround ของ
Ubuntu bug 2142087) เพราะจะเสีย splash ทั้งช่วงที่ amdgpu ยังไม่โหลด

### แผนตรวจวัดผล (ทำก่อน/หลังแก้)
- บูตดิสก์ติดตั้งใน QEMU แบบ overlay + `-display none`
  + `-monitor unix:…` แล้ว `screendump` ทุก 250 ms ~45 s
- วิเคราะห์ PPM: เวลาจากเฟรมแรกที่ไม่ดำ → เฟรม splash, จำนวนช่วงดำ, ความยาวช่วงดำ
- รอบแรกที่ลอง: QEMU ค้างที่ OVMF (`BdsDxe: starting Boot0002 "UEFI Misc Device"`
  แล้วเงียบ) ต้องใช้ OVMF_VARS สด + `-boot order=c` ก่อนวัดจริง
- ยืนยันสุดท้ายบนเครื่องจริงอีกครั้ง (QEMU ไม่มี amdgpu จึงไม่เห็น mode switch จริง)

### ไฟล์ที่แก้
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target` (dracut args + GRUB)
- `runtime/config/install/gnome.sh` (ถ้า GRUB background ต้องติดตั้งภาพ)
- `build/verify-usb.sh` (ตรวจ splash asset และ args ใหม่)

---

## 4) ผลตรวจ log ใน /var ตอนเปิดเครื่องครั้งแรก

`tmos-first-boot-test.service` (enabled) รันจบปกติ:

```
SUMMARY PASS=19 FAIL=0 WARN=2 SKIP=2
RESULT=complete
LOG=/var/test/log/tmos-first-boot-20261117T233359Z.log
```

- PASS: identity, profile/GPU, RPM DB integrity, ext4 root, ESP, default target,
  TMOS graphics RPMs, GPU media RPMs, NetworkManager, firewalld, branding,
  tms-kms-broker, no failed units, block devices, network state, 9 launchers,
  GPU/render node, Rusticl OpenCL
- SKIP: GNOME shell/PipeWire/lock screen (ต้องมี session), server SSH checks
- WARN 1 — **SELinux check แตกเพราะ bug ในสคริปต์เอง**
  ```
  bash: -c: line 1: syntax error in conditional expression: unexpected token `]'
  [[ $(getenforce 2>/dev/null) == Enforcing ]
  ```
  บรรทัดนี้ขาด `]]` → WARN ทุกเครื่อง (ของจริง SELinux เป็น enforcing=1
  ตาม audit log และ `/etc/selinux/config`)
- WARN 2 — **VA-API H.264 encode smoke ล้ม (exit=234)**
  ```
  [VAAPI] No VA display found for device /dev/dri/renderD128.
  Device creation failed: -22.
  ```
  ตรวจแล้ว: `radeonsi_drv_video.so` มี, symlink ไป `libgallium-26.3.0.so`,
  `libva.so.2`, `libLLVM.so.23.1`, `libdrm_amdgpu.so.1`, `libSPIRV-Tools.so`
  ครบ; OpenCL (Rusticl) ผ่าน → ยังสรุปสาเหตุไม่ได้ ต้อง repro บนเครื่องจริง
- `/var/log/tmos-installer.log` และ `tmos-gnome-install.log` ไม่มี error
  ที่ทำให้ติดตั้งล้ม (มีแต่ SELinux relabel ตามปกติ)
- `var/log/boot.log` ไม่มี failed unit

### สิ่งที่จะทำเพิ่ม (แยกจาก 3 ข้อหลัก)
- แก้ `check_optional 'SELinux enforcing' …` ให้เป็น `[[ … == Enforcing ]]`
- เพิ่ม diagnostic ใน VA-API smoke: `LIBVA_MESSAGING_LEVEL=2`,
  `LIBVA_DRIVER_NAME=radeonsi`, และถ้ามี `vainfo` ให้พิมพ์รุ่น driver
- `tests/test-first-boot-diagnostics.cjs` เพิ่ม assert ว่าเครื่องหมาย `]]` ครบ

---

## 5) ลำดับงานและเกณฑ์ผ่าน

### เฟส 1 — แก้โค้ด + เทสต์ (ยังไม่ build)
1. แก้ 7 ไฟล์หลักของ image: `gnome.sh` (gdm + infra, ไม่ใช้ comps group),
   `installer/src/main.c` (คำถาม Bluetooth + `--bluetooth=`),
   `gnome-compat.js` (import), `tmos-first-boot-test` (`]]`),
   `tt-install-target` (`vt.handoff=7` + Bluetooth option/label/args),
   `build/prune-firmware.sh` (bluetooth policy) และ `verify-usb.sh`
2. แก้ TMF (ข้อ 10): `App/TMF/src/files/list.js`, `App/TMF/src/core/errors.js`
3. แก้ TMC (ข้อ 9): `App/TMC/run-tmc.sh`,
   `App/TMB/scripts/managed_app_lifecycle.sh`, TMA C++
4. Server profile (ข้อ 11): pack `Server App/TMSystem` + `Server App/TMGit`,
   เพิ่มคำถาม TMGit ใน `installer/src/main.c`, ติดตั้ง/seed startup ใน
   `tt-install-target`, unit `tmsystem.service`
5. เพิ่ม/แก้เทสต์: app allowlist, extension import, first-boot `]]`,
   prune-firmware Bluetooth fixture, installer option test, TMF symlink/permission,
   TMSystem startup schema
6. `node --test tests/*.cjs`, `node --test App/TMF/tests/**/*.test.js`,
   `node --test "Server App/TMSystem/test"` ต้องผ่าน
   (ยกเว้น flake เดิม `test-cli-renderer` repeated Ctrl+C ที่ผ่านเมื่อรันเดี่ยว)
7. `bash -n` ทุกสคริปต์ที่แก้ + `build/preflight-tests.sh`

### เฟส 2 — build
7. rebuild TMA shell + TMC (สำหรับข้อ 9) — ใช้เวลานาน (Chromium)
8. build image ใหม่ผ่าน gnome-terminal ตามปกติ (`./build.sh … --non-interactive`)

### เฟส 3 — ตรวจรับ
9. ตรวจ image: `gnome-compat.js` ใหม่, ไม่มีแพ็กเกจแอป Fedora,
   มี `vt.handoff=7` ใน grub config, มี `--bluetooth=` ใน installer
10. ติดตั้งทดสอบ (QEMU + เครื่องจริง) แล้วตรวจ:
   - App Grid เหลือ 10 รายการ
   - journal ไม่มี "Extension topbar-appgrid" error, top bar/overview ทำงาน
   - กด `Super+C` ซ้ำ 3 ครั้ง → TMC ขึ้นหน้าสุดทุกครั้ง
   - TMF: เปิด symlink (ไฟล์/โฟลเดอร์) ได้, ไฟล์ไม่มีสิทธิขึ้น 403 + ข้อความ
   - first boot: `WARN` เหลือเฉพาะที่ตั้งใจ, SELinux = PASS
   - วัดช่วงจอดำซ้ำ (ก่อน/หลัง) และแนบตัวเลข

## 6) ความเสี่ยง / ทางถอย

- จะไม่มี file manager (`nautilus`) และ terminal (`ptyxis`) ในเครื่อง
  (TMT ใช้แทน terminal ได้) — **ยืนยันแล้วว่าให้ถอด**
- `dnf install gdm` ไม่ดึง `gnome-backgrounds`/`localsearch`/thumbnailers
  → Appearance จะเห็นเฉพาะภาพ TMOS, ไม่มี thumbnail ใน file dialog
  (ถ้าต้องการเพิ่มได้โดยไม่เพิ่มแอป)
- ถ้า GNOME ขาด infra ตัวใด จะเห็นตอนติดตั้งจริง → เติมใน `desktop_infra_packages`
  แล้ว build ซ้ำ
- งาน dracut/hostonly แยกออกจากรอบนี้ (ไม่เกี่ยวกับจอดำ)
- ทุกไฟล์แก้แบบ focused diff; ถอยกลับได้ด้วยการ revert ไฟล์เดียวต่อข้อ

---

## 7) ผลการศึกษา: Fedora / Ubuntu / Linux Mint / docs

### 7.1 การคุมชุดแอปที่ติดตั้ง

| distro | กลไก | ผล |
|---|---|---|
| Fedora | comps group `gnome-desktop` (mandatory + default) | ติดตั้งแอปทั้งชุดตาม default — ต้นเหตุของ TMOS |
| Ubuntu | metapackage `ubuntu-desktop-minimal` (Depends = shell, gdm3, gnome-control-center, gnome-settings-daemon, nautilus, session ฯลฯ; แอปอย่าง calculator/clocks/logs/system-monitor/text-editor/terminal เป็น Recommends) | คุมชุดแอปได้แม่น; `ubuntu-desktop` (full) เพิ่มแอปทีหลัง |
| Linux Mint | metapackage `mint-meta-*` แบบเดียวกับ Ubuntu | คุมชุดแอปด้วย meta package ไม่ใช่ group |
| Arch | ไม่มี group; ผู้ใช้เลือก package เอง | — |

ข้อสรุป: distro ที่คุมชุดแอปแน่นอนใช้ **explicit allowlist** (Depends) ไม่ใช่
"group install แล้ว prune" — TMOS เลือกวิธีเดียวกันคือไม่ใช้ comps group เลย
ติดตั้ง `gdm` ตรง ๆ (ซึ่งลาก `gnome-shell` → `gnome-control-center` ผ่าน
`Requires`) แล้วเติม infra ไม่กี่ตัว จึงได้เฉพาะสิ่งที่จำเป็นจริง
(ระยะยาวอาจทำ meta package ของ TMOS แบบ `ubuntu-desktop-minimal`)

อ้างอิง: `packages.ubuntu.com/noble/ubuntu-desktop-minimal`

### 7.2 Plymouth / flicker-free boot

| distro/docs | กลไก |
|---|---|
| Fedora | `rhgb quiet` + plymouth + BGRT; `GRUB_TIMEOUT_STYLE=hidden`, `GRUB_TIMEOUT=0`, `gfxterm` (เหมือน TMOS); plymouth ใช้ simpledrm เป็นค่าเริ่มต้นบน UEFI |
| Ubuntu | `quiet splash` + flicker-free: TIMEOUT=0 + hidden + `gfxpayload=keep` + **`vt.handoff=7`** (ยืนยันจาก `debian/rules`: `DEFAULT_CMDLINE := quiet splash`, `FLICKER_FREE_BOOT := yes`, `--enable-quiet-boot --enable-quick-boot --enable-gfxpayload-dynamic`) |
| Linux Mint | ฐาน Ubuntu ใช้ GRUB/plymouth ชุดเดียวกัน ต่างที่ theme/โลโก้ |
| Arch wiki (Plymouth) | plymouth ใช้ SimpleDRM บน UEFI โดยปริยาย "เพื่อให้ splash ขึ้นเร็วบนเครื่องที่โหลด GPU driver ช้า (เช่น AMD) และลบ flicker ระหว่าง logo เมนบอร์ดกับ Plymouth"; ปิดด้วย `plymouth.use-simpledrm=0` |
| Fedora Discussion 186090 | อาการเดียวกันเป๊ะ: `UEFI → OEM logo → ดำ ~2s → Plymouth` บน Fedora 43 (Intel) — ยังไม่มีคำตอบในกระทู้ |
| Ubuntu bug 2142087 | simpledrm ไม่คืน card0 → amdgpu ได้ card1 → GDM init ผิด device แล้ว crash/restart = ดำ 5–10s; workaround `initcall_blacklist=simpledrm_platform_driver_init` (เสีย splash) |

ความหมายของ `vt.handoff=7` (AskUbuntu 32999): `gfxpayload=keep` บอก GRUB อย่า
สลับ video mode กลับเป็นค่า firmware ก่อนบูต kernel และ `vt.handoff=7` บอก kernel
ให้ไม่ reset/เคลียร์ VT ปัจจุบัน — สองตัวนี้คือชุดเดียวกัน

### 7.3 ข้อสรุปต่อ TMOS

1. TMOS ทำถูกแล้วที่ใช้ simpledrm (ไม่ตั้ง `plymouth.use-simpledrm`)
   และตั้ง `GRUB_GFXPAYLOAD_LINUX=keep`
2. TMOS **ขาด `vt.handoff=7`** → kernel เคลียร์ VT ทำให้เกิดช่วงดำ
   ก่อน plymouth วาด (ตรงกับอาการที่ผู้ใช้เห็น)
3. เครื่องจริงของ TMOS เป็นแบบ simpledrm minor 0 / amdgpu minor 1
   (pattern เดียวกับ Ubuntu bug) แต่ยังไม่มี GDM crash เพราะ mutter เลือก card1 ได้
   → ไม่ต้อง blacklist simpledrm
4. initramfs 92 MiB ทำให้ถึง plymouth ช้า → เป็นงานเพิ่มความเร็วแยก
   ไม่ใช้เป็นตัวแก้จอดำ

### 7.4 สิ่งที่จะทดลองและวัดผล

- เพิ่ม `vt.handoff=7` แล้ววัดช่วงดำด้วย QEMU screendump (ก่อน/หลัง)
- ตรวจ `dmesg | grep -E "Initialized (simpledrm|amdgpu)"` ว่าลำดับ minor
  ไม่เปลี่ยน และ `gnome-shell` ยังเลือก card1
- ถ้ายังมีช่วงดำ: เพิ่ม `GRUB_BACKGROUND` แล้ววัดซ้ำ
- ยืนยันบนเครื่องจริง (QEMU ไม่มี amdgpu จึงไม่เห็น mode switch จริง)

---

## 8) Bluetooth: Intel only

### ข้อกำหนด
รองรับ Bluetooth เฉพาะชิป Intel — ไม่รองรับ Broadcom, Realtek, Qualcomm,
MediaTek, Marvell

### สภาพปัจจุบัน (ตรวจจากเครื่องจริง)
- `bluez`, `bluez-libs`, `bluez-obexd` ติดตั้งอยู่แล้ว
- **ไม่มี `intel/ibt-*.sfi` เลย** → Intel Bluetooth ใช้ไม่ได้
- สาเหตุ: Fedora 45 แยก Intel Bluetooth firmware ไว้อีก package
  ชื่อ `iwlbluetooth-firmware` (ยืนยันจาก repo F45: มี 122 ไฟล์ `intel/ibt-*`)
  แต่ installer ไม่ได้ติดตั้ง package นี้
- `build/prune-firmware.sh` เก็บ dir `intel/` ทั้งก้อน แต่ไม่ตรวจว่ามี ibt
- เมื่อ Wi-Fi = off ตัว prune ลบ `brcm/`, `rtl_bt/`, `qca/`, `mediatek/` ไปแล้ว
  แต่ถ้า Wi-Fi = on จะยังคง Bluetooth firmware ของค่ายอื่นไว้

### แผนแก้
1. **Installer UI** (`installer/src/main.c`): ในบล็อก Intel + GNOME (ต่อจากคำถาม
   Wi-Fi) เพิ่มคำถาม
   `Enable Bluetooth support? [Y/n]` → เก็บค่าเป็น `--bluetooth=on|off`
   (ค่าเริ่มต้น `on` เพื่อให้ "เหมือนเดิม" ที่ Bluetooth ติดมาด้วย, กด `n` เพื่อไม่ลง)
   และ `setenv("TT_INSTALL_BLUETOOTH", ...)`
2. `tt-install-target`: รับ `--bluetooth=on|off`; ถ้า `on` เพิ่ม
   `iwlbluetooth-firmware` ในลิสต์ติดตั้ง; เปลี่ยน label เป็น
   `Keeping firmware for <gpu> graphics, wired LAN and Bluetooth (Intel)`;
   ส่ง policy ให้ prune-firmware และตรวจ `intel/ibt-*.sfi*` มีจริง (fail ถ้าไม่มี)
3. `build/prune-firmware.sh` เพิ่ม argument ที่ 4 `bluetooth_policy`
   - `intel` (ค่าเริ่มต้น): เก็บเฉพาะ `intel/ibt-*`, ลบค่ายอื่น
   - `off`: ลบ Bluetooth firmware ทั้งหมด
   ลบเฉพาะที่ระบุ:
   - `rtl_bt/` (Realtek BT — Wi-Fi อยู่ที่ `rtw88/`, `rtw89/`, `rtl_nic/`)
   - `qca/` (Qualcomm BT; Wi-Fi ath10k อยู่ที่ `ath10k/`)
   - `brcm/*.hcd` (เก็บ `brcm/brcmfmac*` ที่เป็น Wi-Fi)
   - `mediatek/**` เฉพาะชื่อที่มี `BT_RAM_CODE` หรือ `_bt`
   - `mrvl/*uart*`, `mrvl/btmrvl*` (เก็บ `mrvl/pcie*.bin` ที่เป็น Wi-Fi)
4. `tests/test-prune-firmware.sh`: เพิ่ม fixture `rtl_bt`, `qca`,
   `brcm/BCM*.hcd`, `mediatek/mt79xx/BT_RAM_CODE_*.bin`, `mrvl/helper_uart_*.bin`,
   `intel/ibt-0040-0041.sfi` → policy `intel` ต้องเหลือเฉพาะ `intel/ibt-*`;
   policy `off` ต้องไม่เหลือ BT เลย
5. `build/verify-usb.sh`: ตรวจว่ามี `iwlbluetooth-firmware` ใน snapshot
   และ initramfs/rootfs ของ installed system มี `intel/ibt-*`

### ค่าเริ่มต้น
- Intel + GNOME: `Enable Bluetooth support? [Y/n]` (ค่าเริ่มต้น on)
- ถ้าเลือก `n`: ไม่ติดตั้ง `iwlbluetooth-firmware` และ prune Bluetooth firmware
  ทั้งหมด (ไม่เหลือค่ายใดเลย)

### หมายเหตุ
- ถ้าอนาคตต้องการ Bluetooth ค่ายอื่น ให้เปลี่ยน policy เป็น `both`
  (เพิ่มค่าใน prune-firmware.sh + label)
- `gnome-bluetooth` ยังติดตั้งตามปกติ (เป็น UI ไม่ผูกกับค่ายชิป)

---

## 9) TMC: กด Super+C แล้วหน้าต่างถูกทับ

### อาการ
กด `Super+C` ขณะ TMC เปิดอยู่แล้ว — หน้าต่างไม่ขึ้นมาหน้าสุด (ถูกหน้าต่างอื่นบัง)
หรือไม่มีอะไรเกิดขึ้น

### สาเหตุ (ยืนยันจากโค้ด)
1. `App/TMB/scripts/managed_app_lifecycle.sh` — `tmos_managed_begin()` ถือ
   `$XDG_RUNTIME_DIR/TMC.launch.lock`; ถ้ามี instance เดิมอยู่ จะ `exit 0`
   ทันที ("A second launch is a successful no-op")
2. `App/TMB/scripts/enable_single_instance.cjs` ตัด activation transport ออก
   โดยเจตนา ความเห็นในไฟล์ระบุว่า
   "A duplicate launch exits successfully without contacting or focusing it."
3. TMC shell (`tmc`) เป็น Chromium Views (TMA shell) ไม่มี GApplication/
   D-Bus name ที่จะ activate ได้เอง จึงไม่มีทางยกหน้าต่างจากภายนอก

### แผนแก้ (เฉพาะ TMC ก่อน)
1. เพิ่ม activation socket ใน TMA shell
   - ไฟล์ใหม่ `App/TMB/tma/app/tma_single_instance.{h,cc}`
     (หรือกู้บางส่วนจากของเดิม) — หลังได้ lock สำเร็จ ให้ `listen()` บน
     `$XDG_RUNTIME_DIR/<TMA_APP_ID>.activate.sock` (0600)
   - รับข้อความ `raise\n` → เรียก callback ที่ลงทะเบียนไว้
2. `App/TMB/tma/browser/tma_browser_main_parts.cc` (จุดสร้าง window):
   ลงทะเบียน callback → `widget->Restore()` ถ้า minimized แล้ว `widget->Activate()`
   (และ `widget->Show()` ถ้าจำเป็น) — ต้องเรียกบน UI thread
3. `App/TMB/tma/app/tma_main.cc`: รับ argument `--activate`
   - ก่อน logic lock: connect ไปที่ socket, ส่ง `raise\n`, exit 0
   - ถ้า connect ไม่ได้ → ตกลงไปเส้นทางเดิม (สร้าง instance ใหม่)
4. `App/TMB/scripts/managed_app_lifecycle.sh`: เพิ่มโหมด
   `tmos_managed_begin --on-running=activate` → ถ้าพบ instance เดิมให้
   **ไม่** `exit 0` แต่คืนสถานะพิเศษให้สคริปต์เรียก `$APP --activate`
   (ค่าเริ่มต้นคงพฤติกรรมเดิม lock-only เพื่อไม่กระทบ TML/TMV/TMS/TMG)
5. `App/TMC/run-tmc.sh`: ใช้โหมดใหม่ แล้วรัน
   `"$APP" --activate 9>&-` เมื่อมี instance เดิม (ไม่ต้อง start server ซ้ำ)

### เทสต์ / เกณฑ์ผ่าน
- unit: เปิด socket listener จำลอง, ส่ง `raise` แล้วต้องได้ callback 1 ครั้ง;
  ส่งซ้ำ 3 ครั้งต้องได้ 3 ครั้ง และไม่มี crash
- manual บน Wayland: เปิดหน้าต่างอื่นทับ TMC → กด `Super+C` ซ้ำ 3 ครั้ง →
  TMC ต้องขึ้นมาหน้าสุดและมี focus ทุกครั้ง
- กด `Super+C` ตอน TMC ยังไม่เปิด → ต้องเปิดใหม่ปกติ (ไม่มี regression)

### ความเสี่ยง
- ต้อง rebuild TMA shell (Chromium) → TMC ต้อง build ใหม่ (ใช้เวลา)
- ถ้า Wayland compositor ปฏิเสธ activation (focus-stealing) จะได้แค่
  `widget->Activate()` ซึ่งปกติเพียงพอเมื่อมาจากคีย์ลัดของผู้ใช้เอง

---

## 10) TMF: เปิด symlink ไม่ได้ + ไฟล์ไม่มีสิทธิขึ้น Internal server error

### 10.1 เปิด symlink ไม่ได้

**สาเหตุ:** `App/TMF/src/files/list.js`
- `statEntry()` ใช้ `fsp.lstat()` แล้วเอา `stat.isDirectory()` / `stat.size`
  ตรง ๆ → symlink ไปโฟลเดอร์ถูกมองเป็นไฟล์ (`kind: 'other'`, `isDir: false`)
  และขนาดเป็นความยาวของลิงก์ ไม่ใช่ขนาดไฟล์จริง → viewer เปิดไม่ได้/ข้อมูลผิด
- `listDirectory()` ตัดสินโฟลเดอร์จาก `dirent.isDirectory()` ซึ่งเป็น `false`
  สำหรับ symlink → เข้าโฟลเดอร์ที่เป็น symlink ไม่ได้

**แผนแก้:**
- `statEntry()`: ถ้า `lstat.isSymbolicLink()` ให้ `fsp.stat()` (follow) เอา
  metadata ของ target มาใช้ตัดสิน `isDir`/`kind`/`size`; เก็บ `isSymlink: true`
  และเพิ่ม `linkTarget` (realpath)
  - broken symlink → คงข้อมูล lstat, `kind: 'other'`, `broken: true`
- `listDirectory()`: symlink ให้ stat target เพื่อตัดสิน `isDir`
  (ยังไม่ traverse ตอน search เหมือนเดิม) และจัดเรียงเข้ากลุ่มโฟลเดอร์
- คงข้อจำกัดด้านความปลอดภัยเดิม: `/api/fs/run` และ `/api/fs/text/save`
  ยังปฏิเสธ symlink (ไม่รัน/ไม่เขียนทับผ่านลิงก์)

### 10.2 ไฟล์ไม่มีสิทธิ → ขึ้น Internal server error

**สาเหตุ:** `App/TMF/src/core/errors.js` — `toAppError()` แปลง error ที่ไม่ใช่
`AppError` ทุกตัวเป็น `AppError('Internal server error', 500, expose:false)`
และ `server.js` ส่งข้อความกลางออกไป ทำให้ `EACCES` กลายเป็น 500

**แผนแก้:** map error ของ fs ตาม `err.code` (ใช้ `err.path` ในข้อความ):
| code | ผลลัพธ์ |
|---|---|
| `EACCES`, `EPERM` | 403 `Permission denied: <path>` |
| `ENOENT` | 404 `Not found: <path>` |
| `ELOOP` | 400 `Too many levels of symbolic links: <path>` |
| `EISDIR`, `ENOTDIR` | 400 ข้อความตามชนิด |
| `EROFS` | 403 `Read-only file system` |
| `ENOSPC`, `EDQUOT` | 507 `No space left on device` |
| อื่น ๆ | คง 500 `Internal server error` |

- ตัด home directory เป็น `~` ในข้อความก่อนส่ง
- UI ไม่ต้องแก้: `web/js/viewer.js` แสดง `data.error.message` อยู่แล้ว

### เทสต์ / เกณฑ์ผ่าน (`App/TMF/tests/`)
- `files/list.test.js`: symlink → ไฟล์ (kind/size ถูก), symlink → โฟลเดอร์
  (`isDir: true`, เข้าได้), broken symlink (`broken: true` ไม่ throw)
- `files/text.test.js`: อ่านไฟล์ผ่าน symlink ได้
- `server/server.test.js`: ไฟล์ `chmod 000` → 403 + ข้อความ `Permission denied`
  (ไม่ใช่ 500); path ไม่มีจริง → 404; symlink วน → 400
- รัน `node --test App/TMF/tests/**/*.test.js` ต้องผ่านทั้งหมด

---

## 11) Server profile: TMSystem (บังคับ) + TMGit (เลือก) + autostart

### ข้อกำหนดจากผู้ใช้
1. server profile: **ติดตั้ง TMSystem ทุกครั้ง ไม่ต้องถาม**
2. server profile: **ถามว่าจะติดตั้ง TMGit หรือไม่**
3. TMSystem **เปิดเองตอนบูต**
4. TMGit **ไม่แตะระบบ** (ไม่สร้าง systemd unit) — ถ้าเลือกติดตั้ง ให้เพิ่ม
   startup ภายใน TMSystem แทน

### สภาพปัจจุบัน
- `Server App/TMSystem` (v1.3.0, node ล้วน + tmux) และ `Server App/TMGit`
  (v1.0.0, node + git CLI) เป็นโปรเจกต์แยก ยังไม่ถูก pack/ติดตั้งโดย TMOS
- TMSystem เก็บ startup ที่ `$DATA_DIR/startup.json`
  schema: `{"version":1,"entries":[{id,name,cwd,command,enabled,createdAt}]}`
  (id = hex 8 ตัว, mode 0600) และรันตอนบูตแบบ idempotent ใน tmux session
  `tm-st-<id>` เฉพาะ entry ที่ `enabled: true`
- `deploy/tmsystem.service` เป็นตัวอย่าง (User=timeandtime, path
  `/home/timeandtime/TMSystem`) → ต้องปรับให้เป็นของผู้ใช้ที่ติดตั้งจริง
- server profile ปัจจุบันลงแค่ `openssh-server`; ยังไม่มี `nodejs`/`tmux`

### แผน
1. **Packaging**
   - เพิ่ม `Server App/TMSystem` และ `Server App/TMGit` เข้า pipeline pack
     (`tar.gz` + `sha256`) แล้วคัดลอกเข้า `repo/apps`
   - ติดตั้งที่ `/opt/tmos/apps/tmsystem` และ `/opt/tmos/apps/tmgit`
   - data ที่ `/var/lib/tmos/tmsystem` และ `/var/lib/tmos/tmgit` (0700, owner=user)
2. **Installer (server profile)**
   - `installer/src/main.c`: บล็อก server เพิ่มคำถาม `Install TMGit? [y/N]`
     → `--tmgit=on|off`
   - `tt-install-target`: ติดตั้ง TMSystem **เสมอ**; TMGit เฉพาะเมื่อ `--tmgit=on`
   - เพิ่ม `nodejs` และ `tmux` ในลิสต์แพ็กเกจของ server profile
     (อนุมัติแล้ว 2026-11-18 ตาม `docs/package-policy.md`)
3. **systemd (TMSystem เท่านั้น)**
   - unit `tmsystem.service`: `Type=simple`, `Restart=on-failure`,
     `RestartSec=3`, `KillMode=process`
   - `User=<user ที่สร้างตอนติดตั้ง>`,
     `WorkingDirectory=/opt/tmos/apps/tmsystem`,
     `Environment=PORT=8005 HOST=127.0.0.1 FILES_ROOT=/ DATA_DIR=/var/lib/tmos/tmsystem`,
     `ExecStart=/usr/bin/node server/index.js`
   - `systemctl --root enable tmsystem.service` → เปิดเองตอนบูต
4. **TMGit (เมื่อเลือกติดตั้ง) — ไม่สร้าง unit**
   - seed `/var/lib/tmos/tmsystem/startup.json`:
     ```json
     {
       "version": 1,
       "entries": [
         {
           "id": "<8 hex>",
           "name": "TMGit",
           "cwd": "/opt/tmos/apps/tmgit",
           "command": "node server/index.js",
           "enabled": true,
           "createdAt": "<ISO-8601>"
         }
       ]
     }
     ```
   - TMSystem จะสตาร์ท TMGit ใน tmux session `tm-st-<id>` ตอนบูต
   - ไม่แตะ `/etc/systemd/system` ของ TMGit
5. **ทางเลือก**: ถ้า user ปิด entry ใน TMSystem, TMGit จะไม่ถูกสตาร์ท
   (พฤติกรรมตามต้องการ: TMSystem เป็นผู้คุม)

### เทสต์ / เกณฑ์ผ่าน
- `node --test` ใน `Server App/TMSystem/test` และ `Server App/TMGit/test` ผ่าน
- schema test: เขียน `startup.json` ตามด้านบนแล้ว `StartupManager.readStore()`
  อ่านได้ และ boot run สร้าง tmux session `tm-st-<id>`
- QEMU (server profile + TMGit=on):
  - `systemctl is-enabled tmsystem` = enabled
  - หลังบูต: `tmux -L tmsystem ls` มี session `tm-st-<id>` ของ TMGit
  - `curl 127.0.0.1:8005/` และ `curl 127.0.0.1:8000/` ตอบ 200
- QEMU (server profile + TMGit=off):
  - ไม่มี entry ใน `startup.json` และไม่มี session TMGit
  - TMSystem ยังทำงานปกติ (ไม่มี TMGit ก็ไม่พัง)

### ความเสี่ยง / ข้อควรรู้
- `tmux` เป็น dependency ใหม่ของระบบ (อนุมัติแล้ว 2026-11-18)
- TMSystem ไม่มี authentication → bind `127.0.0.1` เท่านั้น (ค่าเริ่มต้น)
- ถ้า TMSystem ไม่ขึ้น TMGit ก็ไม่ขึ้น (เป็นพฤติกรรมที่ผู้ใช้กำหนด)
- TMSystem/TMGit ต้องใช้ Node ≥ 22 (TMOS มี nodejs 22 อยู่แล้วใน gnome;
  server profile ต้องเพิ่ม)
