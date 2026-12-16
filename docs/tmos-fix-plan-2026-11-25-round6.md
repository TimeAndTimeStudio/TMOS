# TMOS — แผนแก้รอบ 6 (2026-11-25)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ด / ยังไม่ build**
> หลักฐานที่ตรวจสอบ:
> - ดิสก์เครื่องจริง `/home/timeandtime/Mounts/TMOS` (boot ล่าสุด `2026-11-25 11:30:49–11:33:18`)
> - ภาพหน้าจอ TMS preview (`media_1795610107392_fd186222.jpg`)
> - วิดีโอบูตเครื่อง `/home/timeandtime/Downloads/video_20261125_193026.webm` (58 วินาที)

---

## เฟส 1 — กดปุ่ม `Super` เปิด Overview ไม่ได้

### 1.1 อาการ
- กดปุ่ม `Super` (แตะปล่อย) บนเดสก์ท็อปหรือขณะใช้งานแอปแล้วไม่เปิดหน้า Overview

### 1.2 สาเหตุแบบละเอียด
1. ใน dconf (`org.gnome.mutter`), ค่า `overlay-key` ถูกปิดไว้ (`''`) เพื่อกันไม่ให้ชนกับ `Super+A`
2. ใน `Extension/topbar-appgrid@local/extension.js` (บรรทัด 935–975) พยายามจับการแตะปุ่ม `Super` เองผ่าน `global.stage.connect('captured-event', ...)` โดยเช็ค `KEY_PRESS` → `KEY_RELEASE` ของ `Clutter.KEY_Super_L` / `KEY_Super_R` ภายใน `< 450ms`
3. **ปัญหาบน GNOME Shell 51 / Wayland**:
   - เมื่อไม่ได้เปิด popup grab ของ Shell และโฟกัสอยู่ที่หน้าต่าง Wayland client (หรือเดสก์ท็อป), Mutter จัดการ key event ระดับ compositor และไม่ได้ส่ง `Super_L` `KEY_PRESS`/`KEY_RELEASE` ผ่าน `global.stage` `captured-event` ในทุกกรณี
   - ขณะเดียวกันเพราะ `overlay-key` ถูกปิดเป็น `''` ทำให้ Mutter ไม่ยิง signal `overlay-key` ด้วย → ผลคือการกด `Super` เดี่ยวๆ เงียบสนิท เปิด Overview ไม่ได้

### 1.3 แนวทางแก้
1. เปิดใช้ `org.gnome.mutter` `overlay-key = 'Super_L'` (ค่ามาตรฐานของ GNOME) เพื่อให้ Mutter จับการแตะ `Super` เดี่ยวๆ ระดับ compositor ได้ 100% ทุกหน้าต่าง โดยไม่ชนกับ `Super+A` หรือ `Super+L` (Mutter แยก chord อัตโนมัติอยู่แล้ว)
2. เชื่อม `global.display.connect('overlay-key', ...)` (หรือปล่อยให้ handler มาตรฐานของ GNOME Shell ทำงาน) โดยถ้า Control Center (`Super+A`) กำลังเปิดอยู่ให้ปิด Control Center ก่อน แทนการเปิด Overview ซ้อน
3. คง logic ใน `captured-event` เฉพาะตอนที่ `menu.isOpen` เพื่อจัดการปิด Control Center เมื่อกด `Super+A` ซ้ำ

### 1.4 เกณฑ์ผ่าน
- แตะปุ่ม `Super` จากหน้าเดสก์ท็อปและจากในหน้าต่างแอป Wayland ใดๆ → เปิด/ปิด Overview ได้ทุกครั้ง
- กด `Super+A` → เปิด/ปิด Control Center ได้ปกติ ไม่ไปเปิด Overview ซ้อน
- กด `Super+L` → ล็อกหน้าจอได้ปกติ

---

## เฟส 2 — `Super+A` ลากสไลเดอร์เสียง/แสงแล้วปิดหน้าไปเลย (ไม่เห็นสไลเดอร์ OSD ล่าง)

### 2.1 อาการ
- เปิด `Super+A` แล้วลากสไลเดอร์เสียงหรือแสง → กล่อง Control Center หายไปทั้งหน้าและปิดตัวเองไปเลย โดยไม่มีกล่องสไลเดอร์ OSD ด้านล่างขึ้นมาให้ดู

