# TMOS Desktop (TD) — แผนสร้าง desktop ใหม่ทั้งหมดด้วยภาษา C (v1.1)

วันที่: 2026-12-10
สถานะ: **แผน v1.1 — ล็อกการตัดสินใจครบ + เพิ่มสถาปัตยกรรมแบบโมดูลาร์** พร้อมเริ่ม M0
ขอบเขต: ถอด GNOME เขียน desktop + app stack ใหม่ทั้งหมดด้วย C แบบ minimal ถึงระดับ libc + kernel + Wayland + Vulkan หน้าตาเหมือน GNOME และแยกเป็นโมดูลอัปเดต/ถอดได้อิสระ

> ต้องผ่าน [`docs/package-policy.md`](package-policy.md) ทุกครั้งที่เพิ่ม/ลบแพ็กเกจ แยกผล build ออกจากผลฮาร์ดแวร์จริงเสมอ
>
> **AI/agent เริ่มงาน:** อ่าน [`docs/td/AI-START-HERE.md`](td/AI-START-HERE.md) ก่อน แล้วตามด้วย [`docs/td/README.md`](td/README.md)

---

## 0. การตัดสินใจที่ล็อกแล้ว

| รหัส | หัวข้อ | ข้อสรุป |
|---|---|---|
| D1 | ฐาน compositor | เขียนจาก **libwayland เปล่า ๆ** เอง |
| D2 | C only | **libc + kernel + Wayland + Vulkan** (ไม่มี cairo/pango/freetype/libdrm/libinput/libxkbcommon/glib/GTK) |
| D3 | render | **Vulkan** |
| D4/D5 | GTK / Settings | ถอด GTK/libadwaita/gnome-control-center หมด เขียน Settings ใหม่ (C) |
| D6 | X11 | Wayland-only เข้ม (ไม่มี XWayland/X11) |
| D7 | เปลี่ยนผ่าน | ถอด GNOME ทันที |
| D8 | เป้าหมาย | GNOME parity เต็ม |
| D9 | แบรนด์ | **TMOS Desktop (TD)** → `App/TD`, binary `td-*` |
| D10 | a11y/IME | ไม่ทำ |
| D11 | ฮาร์ดแวร์ | ทุกตัวพร้อมกัน (AMD/Intel/QEMU) |
| D15 | Tray icons/menu | **ไม่เพิ่มแพ็กเกจไอคอนธีม** (ผู้ใช้ไม่อนุมัติ 2026-12-16) — tray tile ใช้ **ไอคอนของแอป** (ตัวอักษรแรกของชื่อแอป) ไม่แปลงเป็น wifi/แบต/ฯลฯ; เมนูคลิกขวาเหลือ **Close อย่างเดียว** (ไม่มี DBusMenu/Activate) |
| D14 | ภาษา UI | **UI อังกฤษเท่านั้น** ไม่มีปุ่มสลับภาษาใน Settings และไม่วาดข้อความไทยบน UI; ภาษาไทยเหลือเฉพาะ **keyboard layout (en/th)** ตามคำสั่งผู้ใช้ 2026-12-16 (แทนที่ N2 เดิม); โมดูล `td-i18n` คงไว้แต่ไม่ถูกเรียกจาก UI |
| D13 | Screenshot | **ไม่ทำในแผน** — ถอด Print/screenshot UI และ gate ออก (ผู้ใช้สั่ง 2026-12-15); shortcut Print ไม่ถูกผูกในแผน |
| D12 | บัญชีผู้ใช้ | **บัญชีเดียว (single account)** — ไม่มี multi-account/switch-user; greeter แสดงบัญชีเดียว และ logout กลับ greeter เพื่อ login บัญชีเดิม (ผู้ใช้สั่ง 2026-12-15) |
| N1 | ระบบ | **minimal** ตัดระบบไม่จำเป็น |
| N2 | ภาษา UI ระบบ | **อังกฤษเท่านั้น** (แก้ 2026-12-16, D14) — ไทยเหลือเฉพาะ keyboard layout |
| N3 | คีย์บอร์ด | **en (US) + th** เท่านั้น |
| N4 | แอป nodejs | ย้ายเป็น C หน้าตาเหมือนเดิม |
| Q1 | D-Bus | **เขียน wire protocol เอง** (ไม่ link libdbus) |
| Q3 | ข้อความ | **เขียน TTF parser + rasterizer + Thai shaper เอง** (ไม่มี FreeType/HarfBuzz) |
| Q4 | ความหมาย N4 | **ทั้ง UI เป็น native C** (ไม่มี HTML/Chromium UI) |
| Q5 | Chromium | **เหลือแค่ TMB** เป็นแอป C++ เดียว (วิเคราะห์ DRM/Widevine: [`td/browser-tmb-vs-own.md`](td/browser-tmb-vs-own.md)) |
| Q6 | Steam / audio | ตัดทั้ง Steam และ PipeWire แล้ว **เขียน ALSA เอง** (ข้อ A1) |
| Q7 | Server App | ย้าย TMSystem/TMGit เป็น C และลบ nodejs ทั้งหมด |
| Q2 | นำภาพขึ้นจอ | **KMS (ioctl) + Vulkan dmabuf + page-flip, dlopen ICD** ไม่ใช้ VK_KHR_display |
| A1 | เสียง | **เขียน ALSA userspace เองบน `/dev/snd`** (ไม่มี PipeWire/PulseAudio) |
| MOD1 | สถาปัตยกรรมโค้ด | **แยก TD เป็นโมดูลอิสระ** build/ติดตั้ง/อัปเดต/ถอดแยกกันได้ (ข้อ 4.5) |
| MOD2 | Notification | **ไม่ทำระบบแจ้งเตือน** — ถอด `td-notifyd` และ UI แจ้งเตือนใน shell |
| UX1 | หน้าตา | **เหมือน GNOME ที่ลง extension `topbar-appgrid@local` ปัจจุบัน** — ธีมแบนเหลี่ยม โทนดำ + accent ส้ม (สเปกละเอียดข้อ 4.6) |
| DRM1 | DRM content | **รองรับ Widevine/EME ผ่าน TMB เท่านั้น** — คง Chromium; ไม่เขียนเบราว์เซอร์เอง ([วิเคราะห์](td/browser-tmb-vs-own.md)) |

