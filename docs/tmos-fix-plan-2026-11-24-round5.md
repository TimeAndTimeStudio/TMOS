# TMOS — แผนแก้รอบ 5 (2026-11-24)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ด/ยังไม่ build**
> เอกสารนี้อ้างอิงภาพ/วิดีโอที่ผู้ใช้ส่งมา:
> - `IMG_20261124_213926.jpg` — Super+A control center + กล่องสไลเดอร์ด้านล่าง
> - `IMG_20261124_214117.jpg` — polkit “Authentication Required” (จุด 8 จุด)
> - `video_20261124_213954.mp4` — บูตเครื่อง: ASUS logo → จอดำ/เทา ~10 วิ → TMOS
> - `video_20261124_214031.mp4` — TMOS splash → GDM
> - `video_20261125_064547.mp4` / `.webm` — polkit กด Authenticate (จุด 8 จุดขยับซ้าย)

---

## เฟส 1 — เก็บหลักฐานที่ยังขาดก่อนลงมือแก้

- วัด boot video ของ build 65 บน N100 เพื่อดูว่าช่วง loader ยังมีจอว่าง/เทาหรือไม่ (สำหรับข้อ 2)
- ตรวจ test pattern ของ TMS preview เพื่อยืนยัน orientation (สำหรับข้อ 5)
- *(หมายเหตุ: ข้อ 1 ยืนยันแล้วว่าใช้แบบ `SERVER` และข้อ 4 ยืนยันเฟรมต่อเฟรมจาก `video_20261125_064547.webm` แล้ว)*

---

## เฟส 2 — แก้บั๊กหลักที่มีผลกับผู้ใช้บ่อย (ข้อ 5 + ข้อ 4)

### 5) TMS preview กลับหัว + เห็นแค่ซ้ายบน; ต้องเต็มจอ (output ยังปกติ)

#### 5.1 อาการ
- หน้าต่าง TMS แสดง preview ที่ **กลับหัว (Y-flip)** และเห็นเพียง
  **มุมซ้ายบน** ของภาพ
- ไฟล์ที่อัด/สตรีมออกมา **ปกติ** (เฉพาะ preview ผิด)

#### 5.2 จุดในโค้ด
- `App/TMB/tma/browser/tma_kms_preview.cc`
  - `TmaKmsPreview::SetFrame(...)`
    → `layer_->SetTransferableResource(resource, release, size)`
    โดย `size` = ขนาดเฟรมเต็ม (เช่น 1920×1080)
  - `SetBounds(bounds)` = ขนาด aperture (เช่น 400×300)
- `ui/compositor/layer_with_external_texture.h/.cc`
  - `texture_size_in_dip` ใช้คำนวณ UV; layer bounds = พื้นที่วาด
  - comment: resource ถูกสมมติให้เป็น **top-left origin**
- `gpu/command_buffer/common/shared_image_info.h`
  - `surface_origin` (kTopLeft/kBottomLeft) ของ SharedImage
- ฝั่ง media: `App/TMS/src/media/preview-frame-socket.c`,
  `tms-kms-media.c`, `kms-gpu-compositor.c` (เฟรมที่ export)

#### 5.3 สมมติฐาน
1. **เห็นแค่ซ้ายบน**: `texture_size_in_dip` = ขนาดเฟรมเต็ม แต่ layer bounds
   = aperture → UV แสดงเฉพาะ bounds/texture (มุมซ้ายบน) ไม่ scale เต็ม
2. **กลับหัว**: เฟรมจาก EGL/DMA-BUF มี origin bottom-left แต่ SharedImage/
   TextureLayer ถือ top-left → ภาพพลิก Y
3. ขนาด/stride/pitch ของ preview frame ต่างจากที่ประกาศ (ทำให้ crop)

#### 5.4 แนวทางแก้ (ร่าง)
- **Scale เต็ม aperture**:
  - ใช้ `layer_->SetTransferableResource(resource, release, layer_->bounds().size())`
    (หรือ `SetTextureSize(layer_->bounds().size())`) เพื่อให้ UV ครอบเต็ม texture
  - อัปเดตเมื่อ `SetBounds` เปลี่ยน (texture size ต้องตาม bounds)
  - รักษา aspect ratio: ถ้า aperture ไม่ตรง aspect ของจอ ให้ใช้ fit/letterbox
    (ตามที่ web UI กำหนด `previewFrame` aspect)
