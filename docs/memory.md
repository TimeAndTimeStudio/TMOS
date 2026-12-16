# TMOS — Project Memory

บันทึกความเข้าใจโดยรวมของโครงการ (สรุปกระชับ) สำหรับกลับมาอ่านต่อ อัปเดต **2026-11-12**
สถานะ/หลักฐานละเอียดและรายการตามรอบงาน อ้างอิงจาก `work.md` และเอกสารใน `docs/` — ไฟล์นี้ไม่ใช่แหล่งหลักฐานทดสอบใหม่ ใช้เป็นดัชนีความจำเท่านั้น

## โครงการคืออะไร

TMOS เป็นชุดระบบ Fedora-based พร้อมแอปและ GNOME integration ของตัวเอง:

- **Fedora 45 image (x86_64, offline USB)** — build ผ่า QEMU/KVM guest บน Fedora Cloud, มี verifier (checksum + manifest) และ installer (`tt-install`)
- **ชุดแอป TM\*:** TMB (browser/Chromium), TMT (terminal), TMC (wallpaper/app server), TMF (files/media), TMV (media player/recording), TMS (screen capture/streaming)
- **GNOME Shell extension + adapters** สำหรับ GNOME 50/51
- **GPU สองค่าย:** AMD (Rusticl OpenCL + RadeonSI) และ Intel N100 (Mesa iris + ANV, VA-API iHD); Intel รุ่นเก่าใช้ profile server ที่ไม่ลง graphics stack
- **งานหัวข้อหลัก:** ย้ายการจับหน้าจอ **TMS ไป DRM/KMS เท่านั้น** บน AMD/Wayland (ไม่มี Portal/PipeWire video fallback), FFmpeg ของ TMOS สำหรับ codec/RTMP, GPU composition, preview ในแอป 30/60 FPS

## โครงสร้างหลักของ workspace

| พาธ | เนื้อหา |
|---|---|
| `App/` | ซอร์สแอป; TMS media engine อยู่ใน `App/TMS/src/media/`, broker อยู่ `App/TMS/src/kms/`; TMB Chromium integration อยู่ใน `App/TMA/` |
| `build/`, `build.sh` | version selection, QEMU/KVM build controller, package resolution, verifier (`verify-usb.sh`, `verify-amd-mesa-payload.sh`) |
| `gpu-amd/`, `gpu-intel/` | builders/Mesa packaging แยกค่าย |
| `installer/`, `runtime/`, `config/` | tt-install, services, artwork, profile policy, `config/packages/installed-system.txt` |
| `Extension/` | GNOME Shell extension |
| `tests/`, `App/*/tests/` | regression + fixtures (ไม่แทนการทดสอบ GUI/GPU จริง) |
| `docs/` | สถานะรายหัวข้อ + เกณฑ์ทดสอบ; เริ่มจาก `docs/README.md` |
| `work.md` | บันทึกตามลำดับเวลาพร้อมหลักฐานผลงาน |
| `HANDOFF.md` | ส่งต่องาน TMS DRM/KMS ไปเครื่องอื่น (ไทย) |
| `../TMOS-data/` | build/cache/log/output ภายนอกซอร์ส (ต้องตรวจ manifest/hash ก่อน reuse) |

## สถานะล่าสุด (2026-11-12)

- **Release 1.0.0:** image `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img` ผ่าน `verify-usb.sh`, `usb-image.cjs check` และ SHA-256 check (`8a216d71...e4`). ยัง **ไม่ได้** บูต/ติดตั้งใน VM แยก ยังไม่ได้ทดสอบ first boot จริง
- **TMB:** rebuilt + แพ็กใหม่ (hash ของ `tmb-bin` ใน output ตรงกับ binary ต้นทาง); ถอด URL/ลิงก์ Google ที่เป็น browser-owned จาก UI ตาม `docs/tmb-google-ui-links.md` (ลิงก์ในหน้าเว็บธรรมดาไม่อยู่ในขอบเขต)
- **เวอร์ชันหลัก:** Fedora 45, Mesa 26.3.0, FFmpeg n8.1.3, libva 2.24.1, GmmLib 22.10.2, Intel media 26.3.5 (อ้าง `build-manifest.json`)
- **TMS (media engine):** work-in-progress; รอบล่าสุดผ่าน JS regression, native fixtures และ real shell build (7 พ.ย.) แต่ **ยังไม่มี hardware acceptance**