---

## 1. เป้าหมาย

สร้าง TD ที่เป็น display server + WM + shell + settings + greeter + app stack ที่ TMOS เขียนเองด้วย C17, พึ่ง ABI ภายนอกน้อยสุด (ข้อ 4.3), หน้าตาเหมือน GNOME, minimal (ไม่มี GNOME/GTK/nodejs/X11/dconf/pipewire/steam), รันแอป TM* ที่ย้ายเป็น C แล้ว, TMS DRM/KMS broker ยังทำงาน และ **แยกเป็นโมดูลที่ build/ติดตั้ง/อัปเดต/ถอดได้อิสระ (ข้อ 4.5)**

**นอกขอบเขต:** a11y (at-spi2), IME/CJK, X11/XWayland, เสียงผ่าน PipeWire/PulseAudio (ใช้ ALSA เขียนเองแทน — A1), **การเขียนเบราว์เซอร์เอง** (DRM content ใช้ TMB — DRM1)

---

## 2. ที่ต้องถอด GNOME (inventory)

| # | รายการ | ตำแหน่ง | แทนด้วย |
|---|---|---|---|
| G1 | `gdm` + ธีม | `gnome-profile.txt`, `gnome.sh`(80,234–300), `tt-install-target`(1124,1815–1928) | `td-greeter` |
| G2 | `gnome-shell`/`mutter` | RPM closure ของ gdm | `td-compositor`+`td-shell` |
| G3 | `gnome-settings-daemon` | RPM closure | `td-settingsd` |
| G4 | `gnome-session*` | RPM closure | `td-session`+`wayland-sessions/td.desktop` |
| G5 | `gnome-control-center` | `gnome.sh`(587–699) | `td-settings` |
| G6 | dconf/GSettings | `/etc/dconf/db/local.d/*` | config store ของ TD |
| G7 | extension | `Extension/` | ลบ |
| G8 | `XDG_CURRENT_DESKTOP=GNOME` | `gnome.sh`(694–698) | `TD` |
| G9 | hacks ของ GNOME | `gnome.sh`(159–231,303–318) | ตัด |
| G10 | first-boot checks | `first-boot-test/...` | เช็ค TD |
| G11 | พฤติกรรม GNOME | `docs/tray-support.md`, `docs/gnome-overlays.md` | นิยามใหม่ |
| G12 | Steam/TMF/TML integration | `gnome.sh`(499–585,734–744) | ตัด Steam, คง TMF/TML |

