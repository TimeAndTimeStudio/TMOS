# TD Phase M9 — Hardening & Acceptance

สถานะ: เริ่มแล้ว (2026-12-15) — slice 1: QEMU acceptance summary tool
(`make acceptance QEMU_LOG=…`) ตรวจ gate 11/11 + JSON, ระบุ hardware = NOT RUN
อย่างชัดเจน; ยังไม่ได้ทดสอบ AMD/Intel
อ้างอิง: แผนหลักข้อ 8 (เกณฑ์ผ่าน) · [README เฟส](README.md) · ต่อจาก [M8](M8-remove-gnome-image.md)

## หลักฐานที่ทำแล้ว (slice 1 — QEMU acceptance summary)

- `tools/m9-acceptance.sh` (ใหม่): อ่าน log ของ `qemu-m1-guest.sh` แล้วตรวจ gate
  ที่ต้องมี (`hotplug, egl, chromium, latency, lock, session, portal, greeter,
  tray, audio, integration`) ว่าขึ้น `[m1] <id> gate: PASS` ครบ; พิมพ์สรุป
  และเขียน JSON (`--json`) ที่แยก `qemu_pass` กับ `hardware_pass=false`
- `make acceptance QEMU_LOG=<log>` เรียก tool นี้ (exit non-zero ถ้า gate ขาด)
- ผลจริงกับ `/tmp/qemu-m7-tray-audio.log`: `acceptance: gates=11/11`,
  `acceptance: qemu = 1`, JSON 11 รายการ pass หมด, `hardware_pass: false`
- **ไม่มีการอ้างผลฮาร์ดแวร์จาก QEMU**: hardware items (RX 6600 / N100 / DRM
  content / soak) ยัง NOT RUN ตามนโยบาย

## เป้าหมาย (Goal)

พิสูจน์บนฮาร์ดแวร์จริงว่า TD เสถียรและตรงเกณฑ์ทั้งหมด ก่อนประกาศเสร็จ

## ขอบเขต (In scope)

- ทดสอบ **AMD RX 6600 + Intel N100 + QEMU** พร้อมกัน
- 60 Hz, frame pacing, input latency
- memory soak (ไม่ leak, ไม่โต), crash recovery
- regression แอป TM* + TMB + TMS
- ตรวจสเปกหน้าตาข้อ 4.6 ทุกหน้าจอบนฮาร์ดแวร์จริง

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M8 ผ่าน (image TD)

## งาน (Tasks)

- [ ] บูต/ติดตั้งบน AMD จริง + บันทึก GPU/driver/render node
- [ ] บูต/ติดตั้งบน Intel N100 จริง
- [ ] รันใน QEMU (llvmpipe) ครบวง
- [ ] วัด 60 Hz / drops / latency ≥ เวลาที่กำหนด
- [ ] soak หลายชั่วโมง + ตรวจ RAM/FD
- [ ] ทดสอบ close/crash/disconnect/lock/unlock/hotplug แล้ว resource คืนครบ
- [ ] เทียบภาพทุกหน้าจอกับ GNOME + extension ปัจจุบัน
- [ ] ตรวจ **DRM content (Widevine/EME)** ของ TMB: EME/`chrome://media-internals` + H.264/AAC บน AMD/Intel
- [ ] อัปเดต `work.md` + สถานะใน `docs/td/README.md`

## เกณฑ์ผ่าน (Definition of Done)

- [ ] ผ่านเกณฑ์ข้อ 8 ของแผนหลักครบทุกข้อ
- [ ] ทุกโมดูลผ่าน ABI guard + เทสต์ต่อโมดูล
- [ ] ไม่มี regression ของแอป/TMS
- [ ] หลักฐานแยกชัด: fixture vs ฮาร์ดแวร์จริง

## การทดสอบ/หลักฐาน (Tests & evidence)

- log ต่อฮาร์ดแวร์ + ค่า FPS/latency/drops
- ภาพเทียบหน้าจอ
- รายงาน soak

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ผ่าน QEMU แต่พังบน GPU จริง | ทดสอบ AMD/Intel จริงตั้งแต่ M1 เป็นต้นไป |
| เกณฑ์ 60 FPS ไม่ถึงบนบางค่าย | วัดเร็วก่อน, ปรับ damage/pacing |

## QEMU acceptance with the installed desktop image (2026-12-15)

- `make acceptance QEMU_LOG=<m1-final.log> DESKTOP_LOG=<desktop serial.log>`
  reports `gates=12/12`: the 11 in-memory gates (hotplug, EGL, Chromium,
  latency, lock, session, portal, greeter, tray, audio, integration) plus the
  new `installed-desktop` gate from `make m8-desktop` (25 guest checks).
- `hardware = NOT RUN` is unchanged: AMD RX 6600, Intel N100, DRM content and
  soak are still open; no QEMU result is used as a hardware claim.
