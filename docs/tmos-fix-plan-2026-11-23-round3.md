# TMOS — แผนแก้รอบ 3 (2026-11-23)

> **สถานะ: เขียนแผนเท่านั้น — ยังไม่แก้โค้ดตามเอกสารนี้**
> เป้าหมาย: GDM ไม่มี fade ตอนเปิด, จุด polkit ไม่ขยับซ้ายตอนกดยืนยัน,
> และ placeholder `Password` อยู่กลางช่อง

---

## 1) อาการที่ต้องแก้

| # | หน้า | อาการ |
|---|---|---|
| 1 | GDM password | ตอนบูต ช่องรหัสยัง **จาง/fade มาแสดง** แม้แก้ fade หลักแล้ว |
| 2 | sudo/polkit | พิมพ์รหัสแล้วกด **Authenticate/ยืนยัน** จุด `■` **ขยับไปทางซ้ายเล็กน้อย** |
| 3 | sudo/polkit | placeholder `Password` **ชิดซ้าย** ไม่กลางช่อง |
| 4 | GDM | placeholder `Password` ต้องอยู่กลางช่อง (ตรวจว่าไม่ regression) |

---

## 2) หลักฐาน/จุดที่พบในโค้ด

### 2.1 GDM ยังมี fade
- `build/tmos-build-gdm-theme.c` patch `loginDialog.js` เฉพาะ:
  - `open()`: `opacity = 255` ไม่มี `ease`
  - `_showPrompt()`: `authPrompt.opacity = 255`
  - banner fade
- แต่ `AuthPrompt` ยังมี fade ของ **entry area / button** ใน
  `authPrompt.js`:
  - `_showPrompt`/`_onShowMessage` → `_fadeInElement(this._entryArea)`
  - `_onShowButton` → `_fadeInElement(this._authButton)`
  - `setQuestion` → `_fadeInElement(this._entryArea)`
  - `_fadeInElement(element)` ตั้ง `opacity = 0` แล้ว `ease({opacity:255, duration:MESSAGE_FADE_OUT_ANIMATION_TIME})`
- `loginDialog.js` ยังมี `_loginScreenSessionActivated()` ที่
  `this.ease({opacity:255, duration:_FADE_ANIMATION_TIME})`
- `authPrompt.js` ไม่ได้ถูก override ใน `G_RESOURCE_OVERLAYS`
  (ปัจจุบัน override เฉพาะ `/usr/share/tmos/gdm-shell-gdm/loginDialog.js`,
  `panel.js`, `tmosWallpaper.js`)

### 2.2 polkit จุดขยับซ้าย
- `polkitAgent.js` `AuthenticationDialog`:
  - `_onEntryActivate()` ตั้ง `passwordEntry.reactive = false`
  - `_onSessionRequest()` เรียก `passwordEntry.show()`, `set_text('')`,
    `reactive = true`
- `_stylePasswordEntry()` ใน extension ตั้ง `show_peek_icon = false`,
  `x_align = CENTER` **ครั้งเดียว** และ watch เฉพาะ:
  `notify::text`, `notify::password-char`, `notify::password-visible`
- ไม่ได้ watch `notify::reactive`, `notify::mapped`, `notify::show-peek-icon`,
  `notify::secondary-icon`
- เมื่อ polkit เปลี่ยน state/สร้าง icon ใหม่ (peek/busy/secondary) ความกว้าง
  text area อาจเปลี่ยน → `x_align: CENTER` จัดกลุ่มจุดใหม่ → ขยับซ้าย
- CSS ปัจจุบัน:
  - `padding: 12px 14px` (สมมาตร)
  - ยังไม่มี rule ที่บังคับ `.peek-password` / secondary icon ให้ width 0
  - ถ้า icon กลับมาแสดง จะกินความกว้างด้านขวา จุดจึงเลื่อนซ้าย

### 2.3 placeholder ชิดซ้าย
- GDM: hint ถูกจัดกลางจาก layout ของ `_entryArea`/`StLabel` (ภาพ
  `01-idle.png` center ≈ 1015) — ต้องรักษาไว้
- polkit: `St.Entry` hint label (`StLabel.hint-text`) ไม่ได้ตั้ง
  `x_align = CENTER` และ CSS ยังไม่มี `text-align: center`
  → ภาพ `92-polkit.png` เห็น `Password` ชิดซ้าย (x ≈ 489)

---

## 3) แผนแก้ (ยังไม่ลงมือ)

### 3.1 GDM — ปิด fade ที่เหลือ
1. เพิ่ม `authPrompt.js` overlay ใน `build/tmos-build-gdm-theme.c`
   - ดึง `/org/gnome/shell/gdm/authPrompt.js` จาก `libshell-*.so`
   - replace `_fadeInElement()` ให้เป็น:
     ```js
     _fadeInElement(element) {
         if (!element) return;
         element.set({ opacity: 255, visible: true });
     }
     ```
   - เขียนไปที่
     `/usr/share/tmos/gdm-shell-gdm/authPrompt.js`
   - ใช้ `G_RESOURCE_OVERLAYS=/org/gnome/shell/gdm=...` เดิม
2. Patch `loginDialog._loginScreenSessionActivated()`
   - เปลี่ยน `this.ease({opacity:255,...})` เป็น `this.opacity = 255;`
   - คง `_bindOpacity/_unbindOpacity` ไว้เฉพาะกรณีสลับ session จริง
3. ตรวจว่า `_onVerificationComplete` (fade หลัง login) ไม่ถูกแตะ
   เพราะเป็นช่วงออกจาก GDM ไม่ใช่ตอนเปิด
4. เพิ่ม test:
   - builder มี `authPrompt.js` overlay
   - `_fadeInElement` ไม่มี `.ease(`
   - `_loginScreenSessionActivated` ไม่มี `duration: _FADE_ANIMATION_TIME`

### 3.2 polkit — ทำให้จุดนิ่ง
1. `_watchPasswordEntry()` เพิ่ม signal:
   - `notify::reactive`
   - `notify::mapped`
   - `notify::show-peek-icon`
   - `notify::secondary-icon`
   ทุกตัวเรียก `_stylePasswordEntry(entry)`
2. `_stylePasswordEntry()`:
   - `entry.show_peek_icon = false`
   - `text.set_x_align(Clutter.ActorAlign.CENTER)`
   - หลีกเลี่ยงการคำนวณ `translation_x` จาก width (แก้ปัญหาเดิม)
3. CSS เพิ่ม:
   ```css
   .prompt-dialog-password-entry .peek-password,
   .prompt-dialog-password-entry .peek-password StIcon {
       width: 0 !important;
       min-width: 0 !important;
       margin: 0 !important;
       padding: 0 !important;
       opacity: 0 !important;
   }
   ```
   เพื่อไม่ให้ icon กลับมากินความกว้าง
4. ตรวจ `:insensitive` / `:focus` ว่า padding, font-size, letter-spacing
   เท่ากับ normal (rule เดียวกันทุก state)
5. ถ้ายังขยับ:
   - วัด `entry.get_allocation_box()` และ `text.get_allocation_box()`
     ก่อน/หลัง Authenticate ใน VM
   - ถ้า text actor width เปลี่ยนจริง ให้ใส่ entry ในการ์ด/กล่องความกว้างคงที่
     หรือ reserve icon slot ซ้าย-ขวาให้เท่ากัน

### 3.3 placeholder กลางช่อง
1. polkit:
   - หา hint label ภายใน entry (`StLabel.hint-text` หรือ child ที่ style
     class นี้) แล้วตั้ง `x_align = CENTER`, `x_expand = true`
   - เพิ่ม CSS:
     ```css
     .prompt-dialog-password-entry StLabel.hint-text {
         text-align: center;
     }
     ```
