# TD — ไฟล์เริ่มงานสำหรับ AI (AI START HERE)

ไฟล์นี้คือ **จุดเริ่มอ่านของ agent/AI** ที่จะลงมือทำ TMOS Desktop (TD)
อ่านไฟล์นี้ให้จบก่อนแตะโค้ด แล้วจึงเปิดเอกสารที่อ้างถึงตามลำดับ

สถานะ: M0 **เสร็จ** (2026-12-10) — M1 ส่วนซอฟต์แวร์เสร็จ (เหลือด่านจอจริง) — M2 เสร็จใน QEMU — M3 ทำถึง slice 34 (DRM hotplug + interactive WM move/resize/focus) + work-area wiring — M5 เริ่มแล้ว (config store: --dump + panel ใช้ theme/clock/animations + live reload) — M4 เริ่มแล้ว (top-bar panel + clock + calendar + Control Center + Overview (ค้นหา + idle-stop caret+clock + เลือกแบบ grid + Enter/คลิกเปิดแอป + Escape + status); ดู [`M4-shell-ui.md`](M4-shell-ui.md)) — M6 เริ่มแล้ว (lock/greeter + PAM path (dlopen) + login→session handoff + Super+L/idle + td-session start/stop; ยังไม่มี logind/systemd --user) — M7 เริ่มแล้ว (portal surface: version/Request.Close + deferred request queue/Close cancel) — M8 เริ่มแล้ว (GNOME/nodejs removal + compose pin + boot gate 48 checks + **desktop image บูต systemd→session→compositor(KMS)+panel+evdev จริง**: `make m8-desktop` 25 checks + ค้นหา/launch จากคีย์บอร์ดจริง / negative control ผ่าน; **full Fedora 44 image ไม่มี GNOME/nodejs ผ่าน 27 checks (`make td-full-desktop`)**) — M9 เริ่มแล้ว (QEMU acceptance 12/12 gates รวม installed-desktop; hardware NOT RUN: AMD ถูก GNOME ยึด DRM master, ไม่มี Intel N100)
เจ้าของแผน: [`tmos-desktop-c-only-plan-2026-12-10.md`](../tmos-desktop-c-only-plan-2026-12-10.md)

---

## 0. ลำดับอ่าน (ทำตามลำดับ)

1. **ไฟล์นี้** — กฎ + งานแรก
2. [`README.md`](README.md) — ดัชนีเฟสทั้งหมด
3. [`M0-foundations.md`](M0-foundations.md) — เฟสที่จะลงมือ
4. [`../tmos-desktop-c-only-plan-2026-12-10.md`](../tmos-desktop-c-only-plan-2026-12-10.md) — แผนหลัก (สถาปัตยกรรม/การตัดสินใจ/สเปกหน้าตา 4.6)
5. [`../package-policy.md`](../package-policy.md) — นโยบายแพ็กเกจ (บังคับ)
6. [`../../HANDOFF.md`](../../HANDOFF.md) — บริบทรวมของโปรเจกต์

---

## 1. กฎเหล็ก (ห้ามละเมิด)

1. **ห้ามเพิ่ม/ลบ/เปลี่ยนแพ็กเกจเอง** ต้องเสนอเป็นรายตัว + รออนุมัติตาม `package-policy.md` (ระบุเหตุผล/ขนาด/dep/ถ้าไม่ติดตั้งจะเสียอะไร) แล้วบันทึกในตารางอนุมัติ
2. **แยกผล "build/fixture" ออกจาก "ฮาร์ดแวร์จริง" เสมอ** — ห้ามสรุปว่าผ่านจาก fixture หรือค่าที่ร้องขอ
3. **TD ต้องเป็น C17** (`-Wall -Wextra -Werror`) และไม่พึ่ง ABI ต้องห้าม (ข้อ 4.3): ไม่มี GTK/Qt/wlroots/libweston/cairo/pango/freetype/harfbuzz/libinput/libxkbcommon/libdrm/libgbm/libseat/glib/libdbus/pipewire
4. **ทุกอย่างเป็นโมดูล** (ข้อ 4.5): 1 โมดูล = 1 หน่วย build/ติดตั้ง/อัปเดต/ถอด; ห้ามเขียน monolith
5. **ห้ามข้ามเกณฑ์ผ่าน (DoD)** ของเฟสก่อน; ถ้าจำเป็นต้องข้าม ให้บันทึกเหตุผลใน [`../../work.md`](../../work.md)
6. **ห้ามยึด path ของเครื่องเดิม** (`card1`, `renderD128`, display ID) — enumerate ใหม่ทุกเครื่อง
7. **ห้ามรัน node เป็น root / ปิด polkit/session check / chmod อุปกรณ์ DRM** เพื่อแก้ปัญหา
8. ทุกโมดูลใหม่ต้องมี `module.conf` + เทสต์ + ABI guard **ตั้งแต่แรก** (ไม่เก็บทีหลัง)
9. ไม่เริ่ม build Chromium/image เต็มโดยพลการ — ผู้ใช้จะสั่งเอง
10. **ไม่ทำระบบแจ้งเตือน** (MOD2) — ห้ามเพิ่ม notification daemon/UI
11. **ไม่เขียนเบราว์เซอร์เอง / ห้ามถอด TMB** — DRM content (Widevine/EME) รองรับผ่าน TMB เท่านั้น (DRM1)

