# แผนแก้ไข TMOS UI / บูต / Control Center / GDM / TMC / TMF

วันที่: 2026-11-22
สถานะ: **แผน — ยังไม่ลงมือแก้ตามแผนนี้**

เป้าหมายรวม: แก้ทุกข้อที่ผู้ใช้แจ้ง ให้ผ่านการทดสอบที่ดักได้ทุกเส้นทาง
แล้วจึงเอาการรองรับการ์ดจอ VM ออกจาก image เป็นขั้นสุดท้าย

---

## 0) ข้อมูลจากการตรวจระบบจริง (`/home/timeandtime/Mounts/TMOS`)

- mount อยู่ที่ `/dev/sdb2` (ext4) เป็นระบบที่ติดตั้งจริง ไม่ใช่ image ใน QEMU
- `etc/plymouth/plymouthd.conf`: `Theme=tmos`, `ShowDelay=0`, `DeviceTimeout=8`
- cmdline: `rhgb quiet ... plymouth.ignore-serial-consoles` (ไม่มี `plymouth.debug`)
- theme: `usr/share/plymouth/themes/tmos/{tmos.plymouth,tmos.script,watermark.png}`
  - `watermark.png` มีขนาดเพียง 551 bytes และ `tmos.script` เป็นสคริปต์ static
    ที่โหลด `watermark.png` ตรง ๆ (ไม่พบ frame/ชุด animation)
- initramfs: `boot/initramfs-7.3.4-300.fc45.x86_64.img` ขนาด 52M แต่ไฟล์เป็น
  `0600 root` → อ่านด้วย user ปกติไม่ได้ (`lsinitrd` = Permission denied)
- journal ของเครื่องจริงอ่านได้ (boot 05:52:01–05:54:29):
  - kernel start `05:52:01.873`
  - `plymouth-start.service` start `05:52:02.303`, started `05:52:02.372`
  - `systemd-udevd` ใน initramfs ใช้เวลา ~13 วินาที (`02.113` → `15.077`)
  - switch-root `05:52:15.06`
  - `gdm.service` start `05:52:26.577` → GDM พร้อมหลัง kernel ~25 วินาที
- extension ที่ติดตั้งจริงยังมีบั๊ก `if (visible)` (บรรทัด ~1203) → ดูข้อ 0.1
- GDM overlay ที่ติดตั้งจริงมี auto-select อยู่แล้วใน `_loadUserList`
  (`loginDialog.js` ~2050–2062) แต่ยังมีอาการ user list โผล่ก่อนแล้วค่อยย่อ
- TMC บนเครื่องจริง: `.desktop` ที่ไม่ถูกซ่อนมี 9 แอป TMOS + `Settings`
  (`org.gnome.Settings.desktop`) — ยังไม่พบ Steam ใน mount นี้
- polkit dialog อยู่ใน shell (`polkitAgent.js`) คลาส `AuthenticationAgent`
  ถูก export เป็น `Component` และมี `_currentDialog._passwordEntry`
- extension ที่ติดตั้ง: `usr/share/gnome-shell/extensions/topbar-appgrid@local/extension.js`
  mtime 12:56 (ยังมีบั๊ก `visible`)

### 0.1 บั๊กที่พบระหว่างทดสอบ (สำคัญที่สุด)
`_update()` ใน `Extension/topbar-appgrid@local/extension.js` อ้างตัวแปร `visible`
ที่ถูกลบไปตอนเปลี่ยนให้ซ่อน top bar ตลอด:

```js
this._hideWorkspaceThumbnails();
if (visible)                 // ReferenceError
    this._refreshBlurBackground(true);
```

ผลกระทบ:
- `enable()` throw หลังซ่อน top bar → extension manager เรียก `disable()`
- `disable()` ทำ `this._injections.clear()` → override ทั้งหมดถูกถอดออก
  (AuthPrompt, polkit, workspace radius, ฯลฯ)
- อาการที่ผู้ใช้เห็นจึงแยกกันได้: top bar หาย, Control Center เปิดได้บ้าง,
  แต่ polkit ยังเป็นวงกลม, workspace ยังมน, และบางอย่างทำงานไม่ครบ
- แก้แล้วใน source เมื่อรอบก่อน (`this._refreshBlurBackground(true);`)
  และกำลัง build image ใหม่ (PID 176124) — แต่ **ยังไม่รวมแผนข้ออื่นในเอกสารนี้**

---

## 1) เป้าหมายและเกณฑ์ผ่าน (Definition of Done)