2. GDM:
   - ตรวจ hint ยัง center (ไม่ต้องแก้ถ้าไม่ regression)
   - เพิ่ม test ว่า hint rule ยังอยู่
3. ตรวจทั้ง 3 สถานะ: ว่าง, focus, กำลัง authenticate

---

## 4) ไฟล์ที่คาดว่าจะแก้

| ไฟล์ | สิ่งที่แก้ |
|---|---|
| `build/tmos-build-gdm-theme.c` | `authPrompt.js` overlay + `_loginScreenSessionActivated` |
| `Extension/topbar-appgrid@local/extension.js` | watch state เพิ่ม, center hint |
| `Extension/topbar-appgrid@local/stylesheet.css` | peek icon width 0, hint center, state padding |
| `tests/test-gdm-login-wallpaper.cjs` | authPrompt overlay/no fade |
| `tests/test-tmos-extension-password-input.cjs` | state hooks, hint center |
| `docs/tmos-test-checklist-2026-11-23.md` | ผลตรวจรอบ 3 |

---

## 5) แผนตรวจใน VM

1. Boot → จับภาพ GDM ตั้งแต่เฟรมแรก:
   - เฟรมแรกต้องมีช่องรหัส opacity เต็ม (ไม่ใช่ 0 แล้วค่อยจาง)
   - วัดค่า mean/pixel diff ระหว่างเฟรมแรกกับ idle
2. พิมพ์ 8 ตัว → จับภาพก่อนกด Authenticate
3. กด Authenticate → จับ 10 เฟรมห่าง ~80 ms
   - วัด bbox/center ของจุดทุกเฟรม
   - ต้องได้ center เดิม ±2 px และ spacing เดิม
4. ตรวจ placeholder:
   - ก่อนพิมพ์: bbox center ของ `Password` ต้องตรงกลางช่อง ±2 px
5. ผ่าน preflight + build image + ตรวจ hash

---

## 6) เกณฑ์ผ่าน

- GDM: ไม่มีเฟรม fade ของช่องรหัส (เปิดมา opacity 255)
- polkit: จุด `■` center ไม่เปลี่ยน > 2 px ตอนกด Authenticate
- placeholder `Password` center ±2 px ทั้ง GDM และ polkit
- ไม่มี regression ที่จุด/ระยะห่าง/ฟอนต์ในสถานะ focus/insensitive

> **ยังไม่มีการแก้โค้ดใด ๆ ตามแผนนี้ใน commit นี้**
---

## 7) ตรวจ `/home/timeandtime/Mounts/TMOSaaa` (N100) — 2026-11-23

> ผลตรวจจาก disk ที่ mount อยู่ (อ่านอย่างเดียว) — **ยังไม่แก้โค้ด**

### 7.1 ข้อมูลเครื่อง
- `GPU=intel` (N100, i915), `PROFILE=gnome`
- `WIFI=on`, `BLUETOOTH=on`, Fedora 45
- TMF บน disk นี้มี `pathIsMountpoint` แล้ว (3 จุด) → fix TMF อยู่ในเครื่องนี้
- `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"` มีแล้ว
- first-boot check: `pass=4 fail=1 skip=1`
  - boot 53.247s (firmware 7.942 + loader 8.883 + kernel 0.724 + initrd 13.753 + userspace 21.943)
  - TMS KMS capture FAIL (Polkit), Plymouth visual SKIP

### 7.2 Error ที่ต้องแก้ (สำคัญ)

#### A. Wi-Fi RTL8821CE ใช้ไม่ได้ — firmware หาย
```
rtw88_8821ce 0000:01:00.0: failed to request firmware
rtw88_8821ce 0000:01:00.0: failed to load firmware
rtw88_8821ce 0000:01:00.0: probe with driver rtw88_8821ce failed with error -22
```
- `/usr/lib/firmware/rtw88/` **ไม่มี**
- `realtek-firmware` **ไม่ได้ติดตั้ง**
- `linux-firmware` ใน Fedora 45 ไม่มี rtw88 (แยกเป็น `realtek-firmware`)
- แผนแก้:
  1. ใน `tt-install-target` เพิ่ม `packages+=(realtek-firmware)` เมื่อ `wifi_support=on`
  2. เพิ่ม verification: `firmware_present "$target/usr/lib/firmware/rtw88/rtw8821c_fw.bin*"`
  3. ตรวจ `iw`/`wpa_supplicant`/`NetworkManager-wifi` ยังมี
  4. ทดสอบ N100: `ip link` ต้องเห็น `wlan0`, `dmesg | grep rtw88` ต้องไม่มี error
- หมายเหตุ: ถ้าไม่รองรับ Wi-Fi รุ่นอื่น ให้คงนโยบายเฉพาะ Realtek RTL8821CE + Intel ที่มีอยู่

#### B. GDM/extension มี disposed-object warnings
```
Object St.Button ... has been already disposed — impossible to set any property
Object St.Widget ... has been already disposed
Object Gjs_status_system_PowerToggle ... has been already disposed
```
- เกิดตอน GDM เริ่ม/ปิด session และตอน shutdown
- ยังไม่ crash แต่ควรแก้เพราะอาจทำให้ extension/Power menu มีอาการค้าง
- แผนแก้:
  - ก่อน set property ใน `_stylePasswordEntry` / `_watchPasswordEntry`
    ตรวจ `entry`/`text` ยังไม่ถูก destroy (`text.get_stage()`, `entry.mapped` หรือ flag)
  - `_hookPowerMenu` เก็บ signal id และ disconnect ตอน disable
  - `_openPowerDialog` ตรวจ `this._powerDialog`/actor disposed ก่อน `close()`
  - เพิ่ม test ว่า disable แล้วไม่ throw

### 7.3 Warning ที่ยังไม่Critical (บันทึกไว้)
- `gkr-pam: unable to locate daemon control file`
  - มี `tmos-gnome-keyring` / `tmos-gnome-keyring-pam` ติดตั้งแล้ว
  - อาจเป็น control file `/run/user/<uid>/keyring/control` ไม่ถูกสร้างตอน login
  - แผน: ตรวจ service/autostart ของ gnome-keyring, ถ้าไม่ใช้ keyring ให้ปิด PAM module เพื่อลด log
- `Gdm: Failed to list cached users` + `ColorManager activation failed`
  - startup race กับ AccountsService/colord; ตรวจว่า service ถูก enable
- `intel_ish_ipc: Timed out waiting for HW ready` / `ISH hw start failed`
  - firmware `intel/ish` มีอยู่; น่าจะเป็น hardware/kernel; ไม่กระทบภาพ/เสียง
- `ibus-daemon` ไม่มี (มีแต่ `ibus-libs`)
  - TMOS ใช้ xkb layout; ถ้าไม่ต้องการ IME ให้ถือว่าเป็นเจตนา
- ACPI `TPD0` not found, UFS RPMB, i801 SMBus busy
  - firmware/kernel/hardware ปกติ; ไม่ใช่ TMOS regression

### 7.4 สิ่งที่ **ไม่พบ**
- ไม่พบ `EXT4-fs error`, `I/O error`, `remount read-only` หรือ filesystem corruption
- ไม่พบ TMF `Internal server error` ใน boot นี้ (TMF มี fix แล้ว)
- GDM/polkit: ยังไม่มี round-3 fix (fade/จุดขยับ/placeholder) — อยู่ในแผนข้อ 1–3

### 7.5 ลำดับทำรอบ 3 (หลังอนุมัติ)
1. GDM fade (`authPrompt.js` overlay + `_loginScreenSessionActivated`)
2. polkit จุดนิ่ง (state hooks + peek icon width 0)
3. placeholder center
4. Wi-Fi firmware (`realtek-firmware` + verification)
5. disposed-object guards
6. preflight → build image → VM → N100 (Wi-Fi + Plymouth + TMS KMS)