---

## 3. นโยบาย minimal

**เก็บ:** kernel+modules, dracut, plymouth, GRUB/shim, firmware(GPU/network), systemd(+logind/journald), bash/coreutils/shadow-utils/util-linux, sudo/audit/SELinux/firewalld, dnf5/fedora-release/repos, NetworkManager/iproute/chrony, แอป TD, แอป TM* (C), parted/e2fsprogs/dosfstools/exfatprogs (TMF), Kanit+JetBrains Mono, polkit, FFmpeg ของ TMOS (สำหรับ TMS), **เสียง: ALSA เขียนเองบน `/dev/snd`**

**ตัด:** GNOME ทั้งชุด, GDM, dconf/gsettings, **nodejs**, GTK/libadwaita, X11/xkb-config, a11y/ibus, **PipeWire/PulseAudio (Q6)**, **Steam + 32-bit GL (Q6)**, ภาษาอื่นนอกจาก en/th

**หมายเหตุ:** แพ็กเกจอย่าง NetworkManager/polkit/dnf5 ยังดึง `glib`/`libdbus` ภายในอยู่ — minimal หมายถึง *โค้ดเรา* ไม่พึ่ง lib เหล่านี้ ไม่ใช่ไม่เหลือ lib เลย
**เสียง (A1):** ตัด PipeWire/PulseAudio แล้ว **เขียน ALSA userspace เอง** บน kernel ioctl `/dev/snd` (ยังตรง D2) — ให้ TMS/TMB/แอปใช้ mixer/stream ของ TD

---

## 4. สถาปัตยกรรม

### 4.1 องค์ประกอบ

`td-compositor`(แทน Mutter) · `td-shell`(แทน gnome-shell) · `td-session` · `td-settingsd` · `td-settings` · `td-greeter`(แทน GDM) · `td-portal` · `td-trayd` · `libtd`

### 4.2 ของที่ต้องเขียนเอง (เพราะไม่มี library)

DRM/KMS (ioctl), evdev input, layout en/th (ไม่มี xkb), seat/logind, **text (TTF parser + rasterizer + Thai shaping)**, 2D/widget, **D-Bus wire protocol เอง**, config, clipboard/MPRIS, **ALSA เองบน /dev/snd**

### 4.3 ABI ที่อนุญาต

- libc + syscalls (epoll/signalfd/timerfd/eventfd/memfd/ioctl/netlink/Unix socket)
- `libwayland-client/server` + `wayland-protocols`
- **Vulkan** — **ไม่ใช้ loader** (dlopen ICD เอง: `libvulkan_radeon.so`/`libvulkan_intel.so`/`libvulkan_lvp.so` ผ่าน `vk_icdGetInstanceProcAddr`)
- build: gcc/clang + make
- ห้าม: GTK/Qt/wlroots/libweston/cairo/pango/freetype/harfbuzz/libinput/libxkbcommon/libdrm/libgbm/libseat/glib/libdbus/pipewire

### 4.4 การนำภาพขึ้นจอ (display/scanout) — ยืนยันแล้ว (Q2)

เดิมผู้ใช้เลือก "VK_KHR_display อย่างเดียว + จัดการ DRM เอง + คุย ICD ตรง" — จึงต้องอธิบายข้อจำกัดก่อนสรุปแนวทางสุดท้าย:

**ปัญหา VK_KHR_display:**
1. **Mesa แทบไม่รองรับ** — RADV (AMD) และ ANV (Intel) **ไม่เปิด VkDisplayKHR / VK_KHR_display** บน Linux; llvmpipe (QEMU) ไม่มี display output เลย → บนฮาร์ดแวร์เป้าหมายทั้งหมด (RX 6600, N100, QEMU) **จะหา display ไม่เจอ = สตาร์ทไม่ขึ้น**
2. **ข้าม KMS** → ขัดกับ logind/DRM master, hotplug, สลับ VT, หลายจอ, DRM lease; แชร์จอกับ DRM client อื่นไม่ได้
3. **โหมด/ฟอร์แมต**: VK_KHR_display ตั้งโหมดเอง แต่ขาดกลไก dmabuf modifier negotiation ที่ compositor ต้องใช้กับ client