---

## 2. เป้าหมายย่อ

สร้าง **TD** = display server + WM + shell + settings + greeter + app stack เขียนเองด้วย C17
หน้าตาเหมือน GNOME + extension `topbar-appgrid@local` ปัจจุบัน (สเปกข้อ 4.6), minimal, แยกเป็น **18 โมดูล** อิสระ, รันแอป TM*/TMB และ TMS DRM/KMS broker ยังทำงาน

- **นอกขอบเขต:** a11y (at-spi2), IME/CJK, X11/XWayland, PipeWire/PulseAudio (ใช้ ALSA เอง — A1), Steam, notification
- **Rendering:** Vulkan (dlopen ICD) + KMS(ioctl)+dmabuf+page-flip — **ไม่ใช้ VK_KHR_display** (ข้อ 4.4)
- **ข้อความ:** TTF parser + rasterizer + Thai shaper เอง
- **DRM content (Widevine/EME):** รองรับผ่าน **TMB เท่านั้น** — คง Chromium, ไม่เขียนเบราว์เซอร์เอง (DRM1)

---

## 3. สถานะปัจจุบัน

| สิ่ง | สถานะ |
|---|---|
| แผนหลัก v1.1 + การตัดสินใจ D1–D11/N/Q/A/MOD/UX | ✅ ล็อกครบ ไม่มีคำถามเปิด |
| เอกสารเฟส M0–M9 + M0.5 | ✅ เขียนครบ (`docs/td/`) |
| โค้ด `App/TD/` | ✅ M0 เสร็จ (18 โมดูล + contract + libtd-core/libtd-config) |
| GNOME ยังอยู่ | ⏳ จะถอดที่ M8 |
| แอป nodejs ยังอยู่ | ⏳ จะย้ายที่ M0.5 (ต้องจบก่อน M8) |

**งานถัดไป = ปิด DoD ที่เหลือของ M3–M7 บน QEMU image ที่บูตได้แล้ว แล้วจึงทำ AMD/Intel** — เฟส M8 desktop image บูตใช้งานได้ใน QEMU แล้ว (`make m8-desktop`, `make m8-desktop-negative`) ดู [`M2-wayland-server.md`](M2-wayland-server.md), [`M3-scene-wm.md`](M3-scene-wm.md)

---

## 4. งานแรก: M0 (ทำตามขั้นนี้)

เป้าหมาย M0: ให้ทุกโมดูลแยก build/ทดสอบ/ติดตั้งได้ และล็อกสัญญาระหว่างโมดูล — ยังไม่วาดจอ

### 4.1 สร้างโครง

```
App/TD/
  modules/<module>/{Version,module.conf,build.sh,pack.sh,update.sh,src/,tests/}
  (+ protocols/*.xml เมื่อโมดูลใช้ Wayland protocol นอก core — generate ตอน build)
  versions.json
  Makefile
```

- สร้าง **stub ครบ 18 โมดูล** (9 lib + 9 prog ตามตารางข้อ 4.5.1) ให้ build ผ่าน
- `versions.json`: pinned module version (แบบ `config/app-versions.json`)

### 4.2 ล็อกสัญญา (contracts)

- **Library ABI:** soname versioned (`libtd-render.so.1`) + `td_module_version` guard ปฏิเสธเมื่อ ABI ไม่ตรง (แบบ native bridge ของ TMS)
- **D-Bus เราเอง:** version ในชื่อ เช่น `th.tmos.TD.Settings1`, `th.tmos.TD.Portal1`
- **Config:** namespace ต่อโมดูล → `runtime/config/td/<module>/` + `td-<module>.conf`
- **module.conf:** deps / provides / services / degrade-note (ถ้าถอดแล้วเสียอะไร)