| # | ข้อ | เกณฑ์ผ่าน |
|---|-----|-----------|
| 1 | Plymouth ขึ้นเร็ว | ภาพ logo ปรากฏภายในเวลาที่วัดได้ชัดเจน (ดู 3.1) ไม่มีจุด/จอดำยาว, บันทึกเวลา before/after |
| 2 | TMC ไม่มีแอปแปลก | รายการ `/api/apps` ตรงกับชุดที่อนุมัติ (9 TMOS + ที่กำหนด) ไม่มีรายการซ้ำ/ซ่อนไม่หมด |
| 3 | กล่องเวลาเว้นระยะ Y | ระยะห่างจากปุ่ม/แถวบน ≥ 10px (วัดพิกเซล) และไม่ชิดขอบ |
| 4 | Super+A เปิดกลางจอทันที | เฟรมแรกที่เมนูปรากฏอยู่กลางจอ (x,y ตรงกลาง ±2px) ไม่มีสไลด์จากด้านข้าง, กดครั้งเดียวขึ้นทุกครั้ง |
| 5 | GDM ขึ้นหน้าใส่รหัสเลย | เฟรมแรกของ greeter เป็นหน้า Password (ไม่เห็น user list) หรือเห็นไม่เกิน 1 เฟรม |
| 6 | จุดรหัสไม่ขยับตอน hover | ตำแหน่งจุด (พิกเซล) ก่อน/หลังเอาเมาส์ชี้/ออก เท่ากัน ±1px |
| 7 | กด Confirm แล้วจุดไม่ขยับ x | ตำแหน่งจุดก่อน/ระหว่าง/หลังกด Confirm เท่ากัน ±1px |
| 8 | sudo/polkit เป็นจุดเหลี่ยม | หน้าต่าง sudo แสดง `■` ไม่มีวงกลม ไม่มี caret |
| 9 | Super เดี่ยวเปิด Overview | แตะ Super เปิด, แตะซ้ำปิด, ไม่ชนกับ Super+A/Super+C |
| 10 | ทดสอบครบทุกทาง | test harness + manual matrix ผ่าน, มีหลักฐานภาพ/ไฟล์ครบ |
| 11 | เอารองรับ GPU VM ออก | image ไม่มีไดรเวอร์/โมดูล VM GPU ตามรายการที่อนุมัติ และยังบูตบนฮาร์ดแวร์จริงได้ |

---

## 2) แผนแก้ทีละข้อ

### 2.1 Plymouth ขึ้นช้า (ตรวจ + แก้)
**สมมติฐานที่ต้องพิสูจน์**
1. initramfs ใช้เวลาใน udev ~13s (device/firmware probing) ก่อน switch-root
   ทำให้เห็นจอดำ/โลโก้ช้า แม้ `plymouth-start` จะเริ่มที่ 2.3s
2. ธีม `tmos` ใน initramfs อาจโหลด asset/plugin ไม่ครบ (ยังอ่าน initramfs ไม่ได้)
   ทำให้ plymouthd แสดงผลไม่ต่อเนื่องหรือรอจน switch-root
3. watermark.png เล็กมาก (551 bytes) อาจเป็นภาพ placeholder/โลโก้ความละเอียดต่ำ
   ทำให้ดูเหมือน "ยังไม่ขึ้น"

**สิ่งที่ต้องเก็บก่อนแก้**
- อ่าน initramfs ด้วย root (ต้องขอสิทธิ์ผู้ใช้ หรือทำใน QEMU ที่เราแก้ offline ได้):
  `sudo lsinitrd /boot/initramfs-*.img | grep -E 'plymouth|tmos|script.so'`
- เปิด `plymouth.debug` ชั่วคราว (cmdline) หรือเพิ่ม `plymouth.debug` ใน
  `/etc/plymouth/plymouthd.conf` แล้วอ่าน `/var/log/plymouth-debug.log`
- วัดเวลาจริงด้วยการอัดเฟรม 60fps (QEMU screendump loop หรือกล้อง) แล้วหา
  เฟรมแรกที่มีพิกเซลส้มของโลโก้ + เฟรมที่ GDM ปรากฏ
- ตรวจ `systemd-analyze blame` / journal ว่า 13s อยู่ใน subsystem ใด
  (`udevadm info`, amdgpu firmware, nvme)

**แนวทางแก้ (เลือกตามผลวัด)**
- ถ้า initramfs ไม่มี theme/plugin: เพิ่ม `install_items` ใน dracut conf
  หรือแก้ `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
  ให้คัดลอก `tmos.script`, `watermark.png`, `script.so`, `tmos.plymouth`
  และตั้ง `plymouthd.conf` ใน initramfs ให้ครบ
- ถ้า udev ช้าเพราะ probing: พิจารณา `rd.driver.pre=amdgpu`/blacklist ที่ไม่ใช้,
  ลด `DeviceTimeout` (ทดสอบทีละตัว), ตรวจ firmware โหลดช้า
- ถ้า watermark เป็น placeholder: เปลี่ยน asset เป็นโลโก้ความละเอียดสูง
  (SVG→PNG ตามขนาดจอ) และปรับ `tmos.script` ให้ cache image
- ห้ามรวมหลายตัวแปรในการ build หนึ่งครั้ง (single-variable rule)

**ไฟล์ที่เกี่ยวข้อง**
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target`
- `runtime/config/plymouth/**`, `build/generate-installer-splash.cjs`
- `build/build-initramfs.sh`, `build/build-usb.sh`
- `/etc/plymouth/plymouthd.conf`, dracut conf ใน image

### 2.2 TMC มีแอปแปลก ๆ
**ตรวจก่อน**
- เรียก `/api/apps` ของ TMC บนเครื่องจริง (หรือรัน backend บน host ด้วย
  `XDG_DATA_DIRS=/home/timeandtime/Mounts/TMOS/usr/share`) แล้วเทียบรายการ