- **แก้กลับหัว**:
  - ตรวจ origin ของเฟรมด้วย test pattern (มุมบนซ้ายเป็นสี/ตัวอักษร)
  - ถ้าเป็น bottom-left: สร้าง SharedImageInfo ด้วย
    `surface_origin = kBottomLeft_GrSurfaceOrigin`
    หรือ flip layer ด้วย `gfx::Transform` (scale Y = -1 + translate)
  - ห้ามแก้ที่ encoder/output (ไฟล์ปกติอยู่แล้ว)
- ตรวจ `preview-frame-socket` ว่า width/height/pitch/format ตรงกับที่ compositor
  export และไม่มีการสลับ src/dst

#### 5.5 เกณฑ์ผ่าน
- Preview แสดง **เต็มจอ ถูกหัว** (ไม่ crop/ไม่กลับหัว)
- ไฟล์ที่อัด/สตรีมยังปกติ (เปรียบเทียบก่อน/หลัง)
- ไม่มี flicker/screen-in-screen (capture mask เดิมยังทำงาน)
- ทดสอบทั้ง display แนวตั้ง/แนวนอน และ 1080p/1440p (ถ้ามี)

---

### 4) polkit: จุดสี่เหลี่ยมขยับซ้ายเล็กน้อยตอนกด Confirm

#### 4.1 อาการ (จากรูป `IMG_20261124_214117.jpg` + วิดีโอ `video_20261125_064547.mp4`)
- ช่องรหัสมีจุดสี่เหลี่ยม 8 จุดกึ่งกลาง
- กด **Authenticate/Confirm** → จุดขยับซ้ายเล็กน้อย (เฉพาะตอนกด)
- เมื่อใส่รหัสผิด ข้อความ `"Sorry, that didn't work. Please try again."` แสดงเป็น label ด้านนอกช่องรหัส — **ต้องการให้แสดงในช่อง input แบบหน้า GDM** (ซ่อนข้อความ error ด้านนอก และแสดง placeholder `'Incorrect password'` กลางช่อง input เหมือน `showPasswordFailure` ใน `build/tmos-build-gdm-theme.c:491-500`)

#### 4.2 จุดในโค้ด
- `Extension/topbar-appgrid@local/extension.js`
  - `_stylePasswordEntry`: `text.set_password_char('\u25A0')`,
    `text.set_x_align(CENTER)`, `show_peek_icon=false`, `_centerPasswordHint`
  - `_watchPasswordEntry`: watch `reactive`, `mapped`, `show-peek-icon`,
    `secondary-icon`, `translation-x/y` (pin wiggle)
- `stylesheet.css`:
  - `.prompt-dialog-password-entry` width 20em, padding 12px 14px,
    `letter-spacing: 6px`, states base/hover/focus/active/insensitive
- GNOME `polkitAgent.js` (shell 51):
  - `_onEntryActivate()` → `passwordEntry.reactive = false`
  - `reactive` ผูกกับ `clutter_text.editable`
  - `_onSessionCompleted(false)` → `wiggle(entry)` (6px, 65ms ×3)

#### 4.3 หลักฐานยืนยันจากวิดีโอ (`video_20261125_064547.webm`, 15fps)
- **`f_001`–`f_011`**: จุดสี่เหลี่ยม 8 จุดอยู่กึ่งกลางช่องรหัสพอดี
- **`f_012` (~0.80 วิ — เฟรมที่กด Authenticate และปุ่มเข้าสถานะ insensitive)**: **จุด 8 จุดขยับไปทางซ้ายทันที** ก่อนที่กล่องจะ fade หายไปใน `f_013`
- **ยืนยันแล้ว**: เคสนี้คือ **รหัสถูก** (เครื่องปิดทันที) → **ตัดสมมติฐาน `wiggle()` ออกได้ 100%** (เพราะ `wiggle()` ทำงานเฉพาะตอนรหัสผิด)
- **สาเหตุหลัก**: ตอน `_onEntryActivate()` ตั้ง `passwordEntry.reactive = false` → `clutter_text.editable = false` (หรือ state `:insensitive`) ทำให้ Pango/ClutterText คำนวณความกว้างข้อความใหม่ (caret/trailing letter-spacing) → จุดที่ center ขยับซ้ายในเฟรมนั้นพอดี

