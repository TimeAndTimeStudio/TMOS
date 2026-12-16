# แผนแก้ไขรอบถัดไป — OSD / Flicker / Sudo dots / Hover dots / VM test Mesa

วันที่: 2026-11-22
สถานะ: **แผน — ยังไม่ลงมือแก้ตามเอกสารนี้**
บริบท: image ล่าสุดกำลัง build ด้วยข้อจำกัด GPU เฉพาะ RX 6600 (amdgpu) และ N100 (i915)

---

## 1) ปัญหาที่ผู้ใช้แจ้ง

1. เลื่อนปรับเสียงแล้ว UI วาบ/หาย
2. เลื่อนปรับเสียงแล้วมีแถบระดับ (แสง/เสียง) โผล่ล่างกลางจอ — ต้องการเอาออก
3. sudo/polkit ยังเป็นจุดวงกลม — ต้องเป็นจุดสี่เหลี่ยม
4. ต้องการ Mesa สำหรับทดสอบใน VM (แยกจาก image ที่ปล่อย)
5. พิมพ์รหัสแล้วเอาเมาส์เล็งช่องรหัส จุดสี่เหลี่ยมขยับชิด/ห่างสลับกัน — ต้องนิ่ง
6. เขียนแผน .md ก่อนแก้ (เอกสารนี้)

---

## 2) สาเหตุที่พบ/สมมติฐาน

### 2.1 UI วาบตอนเลื่อนเสียง
- extension มี timer 50ms (`_centerTimer`) ที่คอยเลื่อน `_boxPointer` มาที่กลางจอ
  ขณะเปิด Control Center
- ขณะลากสไลเดอร์เสียง ขนาด/ตำแหน่ง popup เปลี่ยน ทำให้ `_reposition`
  และ timer แย่งกันเลื่อน → popup กระตุก/วาบ
- OSD ของเสียง/แสงก็เด้งขึ้น-ลงระหว่างลาก อาจถูกมองเป็น UI วาบ

### 2.2 OSD ล่างกลางจอ
- GNOME Shell แสดง OSD ผ่าน `Main.osdWindowManager`
  (`volume.js` → `showAll`, `shellDBus.js` → `showOne/showAll`)
- ยังไม่มีโค้ดปิด OSD ใน TMOS

### 2.3 sudo/polkit ยังวงกลม
- extension patch `PolkitAgent.Component._onInitiate` แล้ว style
  `_currentDialog._passwordEntry` แต่:
  - เครื่องที่ผู้ใช้ทดสอบอาจเป็นระบบติดตั้งเก่าที่ยังมีบั๊ก `visible`
    (extension ถูก disable → injection ถูกถอด)
  - polkit dialog อาจสร้าง entry หลัง `_onInitiate` (async) ทำให้ patch พลาด
- ต้องมี watcher ที่ครอบทุก `St.PasswordEntry` ใน dialog ไม่พึ่ง timing

### 2.4 จุดขยับตอน hover
- มี timer 1s ที่ re-apply glyph/letter-spacing (`_tmosSpacingTimer`)
  ทำให้เกิด relayout เป็นระยะระหว่างพิมพ์
- การคำนวณ center ใช้ `entry.get_parent().width` และ `get_preferred_width`
  ถ้า hover เปลี่ยน border/padding/content box แม้ 1px จุดจะถูกจัดกลางใหม่
- text-changed ถูกเชื่อมหลาย handler (notify::text + text-changed) ทำให้
  set_attributes/center ถูกเรียกซ้ำในเฟรมเดียวกัน
- CSS hover/active เปลี่ยนสีขอบ แต่ต้องกันไม่ให้ width/padding เปลี่ยน

### 2.5 VM test Mesa
- image ที่ปล่อยตัด VM GPU ออกแล้ว (virtio/vmwgfx/qxl/bochs/cirrus/hyperv/vkms)
- ทำให้ QEMU GUI test ทำไม่ได้หลังติดตั้ง
- ต้องการ Mesa/RPM สำหรับ VM **แยกจาก release** เพื่อใช้ทดสอบ UI เท่านั้น

---

## 3) แนวทางแก้