**ทางที่ทำงานได้จริงบนเป้าหมาย:**
- compositor ถือ **DRM master** ผ่าน logind → enumerate connector/CRTC
- **Vulkan จัดสรร scanout image** ด้วย `VK_EXT_image_drm_format_modifier` แล้ว export dmabuf (`VK_EXT_external_memory_dma_buf`) → `ADDFB2` → **DRM page-flip** (KMS ioctl เอง)
- ไม่ต้อง libgbm (Vulkan จัดสรร buffer เอง), ไม่ต้อง VK_KHR_display, ไม่ต้อง loader (dlopen ICD)
- client dmabuf ถูก import เข้า Vulkan ด้วย extension เดียวกัน
- ต้องใช้ extension: `VK_EXT_external_memory_dma_buf`, `VK_EXT_image_drm_format_modifier` (+ core Vulkan) — เป็นส่วนหนึ่งของ Vulkan จึงตรง D3

**สรุป (ยืนยันแล้ว):** ใช้ **KMS(ioctl) + Vulkan-rendered dmabuf + page-flip, dlopen ICD** — ไม่ใช้ VK_KHR_display เพราะไม่รองรับฮาร์ดแวร์เป้าหมาย ยังคง "คุย ICD ตรง" และ "จัดการ DRM เอง" ตามที่ต้องการ

### 4.5 โมดูลาร์ — แยก TD เป็นโมดูลอิสระ (MOD1)

เป้าหมาย: ทุกส่วนของ TD **build / ติดตั้ง / อัปเดต / ถอด แยกกันได้** โดยไม่ต้องสร้าง image ใหม่ทั้งก้อน — ลดงานใหญ่ในอนาคต

**หลักการ**
1. **1 โมดูล = 1 หน่วยติดตั้ง** แยกเวอร์ชัน/build/pack/update เอง (แบบเดียวกับที่ `App/*` ทำอยู่: `APP_VERSION`, `build.sh`, `pack.sh`, `update.sh`)
2. โมดูลคุยกันผ่าน **interface ที่นิ่ง**: Wayland protocol, D-Bus interface ของเรา, config schema, library ABI ที่มี version guard
3. อัปเดตโมดูลใดโมดูลหนึ่งได้โดยไม่ต้อง rebuild โมดูลอื่น (ยกเว้น ABI เปลี่ยน → guard ปฏิเสธ)
4. ถอดโมดูลได้แบบ **degrade gracefully** ตาม dependency ที่ประกาศไว้
5. image ประกอบจาก **pinned versions** ใน `versions.json` (แบบ `config/app-versions.json`)

### 4.5.1 ตารางโมดูล

| กลุ่ม | โมดูล | ชนิด | หน้าที่ | แทนของเดิม |
|---|---|---|---|---|
| lib | `libtd-core` | `.so` | event loop (epoll/timerfd/...), util, log, error | — |
| lib | `libtd-config` | `.so` | config store (client + schema) | dconf/GSettings |
| lib | `libtd-wayland` | `.so` | Wayland client/server helper + protocol glue | — |
| lib | `libtd-render` | `.so` | Vulkan (dlopen ICD) + KMS/dmabuf/page-flip | libdrm/libgbm, mutter render |
| lib | `libtd-input` | `.so` | evdev + seat/logind + layout en/th | libinput/libxkbcommon |
| lib | `libtd-text` | `.so` | TTF parser + rasterizer + Thai shaper | freetype/harfbuzz/pango |
| lib | `libtd-audio` | `.so` | ALSA (`/dev/snd`) | pipewire/pulse |
| lib | `libtd-dbus` | `.so` | D-Bus wire protocol (client + bus) | libdbus |
| lib | `libtd-widget` | `.so` | widget/scene/theme บน render+text | GTK/Clutter |
| prog | `td-compositor` | bin | display server + WM | mutter |
| prog | `td-shell` | bin | panel/overview/grid/dash/OSD | gnome-shell |
| prog | `td-session` | bin | session manager | gnome-session |
| prog | `td-settingsd` | bin | settings daemon (media keys/power/idle) | gnome-settings-daemon |
| prog | `td-settings` | bin | GUI ตั้งค่า | gnome-control-center |
| prog | `td-greeter` | bin | หน้าจอ login | GDM |
| prog | `td-portal` | bin | portal backend | xdg-desktop-portal-gnome |
| prog | `td-trayd` | bin | tray / StatusNotifier | GNOME extension |
| prog | `td-lock` | bin | lock screen / saver | (ใน shell) — อาจรวมใน `td-shell` |