#### 4.4 แนวทางแก้ (ร่าง)
- **แก้จุดขยับตอนกด Confirm (`reactive = false` / `editable = false`)**:
  - คง `clutter_text.editable = true` ระหว่าง auth (หรือป้องกันไม่ให้ `reactive = false` ไปเปลี่ยน `editable`) + ล็อกความกว้าง text actor คงที่พร้อม `x_align = CENTER`
  - ตรวจ CSS `:insensitive` ของ `.prompt-dialog-password-entry` และ fix ความกว้าง dialog/ปุ่ม (`min-width`) ทุก state ให้ไม่ขยับ
- **แสดงข้อความรหัสผิดในช่อง input แบบหน้า GDM** (ทั้ง polkit และ lock screen):
  - อ้างอิง `showPasswordFailure()` + `passwordPlaceholder` ใน `build/tmos-build-gdm-theme.c` (L491–500)
  - ซ่อน error message label ด้านนอก (`"Sorry, that didn't work. Please try again."`)
  - เมื่อ auth ไม่ผ่าน: ล้างช่องรหัสและแสดง `'Incorrect password'` (หรือข้อความผิดพลาด) ใน placeholder กึ่งกลางช่อง input และหายไปทันทีเมื่อเริ่มพิมพ์ใหม่
- ทดสอบซ้ำกับ polkit จริง (ไม่ใช่ GDM)

#### 4.5 เกณฑ์ผ่าน
- x-center ของจุดก่อน/หลังกด Confirm ต่างกัน ≤ 1 px (วัดจากภาพ)
- ไม่มีการขยับทั้งกรณีรหัสถูกและผิด
- เมื่อใส่รหัสผิด ข้อความแจ้งเตือนแสดง **ในช่อง input** เหมือนหน้า GDM (ไม่แสดง `"Sorry, that didn't work. Please try again."` ด้านนอก) และหายไปเมื่อพิมพ์ใหม่

---

## เฟส 3 — แก้ UX ของ Control Center และหน้า Boot Installer (ข้อ 3 + ข้อ 1)

### 3) Super+A control center: ลากสไลเดอร์แล้วกล่องกระพริบ + อยากให้ปิดกล่องแล้วใช้สไลเดอร์ล่าง

#### 3.1 อาการ (จากรูป/คำอธิบาย)
- ลากสไลเดอร์เสียง/แสงใน Super+A → **กล่อง quick settings กระพริบ/วาป**
- ต้องการ: ขณะปรับ ให้ **ปิดกล่อง Super+A** และแสดง **กล่องสไลเดอร์ด้านล่าง**
  (ตามภาพ `IMG_20261124_213926.jpg` — มีสไลเดอร์ brightness เดี่ยวกลางล่าง)

#### 3.2 จุดในโค้ด (ตรวจแล้ว read-only, 2026-11-24)
- `Extension/topbar-appgrid@local/extension.js`
  - `_toggleControlCenter()` (~1035): `menu.actor.opacity = 0` → `open({animate:false})`
    → ตั้ง `opacity = 255` หลัง **220ms** (1064–1068)
  - `_scheduleCenterControlCenter()` (1071) — timer **50ms** เรียก
    `_centerControlCenter()` ตลอดเวลาที่เมนูเปิด
  - `_centerControlCenter()` (1095) — ตั้ง `pointer.translation_x/y` ทุกครั้ง
  - override `_reposition` ของ BoxPointer (836–843): เรียก `_tmosCenter()`
    **ทุกครั้งที่ popup content เปลี่ยน** (ค่า slider เปลี่ยนทุกเฟรมตอนลาก)
  - blur: `_refreshBackgroundActor` (1678) — **reuse effect เดิม**
    (`surface.get_effect('tmos-appgrid-blur')` สร้างเฉพาะเมื่อไม่มี)
    → **ไม่ใช่ตัวสร้าง flicker**
- `Extension/topbar-appgrid@local/stylesheet.css`
  - `.osd-window` (~1054, 1304)
  - `.tmos-control-center .quick-slider .slider` (1521, 1583)