---

## 9) ตรวจ `/home/timeandtime/Mounts/TMOS` — ทำไม Plymouth ยังช้า/มีจอดำ

> disk นี้เป็น N100 GNOME (`GPU=intel`, `PROFILE=gnome`, `WIFI=on`)
> อ่าน journal แบบ read-only — **ยังไม่แก้โค้ด**

### 9.1 เวลาบูตที่วัดได้
จาก `/var/log/tmos-first-boot-check.log`:
```
firmware 7.942s + loader 8.883s + kernel 0.724s + initrd 13.753s + userspace 21.943s = 53.247s
graphical.target reached after 21.942s in userspace
```
- ก่อน Plymouth เริ่ม มี firmware + loader ≈ **16.8s**
- initrd ใช้ **13.75s** (simpledrm-only, `rd.driver.pre=nvme simpledrm`)
- userspace ถึง graphical target **21.9s**

### 9.2 Timeline ของ boot ที่บันทึกไว้ (22:05:39)
```
22:05:39  kernel: simpledrm initialized, fbcon: Deferring console take-over
22:05:40  plymouth-start.service started
22:05:50  initrd-switch-root (initrd ~10s)
22:05:52  switch-root stopped
22:05:54  i915 loaded, fbcon: Deferring console take-over
22:06:00  plymouth-quit-wait.service started
22:06:00  gdm.service started
22:06:02  GDM gnome-shell starts
22:06:03  gdm.service: Main process exited, status=1/FAILURE
22:06:03  gdm.service: Killing process 971 (plymouth) with SIGKILL
22:06:03  fbcon: Taking over console
22:06:03  Console: switching to colour frame buffer device 240x67
22:06:03  plymouth-quit-wait.service stopped
22:06:07  GDM gnome-shell i915/EGL ready (แจ้งภาพ)
```
→ เห็นช่วง **22:06:03–22:06:07** ที่ Plymouth ถูกปิดและ fbcon เข้ายึด console
ก่อน GDM จะวาดจริง ประมาณ **4 วินาที**

### 9.3 Root cause ที่พบ

#### A. `plymouth-quit.service` ไม่ได้ทำงานตามที่ออกแบบ
- มี drop-in:
  `ExecStart=-/usr/bin/plymouth quit --retain-splash`
- แต่ `gdm.service` มี:
  ```
  Conflicts=plymouth-quit.service
  After=plymouth-quit.service
  ```
  → `plymouth-quit.service` ไม่ถูก start ตอน boot (journal ไม่มี start)
  → drop-in `--retain-splash` **ไม่เคยถูกใช้**
- GDM เป็นคนสั่ง `plymouth quit` เอง (และ kill plymouth process)
- `gdm.service` ยัง fail ด้วย `status=1` แล้วค่อย restart ใน boot นี้
  ทำให้มีช่วงที่ไม่มีทั้ง Plymouth และ GDM

#### B. fbcon เข้ายึด console หลัง Plymouth quit
- kernel ตั้ง `fbcon: Deferring console take-over` ตั้งแต่ simpledrm/i915
- เมื่อ Plymouth quit ที่ 22:06:03 → `fbcon: Taking over console`
  + `Console: switching to colour frame buffer device 240x67`
- การ takeover นี้เขียนทับ/ล้างเฟรม splash ก่อน GDM วาด
- แม้ใช้ `--retain-splash` ก็ยังต้องทดสอบว่า fbcon takeover ล้างภาพหรือไม่

#### C. GRUB background ยังไม่ยืนยันว่าแสดงจริง
- `/etc/default/grub` มี `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"`
- แต่ `grub.cfg`/`tmos-grub.png` อ่านไม่ได้ด้วย user (permission)
- ต้องตรวจด้วย root/ตอนบูตว่า `background_image` ถูกใช้จริง
- ถ้า GRUB ไม่วาด background (timeout=0/hidden) ช่วง loader 8.9s จะยังดำ

#### D. comment ใน `/etc/default/grub` ล้าสมัย
- comment บอก “native DRM driver available … forcing simpledrm makes splash disappear”
- แต่ค่าจริงคือ `UseSimpledrm=1` + simpledrm-only initramfs
- ทำให้สับสนเวลาวิเคราะห์/แก้รอบถัดไป

### 9.4 แผนแก้ (ยังไม่ลงมือ)

1. **GDM handoff**
   - ทดสอบ service แยก `tmos-plymouth-retain.service`:
     `Before=gdm.service`, `ExecStart=/usr/bin/plymouth quit --retain-splash`
     (ชื่อ unit ใหม่เพื่อไม่ชน `Conflicts=plymouth-quit.service` ของ GDM)
   - หรือ patch `gdm.service` ให้ไม่ `Conflicts=plymouth-quit.service`
     และให้ `plymouth-quit` (retain) ทำงานก่อน GDM
   - วัดว่า `fbcon: Taking over console` ยังเกิดก่อน GDM หรือไม่
   - ถ้า fbcon ยังล้างภาพ ให้ทดลองคง plymouthd ไว้จน GDM พร้อม
     (hold/quit หลัง GDM first frame) หรือใช้ BGRT/two-step
2. **GRUB / ก่อน Plymouth**
   - ตรวจ `grub.cfg` ว่ามี `background_image` และไฟล์มีจริง
   - ตรวจภาพตั้งแต่ power-on ว่า logo GRUB ต่อเนื่องถึง Plymouth
   - ถ้าไม่ต่อเนื่อง พิจารณา `GRUB_TIMEOUT`/background draw หรือ BGRT theme
3. **initrd 13.75s**
   - ตรวจ dracut modules/firmware ที่ยังไม่จำเป็น (simpledrm-only อยู่แล้ว)
   - ลดขนาด/จำนวน module เพื่อลดเวลา initrd
   - แต่ต้องยืนยันว่า logo ถูกแสดงระหว่าง initrd ไม่ใช่ดำ
4. **firmware/loader 16.8s**
   - เป็นข้อจำกัดฮาร์ดแวร์/เฟิร์มแวร์เป็นหลัก
   - สิ่งที่ TMOS ทำได้คือ GRUB background/BGRT ให้มี logo ระหว่างรอ
5. **แก้ comment `/etc/default/grub`** ให้ตรงกับ simpledrm-only
6. **ทดสอบซ้ำ**
   - อัดวิดีโอ 120–240 fps ตั้งแต่กดเปิด
   - วัดช่วงดำ: ก่อน Plymouth / หลัง Plymouth quit → GDM
   - ต้องไม่มีช่วงดำ > 1 เฟรม และ logo ต่อเนื่อง

### 9.5 ข้อสังเกตเพิ่ม
- `GRUB_BACKGROUND` ถูกใส่ทุก installed profile (gnome/server/minimal)
  → ถ้า Server/Minimal ต้องการดำสนิท ต้องแยกตาม profile
- Wi-Fi RTL8821CE ยัง error (`realtek-firmware` ไม่ได้ติดตั้ง) — อยู่ในแผนข้อ 7

---

## 10) GDM → GNOME: เหมือนยังเห็น topbar

> **หมายเหตุ:** วิดีโอที่แนบมา (`video_20261124_060913.mp4`, 46.6s)
> จบที่หน้า GDM login ยังไม่ถึงช่วงล็อกอินเข้า GNOME
> จึงยังไม่มีเฟรมยืนยัน topbar ตอน transition — ต้องอัดช่วงล็อกอินเพิ่ม

### 10.1 สิ่งที่สังเกต
- ผู้ใช้เห็นแถบด้านบนคล้าย topbar ระหว่าง GDM → GNOME
- ภาพที่แนบมาเป็นหน้าต่าง TMS ซึ่งมี **window CSD titlebar**
  (minimize/maximize/close) ตรงกลางบน — อาจถูกเข้าใจผิดว่าเป็น topbar