### 4.5.2 สัญญาระหว่างโมดูล (contracts)

- **Library ABI:** soname แบบ versioned (`libtd-render.so.1`) + `td_module_version` / ABI guard ตรวจตอนโหลด (แบบเดียวกับ native bridge/ABI guard ของ TMS)
- **Wayland:** `td-compositor` เป็นผู้เดียวที่ถือ DRM master; โมดูลอื่นเป็น client / layer-shell
- **D-Bus ของเราเอง:** interface แยกต่อโมดูล ใส่ version ในชื่อ เช่น `th.tmos.TD.Settings1`, `th.tmos.TD.Portal1`
- **Config:** แต่ละโมดูลมี namespace ของตัวเอง `runtime/config/td/<module>/` และไฟล์ `td-<module>.conf`
- **Packaging:** แต่ละโมดูลมี `Version` + `module.conf` (deps/provides/services/degrade-note) + `build.sh` + `pack.sh` + `update.sh` + `tests/`
- **Graceful degradation:** `module.conf` ระบุว่า "ถ้าถอดโมดูลนี้จะเสียอะไร" (เช่น ถอด `td-portal` → เปิดไฟล์ผ่าน portal ไม่ได้)

### 4.5.3 โครงไดเรกทอรี

```
App/TD/
  modules/<module>/{Version,module.conf,build.sh,pack.sh,update.sh,src/,tests/}
  versions.json        # pinned module versions (compose เข้า image)
  runtime/             # systemd unit / polkit / config ของแต่ละโมดูล
```
(ปรับให้ตรงกับ pattern เดิมได้: `runtime/config/td/<module>/...`)

**ประโยชน์:** อัปเดต/ถอดแยกได้, ลดงานใหญ่ในอนาคต, เทสต์ต่อโมดูล, build เฉพาะโมดูลที่แก้

### 4.6 สเปกหน้าตาและพฤติกรรม — ให้เหมือน GNOME + extension ปัจจุบัน (UX1)

สกัดจาก `Extension/topbar-appgrid@local` (extension.js 2729 บรรทัด, stylesheet.css, tray.js, wallpaper-player.js, tmb-window-state.js) — TD ต้อง reproduce พฤติกรรมและธีมนี้

#### 4.6.1 Theme tokens (ธีม "apps" แบน)

| องค์ประกอบ | ค่า |
|---|---|
| มุม | **`border-radius: 0` ทุก element** (เหลี่ยมล้วน — จุดเด่นสุด) |
| เส้นขอบ | 1px, `#2c2c32` / `#303030` |
| พื้นหลัง panel | `#101010` |
| พื้นหลังเมนู/dialog | `#171717`; elevated `#1a1a1e`; hover `#26262c` / `#292929` |
| Control Center bg | `#0e0e11`, surface `#1a1a1e`, border `#2c2c32` |
| ตัวอักษร | `#f1f1f4` (หลัก), `#eee`, muted `#9c9ca6` / `#aaa`, error `#ff8b72` |
| Accent | `#ff8a1e` (หลัก), `#ff7900` (selection), hover `#ff9f3f`, active `#e26e00`; ข้อความบน accent = `#000000` |
| เงา | **ไม่มี shadow / text-shadow / icon-shadow ทั้งหมด** |
| Selection | bg `#ff7900`, ตัวอักษรขาว |
| ฟอนต์ | Kanit (UI), JetBrains Mono (terminal/code) |
| แอนิเมชัน | **ปิด** (`enable-animations=false`) |

#### 4.6.2 Top bar / Overview

- **Top bar ซ่อนปกติ** (`panelBox.hide()`, height 0, `affectsStruts=false`) — แสดงเฉพาะตอนเปิด Overview
- **ไม่มีปุ่ม Activities** (width 0, opacity 0)
- **Super** = toggle Overview (กดซ้ำปิด), ค่าเริ่มต้นเปิดด้วย Super เพียงปุ่มเดียว
- **Overview blur radius 60**, brightness 1.0
- **ซ่อน workspace thumbnails** ใน Overview
- Tray (StatusNotifier) อยู่ขวาของ top bar (โผล่ตอน Overview/app grid)
- Clock format 12h, timezone Asia/Bangkok, calendar เริ่มสัปดาห์วันจันทร์