### 2.2 สาเหตุแบบละเอียด
1. ในรอบ 5 เราเพิ่ม `_hookControlCenterSliders(menu)` ใน `Extension/topbar-appgrid@local/extension.js` (บรรทัด 1083–1113):
   - ตอน `drag-begin` สั่ง `menu.actor.opacity = 0` (ทำให้กล่อง Control Center หายไปจากจอทันที)
   - ตอน `drag-end` สั่ง `menu.close()` (ปิดกล่อง Control Center ทันทีเมื่อปล่อยเมาส์)
2. **จุดที่ผิดพลาด**: ใน GNOME Shell การลาก `Slider` ภายใน Quick Settings **ไม่ได้เรียก `Main.osdWindowManager.show(...)` ให้อัตโนมัติ** (GNOME จะแสดง OSD ล่างเฉพาะตอนกดปุ่มคีย์บอร์ด Volume/Brightness Up/Down เท่านั้น)
3. ผลลัพธ์คือเมื่อเริ่มลาก: กล่อง Control Center ถูกซ่อนเป็น `opacity = 0` + ไม่มี OSD ล่างโผล่ขึ้นมา → ผู้ใช้จึงเห็นเหมือนหน้าต่างปิดหายไปเฉยๆ

### 2.3 แนวทางแก้ (ยืนยันแล้ว: ค้างกล่อง Super+A ไว้ห้ามปิด + ไม่ต้องแสดง OSD ล่าง)
1. **ห้ามซ่อนและห้ามปิดกล่อง Super+A ตอนลากสไลเดอร์**:
   - ถอด `menu.actor.opacity = 0` ใน `drag-begin` และถอด `menu.close()` ใน `drag-end` ออก
   - ไม่ต้องสั่งแสดง OSD ล่างขณะลาก
2. **หยุดกระพริบ/วาปขณะลาก**:
   - คง `this._controlCenterSliderDragging = true` + หยุด timer `_scheduleCenterControlCenter()` ระหว่าง `drag-begin` → `drag-end` เพื่อไม่ให้ `_reposition` หรือ timer 50ms ไปแก้ `translation_x/y` ระหว่างลาก
   - เมื่อ `drag-end` ให้ปลด `this._controlCenterSliderDragging = false` และคงกล่อง Super+A เปิดค้างไว้ตามปกติ

### 2.4 เกณฑ์ผ่าน
- ลากสไลเดอร์เสียง/แสงใน `Super+A` แล้วกล่อง Super+A **เปิดค้างไว้ไม่ปิดและไม่หายไป**
- ไม่มีอาการกระพริบ/วาปขณะลาก และไม่เด้ง OSD ล่างมาซ้อน

---

## เฟส 3 — TMS preview ยังกลับหัว + แสดงแค่มุมซ้ายบน (ตามภาพที่ส่งมา)

### 3.1 อาการ
- จากภาพ `media_1795610107392_fd186222.jpg`: หน้าต่าง TMS แสดง preview **กลับหัว (Y-flip)** และแสดงเฉพาะ **มุมซ้ายบน** เหมือนเดิมไม่เปลี่ยนแปลง

### 3.2 สาเหตุแบบละเอียด (ยืนยัน 100% จากดิสก์ `/home/timeandtime/Mounts/TMOS`)
1. ตรวจไฟล์บนดิสก์เครื่องจริง N100:
   ```
   -rwxr-xr-x. 1 root root 154443056 Nov 24 09:51 /home/timeandtime/Mounts/TMOS/opt/tmos/apps/tms/tms
   ```
   **Binary `tms` ที่ถูกติดตั้งลงอิมเมจยังเป็นไฟล์เก่าของวันที่ `Nov 24 09:51`** (ก่อนที่เราจะแก้ `tma_kms_preview.cc` ในวันที่ `Nov 25 16:08`!)
2. ตรวจไฟล์ฝั่งโฮสต์ใน `TMOS-data/output/apps/TMS/`:
   ```
   -rw-r--r--. 1 timeandtime timeandtime 67495497 Nov 24 09:51 tms-1.0.0.tar.gz
   ```
   สาเหตุคือตอนที่เรา build `ninja -C .../out/Default tma` และรัน `package_tma.sh`, มันไม่ได้อัปเดต tarball `TMOS-data/output/apps/TMS/tms-1.0.0.tar.gz` (ซึ่งต้องแพ็กผ่าน pipeline ของ `App/TMS` หรือคัดลอก binary ใหม่เข้าไปสร้าง `tms-1.0.0.tar.gz` ใหม่)