- รายการที่คาดไว้จาก mount: TMB, TMC, TMF, TMG, TML, TMS, TMSSH, TMT, TMV, Settings
- เช็ก `~/.local/share/applications` (override ของ `hide-panels.sh`) และ
  `.desktop` ที่ `NoDisplay` ไม่ถูกตั้ง / `OnlyShowIn` ผิด
- ถ้าผู้ใช้เห็น "Steam" แสดงว่าเป็นเครื่องที่ติดตั้ง Steam (คนละชุด) ต้องยืนยันชื่อ

**แนวทางแก้**
- เพิ่ม filter ใน `App/TMC/src/index.js` (`discover`/`parseDesktop`) ให้เหลือ
  เฉพาะ TMOS apps + รายการที่อนุญาต (Settings) หรือซ่อน Settings ตามที่ตกลง
- ถ้าเป็นรายการซ้ำจาก user overrides: ตัดสินใจให้ TMC ข้าม
  `~/.local/share/applications` หรือ dedupe ตาม `Name`/`Icon`
- เพิ่ม test: assert รายการ `/api/apps` จาก fixture

### 2.3 กล่องเวลาเว้นระยะแกน Y
- เพิ่ม `margin-top` ให้ `.tmos-clock-toggle` (แนะนำ 10–12px) หรือแทรก
  spacer widget ก่อน clock tile ใน `menu.box`
- ตรวจว่าไม่กระทบความสูง/การจัดกลาง Control Center
- Test: วัดพิกเซลช่องว่างระหว่างขอบล่างของ Quick Settings grid กับขอบบนกล่องเวลา

### 2.4 Super+A เปิดกลางจอทันที + กดครั้งเดียวติด
**สาเหตุที่เป็นอยู่**
- `_centerPopupSourceFor()` วาง source ที่ (กลางจอ x, ใต้ panel) แล้วเรียก
  `menu.open()` — แอนิเมชันเริ่มจากตำแหน่ง source/ด้านข้าง
- timer 50ms ค่อยเลื่อน `_boxPointer` มาที่กลาง → เห็น "โผล่ด้านข้างก่อน"
- `_controlCenterClosedAt` guard 500ms อาจทำให้การกดครั้งแรกหลังปิดถูก ignore
- การ rebind (`removeKeybinding` + `addKeybinding`) อาจแข่งกับ shell ที่ลงทะเบียน
  `toggle-application-view` ตอน startup → บางครั้งครั้งแรกไม่ติด

**แนวทางแก้**
- คำนวณตำแหน่ง popup จากขนาดจริงก่อนแสดง (preferred size) แล้ววาง
  `_boxPointer` ให้กลางจอ **ก่อน** เฟรมแรก
- เปิดแบบไม่ animate (`menu.open({animate:false})` ตาม GNOME 50/51 API)
  หรือ set translation ใน `Meta.LaterType.BEFORE_REDRAW` ก่อน paint แรก
- ลบ guard 500ms (ไม่จำเป็นเมื่อ Super tap แยก handler) และทำให้
  `_toggleControlCenter()` idempotent
- ตรวจ `Main.wm.removeKeybinding`/`addKeybinding` ให้เสร็จก่อนผู้ใช้กด
  (ทำใน `_installControlCenter` + fallback เมื่อ `settings` ยังไม่พร้อม)
- Test: วัด x/y ของ `menu._boxPointer` ในเฟรมแรก (0ms) กับ 300ms ต้องเท่ากัน
  และกด 5 ครั้งติดต่อกันต้องเปิด/ปิดสลับถูกทุกครั้ง

### 2.5 GDM ขึ้นหน้าใส่รหัสเลย (ไม่โชว์ user list ก่อน)
- ใน `_loadUserList()` ก่อน `_onUserListActivated(tmosOnlyUser)`:
  - `this._userSelectionBox.hide()` / `opacity = 0` ทันที
  - ข้าม `GdmUtil.cloneAndFadeOutActor(this._userSelectionBox)` เมื่อเป็น auto-select
  - เรียก activation ก่อน `show()` ของ dialog หรือ set `dialog.visible=false`
    จน prompt พร้อม
- ตรวจลำดับการเรียก `_loadUserList` เทียบ `_showPrompt`
- Test: จับภาพทุกเฟรมตั้งแต่ GDM ปรากฏ (10fps ขึ้นไป) แล้ว assert ว่าไม่มีเฟรม
  ที่เห็น user list (หรือไม่เกิน 1 เฟรม) และเห็น Password ภายใน 2s

### 2.6 จุดรหัสขยับตอน hover (ระยะห่างเปลี่ยน)
**สาเหตุที่เป็นไปได้**
- CSS `:hover`/`:active` ของ `login-dialog-prompt-entry-area` เปลี่ยน
  `border-width` (1px) → content box ของ entry เปลี่ยน → จุดถูกจัดกลางใหม่
- `tmosApplyPasswordStyle()` ถูกเรียกจาก `notify::allocation`,
  `notify::sensitive`, `notify::mapped`, focus และ timer 1s → คำนวณ
  `translation_x` ใหม่จากความกว้างที่เปลี่ยน
**แนวทางแก้**
- รักษา `border-width` คงที่ทุก state เปลี่ยนแค่สี (background/border-color)
  เพื่อไม่ให้ layout เปลี่ยน