- ต้องแยก 2 กรณี:
  1. **GNOME Shell panel** โผล่ชั่วคราวตอนเข้า session
  2. **TMS/Chromium window decoration** (ไม่ใช่ topbar)

### 10.2 จุดในโค้ด
- `Extension/topbar-appgrid@local/extension.js`
  - `_update()` ซ่อน `this._panelBox.hide()` แต่ถูกเรียก **ท้าย** `enable()`
  - `enable()` ทำงานหนักหลายอย่างก่อน `_update()` (background, tray, wallpaper,
    control center, injections ฯลฯ)
  - `Main.layoutManager.panelBox.visible = true` ตอน `disable()` (ไม่เกี่ยว)
- GDM ใช้ `gdm-shell-ui/panel.js` hook `Panel.prototype._updatePanel`
  → `this.hide(); Main.layoutManager.panelBox.hide();` (ซ่อนใน GDM)
- user session ไม่มี hook แบบ GDM ก่อน extension enable

### 10.3 แผนแก้ (ยังไม่ลงมือ)
1. ซ่อน panel ให้เร็วที่สุดใน `enable()` **ก่อน** งานหนัก:
   - `this._panelBox = Main.layoutManager.panelBox; this._panelBox.hide();`
   - `Main.panel.visible = false;` / `Main.panel.hide()`
   - ตั้ง `panelBox.height = 0` ชั่วคราว
2. เพิ่ม hook `Main.layoutManager._updateVisibility` หรือ
   `Main.sessionMode` `updated` ให้ซ่อน panel ทันทีตั้งแต่ session เริ่ม
3. ตรวจว่า panel ไม่ถูก `show()` โดย `overview`/extension อื่น
4. อัดวิดีโอช่วง login 120 fps แล้วดูเฟรมแรกของ GNOME:
   - ถ้าเห็น panel → แก้ตามข้อ 1–2
   - ถ้าเห็นเฉพาะ titlebar ของ TMS → ไม่ใช่ topbar; ปรับ CSD/วิดีโอ
5. เพิ่ม test: `enable()` ต้องเรียก `panelBox.hide()` ก่อน setup อื่น

---

## 11) TMS ยังดึงหน้าจอได้แค่มุม

### 11.1 อาการ
- ภาพ TMS `Screen preview` เป็นภาพ **zoom/crop** ของ wallpaper
  (เห็นเปลือกไม้ใกล้ ๆ) ไม่ใช่ภาพเต็มจอ 1920×1080
- ยังไม่ยืนยันว่า **ไฟล์ export/stream** ก็ crop หรือเฉพาะ preview

### 11.2 จุดในโค้ดที่ต้องตรวจ
- `App/TMS/src/kms/tms-kms-broker.c`
  - `export_plane()` ส่ง `width/height`, `src_x/y/w/h` (16.16), `dst_x/y/w/h`,
    `rotation`, `modifier`, `pitches/offsets`
  - ต้องตรวจค่าจริงด้วย `tms-kms-client --capture DISPLAY_ID`
    ว่า primary plane เป็น 1920×1080, src 0,0, dst 0,0
- `App/TMS/src/media/kms-gpu-compositor.c`
  - `render_layers_timestamped()` แปลง `src_*` เป็น UV และ `dst_*` เป็น NDC
  - **พบความเสี่ยง:** `first_fd` ถูกประกาศนอก loop แล้วบวกสะสม
    `for prior < index first_fd += planes[prior].fd_count;`
    → เครื่องที่มีหลาย plane (primary + cursor/overlay) อาจใช้ fd ผิด
    ควร reset `first_fd = 0` ทุก iteration
  - ตรวจ `rotation`/reflection, `modifier` import, `copy_plane_to_texture` fallback
- `App/TMS/src/media/preview-frame-socket.c` + `App/TMB/.../tma_kms_preview.cc`
  - ส่ง/นำเข้า DMA-BUF ด้วย `width/height/pitch/offset/modifier`
  - ถ้า preview import ใช้ stride/modifier ผิด → ภาพ preview เพี้ยน
    แต่ export อาจถูก
- `App/TMS/src/media/tms-kms-media.c`
  - output เป็น 1920×1080; ตรวจว่า compositor ใช้
    `capture->response.width/height` ถูกต้อง

### 11.3 แผนตรวจ (แยก preview vs export)
1. ตั้ง wallpaper ทดสอบ 4 สีตรงมุมจอ (แดง/เขียว/น้ำเงิน/เหลือง)
2. เปิด TMS preview → ถ่าย screenshot
3. กด export/record 1–2 วินาที → เล่นไฟล์ด้วย TMV/ffprobe
4. เปรียบเทียบ:
   - **preview ถูก แต่ export crop** → compositor/VAAPI
   - **preview crop แต่ export ถูก** → TMA preview import
   - **ทั้งคู่ crop** → broker plane metadata / compositor fd/geometry
5. เก็บ `tms-kms-client --capture` JSON:
   - `width/height`, `src_x/y/w/h`, `dst_x/y/w/h`, `rotation`,
     `modifier`, `plane_type`, `fdCount`
6. ตรวจ multi-plane fd indexing (แก้ `first_fd` ในแผน)
7. เพิ่ม test pattern test ใน `App/TMS/tests/media/` (four corners)

### 11.4 แผนแก้เบื้องต้น (ยังไม่ลงมือ)
- แก้ `first_fd` ให้ reset ต่อ plane
- ถ้า metadata plane ผิด → แก้ `export_plane` (src/dst/rotation)
- ถ้า preview import ผิด → แก้ `tma_kms_preview.cc` (pitch/modifier/offset)
- ถ้า EGL import ผิด → ตรวจ `import_plane`/fallback copy
- เพิ่ม regression test ด้วยภาพ 4 มุม และ multi-plane fd offsets

---

## 12) TMS preview: กระพริบตอนอัปเดต + จับจอในจอ (screen-in-screen)

> ข้อมูลจากผู้ใช้: อัดวิดีโอแล้วภาพกระพริบ, คิดว่าเป็นที่ preview ของ TMS,
> preview ยังกระพริบตอนอัปเดต, และบางครั้งจับภาพเป็น TMS ซ้อนกันหลายชั้น
> **ยังไม่แก้โค้ด** — เพิ่มเข้าแผนก่อน

### 12.1 อาการ
- Preview ของ TMS กระพริบ/วาบเป็นช่วง ๆ ตอนอัปเดตเฟรม
- อัดวิดีโอจาก TMS แล้วเห็นอาการกระพริบนั้นติดไปในไฟล์
- บางครั้งภาพที่แคปได้มี **หน้าต่าง TMS + preview ของ TMS เอง** ซ้อนกัน
  (screen-in-screen) — บางครั้งก็ไม่เป็น
- อาการ intermittence ขึ้นกับว่าตอนแคปเห็น preview layer หรือไม่

### 12.2 จุดในโค้ดที่เกี่ยวข้อง

#### TMA preview (ฝั่งแสดงผล)
- `App/TMB/tma/browser/tma_kms_preview.cc`
  - `TmaKmsPreview` ใช้ `ui::LayerWithExternalTexture`
  - `frame_timer_` ทุก 16 ms เรียก `PresentLatestFrame`
  - มี `PreviewFrameMustClear(last_frame_ns_, now)` และ `PreviewFrameIsFresh`
  - frame เก่าถูก ACK status 1 (drop) และอาจ **clear layer**
  - `parent_layer->StackAtBottom(layer_)` — preview เป็น native layer
    อยู่ในหน้าต่าง TMS (จึงถูก composited ลง primary plane)