- GNOME Shell แสดง **OSD** (กล่องล่าง) เมื่อ volume/brightness เปลี่ยน
  (`js/ui/osdWindow.js`) — กล่องในรูปคือ OSD นี้

#### 3.3 สาเหตุกระพริบ/วาป (ตรวจจากโค้ดแล้ว)
**สาเหตุหลัก (ยืนยันจากโค้ด): re-center ด้วย translation ระหว่างลากสไลเดอร์**
1. ตอนลากสไลเดอร์ ค่าเปลี่ยนทุกเฟรม → menu content เปลี่ยน →
   BoxPointer `_reposition` ถูกเรียก → override ของเราเรียก `_tmosCenter()`
   → `translation_x/y` กระโดด = **กล่องวาปๆ**
2. บวก timer re-center ทุก 50ms (`_scheduleCenterControlCenter`)
   ขณะเมนูเปิด → จุดกระเพื่อมต่อเนื่อง
3. opacity reveal (`0 → 255` หลัง 220ms) — ถ้ามีอะไรทำให้เมนู
   close/reopen ระหว่างปรับ จะเห็นกระพริบขาววาบ

**สมมติฐานที่ตัดออก/ต้องตรวจเพิ่ม**
- ~~Blur effect ถูกสร้างใหม่ทุกครั้ง~~ — **ผิด**: code reuse effect เดิมแล้ว
- ~~`_syncControlCenter` ถูกเรียกจาก notify ของ slider~~ — **ไม่มีฟังก์ชันนี้**
  (ชื่อจริง: `_scheduleCenterControlCenter` / `_centerControlCenter`)
- Popup ถูกปิดเมื่อ OSD ได้ focus (GNOME auto-close) — **ไม่พบหลักฐานในโค้ด**
  → ต้องตรวจเพิ่มตอนรัน (ยังไม่ยืนยัน)

#### 3.4 แนวทางแก้ (ร่าง) — เจาะที่ re-center/translation ก่อน
- **หยุด re-center ระหว่างลากสไลเดอร์**:
  - จับ `drag-begin`/`drag-end` ของ quick slider (`slider.drag-begin`,
    `slider.drag-end` ของ `St.Slider` ใน quick settings)
  - ระหว่างลาก: ระงับ `_tmosCenter()` (เช่น flag `_tmosCenterSuspended`)
    และหยุด timer `_scheduleCenterControlCenter` ชั่วคราว →
    `translation_x/y` ไม่กระโดด → ไม่วาป
  - `drag-end` → resume + re-center ครั้งเดียว
- **ตรวจ opacity reveal**: ถ้าเจอกระพริบขาววาบ ให้ตัดการตั้ง
  `opacity = 0` ตอน open (เปิดแบบ visible ตรง ๆ) หรือสั้นลง < 100ms
- **ตามแบบที่ต้องการ (ปิดกล่อง Super+A ตอนปรับ)**:
  - `drag-begin` → `this._controlCenterMenu().close()` และปล่อยให้ OSD ล่างแสดง
    *(หมายเหตุ: ถ้า `close()` ระหว่างลากตัด pointer grab ของสไลเดอร์ ให้ซ่อน `opacity = 0` ระหว่างลาก แล้วค่อย `close()` ตอน `drag-end` แทน)*
  - `drag-end` → ไม่ reopen อัตโนมัติ (ให้ผู้ใช้เปิดเอง)
  - ต้องเลือก: **(ก)** ค้างกล่องไว้แต่หยุดวาป หรือ **(ข)** ปิดกล่องตามภาพ —
    ร่างนี้ทำ (ข) เป็นค่า default ตามคำสั่งผู้ใช้
- ตรวจว่า OSD แสดงที่ตำแหน่ง/ขนาดตามรูป (กลางล่าง เหนือ dock)
- **ไม่ต้องแตะ blur** (reuse อยู่แล้ว ไม่ใช่ตัวกระพริบ)

#### 3.5 เกณฑ์ผ่าน
- ลากสไลเดอร์แล้วไม่มี flicker/วาป (วัดด้วยการอัดวิดีโอ 60fps)
- กล่อง Super+A ปิดเมื่อเริ่มปรับ และ OSD ล่างแสดงสไลเดอร์ตามภาพ
- ค่าเสียง/แสงเปลี่ยนปกติ, ปุ่ม/สไลเดอร์อื่นยังใช้งานได้