- แยกฟังก์ชัน `applyGlyphAndSpacing()` กับ `centerText()`; เรียก `centerText()`
  เฉพาะเมื่อข้อความ (ความยาว) เปลี่ยน ไม่ใช่ allocation/sensitive/hover
- ใช้ความกว้างคงที่ของ `_entryArea` (440px) เป็นฐานในการคำนวณ
- Timer 1s ใช้แค่ re-assert glyph/letter-spacing ไม่ recenter
- Test: วัดพิกเซลตำแหน่งจุดก่อน hover / ระหว่าง hover / หลังออก ต้องเท่ากัน

### 2.7 กด Confirm แล้วจุดขยับแกน x
- ต้นเหตุ: `_activateNext()` → `updateSensitivity({sensitive:false})` →
  `notify::sensitive` → `tmosApplyPasswordStyle()` → recenter
- แก้ตาม 2.6: ไม่ recenter จาก sensitive; คง translation เดิมไว้
- ตรวจเพิ่มว่า `password-visible`/peek ไม่เปลี่ยน char width
- Test: ภาพก่อนกด, กดค้าง, หลังกด → จุด x เท่ากัน ±1px

### 2.8 sudo/polkit ยังเป็นวงกลม
- หลังแก้บั๊ก `visible` (0.1) extension จะไม่ถูก disable → override polkit
  ควรทำงาน (ปัจจุบัน `_installPasswordStyling` patch `Component._onInitiate`
  แล้ว style `_currentDialog._passwordEntry`)
- ถ้ายังไม่ทำงาน: patch `AuthenticationDialog` ผ่าน `_onInitiate` แบบ deferred
  (idle/`notify::visible`) หรือ watcher สแกน `St.PasswordEntry` ทั้ง
  `Main.uiGroup` เมื่อมี dialog ใหม่
- เพิ่ม `_stylePasswordEntry` ให้ซ่อน caret และตั้ง `letter-spacing` เหมือน GDM
- Test: เปิด terminal รัน `sudo -k; sudo -v` แล้วถ่ายภาพ dialog:
  ต้องเป็น `■` ไม่มีวงกลม/ไม่มี caret

### 2.9 Super เดี่ยวเปิด Overview
- คง `overlay-key=''` (เพื่อไม่ให้ Super tap ชน Super+A)
- เพิ่มตัวจับ Super tap ใน extension:
  - ฟัง `key-press-event`/`key-release-event` ที่ `global.stage` (หรือ display)
  - เมื่อ Super ถูกกด: เริ่ม timer สั้น ๆ; ถ้ามีปุ่มอื่นกดระหว่างนั้น
    (A, C, Tab, ลูกศร ฯลฯ) → ยกเลิก
  - เมื่อปล่อย Super โดยไม่มีปุ่มอื่น → `Main.overview.toggle()`
  - ไม่ทำงานเมื่อมี modal/polkit/GDM
- ต้องแน่ใจว่า Super+A ไม่ trigger overview (cancel on 'a')
- Test: Super เปิด/ปิด, Super+A เปิด Control Center, Super+C เปิด TMC,
  กด Super ค้าง+ปุ่มอื่นไม่เปิด overview

### 2.10 เอารองรับการ์ดจอ VM ออก (ขั้นสุดท้ายหลังทดสอบผ่าน)
**ต้องยืนยันขอบเขตกับผู้ใช้**
- เอาเฉพาะ virtual GPU drivers: `virtio_gpu`, `vmwgfx`, `qxl`, `bochs`, `cirrus`
  (DRI + kernel modules + initramfs) หรือรวม `swrast`/`llvmpipe` ด้วย?
  แนะนำ **เก็บ swrast/kms_swrast ไว้** เพื่อ fallback และใช้ทดสอบ QEMU
- ไฟล์ที่ต้องตรวจ/ลบ:
  - `/usr/lib64/dri/{virtio_gpu_dri.so,vmwgfx_dri.so,qxl_dri.so,bochs_dri.so,cirrus_dri.so}`
  - kernel modules `virtio_gpu.ko*`, `vmwgfx.ko*`, `qxl.ko*`, `bochs.ko*`, `cirrus.ko*`
  - รายการใน dracut/initramfs และ `modprobe`/`modules-load`
  - mesa build/stage ใน `build/build-usb.sh`, `build/build-amd-mesa.sh`,
    `runtime/config/...` (แล้วแต่แหล่งที่ติดตั้ง)
- ลบหลัง test matrix ผ่านทั้งหมด (เพราะ QEMU test ใช้ virtio-gpu)
- Test หลังลบ: `ls` image ไม่พบไฟล์ข้างต้น, `lsinitrd` ไม่มีโมดูล,
  บูตบนเครื่องจริงด้วย AMD/Intel ยังได้, และบันทึกว่า QEMU GUI test ใช้ไม่ได้แล้ว
  (ต้องใช้ VGA/llvmpipe หรือทดสอบบนฮาร์ดแวร์จริง)

---

## 3) แผนทดสอบ (ดักทุกทาง)