#### 4.6.3 Control Center (Super+A) — แทน Quick Settings

- popup ที่ทำเอง โทน `#0e0e11` เหลี่ยม
- quick toggles + slider (เสียง/ความสว่าง), Wi-Fi ผ่าน NetworkManager agent, จัดการ dark-mode toggle
- **clock tile** (แสดงเวลา/วันที่อย่างเดียว กดไม่ได้ กัน popup ปิดพลาด)
- **power actions แยก modal ต่างหาก** กว้าง 380px: แถว Log Out / Restart / Power Off + Cancel เป็นแถวเต็มความกว้างขอบส้ม (`#ff8a1e`)
- ปุ่ม `Super+A` toggle เปิด/ปิด; Super ปิด popup ได้

#### 4.6.4 Lock screen (Super+L) + GDM login

- palette เดียวกับ GDM: เหลี่ยม โทน `#1a1a1e` / `#2c2c32` / `#f1f1f4` / accent `#ff8a1e`
- entry area 440px สูง 82px, ปุ่มส่งเต็มความกว้าง 440×50 สี `#ff8a1e` ตัวอักษรขาว 22px
- รหัสผ่าน glyph 44px ตัวหนา letter-spacing 6px, **ไม่วาด caret**, จุดกึ่งกลาง
- user row สูง 100px + chip ดำ 110px, ชื่อผู้ใช้ 38px
- wallpaper โหมด lock, ไม่มี scrim ทึบ; GDM login ใช้ palette + wallpaper เดียวกัน (ไม่ blur)

#### 4.6.5 Wallpaper player

- รองรับ wallpaper **เคลื่อนไหว** (30 FPS, decode ≤1280×720) และภาพนิ่ง, ต่อจอ (per-monitor)
- โหมด `gdm` / `lock` / `desktop`; config `/etc/tmos/wallpapers/*.json`
- เลือกภาพตาม `color-scheme` (dark/light)

#### 4.6.6 พฤติกรรมอื่นที่ต้องทำ

| หัวข้อ | สเปก | โมดูล TD |
|---|---|---|
| TMB window state restore | compositor/shell เป็นเจ้าของการคืน monitor/workspace/bounds/maximized (Wayland client วางตัวเองไม่ได้) → `~/.config/tmos/tmb-window.json` (APP_CLASS=TMB) | `td-compositor`/`td-shell` |
| Polkit prompt | เหลี่ยม โทน apps, ช่องรหัสกว้าง 20em, จุดเหลี่ยมกึ่งกลาง, ไม่มี caret | `td-shell`/`td-settingsd` |
| Input source popup | กรอบเดียวรอบนอก, item ไม่มีกรอบใน | `td-shell`/`td-settingsd` |
| Dialog scrim | **ไม่มี scrim ทึบ** หลัง dialog | `td-shell` |
| App grid allowlist | `/etc/tmos/app-grid.conf` (`mode=allowlist|all`, 1 desktop ID ต่อบรรทัด, `#` comment) | `td-shell` (`td-settings` เป็น Settings entry) |
| Tray | StatusNotifier/AppIndicator เท่านั้น (ไม่มี XEmbed); คลิกซ้าย activate, คลิกขวา → เมนู TMOS มีแค่ "ปิดแอป" (ไม่ใช้ SIGKILL) | `td-trayd` |
| Settings panels | เปิดเฉพาะ Wi-Fi/Network, Mouse; ซ่อน Applications/Appearance/Notifications/Sound/Privacy/Printers/Online Accounts/Accessibility/Search/Date&Time/Region&Language/Wellbeing | `td-settings` |
| Notifications | **ไม่มี** (MOD2) | — |

**การ map:** ธีม/render → `td-widget`; ฟอนต์ Kanit → `libtd-text`; panel/overview/control center/lock → `td-shell`; blur/scrim/window-state → `td-compositor`; login+wallpaper → `td-greeter`; app grid/tray → `td-shell`+`td-trayd`

---

## 5. ภาษาและคีย์บอร์ด (N2/N3)

- UI ระบบ TD: **อังกฤษ + ไทย** สลับผ่าน Settings (ค่าเริ่มต้น en) — ตาราง string สองภาษา, ไม่ใช้ gettext
- ลบ locale/translation ภาษาอื่น
- คีย์บอร์ด **en (US) + th** ตายตัว, สลับด้วย `grp:ctrl_space_toggle`, ไม่มี xkeyboard-config/libxkbcommon
- แอป TM* แสดง 2 ภาษานี้เท่านั้น; ฟอนต์ Kanit ครอบคลุมอยู่แล้ว