- `App/TMS/web/js/app.js` + `style.css`
  - status poll ตั้ง `preview.width/height`, toggle `.on`
  - `native-preview-active` ใช้ `::before` clip-path เจาะช่อง preview
  - ถ้า status กระพริบ (hasFrame/previewConnected) แล้ว toggle class/ขนาด
    ทุก poll → preview อาจวาบ/กระพริบ

#### TMS KMS capture
- `App/TMS/src/media/preview-frame-socket.c`
  - ส่ง DMA-BUF + metadata, มี pending/ACK
  - ถ้า ACK มาช้า/หลุด หรือ frame ถูก replace ก่อน present
    → preview กระพริบ/ค้าง
- `App/TMS/src/media/tms-kms-media.c`
  - composited frame ถูกส่ง preview ทุกเฟรม
  - ตรวจ `previewFps`, `previewDropped`, `previewConnected`
- `App/TMS/src/media/kms-gpu-compositor.c`
  - output เป็น 1920×1080; ตรวจ geometry/rotation/fd (ดู section 11)

#### Screen-in-screen
- KMS capture อ่าน **primary plane ที่ composite แล้ว**
  ซึ่งมีหน้าต่าง TMS + native preview layer อยู่ด้วย
- เมื่อ preview แสดงผลบนจอเดียวกัน → ภาพที่แคปจึงมี preview ของตัวเอง
- บางครั้งไม่เห็นเพราะ preview layer ยังไม่ถูก compose / ยังไม่ fresh /
  หน้าต่างถูกบัง/อยู่คนละ workspace/แคปก่อนเฟรมแรก

### 12.3 แผนตรวจ (แยก flicker vs recursion)
1. **ปิด preview** (หยุด capture/preview) แล้วอัดหน้าจอ
   - ถ้าหายกระพริบ → ปัญหาอยู่ที่ preview pipeline
2. เปิด preview แต่วางหน้าต่าง TMS ไว้อีก workspace/จอ
   - ถ้าไม่เกิด screen-in-screen → ยืนยันว่าเป็นการแคป primary plane ที่มี preview
3. อัดจอ 120–240 fps เฉพาะ preview
   - วัดว่า preview วาบดำ/ขาวสลับกันกี่เฟรม
4. ดู status จาก TMS:
   - `previewFps` ต้องใกล้ target
   - `previewDropped` ต้องไม่เพิ่ม
   - `previewConnected` ต้องไม่ toggle
5. ใช้ wallpaper ทดสอบ 4 สี/ตัวเลขมุมจอ
   - ตรวจทั้ง preview และไฟล์ export (แยก preview vs encode)
6. ตรวจว่า `PreviewFrameMustClear` clear layer เมื่อ frame เก่าเกิน threshold
   หรือเมื่อ status เปลี่ยน

### 12.4 แผนแก้ที่เสนอ (ยังไม่ลงมือ)

#### A. กัน preview กระพริบ
- TMA preview: **hold last frame** ไม่ clear ระหว่างรอเฟรมใหม่
  - clear เฉพาะเมื่อ capture หยุดจริง (status off) ไม่ใช่ stale ชั่วคราว
  - ตรวจ `PreviewFrameMustClear`/`PreviewFrameIsFresh` threshold
- ใช้ double buffering: แสดงเฟรมล่าสุดจนได้เฟรมใหม่ที่ import สำเร็จ
- TMS web: อย่า toggle `.on`/width/height/class ทุก status poll
  - อัปเดตเฉพาะเมื่อค่าจริงเปลี่ยน
  - อย่า reset canvas size ถ้าไม่เปลี่ยน
  - หลีกเลี่ยงการ re-create clip-path/aperture ทุกเฟรม
- ตรวจ ACK/pending ของ `preview-frame-socket`:
  - ACK ต้องส่งหลัง present จริง ไม่ใช่หลังรับเข้า
  - ถ้า pending เต็ม ให้ drop อย่างสม่ำเสมอ ไม่ clear ภาพ

#### B. กัน screen-in-screen
- **แยก preview ออกจาก plane ที่ถูกแคป**:
  - วาด preview ลง **overlay plane** แยก และให้ broker **ข้าม plane นี้**
    (หรือข้าม plane id/role ของ TMS preview)
  - primary plane ยังแคปหน้าต่างอื่น/เดสก์ท็อป แต่ไม่มี preview ของ TMS
- ทางเลือกอื่น:
  - ย้าย preview ไปอีกจอ/อีก output ที่ไม่ถูกแคป
  - ใช้ capture region ที่ไม่รวม preview (แต่ภาพที่แคปจะขาดบริเวณนั้น)
  - ระหว่าง record/stream ให้ซ่อน preview (ถ้ายอมรับได้)
- ต้องทำให้ deterministic: ไม่ว่า preview จะ fresh/ไม่ fresh
  ภาพที่แคปต้องไม่มี preview ของ TMS

### 12.5 เกณฑ์ผ่าน
- preview นิ่ง ไม่มีเฟรมดำ/ขาวสลับตอนอัปเดต
- ไฟล์อัดไม่กระพริบ (ตรวจ 120–240 fps)
- ไม่มี screen-in-screen ของ TMS แม้เปิด preview ค้างไว้
- `previewDropped` ไม่เพิ่มผิดปกติ และ `previewFps` ใกล้ target

---

## 13) สถานะลงมือ (2026-11-24)

### ลงมือแล้วใน source
- GDM: เพิ่ม `authPrompt.js` overlay (`_fadeInElement` แสดงทันที)
  + patch `_loginScreenSessionActivated` ไม่ให้ fade
- polkit: watch `reactive/mapped/show-peek-icon/secondary-icon`
  + center hint + CSS peek icon width 0
- Wi-Fi: `realtek-firmware` ใน `tt-install-target` + `wifi-profile.txt`
  + ตรวจ `rtw88/rtw8821c_fw.bin`
- topbar: ซ่อน `panelBox`/`Main.panel` ต้น `enable()`
- TMS: reset `first_fd` ต่อ plane
- TMS web: ไม่ zero canvas/toggle `.on` จาก poll ชั่วคราว
- TMA: hold last preview frame (source) แทน clear เมื่อ stale
- TMS app tarball: repack แล้ว (native tools + web ใหม่)
- preflight/tests: เพิ่ม `test-wifi-firmware`, `test-tms-compositor-fd`,
  `test-tms-preview-stability`

### ยังค้าง
- **TMA Chromium binary**: source `tma_kms_preview.cc` แก้แล้ว
  แต่ยังไม่ได้ rebuild TMA shell; image build reuses prebuilt TMS `tms`
  → preview hold fix ยังไม่เข้า binary รอบนี้
- **screen-in-screen**: ยังไม่ได้แยก preview เป็น overlay plane
  ที่ broker ข้าม; TMS web แก้เฉพาะความนิ่งของ canvas
- ต้อง build image + ตรวจ GDM fade/polkit/Wi-Fi/TMS preview ใน VM/N100

---

## 14) Live USB: OEM logo → TMOS logo โดยไม่มีจอดำ

### 14.1 สาเหตุที่ live ยังมีจอดำ
- live initramfs ใช้ theme **`tmos-installer`** ซึ่งเป็น `script` theme
  และ `tmos-installer.script` ตั้ง:
  ```
  Window.SetBackgroundTopColor(0,0,0);
  Window.SetBackgroundBottomColor(0,0,0);
  ```
- เมื่อ Plymouth เริ่มวาดเฟรมแรก มันจะ **ทับ OEM logo ด้วยพื้นดำ**
  ก่อนวาด TMOS logo → เห็นจอดำ/วาบ
- GRUB live ไม่มี `background_image`; ใช้ `set gfxpayload=keep`
  แต่ `gfxterm`/kernel handoff อาจเคลียร์ framebuffer ก่อน Plymouth

