# TMOS — แผนแก้ TMS Preview กลับหัว + 60 FPS (2026-11-25)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ด / ยังไม่ build**

---

## 1) ทำไม TMS Preview ยังกลับหัว (ทั้งที่มีการแก้ `kms-gpu-compositor.c` แล้ว)

### 1.1 สาเหตุ
1. ในรอบล่าสุด เราแก้ `App/TMS/src/media/kms-gpu-compositor.c` (พลิก `bottom`/`top` ใน OpenGL FBO) และแพ็ก `App/TMS/src/` ลง `tms-1.0.0.tar.gz` **แต่ยังไม่ได้สั่ง rebuild binary `tms-kms-media` ใหม่** (หรือ `build-tms-kms-rpm.sh` ใช้ source/RPM ที่ยังไม่ได้อัปเดต)
2. หรือหาก `tms-kms-media` ถูก compile ใหม่แล้ว แต่ `tma_kms_preview.cc` ถูกตั้งเป็น `kTopLeft_GrSurfaceOrigin`:
   - ถ้า `kms-gpu-compositor.c` ยังเป็นตัวเก่า (bottom-left) + `tma_kms_preview.cc` เป็น `kTopLeft_GrSurfaceOrigin` → **preview กลับหัวเหมือนเดิม**
   - ถ้าแก้ `kms-gpu-compositor.c` แล้ว rebuild `tms-kms-media` จริง → **ทั้งไฟล์ที่อัดและ preview จะถูกหัวพร้อมกัน**

### 1.2 แนวทางแก้
1. ตรวจสอบ `tms-kms-media` ที่ติดตั้งในอิมเมจ (`/usr/bin/tms-kms-media` หรือ `/opt/tmos/apps/tms/`) ว่าถูก compile จาก `kms-gpu-compositor.c` ตัวล่าสุดจริงหรือไม่
2. แยกแก้ให้ชัดเจน:
   - **ฝั่ง `kms-gpu-compositor.c`**: พลิกแกน Y ตอนวาดลง FBO (`bottom = 2.f * p->dst_y / source_height - 1.f`, `top = 2.f * (p->dst_y + p->dst_h) / source_height - 1.f`) แล้ว **rebuild `tms-kms-media` RPM/binary** ให้เรียบร้อย
   - **ฝั่ง `tma_kms_preview.cc`**: คง `kTopLeft_GrSurfaceOrigin` (ตรงกับ FBO ที่พลิกแล้ว)

---

## 2) TMS 60 FPS คืออะไร / ทำไมยังเห็น 30 FPS หรือไม่ทำงาน

### 2.1 สาเหตุ
1. **การตั้งค่า Target FPS ของ TMS**:
   - `App/TMS/web/js/app.js` และ `App/TMS/src/scenes/desktop-capture.js` มี preset `1080p30` (30 FPS) และ `1080p60` (60 FPS)
   - ถ้ามีไฟล์ config เดิมบันทึกไว้ (เช่น `quality: '1080p30'`) หรือหน้าเว็บส่ง `1080p30`, backend จะรัน `tms-kms-media --preview <display> 30` ทำให้แสดง `Target 30 FPS`
   - แต่ถ้า `kms-samples` วิ่ง `60/s` (ตาม refresh rate จอ `60.00 Hz`) ตัว `composed` และ `preview` จะถูกจำกัดตาม `Target FPS` ที่ส่งให้ `tms-kms-media`
2. **ในรอบล่าสุด**: เราเปลี่ยน default ใน `app.js`, `index.html`, และ `desktop-capture.js` เป็น `1080p60` / `60` แล้ว (แต่ต้องให้ config เก่าไม่ override กลับเป็น `1080p30`)

### 2.2 แนวทางแก้ (ยืนยันแล้ว: Lock 1080p 60fps เท่านั้น — เอา 30fps ออกทั้งหมด)
1. เอาตัวเลือก `30 FPS` (`1080p30`, `720p30` ฯลฯ) ออกจาก UI (`App/TMS/web/`), preset ใน `App/TMS/web/js/app.js`, และ `App/TMS/src/scenes/desktop-capture.js`
2. บังคับใช้ **1080p 60fps** (`1080p60` / `60`) เป็นค่าเดียวทั้งการ **อัด (record)**, **สตรีม (stream)**, และ **preview**
3. ถ้ามีไฟล์ config เก่าที่บันทึก `30` หรือ `1080p30` ค้างไว้ ให้บังคับ override เป็น `1080p60` / `60` ทันที
