# รายงานผลทดสอบ UI

วันที่: 2026-11-21
สถานะ: ทดสอบ source/automated tests และ build image แล้ว

## 1) TMS error ที่พบ

Journal ของ TMOSa:

```text
tms-kms-broker[664]: KMS capture plane selection failed:
connector=393 crtc=152 crtc_fb=394 planes=18 compatible=6 active=2
exported=2 primary=1 details=[...]
```

สรุป: TMS เลือกจอแล้ว broker หา KMS plane ที่เข้ากันไม่สำเร็จ
เป็นปัญหาของ KMS broker ไม่เกี่ยวกับการแคปหน้าจอของ GNOME

## 2) ภาพหน้าจออ้างอิง

ไฟล์ทดสอบ:

```text
/tmp/tmf-frame4.png
/tmp/tmf-frame5.png
/tmp/tmf-frame6.png
```

ขนาด 3840×1080 (สองจอต่อกัน)

สิ่งที่เห็นใน frame6:
- ซ้าย: หน้าต่าง TMB/TML และ Minecraft launcher โดยมี TMB อยู่ด้านหน้า
- ขวา: TMC App Center แสดงการ์ด TMB, TMF, TMT, TMV, WorkUSB-ng, XTerm
- หน้าต่าง TMF ไม่ได้อยู่ด้านหน้าสุด จึงยังไม่เห็น horizontal rail ชัด ๆ

## 3) สิ่งที่ยืนยันได้จาก source/test

- TMF:
  - `hscroll.js` สร้าง rail และคลิก track แล้ว `scrollLeft = target`
  - `table-wrap` และ `partition-table-wrap` ใช้ rail นี้
  - test `test-tmf-horizontal-scrollbar.cjs` ผ่าน
- TMB:
  - patch script มี `ScrollToThumbPosition(position, true)` ทั้งแนวตั้ง/แนวนอน
  - patch search icon ไม่ซ่อนขณะพิมพ์
  - test `test-tmb-scrollbar-jump.cjs` ผ่าน
- GNOME extension:
  - `set_password_char(0x25AA)` + Pango letter spacing
  - square menu/entry/dialog selectors
  - test `test-tmos-extension-password-input.cjs` ผ่าน
- `build/preflight-tests.sh` ผ่านทั้งหมด

## 4) การแก้ TMS KMS plane selection

แก้ `App/TMS/src/kms/tms-kms-broker.c` ให้ snapshot เฉพาะ:

- plane ที่ compatible กับ CRTC
- plane ที่ active (crtc_id/fb_id ตรง)
- ไม่รวม cursor plane

เพราะ cursor/inactive plane เปลี่ยนระหว่าง export ได้ ทำให้ sample ที่จริงถูกต้อง
ถูกปฏิเสธด้วย `plane selection failed`

build TMS KMS RPM ใหม่แล้ว (`tmos-tms-kms.rpm`) และใส่เข้า image แล้ว

## 5) ผล build ล่าสุด

- TMB build + package ผ่าน; bundle ใหม่เข้า image
- TMF web bundle repack ผ่าน (manual bundle update)
- TMS KMS RPM build ผ่าน; broker fix เข้า image
- TMS app bundle ไม่ได้ rebuild เพราะ TMA compile error; UI ไม่ได้แก้
- image build ผ่าน 20/20
- SHA-256: `5a175571c9a8f5ce107d6acfb6f550df47fd4430dbb7cf06a9a289faf9692f16`

## 6) ข้อจำกัด

- TMB binary ใหม่ยังไม่ได้ทดสอบ interaction จริงบนหน้าจอ
- TMF horizontal rail ยังไม่เห็นในหน้าต่างแยก เพราะหน้าต่างอื่นบังอยู่
- TMS app binary เก่า; เฉพาะ KMS broker RPM ที่แก้
- TMS KMS plane fix เข้า image แล้ว แต่ยังไม่ได้ทดสอบเลือกจอจริงบนเครื่อง