### 14.2 สิ่งที่ repo มีอยู่แล้วแต่ยังไม่ถูกใช้กับ live
`build/generate-installer-splash.cjs` สร้าง **BGRT two-step themes**:
- `tmos-bgrt`
- `tmos-server-bgrt`
โดยใช้:
```
ModuleName=two-step
UseFirmwareBackground=true
DialogClearsFirmwareBackground=false
UseAnimation=false
Transition=none
```
ธีมสอง-step จะ **คง OEM logo จาก BGRT** แล้ววาด TMOS watermark ทับ
→ ไม่มีการเคลียร์เป็นดำระหว่าง OEM → TMOS

แต่ `build/build-initramfs.sh` ยัง include เฉพาะ:
```
--include "$PLYMOUTH_THEME" /usr/share/plymouth/themes/tmos-installer
```
และ `/etc/plymouth/plymouthd.conf` ของ live ยังชี้ theme `tmos-installer`
จึงไม่ได้ใช้ BGRT theme

### 14.3 แผนทำให้ live seamless (ยังไม่ลงมือ)
1. เพิ่ม `tmos-installer-bgrt` ใน `generate-installer-splash.cjs`
   - watermark = TMOS logo + `INSTALLER`
   - ใช้ `two-step`, `UseFirmwareBackground=true`
2. ใน `build/build-initramfs.sh`
   - include theme ใหม่ (`tmos-installer-bgrt`)
   - เขียน `/etc/plymouth/plymouthd.conf` ของ live ให้ `Theme=tmos-installer-bgrt`
   - `ShowDelay=0`, `DeviceTimeout=8`, `UseSimpledrm=1`
3. คง kernel cmdline:
   - `rd.plymouth=1 plymouth.enable=1`
   - `rd.driver.pre=simpledrm`
   - `vt.global_cursor_default=0 rhgb quiet`
   - ไม่โหลด i915/amdgpu ใน initramfs (simpledrm-only)
4. GRUB live:
   - `set gfxpayload=keep`
   - ถ้า `gfxterm` เคลียร์ OEM logo ให้เพิ่ม `background_image`
     (TMOS logo) หรือใช้ `console` โดยไม่แตะ framebuffer
5. ตรวจด้วยกล้อง 120–240 fps:
   - ASUS/OEM logo → TMOS logo ต้องไม่มีเฟรมดำคั่น
   - ถ้ายังมี ให้แยกช่วง: GRUB → kernel / kernel → Plymouth / Plymouth แรก
6. อย่าใช้ `--retain-splash` กับ live TUI หลัง installer เริ่ม
   (คนละช่วงกับ OEM→TMOS)

### 14.4 เกณฑ์ผ่าน
- ไม่มีเฟรมดำระหว่าง OEM logo กับ TMOS logo
- TMOS logo/INSTALLER แสดงต่อเนื่องจน installer TUI พร้อม

---

## 15) ลงมือรอบ 3.1 — TMA rebuild / screen-in-screen / Plymouth (2026-11-24)

### 15.1 TMA Chromium binary (preview hold เข้า binary จริง)
- ตรวจพบว่า checkout `/home/timeandtime/chromium/src` มี `tma/` เวอร์ชันใหม่
  (single-instance ฯลฯ) ที่ **ยังไม่เคย build ผ่าน** กับ Chromium 155
- แก้เฉพาะที่ทำให้ build ไม่ผ่าน โดยไม่แตะพฤติกรรม:
  - `tma_single_instance.cc`: เพิ่ม `<sys/file.h>` (flock), เลิกใช้
    `memset/memcpy` ที่ `-Wunsafe-buffer-usage-in-libc-call` ปฏิเสธ
  - `tma_browser_main_parts.cc`: `Shell::window()` เป็น `gfx::NativeWindow`
    แล้ว → ใช้ `views::Widget::GetWidgetForNativeWindow()`
- copy `tma_kms_preview.cc` (hold last frame) เข้า checkout แล้ว
  `ninja -C out/Default tma` → `[3/3] LINK ./tms`
  - object `tma_kms_preview.o` ใหม่กว่า source: 07:11 > 06:17
  - strip แล้ว 154,443,056 ไบต์, `--version-tms-media` =
    `TMS_GPU_BRIDGE=3 preview=3 overlay=2`
  - sha256 binary ใน tarball:
    `c04eddf59b6ad3b62db33c3a38e6da0888fb2cd102fae7a1c33ceace4f3f4c96`
- repack TMS: `tms-1.0.0.tar.gz` 65 MB (165 MB unpacked), media ABI `gpu=4`

### 15.2 Screen-in-screen: capture mask (แทน overlay-plane ที่ทำไม่ได้)
- ตรวจสถาปัตยกรรมจริง: preview เป็น `ui::LayerWithExternalTexture`
  ในหน้าต่าง Chromium (Wayland surface) → ถูก composite ลง primary plane
  - TMA เป็น Wayland client จึง **ขอ KMS overlay plane เองไม่ได้**
  - broker จึง "ข้าม plane ของ preview" ไม่ได้ เพราะ preview ไม่ใช่ plane แยก
- ทางแก้ที่ลงมือ: **mask เฉพาะ preview aperture ออกจากภาพที่ compose**
  1. TMA เขียน `$XDG_RUNTIME_DIR/tms-capture-mask`:
     `x y w h display_w display_h` (พิกเซลของจอ, relative ต่อจอ)
     - ตำแหน่ง = `web_view_->GetBoundsInScreen()` + `TMS_PREVIEW` rect
       (เฉพาะ preview ไม่ใช่ทั้งหน้าต่าง เพื่อให้ UI อื่นยังอยู่ในภาพ)
     - เฉพาะหน้าต่างที่ถือ preview aperture (`g_capture_mask_owner`)
     - อัปเดตเมื่อขอบเขต/visibility เปลี่ยน, ลบไฟล์เมื่อ preview ปิด/ซ่อน
  2. `tms-kms-media.c` อ่านไฟล์ก่อน compose; ใช้เฉพาะเมื่อ
     `display_w/h` ตรงกับความละเอียดที่แคป (กันไป mask ผิดจอ)
  3. `kms-gpu-compositor` วาดสี่เหลี่ยมดำทับ **หลัง** plane ทั้งหมด
     (`set_capture_mask`, ABI 4)
- ผล: ภาพที่ encode และภาพที่ preview เห็นจะไม่มี preview ซ้อนในตัวเอง
  (preview ยังเห็นเดสก์ท็อปทั้งจอ โดยมีสี่เหลี่ยมดำเล็ก ๆ ตรงตำแหน่ง aperture)

### 15.3 Plymouth live USB: OEM logo → TMOS ไม่มีจอดำ
- `generate-installer-splash.cjs` สร้าง `tmos-installer-bgrt`
  (two-step + `UseFirmwareBackground=true`, watermark TMOS + INSTALLER)
- `build-initramfs.sh`: include theme + `two-step.so` (ธีมนี้ใช้ watermark,
  ไม่ต้องใช้ label renderers ที่ต้องลาก pango/cairo เข้า initramfs)
- `config/packages/installer-runtime.txt`: เพิ่ม `plymouth-plugin-two-step`,
  `plymouth-plugin-label` (มีใน initramfs และ live root)
- live default เปลี่ยนเป็น `Theme=tmos-installer-bgrt` ทั้ง
  `runtime/config/live-root/...` และ `runtime/config/initrd-overlay/...`
- `build-live-root.sh` ติดตั้งไฟล์ธีมลง live root
- `verify-usb.sh`: เพิ่ม 3 ด่านตรวจ (live conf, initramfs conf+ไฟล์ธีม+plugin)

### 15.4 Plymouth → GDM handoff (จอดำ ~4 วิ)
- `gdm.service` มี `Conflicts=plymouth-quit.service` ทำให้ drop-in
  `--retain-splash` ไม่เคยทำงาน และ GDM kill plymouth → fbcon takeover