---

### 1) หน้า boot install text: ขาว + ตัวใหญ่ทั้งหมด ขนาดเท่า “SERVER” ของ profile server

#### 1.1 อาการ/เป้าหมาย
- ตัวอักษรหน้า install/boot ต้อง **สีขาวทั้งหมด** และ **ขนาดใหญ่**
- ขนาดต้องเท่ากับข้อความ **“SERVER”** ที่แสดงใน profile server (Plymouth splash)

#### 1.2 สิ่งที่ต้องยืนยันก่อนแก้ (สำคัญ)
คำว่า “หน้า boot install text” อาจหมายถึง 1 ใน 3 หน้า ต้องวัดจากเครื่องจริงก่อน:
1. **Plymouth splash ของ live installer** (`tmos-installer.script`) — มีข้อความ
   `Image.Text("INSTALLER", 1, 0.62, 0.0)` (ยืนยันจากโค้ด: ไม่มี argument
   สีขาว/ฟอนต์เลย ต่างจาก SERVER ที่ส่ง `1, 1, 1, 1, "Sans Bold 26"`)
2. **TUI ของ tt-installer** (หน้าจอ text ที่ให้เลือก disk/profile/ชื่อ) — เป็นตัวอักษร
   console สีขาวอยู่แล้ว แต่ขนาดขึ้นกับ font ของ console
3. **ข้อความ boot ของ kernel/GRUB** ก่อนถึง installer

ขนาดอ้างอิง “SERVER” ของ profile server:
- `runtime/config/plymouth/tmos-server/tmos-server.script`
  → `Image.Text("SERVER", 1, 1, 1, 1, "Sans Bold 26")` (ขาว, Sans Bold 26)
- หัวข้อใน TUI: `installer/src/main.c` `ui_section("Installation type")`,
  `draw_install_compact_line(..., "TMOS INSTALLER", ...)`

#### 1.3 แนวทางแก้ (ยืนยันแล้ว: ใช้แบบเดียวกับ SERVER)
- **Plymouth splash `tmos-installer.script`** (เป้าหมายหลัก):
  - เปลี่ยน `Image.Text("INSTALLER", 1, 0.62, 0.0)` → `Image.Text("INSTALLER", 1, 1, 1, 1, "Sans Bold 26")` ให้สีขาวและขนาดเท่า `"SERVER"` ใน `tmos-server.script` เป๊ะ
  - รักษาตำแหน่ง center และไม่ชน logo
- **TUI (`tt-installer`)** (ถ้าต้องขยายเพิ่มภายหลัง):
  - ไม่ต้องลงแพ็กเกจฟอนต์เพิ่ม (`ter-132n` ไม่มีใน image); ถ้าต้องการใช้ฟอนต์ที่มีอยู่แล้ว (`FONT=latarcyrheb-sun32`)
- **GRUB/kernel boot text**:
  - คง `vt.global_cursor_default=0` และไม่มีสี override

#### 1.4 เกณฑ์ผ่าน
- ตัวอักษรทุกหน้าของ installer เป็นสีขาว ไม่มีสีอื่น
- ขนาดตัวอักษร TUI/splash ใกล้เคียง “SERVER” (`Sans Bold 26`) ที่อ้างอิง
- ไม่มีข้อความถูกตัด/ล้นจอเมื่อ font ใหญ่

---

## เฟส 4 — ทำให้ Lock Screen เหมือน GDM และแก้ Boot/Plymouth (ข้อ 6 + ข้อ 2)

### 6) Super+L (lock screen) ยังไม่เหมือนหน้า GDM

#### 6.1 อาการ
- กด `Super+L` แล้วหน้าล็อกไม่เหมือนหน้า GDM:
  - wallpaper อาจไม่ใช่ `gdm.svg` (ค่าเริ่มต้น),
  - มี **นาฬิกา/วันที่** กลางจอ,
  - ช่องรหัส/ไดอะล็อกอยู่คนละตำแหน่งกับ GDM (GDM อยู่ล่างขวา),
  - ไม่มี user tile/รูปแบบเดียวกับ GDM