3. เมื่อรัน `./build.sh` เพื่อสร้าง USB image, สคริปต์ระบุว่า *"other app archives are reused"* จึงนำ `tms-1.0.0.tar.gz` ตัวเก่า (`Nov 24 09:51`) ใส่ลงอิมเมจไปทั้งหมด โค้ดที่เราแก้ใน `App/TMA/tma/browser/tma_kms_preview.cc` (`kBottomLeft_GrSurfaceOrigin` + `layer_->bounds().size()`) จึง **ยังไม่เคยถูกนำไปรันบนเครื่องจริงเลย**

### 3.3 แนวทางแก้
1. แพ็ก `tms` binary ตัวใหม่ที่ build แล้วจาก `/home/timeandtime/chromium/src/out/Default/tms` เข้า `TMOS-data/output/apps/TMS/tms-1.0.0/` และสร้าง `tms-1.0.0.tar.gz` ใหม่ (ผ่านสคริปต์ build/package ของ `App/TMS` เพื่อให้ checksum/โครงสร้างถูกต้อง)
2. ตรวจสอบ timestamp และ sha256 ของ `tms` ใน `tms-1.0.0.tar.gz` ว่าตรงกับ binary ตัวใหม่ก่อนสั่ง `./build.sh`
3. หลัง build USB image ตรวจในอิมเมจว่า `/opt/tmos/apps/tms/tms` เป็นไฟล์ใหม่จริง

### 3.4 เกณฑ์ผ่าน
- `/opt/tmos/apps/tms/tms` ในอิมเมจเป็น binary ใหม่ที่รวม patch `tma_kms_preview.cc` แล้ว
- เปิด TMS capture หน้าจอ: preview แสดง **เต็มกรอบและถูกหัว** (ไม่กลับหัว ไม่ crop มุมซ้ายบน) และไฟล์ที่อัด/สตรีมยังปกติ

---

## เฟส 4 — Plymouth ขึ้นช้า + มีการกระพริบ 1 รอบ (ตามวิดีโอและ journal)

### 4.1 อาการ
- จากวิดีโอ `/home/timeandtime/Downloads/video_20261125_193026.webm` และ journal ของเครื่องจริง N100:
  - ช่วงบูตก่อนถึง TMOS splash รู้สึกว่า Plymouth ขึ้นช้า
  - ระหว่างแสดง Plymouth มีอาการ **กระพริบ/จอดำ 1 รอบ** ก่อนจะกลับมาแสดงต่อแล้วเข้า GDM

### 4.2 สาเหตุแบบละเอียด (ยืนยัน 100% จาก journal `-b 0` ใน `/home/timeandtime/Mounts/TMOS`)
ดู timeline จริงจาก kernel/systemd journal ของเครื่อง N100:
```
11:30:49  kernel: [drm] Initialized simpledrm 1.0.0 for simple-framebuffer.0 on minor 0
11:30:49  dracut-cmdline: rd.driver.pre=nvme rd.driver.pre=simpledrm
11:30:50  systemd[1]: Started plymouth-start.service (เริ่มวาดบน simpledrm ใน 1 วิ)
11:30:51  plymouth-switch-root.service finished
11:31:02  switch-root เสร็จ (ใช้เวลา ~11 วินาทีใน initrd)
11:31:04  kernel: [drm] Initialized i915 1.6.0 for 0000:00:02.0 on minor 1
11:31:04  kernel: fbcon: i915drmfb (fb0) is primary device   ← จุดที่จอ "กระพริบ 1 รอบ"!
11:31:06  systemd[1]: Received SIGRTMIN+20 from PID 341 (plymouthd) (Plymouth วาดใหม่บน i915)
11:31:09  tmos-plymouth-retain.service → GDM (11:31:18)
```
แยกสาเหตุได้ 2 ข้อชัดเจน:
1. **สาเหตุที่กระพริบ 1 รอบ (11:31:04)**:
   - เพราะ `/etc/plymouth/plymouthd.conf` ตั้ง `UseSimpledrm=1` และ dracut บังคับ `rd.driver.pre=simpledrm` ทำให้ Plymouth เปิดจอด้วย `simpledrm` ตั้งแต่ `11:30:50`
   - แต่ไดรเวอร์การ์ดจอจริง **`i915` ไม่ได้โหลดตั้งแต่ตอน initramfs** — มันเพิ่งมาโหลดหลัง `switch-root` ตอน `11:31:04` แล้วทำการ **modeset + ถอด `simpledrm` ออกเพื่อยึด `fb0` เป็น `i915drmfb`**
   - จังหวะที่ `i915` ถอด `simpledrm` และรีเซ็ต display pipeline นั่นแหละที่ทำให้จอ **กระพริบ/ดำ 1 รอบ** แล้ว Plymouth ค่อยวาดใหม่บน `i915` ตอน `11:31:06`!