### 3.1 Plymouth timing
- เก็บเฟรมด้วย QEMU `screendump` ทุก 50–100ms ตั้งแต่เริ่มบูต 60–120 เฟรม
- หา timestamp เฟรมแรกที่มีพิกเซลส้ม (โลโก้) และเฟรมแรกของ GDM
- วัด on real hardware: อัดวิดีโอ 60fps หรือใช้ `plymouth.debug` + journal
- เกณฑ์: โลโก้ปรากฏก่อน GDM อย่างมีนัยสำคัญ, ไม่มีจุดสามจุด, ไม่มีจอดำ > 2s
  หลัง plymouthd start (ปรับตามผลวัด baseline)
- เก็บหลักฐาน: `frames/`, `timing.json`, log

### 3.2 GDM / ล็อกสกรีน / polkit
- Cold boot → จับภาพทุกเฟรมช่วง GDM: ต้องไม่เห็น user list (หรือ ≤1 เฟรม)
- พิมพ์ 1 ตัว → วัดจุดกลาง (x center = กลางช่อง ±2px)
- พิมพ์ 5 ตัว → รอ 5s → ระยะจุดเท่าเดิม
- เอาเมาส์ชี้/ออกจากช่องรหัส → จุด x เท่าเดิม
- กด Confirm (รหัสผิด) → ข้อความ `Incorrect password` สีขาว, จุด x ไม่ขยับ,
  ไม่มีเงา
- Esc → ยังอยู่หน้า Password
- รหัสถูก → ล็อกอินได้
- ล็อกสกรีน (Super+L) → จุดเหลี่ยม ไม่มี caret
- `sudo -k; sudo -v` → dialog polkit จุดเหลี่ยม
- เก็บภาพก่อน/หลังทุก state

### 3.3 Control Center
- Super+A ครั้งแรก: วัดตำแหน่ง popup ในเฟรมแรก (ต้องกลาง ±2px)
- กดซ้ำ 5 ครั้ง: เปิด/ปิดสลับถูกทุกครั้ง (ไม่ต้องกดสองครั้ง)
- ตรวจ slider: ไม่มีหัวกลม (pixel shape), ไม่มี Dark Style,
  กล่องเวลามี gap Y ≥ 10px, เวลาอัปเดต
- ตรวจ hover/press ของปุ่มและ input
- ตรวจ top bar ไม่โผล่ (รวมใน Overview)

### 3.4 Overview / desktop preview
- แตะ Super → Overview เปิด, แตะซ้ำปิด
- วัดมุม workspace background: pixel ที่มุมซ้ายบนของ preview ต้องเป็นสีเดียวกับ
  พื้นหลัง (ไม่เห็นเส้นโค้ง) หรือวัดรัศมี = 0
- ตรวจว่า Super+A ไม่เปิด Overview

### 3.5 Screenshot UI
- กด Print → panel ธีมแอป, ปุ่ม Selection ส้ม, handle เหลี่ยม, ไม่มีเงา

### 3.6 TMC
- เรียก `/api/apps` แล้ว assert รายการตรง expected set
- ตรวจว่าไม่มีรายการซ้ำ/แปลก, ไอคอน/ชื่อถูก

### 3.7 TMF Copy/Move (runtime)
ปัญหาเดิม: QMP ส่งคีย์บอร์ดเข้า app window ไม่ถึง
**แนวทางทดสอบที่เชื่อถือได้**
1. เปิด TMF server ใน guest โดยเพิ่ม `hostfwd` ของ QEMU (`-nic user,hostfwd=tcp::18651-:8651`)
2. เปิด web UI ของ TMF จาก host (ถ้า server เสิร์ฟ UI) ด้วย Playwright/Chromium
   แล้วทดสอบ Ctrl+C/Ctrl+X/Ctrl+V, เปลี่ยนโฟลเดอร์, รีโหลดหน้า
   เพื่อยืนยัน clipboard persistence (`localStorage`)
3. ถ้า UI ไม่ได้เสิร์ฟผ่าน HTTP: เพิ่ม test hook/route ชั่วคราว หรือใช้
   WebKit remote inspector ของ TMF (ถ้าเปิดได้) รัน JS จำลองการคลิก/คีย์
4. ตรวจไฟล์จริงใน `documents/` และ `videos/` ว่ามี/ย้ายถูก
- เกณฑ์: copy แล้วไฟล์ปลายทางมี, move แล้วต้นทางหาย, clipboard อยู่ข้ามหน้า/รีโหลด

### 3.8 Harness
- สคริปต์ QMP + Python/PIL (มีอยู่) สำหรับ screenshot/pixel assertions
- เก็บผลใน `/tmp/opencode/<run>/` พร้อม `result.json`
- รันซ้ำได้, ล้าง state ก่อนทุกครั้ง
- เพิ่ม test ใน `tests/` สำหรับ logic ที่ไม่ต้องใช้ GUI (TMC list, TMF clipboard unit)

---

## 4) ลำดับการทำงาน (single-variable)