#### 6.2 หลักฐานในโค้ด (พบแล้ว)
- `Extension/topbar-appgrid@local/extension.js` (~450)
  override `UnlockDialog.UnlockDialog.prototype._createBackground` แล้วสร้าง
  `screen-shield-background tmos-lock-background` พร้อม
  `extension._wallpaperController?.bind(widget, monitorIndex)`
  → **ล็อกสกรีนใช้ wallpaper ของ session/desktop** ไม่ใช่ lock/GDM config
  และเพิ่ม `tmos-lock-logo` (โลโก้มุมล่าง)
- `wallpaper-player.js` (build 65) มี `attachLockWallpapers()` ผูกกับ
  `Main.screenShield._lockScreenGroup` — แต่ background ที่ถูก inject
  มาจาก `_createBackground` (session controller) อาจทับ/ไม่ตรงกับ lock config
- GNOME 51 `unlockDialog.js`:
  - `UnlockDialogClock` (`.unlock-dialog-clock`, time/date/hint)
  - `UnlockDialogLayout` / prompt box (`.unlock-dialog`)
  - GDM ใช้ `loginDialog.js` + ตำแหน่งล่างขวาจาก JS inline ใน
    `build/tmos-build-gdm-theme.c` (ใช้ `tmosBottom`/`tmosDy`,
    `margin_right/margin_bottom = 44` ~บรรทัด 624–648)
    — **ไม่มีฟังก์ชันชื่อ `tmosPlaceBottomRight`** (ชื่อที่เคยอ้างไม่ถูกต้อง)
- `runtime/config/gnome/usr/share/tmos/gdm-custom.css`
  - สไตล์ส่วนใหญ่ผูกกับ `#lockDialogGroup`, `.login-dialog`, `.prompt-dialog`
  - ไม่มี rule สำหรับ `.unlock-dialog`/`.unlock-dialog-clock`/`.screen-shield-background`
- **CSS `.unlock-dialog` มีบางส่วนแล้วใน extension stylesheet**
  (`Extension/topbar-appgrid@local/stylesheet.css` ~20 บรรทัด:
  657–744, 1125, 1263 — รวม `.unlock-dialog .login-dialog-prompt-layout`)
  → ช่องว่างจริงคือ **ไม่มีกฎตำแหน่งล่างขวา + ไม่มีกฎซ่อน clock**
  ไม่ใช่ “ไม่มี CSS เลย”
- **ยืนยัน double-attach จริง**: `_createBackground` เพิ่ม widget เข้า
  `UnlockDialog._backgroundGroup` + bind **session** wallpaper (~469)
  **ซ้อนกัน**กับ `attachLockWallpapers` ที่ผูกเข้า
  `Main.screenShield._lockScreenGroup` (wallpaper-player.js:468) →
  ต้องเลือกทางเดียวตามข้อ 6.4.5

#### 6.3 Root cause (สรุป)
1. **Background**: injection ใช้ session wallpaper แทน lock wallpaper/GDM
   (+ double-attach กับ `attachLockWallpapers` ที่ `_lockScreenGroup`)
2. **Clock**: lock screen แสดงนาฬิกา GDM ไม่มี
3. **Layout**: GDM จัดไดอะล็อกล่างขวาด้วย JS inline ใน
   `build/tmos-build-gdm-theme.c` (`tmosBottom`/`tmosDy`, margin 44);
   lock ใช้ layout กลางจอ — CSS `.unlock-dialog` ของ extension
   มีอยู่แล้วแต่ไม่มีกฎตำแหน่งล่างขวา/ซ่อน clock
4. **Logo**: `tmos-lock-logo` เป็นของ lock โดยเฉพาะ (GDM ใช้ badge ใน wallpaper)

#### 6.4 แนวทางแก้ (ร่าง)
1. เปลี่ยน `_createBackground` ให้ bind **lock wallpaper**:
   - ใช้ `lockWallpaperFile()` / controller โหมด `lock`
   - ค่าเริ่มต้น = GDM wallpaper (`/etc/tmos/wallpapers/gdm.json` → `gdm.svg`)
   - ลบ/ซ่อน `tmos-lock-logo` (หรือให้ตรงกับ GDM)