### 4.3 เขียน libtd-core ก่อน

`libtd-core`: event loop (epoll/timerfd/signalfd/eventfd), util, log, error + unit test

### 4.4 ตามด้วย libtd-config

`libtd-config`: parse/serialize, get/set, notify + unit test

### 4.5 ทำ build system + ตัวตรวจ

- `make` (ล้วน — ไม่ใช้ build system ภาษาอื่น), `make test`
- ตัวตรวจ `module.conf`: ปฏิเสธ module ที่ขาด dep/มี dep วน
- สคริปต์ตรวจ dependency (`ldd`) ว่าไม่ link lib ต้องห้าม

### DoD ของ M0

- [ ] `make` สร้างได้ทุกโมดูล (stub ไม่ล้ม)
- [ ] `make test` ผ่าน 100%
- [ ] ตัวตรวจ `module.conf` ปฏิเสธ dep ขาด/วนได้
- [ ] ABI guard ปฏิเสธเวอร์ชันไม่ตรงได้ (มีเทสต์)
- [ ] ไม่มี dependency นอก ABI ที่อนุญาต (ตรวจด้วยสคริปต์)

---

## 5. Convention (ยึดทุกโมดูล)

| หัวข้อ | ข้อกำหนด |
|---|---|
| ภาษา | C17 + `-Wall -Wextra -Werror` |
| ชื่อ binary/lib | `td-*` / `libtd-*` |
| โครงโมดูล | `App/TD/modules/<module>/{Version,module.conf,build.sh,pack.sh,update.sh,src/,tests/}` |
| config | `runtime/config/td/<module>/td-<module>.conf` |
| D-Bus | `th.tmos.TD.<Name><version>` |
| เทสต์ | ต่อโมดูล — unit/fixture รันซ้ำได้ (headless) |
| ธีม UI | token ตามตาราง 4.6.1 (radius 0, โทนดำ, accent `#ff8a1e`, ไม่มีเงา) |
| ฟอนต์ | Kanit (UI), JetBrains Mono (terminal/code) |
| ภาษา UI | en + th (ตาราง string 2 ภาษา, ไม่ใช้ gettext) |

---

## 6. วงรอบการทำงานต่อหนึ่งรอบ

1. เลือกเฟส/งานย่อยจาก `docs/td/`
2. วางแผนสั้น ๆ → ระบุไฟล์ที่จะแตะ
3. เขียนโค้ด + เทสต์ (พร้อม ABI guard)
4. รัน `make` + `make test` + ตัวตรวจ dep
5. บันทึกหลักฐาน (แยก fixture vs ฮาร์ดแวร์จริง) ลง `work.md`
6. อัปเดตสถานะใน `docs/td/README.md` + ไฟล์เฟส
7. งานเสร็จต้องครบ DoD ของเฟสนั้นก่อนไปเฟสถัดไป

---

## 7. สิ่งที่ต้องถามผู้ใช้ก่อนเสมอ

- จะ **เพิ่ม/ลบแพ็กเกจ** ใด ๆ (ตามนโยบายข้อ 1)
- จะ **เปลี่ยนการตัดสินใจที่ล็อกไว้** (D/N/Q/A/MOD/UX)
- จะเริ่ม **build Chromium / image เต็ม**
- เมื่อต้องเลือกแนวทางที่กระทบสถาปัตยกรรม (เช่น ABI, protocol, D-Bus interface)

---

## 8. สภาพแวดล้อม/ฮาร์ดแวร์เป้าหมาย

- AMD RX 6600 (RADV), Intel N100 (ANV), QEMU (llvmpipe) — ทุกตัวพร้อมกัน (D11)
- ICD: `libvulkan_radeon.so` / `libvulkan_intel.so` / `libvulkan_lvp.so` (dlopen ผ่าน `vk_icdGetInstanceProcAddr`)
- เครื่องพัฒนา: Fedora 45 base; เครื่องรันอาจไม่มี `/dev/dri` — ต้องบันทึกว่าเป็นผลแบบไหน

---

## 9. ที่บันทึกผล

- [`../../work.md`](../../work.md) — ประวัติ/หลักฐานละเอียดตามรอบ
- [`README.md`](README.md) — สถานะต่อเฟส
- [`../README.md`](../README.md) — ดัชนีเอกสารทั้งโปรเจกต์

> เริ่มได้เลยที่ **M0** — สร้าง `App/TD/modules/` + `libtd-core` + `libtd-config` ตามข้อ 4