1. อนุมัติแผน + ตอบคำถามข้อ 6
2. หยุด build ที่ค้างอยู่ (ถ้าต้องการประหยัดเวลา) หรือปล่อยให้จบเป็น baseline
3. แก้บนดิสก์ทดสอบ QEMU ทีละข้อ: 2.4 → 2.5 → 2.6 → 2.7 → 2.8 → 2.9 → 2.3 → 2.2
4. รัน test matrix ข้อ 3 (ยกเว้น Plymouth/VM GPU)
5. sync source + preflight + build image ใหม่
6. ติดตั้ง image ใหม่ลงดิสก์สะอาด → รัน matrix เต็ม + Plymouth timing
7. แก้ Plymouth ตามผลวัด (ถ้าจำเป็น) → build รอบสุดท้าย
8. ทดสอบ TMF ตาม 3.7
9. เอา VM GPU ออก (2.10) → build → ตรวจ image + บูตฮาร์ดแวร์จริง
10. อัปเดต docs + สรุปหลักฐาน

---

## 5) ความเสี่ยง / การย้อนกลับ

- สำรองไฟล์ก่อนแก้: `cp -a` ไฟล์ที่จะแตะไป `/tmp/opencode/backup-<item>/`
- เก็บ disk image snapshot ก่อน patch: `cp --reflink=auto disk.raw disk.raw.bak` (ถ้าที่ว่างพอ)
- ทุกการแก้ต้องมี test ก่อน/หลัง; ถ้าไม่ผ่านให้ revert เฉพาะข้อ
- การลบ VM GPU ทำเป็นขั้นสุดท้ายและแยก build; ถ้าฮาร์ดแวร์จริงมีปัญหา
  ย้อนกลับได้จาก source ก่อนลบ

---

## 6) คำถามที่ต้องตัดสินใจก่อนลงมือ

1. **TMC "แอปแปลก ๆ"** คือรายการใดแน่? (Settings / Steam / รายการซ้ำ)
   ต้องการให้ TMC แสดงเฉพาะ 9 แอป TMOS หรืออนุญาต Settings ด้วย?
2. **VM GPU** ให้ลบเฉพาะ virtio/vmware/qxl/bochs/cirrus หรือรวม swrast/llvmpipe?
   (แนะนำเก็บ swrast ไว้ fallback)
3. **Plymouth**: ขออนุญาตใช้ `sudo` อ่าน initramfs บนเครื่องจริง หรือให้ตรวจ
   ผ่าน QEMU image แทน?
4. **TMF UI test**: ยินดีให้เพิ่ม `hostfwd`/Playwright ใน test harness หรือ
   ต้องการทดสอบด้วยมือบนเครื่องจริง?
5. **Overview**: ต้องการให้ Super tap เปิด Overview ตามปกติ และ Super+A
   เปิด Control Center พร้อมกันหรือไม่ (แผนนี้ทำแบบนั้น)

---

## 7) ภาคผนวก: ไฟล์ที่คาดว่าจะแตะ

- `Extension/topbar-appgrid@local/extension.js`
- `Extension/topbar-appgrid@local/stylesheet.css`
- `build/tmos-build-gdm-theme.c` (GDM overlay JS)
- `runtime/config/gnome/usr/share/tmos/gdm-custom.css`
- `runtime/config/install/gnome.sh` (dconf: Super+A, overlay-key)
- `runtime/config/initrd-overlay/usr/libexec/tt-install-target` (Plymouth)
- `App/TMC/src/index.js` (app list filter)
- `tests/qemu/*` + `tests/test-*.cjs` (harness)
- `docs/*` (บันทึกผล)
---

## 8) การตัดสินใจจากผู้ใช้ (2026-11-22)

1. **TMC**: แสดงทุกแอปที่มี `.desktop` และ blacklist **เฉพาะ TMC**
   - สถานะปัจจุบัน: `~/.config/tmc/blacklist.json` = `["TMC.desktop"]` แล้ว
   - "URL Handler" ที่เห็น: ไม่พบ `.desktop` ชื่อนี้ใน mount ปัจจุบัน
     (อาจเป็น Steam/user entry หรือรายการจากระบบที่ติดตั้งเพิ่ม)
     ตามข้อกำหนดนี้ รายการที่มี `.desktop` จะแสดงทั้งหมด
2. **VM GPU**: ลบออกทั้งหมดหลังทดสอบครบ (virtio/vmware/qxl/bochs/cirrus
   และรายการที่เกี่ยวข้อง)
3. **Plymouth**: ตรวจทั้ง `/home/timeandtime/Mounts/TMOS` และ QEMU image
   - ฝั่ง mount ต้องใช้ root อ่าน initramfs (0600) — ใช้ debugfs กับ image
     ที่ติดตั้งใน QEMU แทนได้ และขอ sudo เฉพาะเมื่อจำเป็น
4. **TMF**: ผู้ใช้จะทดสอบเอง ไม่ต้องเพิ่ม hostfwd/Playwright ใน harness
5. **Super**: แตะ Super เปิด/ปิด Overview; **Super+A** เปิด Control Center

### 8.1 ข้อมูลเพิ่มหลังตรวจ image/build
- live installer initramfs (`images/initramfs.img` ใน image) มี
  `usr/lib64/plymouth/script.so`, theme `tmos-installer` และ plymouthd
  ครบ → ฝั่ง installer ไม่ใช่ต้นเหตุ "logo ไม่ขึ้น"