- เพิ่ม unit ใหม่ `tmos-plymouth-retain.service` (ชื่อใหม่จึงไม่ชน conflict):
  `Before=plymouth-quit-wait.service gdm.service`, `Conflicts=plymouth-quit.service`,
  `ExecStart=-/usr/bin/plymouth quit --retain-splash`, enabled ที่ multi-user.target
- ติดตั้งเฉพาะโปรไฟล์ GNOME (server/minimal คงพฤติกรรมเดิม)

### 15.5 เทสต์
- เพิ่ม `tests/test-tms-capture-mask.cjs` (4 checks)
- `test-mesa-scripts.cjs` อัปเดต live progress total 32 → 35
- `build/preflight-tests.sh` ผ่านทั้งหมด
- `run-native-package-fixture.sh` ผ่าน (ABI 4 ตรงกันทั้ง media/probe/lib)

---

## 16) ผลทดสอบ VM (build 20261124-080634-75088)

### 16.1 ติดตั้งจริงจาก USB image
- ติดตั้ง profile GNOME, GPU VM ลงดิสก์ 24 GiB สำเร็จ 17/17
  (ภาพ `/tmp/opencode/vm54/inst-progress-*.png`)
- target root ตรวจด้วย `debugfs` (ไม่ต้อง mount):
  - `/etc/timezone` = `Asia/Bangkok`
  - `/etc/default/grub` มี `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"`
  - `/usr/share/tmos/gdm-custom.css` + extension มี `letter-spacing: 6px`
  - `authPrompt.js` ที่ติดตั้งมี patch no-fade
  - `/opt/tmos/apps/tms/tms` sha256 =
    `4a3a44dd9cc9b63e946296f0c4ccce8e4bf0716b8dbf6255ef89e391290b8b01`
  - `tools/tms-kms-media.abi` = `gpu_abi=4`
  - `src/media/kms-gpu-compositor.h` = `ABI_VERSION 4u`
  - unit `tmos-plymouth-retain.service` + symlink ถูกติดตั้ง

### 16.2 Plymouth → GDM
- journal: `tmos-plymouth-retain.service` เริ่ม/จบที่ 09:46:34
  แล้ว `plymouth-quit-wait` จบทันที, GDM เริ่มต่อ
- **ไม่มี** `fbcon: Taking over console` หลัง retain quit
  (build 52 มี takeover นี้)
- splash ยังอยู่บนจอหลัง quit ~2 วิ จน GDM/mutter ตั้ง mode เอง
  → ยังเห็นเฟรมดำช่วง GDM compositor เริ่ม ~1.5–2 วิ
  (วัดจาก screendump 0.3 วิ/เฟรม; frame 025–029)
- ช่องว่างที่เหลือเป็นของ GDM เอง (mutter ต้องเป็น DRM master ก่อนวาด)
  ไม่ใช่ fbcon clear แล้ว

### 16.3 Live USB
- บูต live แล้วเห็น TMOS mark + `INSTALLER` จาก two-step theme
  (`/tmp/opencode/vm54-live/frame-009.png`) ก่อนเข้า TUI installer
- QEMU ไม่มี BGRT จึงเป็นพื้นดำ + watermark; การต่อ OEM logo
  ต้องวัดบน N100 จริง

### 16.4 TMS ใน VM — ข้อจำกัด
- `tmos-first-boot-check`: `TMS failed to start: No accessible supported
  VA-API render node was found` และ `TMS KMS list (no capturable display)`
- virtio-gpu ใน QEMU ไม่มี VA-API/KMS display ที่ TMS ต้องการ
  → **ทดสอบ capture/preview/capture-mask ต้องทำบน N100 (i915)**
- สิ่งที่ตรวจได้ใน VM คือ binary/ABI/source ของ capture mask ถูกติดตั้งจริง

---

## 17) ลดจอดำ Plymouth → GDM และทดสอบ capture mask แบบ runtime

### 17.1 ทดลองลำดับ Plymouth/GDM (บน VM ที่ติดตั้งแล้ว)
วัดด้วย screendump 0.12 วิ/เฟรม ทุกกรณี boot เดียวกัน:

| variant | splash จนถึง | จอดำ | greeter เฟรมแรก |
|---|---|---|---|
| baseline `Before=gdm` (ใน image) | ~7.2s | ~1.5s | ~9.0s |
| `After=gdm` + sleep 3 | ~8.1s | ~1.7s | ~9.8s |
| `After=gdm` + sleep 2, ไม่บล็อก graphical | ~6.4s | ~1.6s | ~7.9s |

→ การเลื่อนเวลา quit ไม่ลดช่องดำ เพราะ mutter/GNOME Shell ใช้เวลา ~1.5s
ตั้งแต่ยึด DRM จนวาดเฟรมแรก (ใน QEMU เป็น software rendering ด้วย)

### 17.2 ทำให้เฟรมแรกของ GDM ต่อเนื่องกับ splash
- พบว่า GDM ใช้ `gdm.svg` ขนาด **8.5 MB** เป็นพื้นหลัง → เรนเดอร์ช้าตอน login
- เปลี่ยนเป็น `/usr/share/tmos/gdm-splash.svg` (777 ไบต์):
  พื้นดำ + TMOS mark สีส้มกลางจอ **เหมือน Plymouth splash เป๊ะ**
- วัดซ้ำบน image ที่ publish: จอดำเหลือ **~0.8s (6 เฟรม @0.12s)**
  และเฟรมแรกของ greeter เป็นพื้นดำ + TMOS mark ตำแหน่งเดียวกับ splash
  (`/tmp/opencode/vm57-gap/frame-060.png`) → ต่อเนื่องทางสายตา
- ต้องชี้ทั้ง CSS และ extension fallback (`wallpaper-player.js`) เพราะ
  GDM อาจวาด wallpaper ผ่าน actor ของ extension
- ไฟล์: `runtime/config/gnome/usr/share/tmos/gdm-splash.svg`
  + `gdm-custom.css` (2 จุด) + เทสต์ `tests/test-gdm-splash-handoff.cjs`

### 17.3 Runtime test ของ capture mask (ไม่ต้องใช้ N100)
เพิ่ม fixture ที่รันจริงบน GPU ของเครื่อง build:
- `App/TMS/tests/media/capture-mask-gpu.test.c`
  - compose plane ขาว 64×64 ผ่าน compositor จริง แล้ว `glReadPixels`
  - ไม่มี mask → ขาวทั้งเฟรม
  - mask ครึ่งซ้าย → ซ้ายดำ ขวาขาว
  - mask ครึ่งขวา → ซ้ายขาว ขวาดำ
  - ปิด mask → ขาวทั้งเฟรม
  - ผล: `capture-mask GPU fixture passed (real composited pixels)`
- `App/TMS/tests/media/capture-mask-reader.test.c`
  - อ่านไฟล์ `tms-capture-mask` จริง: รับเฉพาะเมื่อ display ตรงกับที่แคป,
    ปฏิเสธ 0×0/ไฟล์ขาด/garbage, รองรับพิกัดติดลบ
  - ผล: `capture-mask reader fixture passed`
- ทั้งสองถูกรวมใน `build/preflight-tests.sh`

### 17.4 TMA writer — runtime แล้ว
รัน TMA shell ตัวจริง (binary ใน image) บน Wayland session ของเครื่อง build
กับหน้าทดสอบที่ตั้ง `document.title = "TMS_PREVIEW:100,100,400,300"`:
```
$ cat /run/user/1000/tms-capture-mask
100 128 400 300 1920 1080
```
- x/y = ตำแหน่ง content (0,28) + aperture (100,100)
- display 1920x1080 ตรงกับที่แคป → media reader จะ apply mask
- เป็นการยืนยันครบสาย: TMA เขียนไฟล์ → reader อ่าน → compositor วาด
  (สองขั้นหลังมี fixture รันจริง)