---

## 6. ย้ายแอปเป็น native C ทั้งหมด (N4 + Q4)

**หมายเหตุสำคัญ:** Q4 ตอบว่า "ทั้ง UI เป็น native C" → ต้องเขียน UI ของทุกแอปใหม่เป็น C (วาด widget เองด้วย `libtd`) ให้ **หน้าตาเหมือน web UI เดิม** โดยไม่ใช้ HTML/Chromium ปริมาณที่ต้องแทน: JS ประมาณ **121,000 บรรทัด** + HTML/CSS ทั้งหมด

| แอป | ปัจจุบัน | เป้าหมาย |
|---|---|---|
| TMC, TMF, TMG, TML, TMS, TMT, TMV | web UI + node server | native C ทั้ง UI + backend |
| Server App: TMSystem, TMGit | node | native C |
| **TMB** | Chromium (TMA) | **คงไว้เป็นแอป C++ เดียว (Q5)** |
| TMT pty_helper / TMS media | C | คง |
| **TMA** | shell framework สร้าง TMB | คงเฉพาะส่วน build ของ TMB; ไม่เป็นแอปผู้ใช้ |

**หลังย้าย:** ลบ nodejs, ลบ `tmos-*-server.service` (node) ออกและแทนด้วย service ของ TD; port 8650–8657 คงเดิม; `.desktop` คงเดิม

**การตีความ "เหลือแค่ TMB":** TMB (Chromium browser) เป็นแอป non-C ตัวเดียวที่เหลือ; แอปอื่นทั้งหมดเป็น C

**DRM content (Widevine/EME):** รองรับผ่าน **TMB เท่านั้น** — TMB build แบบ Wayland-only + `enable_widevine` + `bundle_widevine_cdm` + `proprietary_codecs` + `ffmpeg_branding="Chrome"` และแพ็ก `libwidevinecdm.so` จาก Chrome อยู่แล้ว การเขียนเบราว์เซอร์เองด้วย C **ไม่ครอบ DRM content** (ต้องมี JS engine + MSE + CDM host interface) — ดูการเปรียบเทียบเต็มที่ [`td/browser-tmb-vs-own.md`](td/browser-tmb-vs-own.md)

---

## 7. เฟสงาน

> หมายเหตุ: ทุกเฟสผลิต/แก้ **เป็นชุดโมดูล** (ข้อ 4.5) — ไม่ใช่ monolith; โมดูลใหม่ต้องมี `module.conf` + เทสต์ + ABI guard ตั้งแต่แรก

- **M0** ข้อกำหนด + โครง **`App/TD/modules/`** (ทุกโมดูลมี Version/module.conf/build/pack/update/tests) + `versions.json` + กำหนด **contract/ABI/D-Bus interface** + style C17 `-Wall -Wextra -Werror` → เริ่มจาก `libtd-core`, `libtd-config`
- **M1** bring-up (`libtd-render`, `libtd-input`, `td-compositor` เปล่า): DRM/KMS ioctl + Vulkan + evdev + logind + VT switch (AMD/Intel/QEMU)
- **M2** `libtd-wayland` + `td-compositor` (xdg-shell/shm/seat/dmabuf/presentation) → **Chromium `--ozone-platform=wayland` เปิดได้**
- **M3** `libtd-widget` + scene/WM (damage/layer/scale/decoration/workspace/snap)
- **M4** `td-shell` (panel/overview/grid/dash/OSD + Control Center Super+A + ธีม apps ตามสเปก 4.6.1/4.6.3)
- **M5** `libtd-config` เต็ม + `td-settingsd` + `td-settings` + shortcut เดิม (`Super+A`,`Super+C`,`Super+L`,`Super+PgUp/Dn`) — Print/screenshot ถูกถอดออกตาม D13
- **M6** `td-greeter` + `td-session` + `td-lock` (ล็อก/greeter ตามสเปก 4.6.4)
- **M7** `td-portal` + `td-trayd` + MPRIS + clipboard (`libtd-dbus`, `libtd-audio`)
- **M8** ถอด GNOME + รวม image (G1–G12, `gnome.sh`→`desktop.sh`, `tt-install-target`, first-boot, docs) โดย compose จาก `versions.json`
- **M9** hardening + acceptance ทุกฮาร์ดแวร์
- **M0.5** ย้ายแอปเป็น native C (ขนาน M1–M7, จบก่อน M8) — แอปก็ทำเป็นโมดูลตาม pattern เดิม