2. ซ่อน `UnlockDialogClock` (time/date/hint) ให้เหมือน GDM
3. จัด prompt box ให้อยู่ล่างขวาแบบ GDM:
   - ย้าย/ปรับ layout ของ `UnlockDialogLayout`/prompt (margin เท่ากับ GDM)
   - ใช้ค่าจาก JS inline ของ `build/tmos-build-gdm-theme.c`
     (`tmosBottom`/`tmosDy`, `margin_right/margin_bottom = 44`)
4. ต่อยอด CSS `.unlock-dialog` ที่มีอยู่แล้วใน `stylesheet.css`
   (~20 บรรทัด) — เพิ่มกฎตำแหน่งล่างขวา + ซ่อน `.unlock-dialog-clock`
   ให้สไตล์ตรงกับ `.login-dialog` (สี่เหลี่ยม/จุดขาว/ปุ่ม/ช่องรหัส)
5. ตรวจว่า `attachLockWallpapers` กับ `_createBackground` ไม่ซ้ำซ้อน:
   - **ยืนยันแล้วว่าซ้ำกันจริง** (คนละ actor group: `_backgroundGroup`
     ของ UnlockDialog กับ `_lockScreenGroup` ของ screenShield)
   - เลือกใช้ทางเดียว (แนะนำแก้ที่ `_createBackground` แล้วลบตัว actor ใน `_lockScreenGroup`)
   - คง TMC Lock Screen config เป็นตัวกำหนด wallpaper
6. คงพฤติกรรมล็อก/ปลดล็อกปกติ + polkit ไม่กระทบ

#### 6.5 เกณฑ์ผ่าน
- ภาพ `Super+L` เทียบ GDM: wallpaper เดียวกัน, ไม่มีนาฬิกา,
  ไดอะล็อก/ช่องรหัสตำแหน่งและสไตล์เดียวกัน
- เปลี่ยน wallpaper ใน TMC แท็บ Lock Screen แล้วมีผลครั้งถัดไปที่ล็อก
- ปลดล็อก/ล็อกซ้ำได้ไม่มี flicker/ค้าง

---

### 2) Plymouth ขึ้นช้า (ตามวิดีโอ)

#### 2.1 หลักฐานจากวิดีโอ/Journal
วิดีโอ `video_20261124_213954.mp4` (1 fps):
```
0–2 วิ   : ดำ
3–7 วิ   : ASUS Vivobook logo
8–17 วิ  : จอว่าง/เทา ~10 วิ   ← ช่วงที่รู้สึกว่า “Plymouth ขึ้นช้า”
18 วิ+   : TMOS logo ขึ้น
```
วิดีโอ `video_20261124_214031.mp4`:
```
0–8.5 วิ : TMOS splash
9 วิ+    : GDM wallpaper/login
```
Journal N100:
```
7.940s firmware + 9.191s loader + 0.732s kernel + 13.777s initrd + 18.578s userspace
```

#### 2.2 สาเหตุ
- Plymouth เริ่ม ~1 วิหลัง kernel (ถูกต้อง) แต่ **ก่อนหน้านั้น** คือ firmware + GRUB
  (รวม ~17 วิ) และช่วง loader ไม่มี logo → จอว่าง/เทา ~10 วิ
- ภาพวิดีโอเป็น build ก่อนที่ถอด `GRUB_BACKGROUND`/`gfxterm` (build 64) —
  ต้องวัด build 65 ซ้ำว่าช่วง loader ยังว่างหรือไม่
- ถ้า GRUB ไม่วาดอะไร framebuffer อาจถูก simpledrm เคลียร์เป็นเทา/ดำ

#### 2.3 แนวทางแก้ (เลือกหลังวัด)
1. **คง OEM logo ระหว่าง loader** (แบบ live USB):
   - GRUB: ไม่ใช้ `gfxterm`, ไม่มี `GRUB_BACKGROUND`/theme, `TIMEOUT=0`,
     `GFXPAYLOAD_LINUX=keep` (build 64 ทำแล้ว)
   - ตรวจว่า ASUS logo อยู่จนถึง kernel/Plymouth; ถ้ายังหาย → ไปข้อ 2
2. **GRUB theme แสดง TMOS logo ระหว่าง loader** (ไม่มีเมนู):
   - `theme.txt` (desktop-image = tmos-grub.png, ไม่มี boot_menu)
   - `GRUB_TIMEOUT=1`, `TIMEOUT_STYLE=menu`, `GRUB_THEME=...`
   - แลกกับ +1 วิ แต่เห็น logo ตั้งแต่ ~8 วิ