### 17.5 ยังต้องวัดบน N100
- เส้นทางเต็ม TMA (title → aperture → mask file) + preview/recording จริง
  ต้องมี i915/VA-API ซึ่ง QEMU ไม่มี
- ระยะจอดำจริงบน N100 (GPU เร่งความเร็ว) คาดว่าสั้นกว่า 1.1s ของ VM

---

## 18) รอบแก้จากผลทดสอบบน N100 (2026-11-24)

### 18.1 กด Enter หลังติดตั้งเสร็จ → จอวาดใหม่/ดำแวบ
- `installer/src/main.c` เดิมเรียก `clear_install_screen()` + `restore_install_terminal()`
  ก่อน `reboot()` → ออกจาก alternate screen ทำให้จอ repaint/ดำก่อนรีบูต
- แก้: เมื่อ `reboot(RB_AUTOBOOT)` สำเร็จ ให้คงเฟรม "Installation complete"
  ไว้บนจอแล้ว `pause()` จนเครื่องรีเซ็ต
- จะ clear/restore เฉพาะกรณี reboot **ล้มเหลว** (เพื่อแสดงข้อความ retry)
- เทสต์: `tests/test-installer-completion-screen.cjs` (เขียนใหม่)

### 18.2 GDM wallpaper เริ่มต้นหาย
- รอบก่อนเปลี่ยน GDM เป็นพื้นดำ+logo เพื่อลดจอดำ → ผู้ใช้เห็นว่า wallpaper หาย
- ผู้ใช้ยืนยัน: **ให้โหลด SVG เดิม** และยอมรับว่าเฟรมแรกของ GDM จะช้าขึ้น
  (ช่วง TMOS splash → GDM)
- แก้: ชี้ `gdm-custom.css` (2 จุด) และ `wallpaper-player.js` (GDM fallback)
  กลับไปที่ `/usr/share/backgrounds/tmos/gdm.svg` ตามเดิม
- `gdm-splash.svg`/`gdm-default.jpg` ที่ทดลองใช้ถูกลบออก
- ยังคง `tmos-plymouth-retain.service` ที่กัน fbcon เคลียร์ splash
- เครื่องติดตั้ง GNOME ใช้ BGRT two-step เหมือน live USB (ข้อ 18.4)

### 18.3 polkit: จุดขยับซ้ายตอนกด Confirm
- ต้นเหตุที่เป็นไปได้หลัก: GNOME เรียก `wiggle(this._passwordEntry)`
  เมื่อ auth ล้มเหลว (animation translation_x เริ่มทางซ้าย)
- แก้: ใน `_watchPasswordEntry` ผูก `notify::translation-x/y`
  แล้ว `entry.set_translation(0, 0)` → ตัวอักษร/จุดไม่ส่าย
  (ยังแสดง error label ตามปกติ)

### 18.4 Plymouth ขึ้นช้า / ให้เหมือน live USB (BGRT)
`/home/timeandtime/Mounts/TMOS` journal:
```
7.940s (firmware) + 9.191s (loader) + 732ms (kernel) + 13.777s (initrd) + 18.578s (userspace)
```
- Plymouth เริ่ม ~1 วิหลัง kernel แต่ก่อนหน้านั้นเป็น firmware+GRUB ~17 วิ
- ผู้ใช้ทดสอบ live USB บน stick จริง: OEM logo อยู่ต่อ → TMOS แทบไม่เห็นจอดำ
- แก้ให้เครื่องติดตั้งใช้วิธีเดียวกับ live:
  1. GNOME ใช้ `tmos-bgrt` (two-step + `UseFirmwareBackground=true`)
     - validation/initramfs รองรับธีมที่ไม่มี `.script`
     - initramfs ใส่ `.plymouth`, watermark, animation frames, `two-step.so`
  2. GRUB **ไม่ใช้ gfxterm/background/theme** และ `TIMEOUT_STYLE=hidden`,
     `GFXPAYLOAD_LINUX=keep` → คง framebuffer ของ firmware ไว้
     (OEM logo ไม่ถูกเคลียร์) จน Plymouth วาด TMOS ทับ BGRT
- Server/Minimal คง `tmos-server`/`tmos` ตามเดิม (text console)
- ธีม GRUB ที่เคยลองใน build 60 ถูกถอดออก (ไม่จำเป็น และทำให้ OEM logo หาย)


---

## 19) รอบแก้ล่าสุด (2026-11-24 เย็น)

### 19.1 หน้า tt-installer ไม่ให้เห็น boot log
- live root: `tt-installer.service`
  - `Before=plymouth-quit.service plymouth-quit-wait.service`
  - `TTYReset=no` (TUI วาดลง VT buffer ขณะ splash ยังบัง)
  - `ExecStartPre=/bin/sh -c 'printf "\033[H\033[2J\033[3J" >/dev/tty1'`
- `plymouth-quit.service.d/10-tmos-installer-delay.conf` หน่วง 1 วิ
- `installer/src/main.c` ล้าง normal screen + scrollback (`ESC[3J`) ก่อนเข้า alternate screen

### 19.2 สาเหตุ “จุด 3 จุด” = Plymouth tribar fallback
- `/usr/share/plymouth/themes/default.plymouth` → `Name=Tribar`, `ModuleName=tribar`
- `tmos-bgrt` โหลดไม่สำเร็จบนเครื่องทดสอบ → Plymouth fallback เป็น tribar (แท่ง 3 อันบนพื้นเทา)
- แก้: เครื่องติดตั้ง GNOME กลับไปใช้ **`tmos` script theme** (พิสูจน์แล้วว่าแสดง splash)
- live USB ยังใช้ `tmos-installer-bgrt` (BGRT/OEM logo ต่อเนื่อง)
- GDM ยังใช้ `gdm.svg` เดิม

### 19.3 สถานะ build
- build 63: `6e1da48a0a7f5c7d5dd4be6e06d14ff25fcc24eb2cb332b03372fa97427accfe` (20/20, 37/37)
  มี fix 19.1 แต่ยังเป็น `tmos-bgrt`
- build 64: กำลังรัน รวม fix 19.2 (`tmos`)

---

## 20) Lock screen wallpaper แยกจาก GDM (Super+L) + ตั้งค่าใน TMC

### 20.1 พฤติกรรม
- **Super+L (lock screen)** มี wallpaper ของตัวเอง
- ค่าเริ่มต้น: ใช้ **GDM wallpaper** (ถ้ายังไม่ตั้งใน TMC)
- TMC มีแท็บ **Lock Screen** แยกจาก Desktop และ GDM
  - เก็บที่ `~/.config/tmc/wallpaper-lock.json`
  - Desktop เก็บ `wallpaper.json`, GDM เก็บ `/etc/tmos/wallpapers/gdm.json`

### 20.2 โค้ด
- Extension `wallpaper-player.js`
  - `readConfig('lock')` → `wallpaper-lock.json`
  - `lockWallpaperFile()` → lock → GDM → default `gdm.svg`
  - `attachLockWallpapers()` → สร้าง `WallpaperController` โหมด `lock`
    ผูกกับ `Main.screenShield._lockScreenGroup` (insert index 0)
  - เปลี่ยน config แล้ว rebuild actor อัตโนมัติ (idle_add)
- `extension.js` เรียก `attachLockWallpapers()` ตอน enable และ destroy ตอน disable
- TMC
  - backend: `lockFile`, GET คืน `lock`, POST `/api/wallpapers/lock`
  - UI: แท็บ `Lock Screen`, คำอธิบาย, ปุ่ม `Apply to Lock Screen`
- เทสต์: `tests/test-lock-wallpaper.cjs` (ผ่าน)