### 3.1 หยุด flicker ตอนลากสไลเดอร์
- ลบ `_centerTimer` 50ms ที่วนตลอดเวลา
- จัดกลาง **ครั้งเดียวตอนเปิด** หลัง layout นิ่ง (คำนวณขนาด preferred ของ
  `_boxPointer`) แล้วไม่ขยับอีกขณะเปิด
- ถ้าจำเป็นต้อง recenter เมื่อ content เปลี่ยน ให้ทำเมื่อ:
  - ขนาดเปลี่ยน > 4px และ
  - ไม่มี pointer button กดอยู่ (กันลากสไลเดอร์)
- เก็บ opacity 255 หลังเผยครั้งแรก; ห้ามตั้ง opacity 0 ซ้ำขณะเมนูเปิด
- ตรวจว่า `_ensureControlCenterExtras()` ไม่ทำงานซ้ำจน grid relayout

### 3.2 ปิด OSD
- บันทึก original methods ของ `Main.osdWindowManager` (`show`, `showAll`,
  `showOne`, `hideAll`) แล้ว override เป็น no-op + `hideAll()`
- ซ่อน actor ของ OSD ทุกจอ (`_osdWindows`) และ `Main.osdMonitorLabeler`
- คืนค่าใน `disable()`
- ครอบทั้งเสียง/แสง เพราะเรียกผ่าน `osdWindowManager` เส้นทางเดียวกัน

### 3.3 Sudo/polkit จุดเหลี่ยม (robust)
- คง patch `Component._onInitiate` แต่เพิ่ม watcher:
  - ทุกครั้งที่ `Main.uiGroup` มี actor ใหม่ หรือ `system-modal-opened`
    ให้สแกน recursive หา `St.PasswordEntry`
  - เรียก `_stylePasswordEntry()` + `_watchPasswordEntry()`
  - ใช้ flag กันซ้ำ (`_tmosPasswordWatched`)
- ตรวจว่า extension enable จริง (บั๊ก `visible` แก้แล้ว)
- เพิ่ม CSS `caret-color: transparent` กับ `.prompt-dialog-password-entry`
- Test: `sudo -k; sudo -v` แล้ววัด hìnhจุด (ต้องเป็นสี่เหลี่ยม ไม่มี caret)

### 3.4 จุดนิ่งตอน hover/พิมพ์
- **ลบ `_tmosSpacingTimer` 1s** (ตัวที่ทำให้ relayout เป็นระยะ)
- เหลือ handler เดียว: `text-changed` → set glyph/letter-spacing + center ครั้งเดียว
- ลบ handler ซ้ำ (`notify::text` บน text/entry) ที่ทำให้ apply หลายครั้ง
- ใช้ความกว้างคงที่ของ `_entryArea` (440px) เป็นฐานคำนวณ center
- บังคับ `border-width: 1px`, `padding: 0` เท่ากันทุก state (base/hover/active)
  เปลี่ยนเฉพาะสี
- ถ้า St รองรับ `letter-spacing` ใน CSS ให้ใช้ CSS แทน Pango attribute
  (เสถียรกว่า); ถ้าไม่รองรับ คง Pango แต่ไม่ re-apply เป็นระยะ
- Test: วัดตำแหน่งจุดทุก keystroke, hover เข้า/ออก, กด Confirm
  (ต้องเท่ากัน ±1px และ gap คงที่ 29px)

### 3.5 VM test Mesa (แยกจาก release)
- สร้างสคริปต์/แพ็กเกจทดสอบ `build/build-vm-test-mesa.sh`:
  - build Mesa ด้วย `gallium-drivers=virgl,svga,radeonsi,iris,llvmpipe`
  - package เป็น `tmos-vm-test-mesa.tar.gz` (ไม่ใส่ใน image/repo/packages)
- เตรียม kernel modules VM (`virtio_gpu`, `vmwgfx`, `qxl`, `bochs`,
  `cirrus-qemu`) สำหรับ test disk โดยคัดลอกจาก kernel RPM/ระบบก่อนลบ
- สคริปต์ `tests/qemu/vm-gpu-test/install.sh`:
  - ติดตั้ง Mesa test + modules ลง **test disk เท่านั้น**
  - ลบ/comment blacklist VM GPU ใน test disk
  - rebuild initramfs ของ test disk ด้วย `--force-drivers virtio_gpu`
- ห้าม artifact นี้เข้า `media.squashfs`, `repo/packages`, หรือ preflight ของ release
- Test: QEMU `-device virtio-vga` กลับมาใช้ทดสอบ UI ได้