3. **ลด loader time**
   - ลดขนาด initramfs (ตัด firmware/โมดูลที่ไม่ใช้), ตรวจ GRUB search/theme
   - วัดซ้ำว่า 9.19s มาจาก disk/USB หรือ GRUB init
4. **Plymouth เริ่มเร็วสุดเท่าที่ทำได้ + ตรวจ `simpledrm`**
   - splash เริ่มที่ ~1 วิหลัง kernel แล้ว; จะเร็วขึ้นไม่ได้นอกจาก kernel เริ่มเร็วขึ้น
   - ตรวจ `/etc/plymouth/plymouthd.conf` (`UseSimpledrm=1`) และ dracut (`rd.driver.pre=simpledrm`) ซึ่งขัดกับคอมเมนต์ใน `/etc/default/grub` ว่าอาจทำให้จอดำตอน `i915`/`amdgpu` เข้ามาแทนที่

#### 2.4 เกณฑ์ผ่าน
- ตั้งแต่หลัง firmware จนถึง GDM **ไม่มีช่วงจอว่าง/ดำ > 0.5 วิ**
- มี logo (OEM หรือ TMOS) ต่อเนื่อง; วัดด้วยกล้อง 60–120 fps
- ไม่มีจอว่างช่วง loader (8–17 วิ)

---

## เฟส 5 — ทดสอบ Build, Preflight และเครื่องจริง N100

- เพิ่มเทสต์/preflight checks + build image + ตรวจ 20/20 + image checks
- ทดสอบบน N100 ครบทุกข้อ: boot video, Super+A slider, polkit (รหัสถูก/ผิด), TMS preview, Super+L lock screen, และหน้า boot installer

---

## ความเสี่ยง
- Font console ใหญ่ขึ้นอาจทำให้ TUI ล้นจอ (ต้องปรับ layout/ขั้นต่ำ)
- GRUB theme อาจทำให้ OEM logo หายหรือเพิ่มเวลา boot
- Blur/OSD interaction อาจกระทบ quick settings อื่น
- Polkit เป็น shell JS ภายใน อาจต้อง patch หลายจุด
- Preview orientation อาจต่างกันตาม GPU (Intel/AMD/VM)

---

## ภาคผนวก A) ข้อมูลจาก `/home/timeandtime/Mounts/TMOSaa` (ตรวจเร็ว ก่อนถอด)

ตรวจแบบ read-only (ดิสก์ N100 `/dev/sdc2`):
```
PROFILE=gnome  GPU=intel  WIFI=on  BLUETOOTH=on  TMGIT=off  FEDORA_RELEASE=45
/etc/plymouth/plymouthd.conf : Theme=tmos  (script theme)
/usr/share/plymouth/themes  : bgrt details spinner text tmos tribar
extension wallpaper-player.js : มี attachLockWallpapers (2 จุด)
extension.js : 76,285 bytes, mtime 2026-11-24 20:21
/etc/tmos/wallpapers/gdm.json : ไม่มี (ไม่มี assignment → default gdm.svg)
/home/test/.config/tmc/ : wallpaper-applied.json, wallpaper-displays.json
                          (ไม่มี wallpaper.json / wallpaper-lock.json)
journal ล่าสุด: boot 13:40:18–13:43:05, gnome-shell 1667
  - “GNOME Shell started …” , “Registering display with GDM”
  - warning: value "-nan" … property 'translation-y'
```
### ข้อสรุปจาก TMOSaa
- เครื่องนี้ใช้ `tmos` (ไม่มี tmos-bgrt) → สอดคล้อง build 64/65
- ยังไม่มี lock wallpaper/desktop wallpaper ที่ตั้งไว้ → lock ต้อง fallback GDM
- extension มี lock feature แล้ว แต่ `_createBackground` ยัง bind session wallpaper
  → น่าจะเป็นเหตุที่ Super+L ไม่เหมือน GDM (ข้อ 6)
- warning `translation-y = -nan` ควรตรวจต่อว่ามาจาก banner/lock positioning
  หรือ control center (อาจเกี่ยวข้องข้อ 3)