- `tt-install-target` คัดลอก theme `tmos` ไปที่
  `/usr/share/plymouth/themes/tmos`, เขียน `plymouthd.conf`
  (`Theme=tmos`, `ShowDelay=0`, `DeviceTimeout=8`) และให้ dracut
  สร้าง initramfs ของเครื่องติดตั้ง — ต้องตรวจ initramfs ของ target
  (อ่านด้วย debugfs จากดิสก์ QEMU หรือ sudo บนเครื่องจริง)
- TMC blacklist ปัจจุบันบนเครื่องจริงคือ `["TMC.desktop"]` และแสดง
  .desktop ที่ไม่ถูกซ่อนทั้งหมดอยู่แล้ว; "URL Handler" ไม่พบใน mount นี้
  (คาดว่าเป็นรายการจาก Steam/user entry) — ตามข้อกำหนดให้แสดงทุก .desktop
  และ blacklist เฉพาะ TMC

---

## 9) ผลทดสอบบนดิสก์ (ก่อน build รอบสุดท้าย)

ทดสอบบน image `3db5fc6b…` (มีแค่ fix `visible`) + patch runtime ตามแผน:

- **GDM ขึ้นหน้าใส่รหัสเลย**: ซ่อน `_userSelectionBox` ก่อน auto-select และ
  skip clone fade → ภาพ GDM แรกเป็นหน้า Password ไม่มี user list
- **จุดรหัส**: วัดพิกเซล (1280×800, ช่อง 795–1235)
  - 1 จุด: center = 1015 (กลางพอดี), hover/ออก = 1015 ไม่ขยับ
  - 5 จุด: จุดอยู่ที่ 963/992/1021/1050/1079, gap 29px คงที่หลังรอ 5 วิ
  - กด Confirm: ตำแหน่งจุดก่อน/ระหว่างกด/หลังกด = 1015 ไม่ขยับ
- **polkit/sudo**: จุดเป็นสี่เหลี่ยม `■` และไม่มี caret
  (`caret-color: transparent` + timer)
- **Super+A**: เปิดแล้วเมนูอยู่กลางจอ (bbox 444–834 center 639) และ
  ไม่มีเฟรมโผล่ด้านข้าง (ซ่อน opacity ไว้จนcentering เสร็จ)
- **Super แตะเดียว**: เปิด Overview ได้ (`_visible=true`) — มีหน้าต่าง时会เห็น
  window picker; ถ้าไม่มีหน้าต่างจะดูคล้าย desktop เพราะ dash/search ถูกซ่อนตามดีไซน์
- **Clock tile**: มี gap 12px จาก Quick Settings grid, ไม่มี Dark Style
- **TMC**: แสดง .desktop ทั้งหมด, blacklist เฉพาะ `TMC.desktop`
  - “Dummy URI Handler” มาจาก `/usr/share/gdm/greeter/applications/mime-dummy-handler.desktop`
    (เป็น dummy ของ GDM ไม่ใช่แอปผู้ใช้; โผล่เฉพาะบาง environment)
- **Plymouth**: initramfs ของเครื่องติดตั้งมี theme/script.so ครบ
  แต่มีเฉพาะ `virtio-gpu.ko` (ไม่มี amdgpu/i915) เพราะ dracut เป็น hostonly
  ใน installer VM → แก้ `tt-install-target` ให้ force-driver amdgpu/i915
  ตาม GPU ที่เลือก เพื่อให้ Plymouth ได้ KMS เร็วบนเครื่องจริง

---

## 10) ตรวจ image a6f0f86d (ก่อนลบ VM GPU)

- GDM: ขึ้นหน้า Password ทันที (ไม่มี user list)
- จุดรหัส: 1 จุด center=1015 (กลางพอดี), hover/ออกไม่ขยับ
- polkit/sudo: 4 จุดสี่เหลี่ยม ไม่มี caret
- Super+A: ไม่มีเฟรมโผล่ด้านข้าง; เมนูโผล่กลางจอหลัง centering
  (bbox 444–834 center 639)
- Super แตะ: เปิด Overview พร้อม window picker (มีหน้าต่าง TMC)
  และ window preview มุมเหลี่ยม
- Clock tile: gap 12px, ไม่มี Dark Style
- TMC: แสดง Settings/Steam/แอป TMOS, ไม่มี TMC (blacklist) และ
  ไม่มี Dummy URI Handler ใน session นี้
- initramfs ที่ติดตั้ง: `--force-drivers 'nvme amdgpu'` + firmware amdgpu
  → Plymouth/KMS บนเครื่อง AMD ควรขึ้นเร็วขึ้น
- image: sha256 `a6f0f86d4ba724d46383f160c31ccb781fe94121a594f2ede34bf6046eecc131`

## 11) ลบ VM GPU (ขั้นสุดท้าย)

`tt-install-target` ลบเฉพาะเครื่องติดตั้ง:
- kernel modules: `drm/virtio`, `drm/vmwgfx`, `drm/qxl`, `drm/vboxvideo`,
  `drm/tiny/bochs.ko*`, `drm/tiny/cirrus.ko*`
- DRI: `virtio_gpu_dri.so`, `vmwgfx_dri.so`, `qxl_dri.so`,
  `bochs_dri.so`, `cirrus_dri.so`