2. **สาเหตุที่รู้สึกว่า Plymouth ขึ้นช้า**:
   - ช่วงก่อน `11:30:49` คือเวลาของ UEFI firmware + GRUB loader (~17 วิ) ที่ GRUB ไม่ได้วาดรูปใดๆ (และ firmware เคลียร์ OEM logo ออกก่อนส่งต่อ)
   - บวกกับช่วง initrd (`11:30:51` → `11:31:02`) ใช้เวลาถึง 11 วินาทีก่อนเข้า userspace

### 4.3 แนวทางแก้
1. **แก้กระพริบ 1 รอบ (ให้ `i915` โหลดตั้งแต่ใน initramfs + เปิด fastboot)**:
   - ตรวจ `tt-install-target` / dracut config ว่า `i915` + firmware (`i915/adlp_dmc.bin`, `tgl_guc_70.bin`, `tgl_huc_7.9.3.bin`) ถูกฝังและ preload (`rd.driver.pre=i915` หรือ `force_drivers+=" i915 "`) ใน initramfs ของเครื่องที่ติดตั้งแล้วหรือไม่ (ถ้า `i915` โหลดตั้งแต่ต้นและใช้ `i915.fastboot=1` จะรับช่วง GOP framebuffer ต่อจาก UEFI โดยไม่ modeset ซ้ำ → **ไม่กระพริบ**)
   - เมื่อ `i915` โหลดตั้งแต่ initramfs แล้ว ให้ประเมินการถอด `UseSimpledrm=1` / `rd.driver.pre=simpledrm` เพื่อไม่ให้เกิดการสลับ renderer กลางทางระหว่าง `simpledrm` → `i915`
2. **แก้ช่วง loader ที่รู้สึกว่าขึ้นช้า**:
   - ถ้า firmware ASUS ยังเคลียร์ OEM logo ช่วง GRUB loader ให้ใช้ GRUB theme แสดง `tmos-grub.png` (ไม่มี boot menu) เพื่อให้เห็นโลโก้ TMOS ตั้งแต่ช่วง loader แทนจอดำ/เทา 10 วิ

### 4.4 เกณฑ์ผ่าน
- บูตเครื่อง N100 จากเปิดเครื่องจนถึง GDM **ไม่มีการกระพริบ/จอดำกลางทาง** (ตรวจจาก journal ว่า `i915` โหลดก่อน `plymouth-start.service` และไม่มีการสลับ `simpledrm` → `i915` กลางทาง)
- ช่วง loader ไม่ค้างจอดำ/เทานาน

---

## เฟส 5 — Build และทดสอบบนเครื่องจริง N100

1. อัปเดต `tms-1.0.0.tar.gz` ด้วย binary ใหม่จาก `App/TMA`
2. รัน `bash build/preflight-tests.sh` ให้ผ่าน 100%
3. รัน `./build.sh` สร้าง USB image ใหม่และตรวจยืนยัน:
   - `/opt/tmos/apps/tms/tms` เป็น binary ใหม่
   - `extension.js` มี fix `Super` overview และ `Super+A` OSD slider
   - initramfs ของ target รวม `i915` early KMS
4. ทดสอบบน N100 ครบทั้ง 4 ข้อ: กด `Super` เปิด Overview, `Super+A` ลากสไลเดอร์, TMS preview เต็มจอถูกหัว, และวิดีโอบูตเครื่องไม่มีกระพริบ