### สถานะความพร้อมต่อคำว่า "เสร็จ"

- แยก **ผล build/fixture ออกจากผลติดตั้งและทดสอบฮาร์ดแวร์จริง** เสมอ (สำคัญที่สุด)
- image release ผ่าน ≠ แอปทำงานหรือ GPU ทำงานในเครื่องจริง
- TMS ยังต้องทดสอบ AMD/VAAPI จริง, 60 FPS, latency, lock/unlock, quiet-Android, RTMP/A-V

## หัวข้องานที่ยังต้องทำ (จัดลำดับหลัก)

1. **Image → VM:** บูต release image ใน QEMU/KVM installer-test VM, ติดตั้ง offline, ทดสอบ first boot (GNOME, Minimal, Server)
2. **GNOME 51:** ทดสอบ extension จริง (Overview, panel/tray, wallpaper, lock/unlock, Polkit, disable/enable)
3. **GPU จริง:** ทดสอบ AMD RX 6600 และ Intel N100/HD 2500 แยกกัน (KMS, VA-API, OpenCL เฉพาะ AMD) บันทึก GPU PCI ID, driver, render node, versions ใช้ QEMU/fixture แทนไม่ได้
4. **TMB regression บน GUI จริง:** error page, About, settings, download/file-chooser/show-in-folder
5. **TMS DRM/KMS acceptance:** ตาม checklist ใน `HANDOFF.md` (AMD XR30/DCC explicit layout, Vulkan GPU copy, pixels, 1080p60 ≥59 FPS หลัง warm-up, drops ≤1%, preview latency P95 ≤150 ms, A/V sync ≤80 ms, soak 30 นาที)
6. **URL inventory** อัปเดตหลังแก้ endpoint (`node build/audit-network-access.cjs --source-only`)

## ข้อกำหนด/กฎที่ต้องรักษา

- **TMS capture ต้องเป็น DRM/KMS เท่านั้น** — ห้าม fallback Portal/PipeWire video, CDP PNG, หรือ CPU full-frame composition
- **Chromium codec flags ของ TMS ปิดตลอด:** `media_use_ffmpeg`, `media_use_openh264`, `proprietary_codecs`, `use_vaapi` = false
- **ห้าม** รัน Node เป็น root, ปิด Polkit/session checks, หรือ chmod อุปกรณ์ DRM เปิดให้ทุกคนเขียน
- **ห้าม** build Chromium/full image หรือแทนที่แอปที่ติดตั้ง **โดยอัตโนมัติ** — ผู้ใช้สั่ง build เอง
- **แพ็กเกจต้องน้อยที่สุด (minimal):** ใช้ explicit package list เท่านั้น ห้าม comps group
  (`dnf group install` ดึง default ทั้งชุด) และ **ห้ามเพิ่ม/เปลี่ยน/ลบแพ็กเกจเอง
  โดยไม่ถามผู้ใช้ก่อน** — ทุกตัวต้องมีเหตุผล + ผลกระทบถ้าไม่ลง และบันทึกใน
  [`docs/package-policy.md`](package-policy.md)
- ไม่สรุป goal เสร็จจนผ่านเกณฑ์ฮาร์ดแวร์; fixture/ค่า FPS ที่ร้องขอไม่ใช่หลักฐาน 60 FPS
- พาธ card/render node/display ID เป็นของแต่ละเครื่อง ต้อง enumerate ใหม่เสมอ
- ก่อนอ้างผล: ตรวจ build ID, checksum, manifest และสถานะของ run นั้น

## จุดเริ่มอ่านต่อ

1. [`docs/README.md`](README.md) — ดัชนีเอกสาร
2. [`docs/project-status-2026-11-12.md`](project-status-2026-11-12.md) — สถานะล่าสุด
3. [`docs/development-handoff.md`](development-handoff.md) — วิธีต่อ/ย้ายเครื่อง (build คำสั่งเดิมแบบ reproducible)
4. [`HANDOFF.md`](../HANDOFF.md) — งาน TMS DRM/KMS เฉพาะ (protocol markers, จุดอ่านโค้ด, acceptance)
5. [`work.md`](../work.md) — ประวัติและหลักฐานละเอียด ดูรอบ/วันที่ตรงกับหัวข้อ
6. [`docs/installer-defects-2026-11-12.md`](installer-defects-2026-11-12.md) — root cause + fix ของ bug installer (Plymouth crash, step-2 label, step-5 dnf5)