- modprobe blacklist: virtio_gpu, vmwgfx, qxl, vboxvideo, bochs, cirrus
- dracut `--omit-drivers` ไม่ใส่ drivers เหล่านี้ใน initramfs
- live installer ยังเก็บไว้ (ต้องรันใน VM เพื่อติดตั้ง/ทดสอบ)
- หลัง build จะบูตด้วย `-device VGA` + llvmpipe เพื่อตรวจว่า
  GDM/Control Center ยังทำงานโดยไม่มี virtio-gpu

---

## 12) Image สุดท้าย (ลบ VM GPU ทั้ง live + target)

- Build: `TMOS Fedora QEMU build: complete (1586s), exit 0`
- Image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
- sha256: `54a6a0743f674e6235239641246d50ded88e7f6c6c43456d11818494da796f6f`
- live media (`media.squashfs` + `images/initramfs.img`):
  - ไม่มี `virtio_gpu_dri.so`, `vmwgfx_dri.so`, `qxl_dri.so`,
    `bochs_dri.so`, `cirrus_dri.so`
  - initramfs `--omit-drivers 'zram nouveau radeon virtio_gpu vmwgfx qxl
    vboxvideo bochs cirrus'`
  - ติดตั้ง image ด้วย QEMU `-device VGA` สำเร็จ (17/17, 3:07)
- target (ติดตั้งจาก image นี้):
  - ไม่มี DRI ของ VM GPU และมี
    `/etc/modprobe.d/99-tmos-no-vm-gpu.conf`
  - initramfs: omit VM GPU, `--force-drivers 'nvme amdgpu'` + firmware amdgpu
- หมายเหตุ: หลังลบ VM GPU แล้ว QEMU GUI ของ *target* ใช้ทดสอบไม่ได้
  (จอ VGA/simpledrm เพี้ยน) — คาดไว้แล้ว; UI ทั้งหมดถูกตรวจบน image
  `a6f0f86d…` ซึ่งโค้ด UI เหมือนกันทุกไฟล์

## 13) การวัด Plymouth บน image สุดท้าย (ข้อจำกัด)

- image สุดท้ายลบ VM GPU ออกแล้ว (virtio/vmware/qxl/bochs/cirrus)
- ทดสอบบูต image สุดท้ายใน QEMU ด้วย `-device VGA` (simpledrm/efifb):
  - live installer: boot ถึง TUI ได้ แต่ Plymouth logo ไม่แสดง (จอดำ/กรอบ noise)
  - installed target: framebuffer เพี้ยน (noise) ไม่สามารถวัด logo/GDM ได้
- ตรวจแล้วว่า initramfs ของ target มี:
  - `--force-drivers 'nvme amdgpu'` + firmware amdgpu
  - `--omit-drivers '… virtio_gpu vmwgfx qxl vboxvideo bochs cirrus'`
- **สรุป: การวัดเวลา Plymouth ที่แท้จริงต้องใช้ฮาร์ดแวร์ AMD/Intel จริง**
  (QEMU ไม่มี GPU ให้จำลองหลังลบ VM GPU)

### วิธีวัดบนเครื่องจริง
1. ติดตั้ง image `54a6a074…` ลงเครื่อง AMD หรือ Intel
2. อัดวิดีโอ 60fps ตั้งแต่กดเปิดเครื่อง (กล้องมือถือหรือ capture card)
3. จด timestamp: เฟรมแรกที่มีโลโก้ TMOS, เฟรมแรกของ GDM
4. เก็บ log:
   `journalctl -b -o short-precise | grep -E 'plymouth|gdm.service|systemd-udevd|amdgpu|i915'`
   `lsinitrd /boot/initramfs-$(uname -r).img | grep -E 'amdgpu|i915|tmos'`
   `dmesg | grep -E 'amdgpu|i915|drm' | head -50`
5. ถ้าโลโก้ยังช้า ให้ดูว่า 13s อยู่ใน udev/firmware หรือ DRM modeset
   แล้วปรับ `rd.driver.pre`, `--force-drivers`, `DeviceTimeout` ตามผล

---

## 14) จำกัด GPU รองรับเฉพาะ RX 6600 และ N100

- AMD profile: เก็บเฉพาะ `amdgpu` (RX 6600) — blacklist/remove
  `radeon`, `i915`, `xe`, `ast`, `mgag200`, `gma500`, `udl`, `gud`,
  `vgem`, `vkms`, `hyperv`, `nouveau`, `nvidia*`, VM GPUs
- Intel profile: เก็บเฉพาะ `i915` (N100) — blacklist/remove
  `amdgpu`, `radeon`, `xe`, `ast`, `mgag200`, `gma500`, `udl`, `gud`,
  `vgem`, `vkms`, `hyperv`, `nouveau`, `nvidia*`, VM GPUs
- Mesa: AMD = `radeonsi,llvmpipe`; Intel = `iris,llvmpipe`
  (ตัด `virgl,svga` และ DRI ของ VM ออกจาก RPM)
- Live media: เก็บเฉพาะ `amdgpu` + `i915` (ติดตั้งได้ทั้งสองเครื่อง)
  ตัด `xe`, radeon, ast, mgag200, gma500, udl, gud, vgem, nouveau, VM
- firmware: AMD เก็บ amdgpu; Intel เก็บ i915 และตัด xe
