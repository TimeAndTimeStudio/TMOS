# TMOS project status — 2026-11-12

สรุปจาก source tree, build log, output manifest และการตรวจ release ล่าสุด แยกผล build ออกจากผลติดตั้งและทดสอบฮาร์ดแวร์

## ผลล่าสุด

| ส่วน | สถานะ | หลักฐาน/ข้อจำกัด |
|---|---|---|
| TMB browser UI | Chromium shell ถูก incremental build และแพ็กใหม่ | `tmb-bin` ใน build output กับ archive hash ตรงกัน; ไม่ได้แทนที่ TMB ในเครื่องพัฒนา |
| Fedora 45 image | Build ใน Fedora 45 Cloud guest ผ่าน KVM และ USB verifier ผ่าน | Release image เดียว, SHA-256 ตรวจตรง; ยังไม่ได้ติดตั้ง image ใน VM แยกจน first boot |
| Fedora/media versions | Fedora 45, Mesa 26.3.0, FFmpeg n8.1.3, libva 2.24.1, GmmLib 22.10.2, Intel media 26.3.5 | ดู `build-manifest.json` ของ release เป็นค่าหลัก |
| manifest finalizer | แก้พาธ Intel Mesa manifest จาก `usr/share` เป็น `share` | Regression test เพิ่มแล้ว; image รอบนี้กู้จาก guest หลัง image verifier ผ่านและตรวจซ้ำก่อนเผยแพร่ |
| TMB Google UI links | ถอดรายการ browser-owned links ตาม `tmb-google-ui-links.md` รวม “Try deleting your cookies” | ไม่ได้บล็อก URL Google ในเว็บที่ผู้ใช้เปิด และยังไม่ใช่การรับรองว่าทุก Google URL ใน upstream ถูกลบ |
| OpenCL / GPU | มี source และผลทดสอบแยกก่อนหน้า | Image release นี้ยังไม่มีผลทดสอบ AMD/Intel GPU, VA-API หรือ OpenCL จริง |
| Install / boot | USB layout ผ่าน verifier | ยังต้องบูตจาก image และทดสอบ installer/first boot แยกต่างหาก |

## Release ปัจจุบัน

- Image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
- SHA-256: `8a216d71d3e932fc6aa10b0779ad748463529bbe93e8b27f0062925c9b2b97e4`
- Manifest: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/build-manifest.json`
- TMB archive: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz`
- TMB shell SHA-256: `fd233b832fd9371e3878abffdc2dafc40abc2df2d35a9225070fd5e6a54e6efc`
- Image guest log: `/home/timeandtime/Documents/EDIT/TMOS-data/work/TMOS/qemu-build/20261112T022432Z-22045/guest-build.log`
- TMB compile log: `/home/timeandtime/Documents/EDIT/TMOS-data/log/TMA/build/20261112-091133-17745/output.log`

ตัว image ผ่าน `build/verify-usb.sh`, `build/usb-image.cjs check` และ SHA-256 check. ในโฟลเดอร์ release มีไฟล์ `.img` หลักหนึ่งไฟล์เท่านั้น. การแทน image ใช้ temp file แล้ว rename หลังตรวจ; sidecar checksum และ manifest ถูกเผยแพร่ตามลำดับ ไม่ได้เป็น transaction atomic ชุดเดียว

## งานถัดไป

1. บูต release image ใน QEMU/KVM installer-test VM จากนั้นติดตั้งแบบ offline และทดสอบ first boot ของ GNOME, Minimal และ Server ตามที่ build รองรับ
2. ทดสอบ Fedora 45 GNOME 51 extension จริง: Overview, panel/tray, wallpaper, lock/unlock, Polkit และ disable/enable
3. ทดสอบ AMD RX 6600 และ Intel N100/HD 2500 แยกกัน: KMS, VA-API, OpenCL เฉพาะ AMD, เปิดแอปและเก็บ stderr/log
4. ทำ regression ของ TMB บน GUI จริงสำหรับ error page, About, extension/settings และดาวน์โหลด ตรวจว่า file chooser/show-in-folder ยังทำงาน
5. ตรวจให้ URL inventory ปัจจุบันตาม source tree หลังแก้ endpoint หรือ Chromium UI patch

ข้อกำหนด TMS DRM/KMS acceptance และงานค้างเฉพาะ media engine ยังคงอยู่ใน [HANDOFF.md](../HANDOFF.md) และส่วน TMS ใน [work.md](../work.md); ผล image build นี้ไม่ได้ปิด hardware acceptance ของ TMS

## เอกสารที่อ่านต่อ

- [คู่มือพัฒนาต่อและย้ายเครื่อง](development-handoff.md)
- [วิธี build image Fedora](fedora-image-build.md)
- [การถอดลิงก์ Google จาก TMB](tmb-google-ui-links.md)
- [ดัชนีเอกสาร](README.md)