---

## 8. เกณฑ์ผ่าน

ไม่มี GNOME/GDM/dconf/nodejs/GTK/X11/pipewire/steam เหลือ · บูต→greeter→login→shell (บัญชีเดียว — D12), lock/unlock, logout→greeter · รัน AMD+Intel+QEMU พร้อมกัน (บันทึก GPU/driver/render node จริง) · TMB + แอป TM* เปิดและหน้าตาเหมือนเดิม · **TMB เล่น DRM content (Widevine/EME) + H.264/AAC ได้ — TMB build มี CDM/Widevine อยู่แล้ว (App/TMA/TMB_PENDING.md) เหลือทดสอบการเล่นจริงบน TD** · TMS DRM/KMS broker ยังทำงาน · en/th สลับได้ + คีย์บอร์ด en/th · shortcut ครบ · hotplug · 60 Hz · **หน้าตา TD ตรงสเปกข้อ 4.6** (เหลี่ยม radius 0, โทนดำ accent `#ff8a1e`, top bar ซ่อน, Super/Super+A, Overview blur 60, lock/greeter ตาม GDM)

---

## 9. ความเสี่ยง

| ความเสี่ยง | ระดับ | บรรเทา |
|---|---|---|
| VK_KHR_display ไม่รองรับฮาร์ดแวร์เป้าหมาย | สูงมาก | ใช้ KMS+dmabuf (ข้อ 4.4) |
| Text stack เองทั้งหมด (TTF+Thai) | สูงมาก | จำกัด en/th, glyph atlas |
| ไม่มี libdrm/libgbm → DRM/GEM เอง | สูงมาก | Vulkan จัดสรร dmabuf + ADDFB2 |
| เขียน D-Bus wire protocol เอง | สูง | เริ่ม client-side + bus daemon เดิม |
| ย้าย **ทั้ง UI** แอปเป็น native C (121k LOC) | สูงมาก | ทำทีละแอป, เทียบภาพกับ web เดิม |
| dlopen ICD ไม่มี loader (dispatch/validation) | กลาง | single-GPU target, เก็บ fallback |
| งานปริมาณมหาศาล | สูงมาก | milestone, MVP, reuse |
| ตัด PipeWire → เขียน ALSA เอง | กลาง | เริ่มจาก playback/mixer พื้นฐานก่อน |
| ABI/interface ระหว่างโมดูลไม่นิ่ง → อัปเดตโมดูลแล้วพัง | กลาง | version guard + เทสต์ต่อโมดูล + pinned `versions.json` |
| Reproduce ธีม apps + พฤติกรรม extension ให้ตรง | กลาง | ใช้ tokens ข้อ 4.6.1 + เทียบภาพกับ GNOME จริงทีละหน้าจอ |
| Widevine CDM เปลี่ยน/ถอนได้ (DRM พึ่ง TMB) | กลาง | pin Chrome/CDM version, ตรวจ EME ต่อ release, ระบุ DRM เป็นฟีเจอร์ของ TMB |

---

## 10. ไฟล์/แพ็กเกจที่ต้องอนุมัติ

**ไฟล์:** `App/TD/modules/*` (แต่ละโมดูล: Version/module.conf/build/pack/update/tests) · `App/TD/versions.json` · `runtime/config/td/*` · `gnome.sh`→`desktop.sh` · `gnome-profile.txt`→`desktop-profile.txt` · ลบ `Extension/` · แยก `runtime/config/gnome/` · `tmos-*-server.service`→service TD · `tt-install-target` (gdm→TD, ตัด nodejs) · `first-boot-test` · `docs/*`

**เพิ่ม:** wayland-protocols (build), vulkan (ICD/drivers มี tmesa), gcc/make (build)
**ลบ:** GNOME ทั้งชุด, gdm, nodejs, GTK/dconf, X11/xkb, pipewire, steam

---

## 11. คำถามเปิด

ไม่มี — ล็อกครบแล้ว (Q1–Q7, Q2, A1, MOD1) หากต้องการเริ่ม M0 แจ้งได้เลย