### 3.6 ตรวจ extension ยัง enable
- ตรวจ log `topbar-appgrid: ...` และ `Main.extensionManager`
- ถ้า enable ไม่ผ่าน ให้แก้ก่อน; ปัญหา OSD/polkit/dots จะตามมา

---

## 4) แผนทดสอบ (ต้องผ่านทุกข้อ)

### 4.1 Control Center + OSD
- Super+A เปิด/ปิด 5 ครั้ง; วัดตำแหน่ง popup เฟรมแรก/หลัง 300ms
- ลากสไลเดอร์เสียงจากซ้าย→ขวา→ซ้าย ด้วยเมาส์:
  - เก็บภาพต่อเนื่อง 30 เฟรม
  - assert popup x/y คงที่ (ไม่กระตุก) และ UI ไม่หาย
- ปรับเสียง/แสงด้วยคีย์:
  - assert **ไม่มี OSD** ล่างกลางจอ (ภาพไม่มี `.osd-window`)
- วัด clock gap 12px, ไม่มี Dark Style, slider เหลี่ยม

### 4.2 Sudo/polkit
- เปิด terminal → `sudo -k; sudo -v`
- ภาพ dialog: จุด `■` เหลี่ยม, ไม่มี caret, ระยะห่างคงที่
- กด Cancel/ยืนยัน ตรวจไม่มี artifact

### 4.3 GDM dots
- cold boot: GDM ขึ้นหน้า Password
- พิมพ์ 1,3,5 ตัวอักษร; ทุกครั้งเอาเมาส์ชี้/ออกจากช่อง
  - วัด center/gap: ต้องเท่ากัน ±1px
- กด Confirm: จุด x ไม่ขยับก่อน/ระหว่าง/หลัง
- รอ 5s: gap คงที่
- ภาพหลักฐาน: `dots-<n>-<state>.png` + ค่าพิกเซลใน `result.json`

### 4.4 VM test Mesa
- ติดตั้ง test disk จาก image สุดท้าย
- ติดตั้ง `tmos-vm-test-mesa` + VM modules
- บูต QEMU `-device virtio-vga`; ตรวจ GDM/Control Center/OSD/polkit/dots
- ตรวจว่า release image (ไม่ใช่ test disk) **ไม่มี** artifact นี้

### 4.5 Regression
- RX 6600/N100 policy: target มีเฉพาะ amdgpu หรือ i915
- ไม่มี VM GPU drivers ใน release
- preflight + build ผ่าน

---

## 5) ลำดับงาน
1. อนุมัติแผน
2. แก้บน test disk: OSD → flicker → dots hover → polkit watcher
3. ทดสอบ matrix 4.1–4.3
4. สร้าง VM test Mesa + สคริปต์ติดตั้ง test disk
5. sync source + preflight + build
6. ติดตั้ง image ใหม่ ตรวจซ้ำ + ตรวจ release ไม่มี VM GPU
7. อัปเดต docs + สรุปหลักฐาน

## 6) ความเสี่ยง/ย้อนกลับ
- สำรองไฟล์ก่อนแก้ (`cp -a` ไป `/tmp/opencode/backup-...`)
- การปิด OSD ต้องคืนค่าใน `disable()` เพื่อไม่ให้ค้างเมื่อ extension ถูกปิด
- การลบ timer อาจทำให้ spacing ยุบอีก → ต้องมี test พิมพ์+รอ 5s ทุกครั้ง
- VM test Mesa ต้องไม่หลุดเข้า release; เพิ่ม preflight ตรวจว่าไม่มี
  `virgl/svga/virtio_gpu_dri` ใน `repo/packages` หรือ `media.squashfs`

## 7) คำถามที่ต้องยืนยัน
1. OSD ที่ให้เอาออกคือทั้งเสียงและแสง ใช่ไหม (แผนนี้ปิดทั้งหมด)
2. VM test Mesa ให้เก็บเป็น artifact ในเครื่อง build หรือสร้างเป็น test image แยก?
   (แผนนี้ทำเป็น tarball/RPM + สคริปต์ติดตั้ง test disk)
3. ต้องการให้ Super+A ยังเปิด Control Center และ Super เปิด Overview ตามเดิมใช่ไหม