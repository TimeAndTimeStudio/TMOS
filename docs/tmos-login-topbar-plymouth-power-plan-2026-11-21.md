# แผนแก้ Plymouth / GDM Login / Top bar / Power

วันที่: 2026-11-21  
สถานะ: **Tecla removal + keyboard menu cleanup implemented and image built; ส่วนที่เหลือยังเป็นแผน**  
ขอบเขต: Plymouth dots, GDM login มุมขวาล่าง, ช่องรหัส, top bar, Super+A, keyboard layout, power button และการยืนยันรหัสก่อนปิดเครื่อง

> **อัปเดต 2026-11-21:** implement แล้วเฉพาะ
> - ถอด Tecla จริงด้วย `tmos-tecla-stub` + ลบไฟล์
> - เอา “Show Keyboard Layout” และ right-click “Keyboard Settings” ออกจากเมนู
>
> image ล่าสุด: `tmos-1.0.0-x86_64.img`
> SHA-256: `ea819d052f238fffc271e414330d9a68ede9be4c058bf89fd34a2aa962640370`
> `verify-usb.sh` ผ่าน และ **QEMU Intel GNOME install ผ่าน**
> ตรวจในดิสก์ที่ติดตั้งแล้ว: `rpm -q tecla` = not installed,
> `rpm -q --whatprovides tecla` = `tmos-tecla-stub`, ไม่มีไฟล์ Tecla เหลือ
> ส่วน GDM card, Super+A Control Center, tray→TMC และ power ยังไม่ได้ลงมือ

---

## 1) สรุปสั้น

ปัญหาที่แจ้งมาแยกเป็น 6 กลุ่ม และมีสาเหตุที่ตรวจพบแล้วบางส่วน:

| # | อาการ | หลักฐาน/สาเหตุที่น่าจะเป็น | ระดับความมั่นใจ |
|---|---|---|---|
| 1 | Plymouth ขึ้น “จุดสามจุด” ของ GNOME/default | initramfs ในเครื่องที่ mount เก่ากว่า theme ที่เพิ่ง copy เข้าไป; อาจเป็น theme เก่าที่ชี้ `ImageDir` ไป `spinner` หรือเป็น spinner ของ GDM หลัง Plymouth quit | สูง (timestamps) / ต้องแยกด้วยการทดสอบ |
| 2 | GDM login มุมขวาล่างไม่สวย ไม่มีรายละเอียด | CSS รอบสุดท้ายบังคับพื้นทึบ `#171717` กรอบ 1px และ radius 0 ทั้งก้อน; ไม่มี header/footer/accent หรือระยะภายในที่ออกแบบ | ยืนยันจาก CSS แล้ว |
| 3 | จุดรหัสไม่เป็นสี่เหลี่ยม/ระยะไม่ถูก | โค้ดใช้ `0x25AA` (small black square) + letter-spacing 6; glyph เล็กเกินไปจนดูเป็นจุด และ GDM อาจไม่ได้โหลด extension ที่ใช้จัดรูป | สูง |
| 4 | เอา top bar ออก และใช้ Super+A เปิด Control Center กลางจอ (เสียง/Bluetooth/power) | panel ยังถูกแสดงตอน Overview; `toggle-application-view` ถูกเขียนเป็น `@as []` ใน dconf จึงไม่มีปุ่มลัดจริง | ยืนยันจาก source + dconf |
| 5 | เอา “Show Keyboard Layout” + right-click “Keyboard Settings” ออก, ถอด Tecla จริง และย้าย tray ไป TMC | `_showLayoutItem`/`addSettingsAction` อยู่ใน `InputSourceIndicator`; Tecla เป็น dependency ของ `gnome-shell`; tray ผูกกับ `Main.panel` | ยืนยันจาก source + rpm |
| 6 | กดปิดเครื่องต้องใส่รหัสทุกครั้ง; ปุ่ม power ใช้พฤติกรรมเดิมที่ยืนยันแล้ว | `HandlePowerKey=poweroff` เป็นค่าเริ่มต้น; polkit rule ครอบเฉพาะ power-off และอาจไม่มีในเครื่องที่ mount | ต้องยืนยันบนเครื่องจริง |

> **ข้อสรุปสำคัญ:** อย่าเพิ่งเปลี่ยน theme หรือ GRUB รอบใหม่นี้ ให้แยกทดสอบ 2 อย่างก่อน
> 1. initramfs เก่าใน `/dev/sdd2` ยังไม่ถูก rebuild
> 2. อาจเป็น spinner ของ GDM ไม่ใช่ Plymouth

---

## 2) ผลตรวจ Plymouth ใน `/home/timeandtime/Mounts/TMOSa`

mount อยู่ที่ `/dev/sdd2` (ext4, rw)

| สิ่งที่ตรวจ | ผล |
|---|---|
| `/etc/plymouth/plymouthd.conf` | `Theme=tmos-bgrt`, `ShowDelay=0`, `DeviceTimeout=8` |
| `tmos-bgrt.plymouth` | `ModuleName=two-step`, `ImageDir=/usr/share/plymouth/themes/tmos-bgrt`, `UseFirmwareBackground=true` |
| assets | `animation-0001..0036.png` และ `throbber-0001..0036.png` เป็น PNG 1×1 RGBA โปร่งใส (alpha 127), `watermark.png` 112×112 |
| `/boot/initramfs-7.3.4-300.fc45.x86_64.img` | mtime **03:06** |
| theme directory `tmos-bgrt` | mtime **10:40** |
| `/etc/plymouth/plymouthd.conf` | mtime **03:02** |
| installer log | dracut รอบ install ใช้ `--force --hostonly --add plymouth`, theme `tmos-bgrt`, และ `two-step.so` |

### 2.1 ข้อสรุปจาก timestamp

initramfs ถูกสร้างเวลา **03:06** แต่ไฟล์ theme ปัจจุบันถูกวางทับเวลา **10:40**  
แปลว่า **initramfs ที่บูตอยู่ยังไม่รู้จักไฟล์ animation/throbber/`ImageDir` ชุดใหม่**  
การ copy ไฟล์ theme เข้า `/usr/share/plymouth/themes/tmos-bgrt` อย่างเดียว **ไม่ทำให้ initramfs เปลี่ยน** — ต้อง rebuild initramfs หรือติดตั้ง image ใหม่

นี่คือสาเหตุอันดับแรกที่ทำให้ยังเห็น indicator เก่า/จุดของ Plymouth แม้ไฟล์ใน root ปัจจุบันจะถูกต้องแล้ว

### 2.2 แยกให้ชัดว่า “จุด” มาจากช่วงไหน

ต้องแยก 2 กรณี:

**กรณี A — จุดอยู่ช่วง Plymouth (ยังเห็น OEM logo/TMOS watermark)**
- เป็น animation/throbber ของ `two-step` ที่ถูกโหลดจาก theme เก่า
- หรือ theme เก่ามี `ImageDir=/usr/share/plymouth/themes//spinner`
- แก้ด้วยการ rebuild initramfs จาก theme ใหม่ แล้วตรวจด้วย `lsinitrd`

**กรณี B — เห็น TMOS logo แล้ว จากนั้นจุดเกิดขึ้นตอน GDM กำลังขึ้น**
- เป็น spinner ของ GDM ระหว่างรอ greeter พร้อม
- เกิดเพราะ installer ปัจจุบัน **ลบ** `plymouth-quit.service.d/10-tmos-retain-splash.conf` และลบ GDM delay ออก (บรรทัด 1023–1036 ของ `tt-install-target`)
- แก้ด้วยการใส่ `--retain-splash` หรือทำ handoff ให้ GDM วาดจอแรกก่อน Plymouth หาย

> ใน source ปัจจุบันมี comment ว่า “Match the live USB: no retain-splash”  
> แต่เอกสาร `docs/plymouth-status.md` เคยสรุปว่า retain-splash คือวิธีแก้จอดำ/ช่วง handoff  
> จึงต้องทดสอบซ้ำแบบแยกตัวแปร ไม่ควรเดา

### 2.3 คำสั่งตรวจที่ต้องรันด้วย sudo

initramfs เป็น mode 0600 root จึงอ่านจาก user session ไม่ได้:

```bash
sudo lsinitrd /home/timeandtime/Mounts/TMOSa/boot/initramfs-7.3.4-300.fc45.x86_64.img \
  | grep -E 'plymouthd.conf|tmos-bgrt|two-step|animation-0001|throbber-0001'

sudo grep -nE 'Theme|ImageDir|ModuleName|UseFirmwareBackground' \
  /home/timeandtime/Mounts/TMOSa/usr/share/plymouth/themes/tmos-bgrt/tmos-bgrt.plymouth
```

ถ้าไม่พบ `tmos-bgrt/tmos-bgrt.plymouth` หรือ `two-step.so` ใน initramfs → ยืนยันว่า initramfs เก่า/ไม่สมบูรณ์

### 2.4 วิธี rebuild initramfs ในเครื่องที่ mount (ทดสอบเร็ว)

ทำหลัง backup และอย่าทำขณะ boot จาก partition นั้น:

```bash
sudo mount --bind /dev  /home/timeandtime/Mounts/TMOSa/dev
sudo mount --bind /proc /home/timeandtime/Mounts/TMOSa/proc
sudo mount --bind /sys  /home/timeandtime/Mounts/TMOSa/sys
sudo chroot /home/timeandtime/Mounts/TMOSa \
  /usr/bin/plymouth-set-default-theme -R tmos-bgrt
```

หรือใช้ dracut ตรง ๆ ให้ตรงกับ installer (ต้องใส่ animation/throbber **ทุกไฟล์** ไม่ใช่แค่ frame แรก):

```bash
sudo chroot /home/timeandtime/Mounts/TMOSa /bin/bash -c '
set -e
kernel_version=$(ls /usr/lib/modules | head -n1)
theme=/usr/share/plymouth/themes/tmos-bgrt
files="/etc/plymouth/plymouthd.conf $theme/tmos-bgrt.plymouth $theme/watermark.png"
for frame in "$theme"/animation-*.png "$theme"/throbber-*.png; do
    files+=" $frame"
done
dracut --force --hostonly --add plymouth --kver "$kernel_version" \
    --install "$files /usr/lib64/plymouth/two-step.so" \
    "/boot/initramfs-$kernel_version.img"
'
```

หลังทดสอบให้ unmount bind mounts:

```bash
sudo umount /home/timeandtime/Mounts/TMOSa/dev \
            /home/timeandtime/Mounts/TMOSa/proc \
            /home/timeandtime/Mounts/TMOSa/sys
```

หลัง rebuild ให้ `lsinitrd` ตรวจซ้ำ และบูตจริง 3 ครั้ง

### 2.5 ถ้ายังเห็นจุดหลัง rebuild

ให้เพิ่ม `plymouth.debug` ชั่วคราวใน kernel cmdline แล้วเก็บ log:

```bash
# ถ้าทดสอบจากเครื่องที่ติดตั้งอยู่แล้ว
sudo plymouth-set-default-theme -R tmos-bgrt
sudo journalctl -b -u plymouth-start -u plymouth-quit -u gdm

# ถ้าทดสอบจาก host ที่ mount partition ไว้
sudo chroot /home/timeandtime/Mounts/TMOSa \
  /usr/bin/plymouth-set-default-theme -R tmos-bgrt
```

ตรวจหาข้อความเหล่านี้:

- `loading animation`
- `loading throbber`
- `now trying more general prefix: animation-`
- `this theme has no throbber`
- `using ... bgrt image`
- `ImageDir` path ที่โหลดจริง

ถ้า log แสดงว่าโหลด `animation-`/`throbber-` จาก `tmos-bgrt` แล้ว แต่ยังเห็นจุด:
- จุดนั้นไม่ใช่ Plymouth theme → ไปตรวจ GDM spinner / `plymouth-quit`
- ถ้าเห็น `spinner` ใน path → theme ใน initramfs ยังเก่า

---

## 3) GDM login มุมขวาล่าง — ดีไซน์ใหม่

### 3.1 สภาพปัจจุบัน

- `build/tmos-build-gdm-theme.c` shift ทั้ง stack (`authPromptAllocation` + `userSelectionAllocation`) ไปมุมขวาล่าง 48px
- `gdm-custom.css` รอบสุดท้ายบังคับ:
  - `background-color: #171717 !important`
  - `border: 1px solid #303030 !important`
  - `border-radius: 0 !important`
- ไม่มี header, footer, accent, ลำดับชั้นข้อมูล หรือ spacing ภายในที่ดี
- ทำให้เป็น “กล่องดำแบน” ไม่มีรายละเอียด

### 3.2 แนวทางที่เสนอ: “TMOS Console Card”

ผู้ใช้ยืนยันให้คง **สไตล์เหลี่ยม ดำ-ส้ม** จึงไม่ใช้กระจกเบลอ/มุมโค้งเยอะ แต่เพิ่มรายละเอียดด้วย header/footer/accent/spacing

```
┌──────────────────────────────────────────────┐  ← เส้นส้ม 2px ด้านบน
│ ■ TMOS                            WORKSTATION │  ← header 44px
├──────────────────────────────────────────────┤
│  ┌────┐  Time And Time                       │
│  │ AV │  @timeandtime                        │
│  └────┘                                        │
│  ┌────┐  Another User                        │
│  │ AV │  @another                           │
│  └────┘                                        │
│                                                │
│  ┌──────────────────────────────────────────┐ │
│  │ LOCK ■ ■ ■ ■ ■ ■                        │ │  ← ช่องรหัส 42px
│  └──────────────────────────────────────────┘ │
│  [ SIGN IN                                 → ]│  ← ปุ่ม 40px
├──────────────────────────────────────────────┤
│ ENTER · SIGN IN                ESC · CANCEL  │  ← footer 28px
└──────────────────────────────────────────────┘
```

### 3.3 Design tokens

| ส่วน | ค่า |
|---|---|
| ตำแหน่ง | primary monitor, bottom-right, margin 48px |
| ความกว้าง | `min(420px, monitor.width - 96px)` |
| พื้น card | `#0b0b0b` (หรือ `rgba(11,11,11,0.96)`) |
| header | `#171717`, สูง 44px |
| เส้นขอบ | 1px `#303030`; เส้นบน 2px `#ff7900` |
| มุม | 0 (คง TMOS Apps) |
| ตัวอักษรหลัก | `#eeeeee`, Cantarell |
| ตัวอักษรรอง | `#8a8a8a` |
| accent | `#ff7900` |
| error | `#ff8b72` / พื้น `#1f1111` |
| ระยะ padding | 20px รอบ content, 16px ระหว่าง block |
| user row | สูง 52px, avatar 32px, selected มีแถบส้มซ้าย 2px |
| password field | สูง 42px, พื้น `#202020`, ขอบ `#303030`, focus `#ff7900` |
| ปุ่ม | สูง 40px, พื้น `#171717`, ข้อความตัวใหญ่ letter-spacing 1.5 |
| footer | สูง 28px, ตัว mono 9–10px |

### 3.4 วิธี implement โดยไม่แตะ logic login

ใน `build/tmos-build-gdm-theme.c` (patch `loginDialog.js`):

1. สร้าง actor ใหม่ใน `_init`
   - `_tmosCard` (`St.Widget`, `reactive:false`, style class `tmos-login-card`)
   - `_tmosHeader` (`St.BoxLayout`, มี TMOS mark + ชื่อ + profile chip)
   - `_tmosFooter` (`St.BoxLayout`, มี hint ซ้าย/ขวา)
   - `insert_child_at_index(_tmosCard, 0)` เพื่อให้ card อยู่หลัง user list/auth prompt
2. ใน `vfunc_allocate` หลัง shift stack ไปมุมขวาล่าง:
   - คำนวณ union ของ `authPromptAllocation` + `userSelectionAllocation`
   - ขยายด้วย padding 20px, header 44px, footer 28px
   - shift stack ขึ้นอีก `footer + padding` เพื่อให้ card ล่างไม่ล้นจอ
   - clamp card กับ `dialogBox`
   - allocate card/header/footer
3. อ่าน profile จาก `/etc/tmos/install.conf` (`PROFILE=server`) เพื่อแสดง `SERVER` หรือ `WORKSTATION`
4. ซ่อน `_logoBin` และ/หรือย้าย `_bottomButtonGroup` ไป footer เพื่อไม่ให้มีโลโก้ลอยซ้ำ
5. ไม่ reparent `_userSelectionBox`/`_authPrompt` เพราะจะกระทบ logic เดิมของ GDM

ใน `runtime/config/gnome/usr/share/tmos/gdm-custom.css`:

- เพิ่ม block ใหม่เป็น block สุดท้าย
- ลบ/แทน block “final opaque, square Apps treatment” ที่บังคับ `.login-dialog-prompt-layout` เป็น `#171717` ทั้งก้อน
- คง `.login-dialog` ให้โปร่งใส เพื่อให้ wallpaper `gdm.svg` เห็น
- ใส่ style ให้:
  - `.tmos-login-card`
  - `.tmos-login-card-header`
  - `.tmos-login-card-profile`
  - `.tmos-login-card-footer`
  - `.login-dialog-user-list-item` (row/selected/hover)
  - `.login-dialog-prompt-entry`
  - `.login-dialog-button`
- หลีกเลี่ยง `backdrop-filter` และ gradient เพราะ St CSS ไม่รองรับเต็มรูปแบบ

### 3.5 ข้อควรระวัง

- GDM overlay ถูก generate ตอน install (`tmos-build-gdm-theme`) — rebuild image อย่างเดียวไม่ update เครื่องที่ติดตั้งแล้ว
- ต้องทดสอบทั้ง GDM login และ lock screen (`unlock-dialog`) เพราะใช้คนละ actor แต่มี selector ร่วม
- ต้องทดสอบ 1366×768, 1920×1080, 2560×1440 และ multi-monitor (primary เปลี่ยน)
- ถ้า banner error ของ GDM ยังอยู่ด้านบนจอ ให้ย้ายเข้า card เป็นแถวใต้ header หรือแสดงเหนือ card

---

## 4) จุดรหัสให้เป็นสี่เหลี่ยมและมีระยะ

### 4.1 สาเหตุ

- โค้ดปัจจุบัน:
  - `text.set_password_char(0x25AA)` — เป็น **small black square** ซึ่งเล็กมากจนดูเป็นจุด
  - `Pango.attr_letter_spacing_new(6 * Pango.SCALE)` — ระยะ 6px
- GDM อาจไม่โหลด extension ที่ใช้จัดรูป:
  - `metadata.json` มี `session-modes: gdm`
  - แต่ `greeter-dconf-defaults` ไม่มี section `org/gnome/shell`
  - `enabled-extensions` อาจมาจาก gschema override `99_tmos-background.gschema.override`
  - ต้องยืนยันด้วย `journalctl -u gdm | grep 'topbar-appgrid'`
- polkit dialog ใช้ `AuthenticationDialog` ที่ไม่ได้ export; extension hook `Component._onInitiate` แล้วอ่าน `this._currentDialog?._passwordEntry` ซึ่งควรทำงาน แต่ต้องทดสอบ runtime

### 4.2 แนวทางแก้

1. เปลี่ยน glyph เป็น **`0x25A0` (BLACK SQUARE)** หรือ `0x25FC` (BLACK MEDIUM SQUARE) เพื่อให้เป็นสี่เหลี่ยมชัด
2. คง letter-spacing เป็นค่าคงที่ตัวเดียว (`PASSWORD_TRACKING = 6`) เพื่อ tune ได้ง่าย
3. reapply glyph เมื่อ:
   - `notify::text`
   - `notify::password-char`
   - `notify::password-visible`
   - `style-changed`
4. ตรวจว่า GDM โหลด extension:
   - ถ้าไม่โหลด ให้เพิ่ม `/etc/dconf/db/gdm.d/99-tmos-extension` + `/etc/dconf/profile/gdm` แล้ว `dconf update`
   - หรือเพิ่ม `enabled-extensions` ใน `greeter-dconf-defaults` (ต้องมีขั้นตอน compile DB)
5. polkit:
   - คง hook `Component._onInitiate`
   - เพิ่ม watcher บน `_passwordEntry` หลัง `_currentDialog` ถูกสร้าง
   - ถ้า `St.PasswordEntry` reset glyph ตอน `password_visible` ให้ reapply ใน `notify::password-visible`
6. อัปเดต test `test-tmos-extension-password-input.cjs` จาก `0x25AA` เป็น glyph ใหม่

### 4.3 เกณฑ์ผ่าน

- GDM login: จุดเป็นสี่เหลี่ยมชัด เว้นระยะสม่ำเสมอ
- lock screen: เหมือน GDM
- polkit/sudo dialog: เหมือนกัน และยังจัดรูปหลังใส่รหัสผิด/retry
- ไม่มีปัญหา cursor/selection ในช่องรหัส

---

## 5) เอา Top bar ออก + Super+A เปิด popup กลางจอ

### 5.1 สภาพปัจจุบัน

- `extension.js` `_update()`:
  ```js
  this._panelBox.visible = visible; // visible = Main.overview.visible
  ```
  → panel ยังโผล่ตอน Overview
- `runtime/config/install/gnome.sh` เขียน keybinding ทุกตัวเป็น `@as []` รวมถึง:
  ```ini
  toggle-application-view=@as []
  toggle-overview=@as []
  switch-input-source=@as []
  ```
- extension ตั้ง handler ของ `toggle-application-view` เป็น no-op:
  ```js
  Main.wm.setCustomKeybindingHandler('toggle-application-view', ..., () => {});
  ```
  → Super+A ไม่มีผลจริง
- `_centerPopupSourceFor(menu)` มีอยู่แล้ว ใช้จัด popup กลางจอได้
- `keyboardIndicator` ยังถูกเก็บไว้; `_addSourceIndicators` แค่ซ่อน language row
- `HIDDEN_SETTINGS_PANELS` ไม่มี `keyboard`; มี `_removeSettingsPanelOverride('keyboard')` เพื่อให้ Keyboard Settings ยังเปิดได้
- tray (`TmosTray`) เพิ่ม icon เข้า `Main.panel` → ถ้าซ่อน panel ทั้งหมด tray จะหายด้วย

### 5.2 ข้อตัดสินที่ยืนยันแล้ว

| หัวข้อ | ข้อตัดสิน |
|---|---|
| `Super+A` | เปิด **Control Center** กลางจอ ไม่ใช่ App Grid |
| เนื้อหา popup | ตั้งค่าเสียง, Bluetooth และ power actions |
| Top bar | ซ่อนตลอดทั้ง session และ Overview |
| Keyboard layout | คง input source/layout ไว้; ไม่ลบทั้งระบบ |
| Keyboard menu items | **เอาออกทั้ง “Show Keyboard Layout” และ right-click “Keyboard Settings”** |
| Settings app | ยังเปิด Keyboard Settings จากแอป Settings ได้ตามปกติ |
| Tray | ย้ายไป **TMC (App Center)** ไม่ใช่ Control Center |
| GDM card | คงสไตล์เหลี่ยม ดำ-ส้ม |

### 5.3 แนวทาง implement

**A. ซ่อน top bar ตลอด**

- เปลี่ยน `_update()` ไม่ให้ `panelBox.visible` ตาม Overview
- ตั้ง `panelBox.hide()` และ `panelBox.height = 0`
- คง `affectsStruts = false`
- ต้องทดสอบว่า Overview ยังใช้งานได้ (window picker, wallpaper, dash ที่ถูกซ่อน)

**B. Super+A เปิด Control Center กลางจอ**

- ใน `gnome.sh` special-case:
  ```bash
  org.gnome.shell.keybindings:toggle-application-view)
      key_value="['<Super>a']"
      ;;
  ```
- ใน extension เปลี่ยน handler เป็น:
  ```js
  Main.wm.setCustomKeybindingHandler('toggle-application-view',
      Shell.ActionMode.NORMAL | Shell.ActionMode.OVERVIEW,
      () => this._toggleControlCenter());
  ```
- `_toggleControlCenter()`:
  - ถ้า popup เปิดอยู่ → close
  - ถ้าปิด → `_centerPopupSourceFor(menu)` แล้ว `menu.open()`
  - ใช้ `Main.panel.statusArea.quickSettings.menu`
- เนื่องจาก panel ถูกซ่อน ให้ตั้ง y ของ `_centerPopupSource` เป็น `monitor.y + 24` แทน `panelHeight`
- popup ต้องรับ keyboard focus และปิดด้วย `Esc`/`Super+A` ซ้ำ

**C. เนื้อหา Control Center**

1. **เสียง**
   - คง volume slider ของ GNOME Quick Settings
   - เพิ่มรายการ output device โดยใช้ `Gvc.MixerControl` (GNOME Shell มีอยู่แล้ว)
   - เลือก device แล้วเรียก `change_output(stream)`
   - ถ้า inline device list มีปัญหา ให้เหลือปุ่ม “Sound Settings” ไป `gnome-control-center sound` เป็น fallback

2. **Bluetooth**
   - คง toggle Bluetooth ของ Quick Settings
   - แสดง device list ที่จับคู่แล้ว/พร้อมเชื่อมต่อ โดย reuse `BluetoothClient`/`BluetoothDevice` ของ GNOME Shell
   - ถ้า reuse submenu ไม่ได้ ให้เพิ่มปุ่ม “Bluetooth Settings” ไป `gnome-control-center bluetooth`

3. **Tray**
   - **ไม่อยู่ใน Control Center** ตามข้อ 5.5; ย้ายไป TMC
   - Control Center เหลือเสียง, Bluetooth และ power actions

4. **Power/สถานะ**
   - top bar หายไปแล้ว จึงต้องมีปุ่ม Log Out / Power Off / Reboot ใน Control Center
   - ใช้ `SystemActions`/`Main.sessionManager` ตาม API ของ GNOME 51
   - Power Off ต้องผ่าน polkit ตามข้อ 6

**D. Keyboard layout / Show Keyboard Layout**

คำว่า “keyboard layout” ในแผนนี้แยกเป็น 5 อย่าง:

> ใน GNOME 51 ปุ่ม “Show Keyboard Layout” ไม่ได้เปิด dialog ใน Shell แต่เปิดแอป **Tecla**
> (`org.gnome.Tecla.desktop`, แพ็กเกจ `tecla-51.0-1.fc45.x86_64`)

| สิ่งที่เห็น | คืออะไร | แผน |
|---|---|---|
| `us` / `th` บน top bar | input source indicator | **คงไว้ในโค้ด** แต่จะไม่แสดงเพราะ top bar ถูกซ่อน |
| Right-click → “Keyboard Settings” | เปิด `gnome-control-center keyboard` | **เอาออกจากเมนู right-click** |
| “Show Keyboard Layout” | หน้าต่างจำลองคีย์บอร์ด (keyboard layout preview) | **เอาออก** |
| Settings app → Keyboard | เปิด `gnome-control-center keyboard` | **คงไว้** |
| On-screen keyboard | accessibility keyboard | **ไม่แตะ** |

- ไม่เรียก `keyboardIndicator.hide()` และไม่ลบ Keyboard panel ออกจากแอป Settings
- override `KeyboardStatus.InputSourceIndicator` หลัง `_init` เพื่อซ่อน/ทำลาย:
  - `_showLayoutItem` (“Show Keyboard Layout”)
  - menu item “Keyboard Settings” ที่สร้างโดย `menu.addSettingsAction(...)`
- ถ้ามี separator ที่อยู่ติดกับรายการเหล่านี้ ให้ซ่อน separator นั้นด้วย
- วิธีหา settings item: หลัง `original.apply()` ให้ไล่ `this.menu._getMenuItems()` แล้วเทียบ label กับ `_('Keyboard Settings')`
  - หรือใช้ index: หา index ของ `this._showLayoutItem` แล้วลบรายการถัดไปที่เป็น settings action พร้อม separator ที่เกี่ยวข้อง
  - ระวังอย่าไปลบ `_propSection`/language rows ที่ยังต้องใช้
- `switch-input-source` ยังเป็น `@as []`; ถ้าต้องการสลับภาษาด้วยคีย์บอร์ดหลังจาก top bar หาย ให้ bind เป็น `['<Super>space']`
- คง layout ที่มีอยู่ (เช่น `us`, `th`) ตามเดิม
- หมายเหตุ: เมื่อ top bar ถูกซ่อนทั้งหมด indicator จะไม่แสดงอยู่แล้ว; การแก้เมนูนี้ทำให้แน่ใจว่าไม่มีรายการค้างเมื่อ indicator ถูกแสดงในบริบทอื่น

#### ระดับการเอาออก — เลือกถอนจริงทั้งหมด

| ระดับ | วิธี | ผล |
|---|---|---|
| UI | ลบ `_showLayoutItem` + right-click “Keyboard Settings”; override `_showLayout()` เป็น no-op | ไม่มีเมนูและเปิดจาก Shell ไม่ได้ |
| Package | แทน `tecla` จริงด้วย **stub package** `tmos-tecla-stub` ที่ `Provides: tecla` และ `Obsoletes: tecla` | ไฟล์/ไบนารี/desktop/icon ของ Tecla ถูกลบ; dependency ของ `gnome-shell` ยังครบ |
| Files | ตรวจว่าไม่มี `/usr/bin/tecla`, desktop, icon, doc, locale, license ของ Tecla เหลือ | ไม่มีไฟล์ที่เกี่ยวข้องเหลือ |
| Shell code | ไม่ patch `keyboard.js`; ใช้ extension override | ไม่เสี่ยงต่อการอัปเดต gnome-shell |

> **ทำไมต้องมี stub:** `rpm -q --whatrequires tecla` → `gnome-shell`
> ถ้าสั่ง `dnf remove tecla` ตรง ๆ จะพา `gnome-shell` ออกไปด้วย
> จึงต้องมี package เล็ก ๆ ที่ให้ capability `tecla` แทน โดยไม่มีไฟล์ใด ๆ

##### 5.3.1 สเปก stub package

สร้าง `build/build-tecla-stub-rpm.sh` (โมเดลจาก `build/build-logos-rpm.sh`):

```spec
Name:           tmos-tecla-stub
Version:        51.0
Release:        2.tmos
Summary:        Stub satisfying gnome-shell's tecla dependency
License:        LicenseRef-TMOS
BuildArch:      noarch
Provides:       tecla = 51.0
Obsoletes:      tecla < 51.0-2
AutoReqProv:    no

%description
Empty replacement for the Tecla keyboard layout viewer. TMOS removes the
viewer and the Show Keyboard Layout menu entry; gnome-shell still requires
the tecla capability.

%files
```

- `Release: 2.tmos` สูงกว่า `51.0-1.fc45` เพื่อให้ dnf/rpm เลือก stub แทน
- `Provides: tecla = 51.0` ทำให้ `gnome-shell` dependency ผ่าน
- `Obsoletes: tecla < 51.0-2` ทำให้การติดตั้ง stub แทนที่ real tecla
- ไม่มีไฟล์ใน `%files`; real tecla files จะถูกลบตอน erase/replace

##### 5.3.2 ขั้นตอนใน installer

หลังติดตั้ง package ชุดหลัก:

```bash
# 1) ติดตั้ง stub (Obsoletes จะแทน real tecla)
rpm --root "$target" -i /run/install/media/repo/packages/tmos-tecla-stub.rpm

# 2) ถ้า real tecla ยังอยู่ ให้ถอดแบบไม่แตะ gnome-shell
if rpm --root "$target" -q tecla >/dev/null 2>&1; then
    rpm --root "$target" -e --nodeps tecla
fi

# 3) ตรวจว่า capability ยังอยู่
rpm --root "$target" -q --whatprovides tecla   # ต้องเห็น tmos-tecla-stub
rpm --root "$target" -q --requires gnome-shell | grep -x tecla
```

> อย่าใช้ `dnf remove tecla` เพราะจะสั่ง remove `gnome-shell` ตาม dependency
> การใช้ `rpm -e --nodeps` ปลอดภัยเฉพาะเมื่อติดตั้ง stub ที่ให้ `tecla` แล้วเท่านั้น

##### 5.3.3 ลบไฟล์ที่เกี่ยวข้อง

หลังถอด real package ให้ตรวจ:

```bash
for path in \
  /usr/bin/tecla \
  /usr/share/applications/org.gnome.Tecla.desktop \
  /usr/share/icons/hicolor/scalable/apps/org.gnome.Tecla.svg \
  /usr/share/icons/hicolor/symbolic/apps/org.gnome.Tecla-symbolic.svg \
  /usr/share/doc/tecla \
  /usr/share/licenses/tecla; do
    [[ -e "$target$path" ]] && echo "leftover: $path"
done
```

- ถ้ามี leftover จาก package เก่า ให้ลบด้วย `rm -rf` ในขั้นตอน build/install
- locale files `tecla.mo` ต้องถูกถอดพร้อม package; ตรวจ `find "$target/usr/share/locale" -name 'tecla.mo'`
- ไม่ต้องสร้าง `/usr/local/share/applications/org.gnome.Tecla.desktop` แล้ว เพราะไม่มี Tecla ให้เปิด

##### 5.3.4 ข้อจำกัด

- `rpm -q tecla` จะตอบว่า **not installed**; `rpm -q --whatprovides tecla` จะเห็น `tmos-tecla-stub`
- `Shell.AppSystem.lookup_app('org.gnome.Tecla.desktop')` จะคืน null
- ถ้าอนาคตมี `dnf update` และ Fedora ใส่ `tecla` กลับมา ให้ `tmos-tecla-stub` ที่มี `Obsoletes` กันไว้; ต้องทดสอบ update path
- การลบ capability `tecla` ออกจาก `gnome-shell` จริง ๆ ต้อง rebuild `gnome-shell` โดยตัด `Requires: tecla` — ไม่แนะนำและไม่จำเป็น

### 5.4 เกณฑ์ผ่าน

- ไม่มี top bar ใน session ปกติและใน Overview
- `Super+A` เปิด/ปิด Control Center กลางจอ
- popup อยู่กลาง monitor ปัจจุบัน และตาม monitor หลัก
- เปลี่ยน output เสียงและเปิด/ปิด/เชื่อมต่อ Bluetooth ได้จาก popup
- มีปุ่ม Power Off/Reboot/Log Out ที่ใช้งานได้
- ไม่มี “Show Keyboard Layout” และ “Keyboard Settings” ในเมนู right-click ของ keyboard indicator
- “Keyboard Settings” ยังเปิดได้จากแอป Settings
- `Esc` ปิด popup, กด `Super+A` ซ้ำปิด

### 5.5 Tray icons → TMC (App Center)

TMC คือ **App Center** (พอร์ต 8650) ไม่ใช่ GNOME panel ดังนั้นต้องมี bridge ระหว่าง StatusNotifierItem ของ GNOME กับ TMC

#### Phase 1 (แนะนำ): snapshot + gdbus

1. **Extension เขียน snapshot**
   - เมื่อ tray item ถูกเพิ่ม/ลบ หรือ `status`/`label` เปลี่ยน ให้เขียนไฟล์:
     ```
     $XDG_RUNTIME_DIR/tmos/tray.json
     ```
   - โครงสร้าง:
     ```json
     {
       "version": 1,
       "updated": 0,
       "items": [
         {
           "id": "appindicator-...",
           "title": "Steam",
           "iconName": "steam",
           "status": "active",
           "pid": 1234,
           "busName": ":1.42",
           "objectPath": "/StatusNotifierItem",
           "interfaceName": "org.kde.StatusNotifierItem",
           "supportsActivation": true,
           "supportsSecondary": false
         }
       ]
     }
     ```
   - เขียนแบบ atomic (tmp + rename) และ mode 0600
   - `busName`/`objectPath`/`interfaceName` มาจาก `AppIndicator`; `iconName` มาจาก `indicator.icon.name`
   - `supportsActivation`/`supportsSecondary` มาจาก introspection ของ item
   - ไม่ต้องส่ง DBusMenu ทั้งก้อน

2. **TMC server**
   - `GET /api/tray` อ่าน snapshot และตรวจว่าเป็นไฟล์ของ UID เดียวกัน, mode 0600
   - `POST /api/tray/activate` `{id, secondary}`:
     - lookup `id` จาก snapshot ฝั่ง server เท่านั้น
     - เรียก `gdbus call --session --dest <busName> --object-path <objectPath> --method <interfaceName>.Activate`
     - ถ้า `secondary` ใช้ `XAyatanaSecondaryActivate`/`SecondaryActivate` ตามที่รองรับ
     - ถ้า `supportsActivation=false` ให้ fallback เป็น focus window ของ app แทน
   - `GET /api/tray/icon/:id` resolve `iconName` จาก icon theme; ถ้าไม่พบใช้ generic TMOS square
   - validate `iconName` เป็น basename เท่านั้น (ห้าม `/`, `..`, NUL) และค้นหาเฉพาะ theme roots ที่กำหนด
   - `POST /api/tray/close` เฉพาะ app ที่ TMC manage ผ่าน `planStopApp`/`planCloseWindow`; app อื่นไม่ kill อัตโนมัติ
   - ห้ามรับ `busName`/`objectPath` จาก client โดยตรง

3. **TMC UI**
   - เพิ่ม Tray strip ใน `index.html` (header) และ/หรือ section “Tray” ใน `servers.html`
   - แต่ละ item: icon + title + status; click = activate; secondary click = secondary activate
   - มีปุ่ม Close เฉพาะ app ที่ manage
   - poll `/api/tray` ทุก 2 วินาที; ถ้าไม่มี snapshot แสดง “Tray unavailable”
   - ต้องเคารพกฎ TMC: ไม่มี emoji, ไม่มี inline style, CSP เดิม

#### Phase 2 (ถ้าต้องการ)

- DBusMenu/right-click menu เต็มรูปแบบ: ต้องมี bridge ให้ extension เปิด native menu หรือ export menu tree
- IconPixmap (base64) สำหรับ app ที่ไม่มี icon name
- SSE/WebSocket แทน polling

#### ข้อจำกัดที่ต้องยอมรับ

- TMC ต้องเปิดอยู่จึงจะเห็น tray icons; top bar ไม่มี tray แล้ว
- ถ้า TMC ปิดอยู่ จะไม่มีที่แสดง tray จนกว่าจะเปิด TMC
- การ activate อาจไม่ทำงานกับ app ที่ไม่รองรับ `org.kde.StatusNotifierItem.Activate`; ต้องมี fallback เป็น focus window หรือแสดงข้อความ

---

## 6) ปิดเครื่องต้องใส่รหัสทุกครั้ง + ปุ่ม power ปิดได้

### 6.1 สภาพปัจจุบันและคำตอบของผู้ใช้

| ไฟล์ | ค่า |
|---|---|
| `runtime/config/gnome/etc/polkit-1/rules.d/80-tmos-power-auth.rules` | ครอบเฉพาะ `power-off` และ `power-off-multiple-sessions`; คืน `AUTH_ADMIN` |
| `runtime/config/power-key/etc/systemd/logind.conf.d/90-tmos-power-key.conf` | `HandlePowerKey=poweroff`, `HandlePowerKeyLongPress=poweroff`, `PowerKeyIgnoreInhibited=no` |
| `runtime/config/gnome/etc/dconf/db/local.d/10-tmos-power-button` | `power-button-action='interactive'`, `power-static=['XF86PowerOff']` |
| installed mount | `/etc/polkit-1/rules.d` เป็น 0750 root:polkitd; อ่านจาก user ไม่ได้; เครื่องเก่าอาจไม่มี rule |

ผู้ใช้ยืนยันว่าพฤติกรรมที่ต้องการคือ **กดสั้นถามรหัส + กดค้างปิด หรือกดสั้นปิดทันที** และระบุว่า “มันเป็นแบบนี้อยู่แล้ว”

ดังนั้นรอบนี้ **ไม่เปลี่ยน `HandlePowerKey` เชิงรุก**:
- ถ้าทดสอบจริงแล้วกดสั้นถามรหัส/กดค้างปิดตรงตามที่ต้องการ → คง config เดิม
- เหลือเพียงทำให้ **shutdown จาก UI ถามรหัสทุกครั้ง** ผ่าน polkit
- ถ้าทดสอบแล้วพบว่ากดสั้นปิดทันทีโดยไม่ถาม และไม่ตรง requirement → ค่อยใช้ fallback ในข้อ 6.2 B

### 6.2 แนวทางที่เสนอ

**A. บังคับ auth ทุกครั้งสำหรับ shutdown**

```js
polkit.addRule(function (action, subject) {
    if (!subject.local || !subject.active)
        return polkit.Result.NOT_HANDLED;

    if (action.id === 'org.freedesktop.login1.power-off' ||
        action.id === 'org.freedesktop.login1.power-off-multiple-sessions')
        return polkit.Result.AUTH_ADMIN; // ไม่ใช้ AUTH_ADMIN_KEEP
});
```

- `AUTH_ADMIN` = ถามทุกครั้ง
- `AUTH_ADMIN_KEEP` = cache — ห้ามใช้
- ถ้าต้องการให้ reboot/halt ถามด้วย ให้เพิ่ม action เหล่านั้นในลิสต์ (เป็นตัวเลือก ไม่บังคับ)

**B. ปุ่ม power — fallback เฉพาะกรณีทดสอบแล้วไม่ตรง**

ถ้าต้องการ “กดสั้นถามรหัส + กดค้างปิด” แต่เครื่องยังกดสั้นปิดทันที:

```ini
[Login]
HandlePowerKey=ignore
HandlePowerKeyLongPress=poweroff
PowerKeyIgnoreInhibited=no
```

เหตุผล:
- กดสั้น → logind ไม่กิน event → GNOME (`power-button-action='interactive'`, `power-static=['XF86PowerOff']`) เปิด end-session dialog → polkit ถามรหัส
- กดค้าง → logind `poweroff` เป็น hardware fallback

ถ้าผู้ใช้พอใจกับ “กดสั้นปิดทันที” อยู่แล้ว → **ไม่ต้องแก้ logind** และคง `HandlePowerKey=poweroff`

**C. ทดสอบว่า GNOME ใช้ logind/polkit จริง**

- `pkcheck --action-id org.freedesktop.login1.power-off --process $$`
- `busctl call org.freedesktop.login1 /org/freedesktop/login1 org.freedesktop.login1.Manager PowerOff b true`
- กด shutdown จาก GNOME menu/Control Center → ต้องมี polkit dialog ทุกครั้ง
- กด Cancel → ไม่ปิดเครื่อง
- กดปุ่ม power สั้น/ค้าง → บันทึกผลจริงว่าเป็นแบบไหน
- reboot → ทดสอบตามที่เลือก

### 6.3 เกณฑ์ผ่าน

- shutdown จาก UI ถามรหัสทุกครั้ง ไม่ cache
- พฤติกรรมปุ่ม power ตรงกับที่ผู้ใช้ยืนยัน (กดสั้นถาม/กดค้างปิด หรือกดสั้นปิดทันที)
- ถ้าเปลี่ยน `HandlePowerKey=ignore` ต้องทดสอบว่ากดสั้นยังทำงาน
- polkit rule ถูกติดตั้งจริงใน `/etc/polkit-1/rules.d/`
- ไม่มี autologin/privileged bypass
- ทดสอบใน QEMU/เครื่องจริง; ถ้า lockout ให้ rollback rule ทันที

---

## 7) ไฟล์ที่ต้องแก้ (เมื่อเริ่มลงมือ)

| ไฟล์ | งาน | test ที่เกี่ยวข้อง |
|---|---|---|
| `build/generate-installer-splash.cjs` | ตรวจ/คง `ImageDir` เป็น `tmos-bgrt`; ยืนยัน transparent frames | `test-plymouth-handoff.cjs` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | คง dracut `--hostonly`; ตรวจ theme asset; ทดสอบ `10-tmos-retain-splash.conf` แยกตัวแปร | `test-plymouth-handoff.cjs`, `verify-usb.sh` |
| `build/verify-usb.sh` | เพิ่มตรวจ `ImageDir`, animation/throbber, `two-step.so`, retain-splash, polkit actions, keybinding | preflight |
| `build/tmos-build-gdm-theme.c` | เพิ่ม card/header/footer allocation + profile label | test ใหม่ |
| `runtime/config/gnome/usr/share/tmos/gdm-custom.css` | ดีไซน์ card ใหม่; ลบ block ทึบที่ทับ | test ใหม่ + GDM runtime |
| `Extension/topbar-appgrid@local/extension.js` | `_toggleControlCenter`, sections เสียง/Bluetooth/power, hide panel, remove `_showLayoutItem` + right-click “Keyboard Settings”, override `_showLayout`, password glyph, polkit watcher | `test-tmos-extension-password-input.cjs` + test ใหม่ |
| `build/build-tecla-stub-rpm.sh` | สร้าง `tmos-tecla-stub` (`Provides: tecla`, `Obsoletes: tecla`, ไม่มีไฟล์) | `test-tecla-removal.cjs` |
| `build/build-usb.sh` | copy `tmos-tecla-stub.rpm` + sha256 เข้า media repo | `test-tecla-removal.cjs` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | ติดตั้ง stub, ถอด real `tecla`, ลบไฟล์ตกค้าง | `test-tecla-removal.cjs` |
| `build/verify-usb.sh` | ตรวจ `rpm -q tecla` ไม่มี, stub provides, ไม่มีไฟล์ Tecla | `test-tecla-removal.cjs` |
| `Extension/topbar-appgrid@local/appindicator/statusNotifierWatcher.js` | เขียน/อัปเดต tray snapshot `$XDG_RUNTIME_DIR/tmos/tray.json` | `test-topbar-control-center.cjs` |
| `Extension/topbar-appgrid@local/tray.js` | lifecycle ของ snapshot writer และรายการ item | `test-topbar-control-center.cjs` |
| `Extension/topbar-appgrid@local/stylesheet.css` | สไตล์ Control Center (เสียง/Bluetooth/power) | `test-topbar-control-center.cjs` |
| `App/TMC/src/tray.js` | ใหม่: อ่าน snapshot, resolve icon, `gdbus` activate | `test-tmc-tray.cjs` |
| `App/TMC/src/index.js` | routes `/api/tray`, `/api/tray/activate`, `/api/tray/icon/:id` | `test-tmc-tray.cjs` |
| `App/TMC/web/index.html` หรือ `servers.html` | Tray strip/section | `test-tmc-tray.cjs` |
| `App/TMC/web/js/tray.js` | UI polling + activate/close | `test-tmc-tray.cjs` |
| `App/TMC/web/css/tray.css` | สไตล์ tray strip (ไม่ inline style) | `test-tmc-tray.cjs` |
| `App/TMC/runtime-files.json` / `scripts/stage-runtime.cjs` | stage ไฟล์ tray ใหม่ | `test-tmc-*.cjs` |
| `runtime/config/install/gnome.sh` | bind `toggle-application-view=['<Super>a']`; คง input sources ไว้ | `test-mesa-scripts.cjs` |
| `runtime/config/gnome/etc/polkit-1/rules.d/80-tmos-power-auth.rules` | คง power-off + `AUTH_ADMIN`; เพิ่ม reboot/halt เฉพาะถ้าต้องการ | `test-mesa-scripts.cjs` |
| `runtime/config/power-key/etc/systemd/logind.conf.d/90-tmos-power-key.conf` | **ไม่แก้เป็นค่าเริ่มต้น**; ใช้ `HandlePowerKey=ignore` เฉพาะ fallback เมื่อทดสอบแล้วกดสั้นไม่ถาม | test ใหม่/`test-mesa-scripts.cjs` |
| `tests/test-*.cjs` | เพิ่ม/แก้ test ตามข้อ above | `build/preflight-tests.sh` |

---

## 8) ลำดับทำงานและ single-variable rule

ห้าม build ใหม่แล้วเปลี่ยนหลายอย่างพร้อมกัน เพราะจะแยกไม่ออกว่าอะไรแก้ปัญหา

### P0 — Plymouth (ทำก่อน)
1. ใช้ image ที่ build แล้ว `tmos-1.0.0-x86_64.img` (SHA-256 `46e8b472...`) เขียน USB และติดตั้ง
2. cold boot 3 ครั้ง; ถ่ายวิดีโอ 60fps ช่วง OEM logo → TMOS
3. ถ้าจุดยังอยู่:
   - rebuild initramfs ในเครื่องติดตั้ง (หรือใช้ image ใหม่)
   - ตรวจ `lsinitrd` ว่า theme/`ImageDir`/frames ถูก
4. ถ้ายังอยู่ และเห็น TMOS logo ก่อนจุด → ใส่ `retain-splash` **อย่างเดียว**
5. ถ้ายังอยู่ และจุดอยู่ช่วง Plymouth → เปลี่ยน `ImageDir`/frames **อย่างเดียว**
6. ห้ามแตะ GRUB จนกว่าจะแยกได้

### P1 — GDM login + password
1. เพิ่ม card design + CSS
2. เปลี่ยน glyph เป็น `0x25A0`
3. ยืนยัน GDM โหลด extension (`journalctl -u gdm`)
4. ทดสอบ GDM/lock screen/polkit
5. ปรับ spacing 4/6px จากภาพจริง

### P2 — Top bar + Super+A + keyboard + tray→TMC
1. bind `toggle-application-view` เป็น `<Super>a`
2. เปลี่ยน handler ให้เปิด Control Center
3. เพิ่ม section เสียง (output device) และ Bluetooth (device list)
4. เพิ่ม Power Off/Reboot/Log Out ใน Control Center
5. extension เขียน tray snapshot
6. TMC เพิ่ม `/api/tray` + UI Tray strip/section
7. ซ่อน panel ตลอด
8. เอา “Show Keyboard Layout” (`_showLayoutItem`) และ right-click “Keyboard Settings” ออก; override `_showLayout`; ถอด Tecla จริงด้วย `tmos-tecla-stub` + ลบไฟล์; คง Keyboard Settings ในแอป Settings
9. ทดสอบ Overview, popup, TMC tray, sound, Bluetooth, power actions

### P3 — Power
1. คง polkit rule `power-off` + `AUTH_ADMIN` และตรวจว่าถูกติดตั้งจริง
2. **ไม่เปลี่ยน `HandlePowerKey`** เว้นแต่ทดสอบแล้วกดสั้นไม่ถาม
3. ถ้าต้องเปลี่ยน ใช้ `HandlePowerKey=ignore` + long press `poweroff` เป็น fallback
4. ทดสอบ UI shutdown, power button, reboot, cancel
5. ตรวจว่า rule ถูกติดตั้งจริง

### P4 — Build image ใหม่
- หลัง P1–P3 ผ่านใน QEMU/mount จึง build image เต็มรอบ
- ตรวจ `verify-usb.sh` + preflight
- ติดตั้งจริงและทำ acceptance ทั้งหมด

---

## 9) Test plan

### 9.1 Static/unit tests

รัน:

```bash
node tests/test-plymouth-handoff.cjs
node tests/test-tmos-extension-password-input.cjs
node tests/test-prompt-entry-layout.cjs
node tests/test-mesa-scripts.cjs
node tests/test-qemu-build-controller.cjs
node --test tests/test-tmc-*.cjs
bash build/preflight-tests.sh
```

เพิ่ม test ใหม่:
- `tests/test-gdm-login-card.cjs`
  - generator มี `tmos-login-card`, header/footer allocation
  - CSS มี selector และ color token
  - bottom-right margin 48
- `tests/test-gdm-extension-enabled.cjs`
  - GDM dconf/gschema override มี `enabled-extensions=['topbar-appgrid@local']`
- `tests/test-topbar-control-center.cjs`
  - `gnome.sh` เขียน `toggle-application-view=['<Super>a']`
  - extension มี `_toggleControlCenter` และ section เสียง/Bluetooth
  - extension เขียน tray snapshot (`tray.json`) และไม่เพิ่ม tray เข้า Control Center
  - `_update()` ไม่แสดง panel
  - `_showLayoutItem` (“Show Keyboard Layout”) ถูก remove/hide
  - right-click “Keyboard Settings” ถูก remove/hide
  - `_showLayout()` ถูก override เป็น no-op
  - มี `tmos-tecla-stub` ที่ `Provides: tecla` และ `Obsoletes: tecla`
  - ไม่มีไฟล์ Tecla เหลือ (`/usr/bin/tecla`, desktop, icon, doc, locale)
  - Keyboard panel ในแอป Settings ยังอยู่
- `tests/test-tmc-tray.cjs`
  - snapshot shape/atomic write/mode 0600
  - `/api/tray` อ่าน snapshot และ validate id
  - `/api/tray/activate` สร้าง `gdbus` args ถูกต้อง (mock)
  - icon resolve/fallback
  - TMC web ไม่มี emoji/inline style และ CSP ผ่าน
- `tests/test-tecla-removal.cjs`
  - spec `tmos-tecla-stub` มี `Provides: tecla` และ `Obsoletes: tecla`
  - installer ติดตั้ง stub + ถอด real tecla + ลบไฟล์ตกค้าง
  - verify-usb ตรวจ `rpm -q tecla` ไม่มี และไม่มีไฟล์ Tecla
- `tests/test-power-policy.cjs`
  - polkit ครอบ `power-off` และใช้ `AUTH_ADMIN` ไม่ใช่ `AUTH_ADMIN_KEEP`
  - ไฟล์ `90-tmos-power-key.conf` ยังเป็น `HandlePowerKey=poweroff` (ค่าเริ่มต้น)
  - ถ้ามี fallback patch ให้ตรวจว่ามีเฉพาะเมื่อเปิดใช้

### 9.2 Runtime บนเครื่องติดตั้ง/QEMU

```bash
# Plymouth
sudo lsinitrd /boot/initramfs-$(uname -r).img | grep -E 'tmos-bgrt|two-step|animation-0001|throbber-0001'
journalctl -b -u plymouth-start -u plymouth-quit -u gdm
cat /sys/firmware/acpi/bgrt/image >/dev/null && echo BGRT_OK

# GDM
journalctl -b -u gdm | grep -E 'topbar-appgrid|GDM theme enabled|JS ERROR'
# ดูว่า extension โหลดใน GDM จริง

# Keybinding
gsettings get org.gnome.shell.keybindings toggle-application-view
# ต้องได้ ['<Super>a']

# Tray → TMC
ls -l "$XDG_RUNTIME_DIR/tmos/tray.json"
curl -fsS http://127.0.0.1:8650/api/tray | head
# เปิด TMC แล้วตรวจว่า tray icons แสดงและ click activate ได้

# Tecla removal
rpm -q tecla                 # ต้องได้ "package tecla is not installed"
rpm -q --whatprovides tecla  # ต้องได้ tmos-tecla-stub
test ! -e /usr/bin/tecla
test ! -e /usr/share/applications/org.gnome.Tecla.desktop
find /usr/share/locale -name 'tecla.mo' -print

# Power
pkcheck --action-id org.freedesktop.login1.power-off --process $$
systemctl show -p HandlePowerKey
```

### 9.3 Real hardware acceptance

- [ ] cold boot 3 ครั้ง: OEM logo → TMOS ไม่มีจุด/จอดำเกิน 0.5s
- [ ] Server profile: เห็น `SERVER` ใต้ logo
- [ ] GDM: wallpaper `gdm.svg` ขึ้น, card มุมขวาล่าง primary, margin 48
- [ ] GDM: Password เป็นสี่เหลี่ยมและเว้นระยะ
- [ ] lock screen: เหมือน GDM
- [ ] polkit/sudo dialog: ช่องรหัสเหมือนกัน
- [ ] ไม่มี top bar ทั้ง session/Overview
- [ ] `Super+A` เปิด Control Center กลางจอ; กดซ้ำ/Esc ปิด
- [ ] เปลี่ยน output เสียงได้จาก Control Center
- [ ] เปิด/ปิด Bluetooth และเชื่อมต่ออุปกรณ์ได้จาก Control Center
- [ ] TMC แสดง tray icons ทั้งหมด; click activate ได้; close app ที่ manage ได้
- [ ] ไม่มี tray icons ใน top bar หรือ Control Center
- [ ] มี Power Off/Reboot/Log Out ที่ใช้งานได้ใน Control Center
- [ ] ไม่มี “Show Keyboard Layout” และ “Keyboard Settings” ในเมนู right-click ของ keyboard indicator
- [ ] `rpm -q tecla` = not installed; `rpm -q --whatprovides tecla` = `tmos-tecla-stub`
- [ ] ไม่มีไฟล์ Tecla เหลือ; Show Keyboard Layout เปิด Tecla ไม่ได้
- [ ] “Keyboard Settings” ยังเปิดได้จาก Settings app
- [ ] shutdown จาก UI ถามรหัสทุกครั้ง
- [ ] ปุ่ม power ตรงกับพฤติกรรมที่ยืนยัน (กดสั้นถาม/กดค้างปิด หรือกดสั้นปิดทันที)
- [ ] reboot ถามรหัส (ถ้าเลือก)
- [ ] multi-monitor: card/popup ตาม primary
- [ ] 1366×768 / 1920×1080 / 2560×1440

---

## 10) ข้อตัดสินที่ยืนยันแล้ว

| # | หัวข้อ | ข้อตัดสิน |
|---|---|---|
| 1 | `Super+A` | เปิด Control Center กลางจอ ไม่ใช่ App Grid |
| 2 | เนื้อหา Control Center | ตั้งค่าเสียง, Bluetooth, Power Off/Reboot/Log Out |
| 3 | Keyboard layout | คง input source/layout; เอา “Show Keyboard Layout” + right-click “Keyboard Settings” ออก; override `_showLayout`; ถอด Tecla จริงด้วย `tmos-tecla-stub` + ลบไฟล์; Keyboard Settings ยังเปิดจากแอป Settings |
| 4 | Tray | ย้ายไป TMC (App Center) ตามข้อ 5.5 |
| 5 | Power button | ผู้ใช้ยืนยันว่าพฤติกรรมปัจจุบันใช้ได้ (กดสั้นถาม/กดค้างปิด หรือกดสั้นปิดทันที); ไม่แก้ logind เชิงรุก |
| 6 | GDM card | คงสไตล์เหลี่ยม ดำ-ส้ม |

> ยังเหลือเพียงการยืนยันบนเครื่องจริงว่าพฤติกรรมปุ่ม power ตรงกับที่ผู้ใช้ระบุ และ `AUTH_ADMIN` ถูกติดตั้งจริง

---

## 11) ความเสี่ยงและ rollback

| การเปลี่ยน | ความเสี่ยง | rollback |
|---|---|---|
| retain-splash | GDM ค้าง/จอดำค้าง | ลบ drop-in แล้ว reboot |
| GDM card JS patch | allocation ผิด/actor overlap | ปิด patch ใน generator แล้ว regenerate |
| GDM extension enable | GDM โหลด extension ไม่ได้ | ลบ dconf gdm override |
| ถอด Tecla | `dnf update` อาจพยายามดึง `tecla` กลับมา | คง `tmos-tecla-stub` + `Obsoletes`; rollback = `dnf install tecla` |
| ซ่อน top bar | เข้าถึง quick settings/tray ไม่ได้ | คืน `_update()` และ keybinding |
| ย้าย tray ไป TMC | TMC ปิดอยู่จะไม่เห็น tray; activate บาง app ไม่ได้ | fallback แสดง tray ใน panel ชั่วคราว |
| `HandlePowerKey=ignore` (fallback) | ปุ่ม power ไม่ทำงาน | คืน `poweroff` ทันที |
| polkit AUTH_ADMIN | ผู้ใช้ไม่มีสิทธิ์ shutdown | คืน rule เป็น `NOT_HANDLED`/ลบ rule |

---

## 12) ภาคผนวก — หลักฐานที่ตรวจแล้ว

### 12.1 Plymouth

```
/home/timeandtime/Mounts/TMOSa/etc/plymouth/plymouthd.conf
  Theme=tmos-bgrt
  ShowDelay=0
  DeviceTimeout=8

tmos-bgrt.plymouth
  ModuleName=two-step
  ImageDir=/usr/share/plymouth/themes/tmos-bgrt
  UseFirmwareBackground=true

animation-0001.png   1x1 RGBA alpha 127
throbber-0001.png    1x1 RGBA alpha 127
watermark.png        112x112 RGBA

boot/initramfs...img  mtime 03:06
theme directory       mtime 10:40
```

### 12.2 GDM

```
gdm-custom.css (ท้ายไฟล์)
  background-color: #171717 !important;
  border: 1px solid #303030 !important;
  border-radius: 0 !important;

loginDialog.js (generated)
  shift authPrompt + userSelection ไป bottom-right 48px

greeter-dconf-defaults
  ไม่มี [org/gnome/shell] enabled-extensions

authPrompt.js (GNOME 51)
  this._passwordEntry = new St.PasswordEntry(...)

polkitAgent.js
  AuthenticationDialog._passwordEntry ถูกสร้างใน _init
  export เฉพาะ AuthenticationAgent as Component
```

### 12.3 Top bar / keybinding

```
10-tmos-keybindings
  toggle-application-view=@as []
  toggle-overview=@as []
  switch-input-source=@as []

extension.js
  _update(): this._panelBox.visible = visible
  setCustomKeybindingHandler('toggle-application-view', ..., () => {})
  keyboardIndicator ยังถูกเก็บ
```

### 12.4 Power

```
80-tmos-power-auth.rules
  org.freedesktop.login1.power-off
  org.freedesktop.login1.power-off-multiple-sessions
  return polkit.Result.AUTH_ADMIN

90-tmos-power-key.conf
  HandlePowerKey=poweroff
  HandlePowerKeyLongPress=poweroff
  PowerKeyIgnoreInhibited=no

10-tmos-power-button
  power-button-action='interactive'
  power-static=['XF86PowerOff']
```

---

## 13) สรุปสิ่งที่ยังไม่ทำ

- ยังไม่แก้โค้ดใด ๆ
- ยังไม่ build image ใหม่
- ยังไม่เขียน USB
- ยังไม่ทดสอบบนเครื่องจริง
- เอกสารนี้เป็นแผน + หลักฐานให้ตัดสินใจก่อนลงมือ
---

## 14) VM graphics support for GNOME (2026-11-21)

GNOME ใน VM ต้องมี Mesa userspace driver สำหรับ virtio-gpu/VMware/software fallback
ไม่ใช่แค่ `iris`/`radeonsi`

### Driver ที่เพิ่ม

| Mesa package | Gallium drivers |
|---|---|
| `tmos-intel-mesa` | `iris,virgl,svga,llvmpipe` |
| `tmos-amd-mesa` | `radeonsi,virgl,svga,llvmpipe` |

DRI ที่ต้องมี:

- `virtio_gpu_dri.so` (QEMU `virtio-vga`)
- `vmwgfx_dri.so` (VMware SVGA)
- `swrast_dri.so` / `kms_swrast_dri.so` (llvmpipe/software fallback)

### QEMU trial

`tests/qemu/installation-smoke.cjs` ใช้:

```text
-vga none -device virtio-vga
```

หลังติดตั้ง ต้องตรวจ:

```bash
ls /usr/lib64/dri/{virtio_gpu_dri.so,vmwgfx_dri.so,swrast_dri.so,kms_swrast_dri.so}
```

### หมายเหตุ Mounts/TMOSa1

- initramfs mtime 12:26
- theme mtime 16:08

initramfs เก่ากว่า theme → Plymouth ยังใช้ frames เก่า (เห็นจุด)
ต้อง rebuild initramfs หรือติดตั้ง image ใหม่ ห้าม copy ไฟล์ theme อย่างเดียว

### Password glyph

- เปลี่ยนจาก `0x25AA` (small square) เป็น `0x25A0` (square)
- เพิ่ม GDM `loginDialog.js` patch: `tmosStylePasswordEntry()` ตั้ง glyph + 6px tracking
- lock screen/polkit ยังใช้ extension watcher เดียวกัน

## 12) อัปเดตสถานะ 2026-11-22 (GDM greeter)

- โครงหน้า login เป็น 3 แถบสีดำ: ปุ่ม `Confirm` / ช่อง Password / ชื่อผู้ใช้
  ตัวอักษรและสี่เหลี่ยมรหัสสีขาวบนพื้นดำ
- Password: กล่องกว้างเต็ม 440px เท่ากับแถบอื่น, จุดสี่เหลี่ยมอยู่กึ่งกลาง,
  เว้นระยะ 6px และคงระยะระหว่างการยืนยัน (ไม่ยุบตอนกด Confirm)
- ไม่มี caret สีขาวในช่องรหัส; ช่องว่าง 18px ระหว่างแถบเป็นสีดำ
  (`.tmos-gdm-gap`) และกรอบใหญ่โปร่งใส
- ชื่อผู้ใช้สีขาวบนพื้นดำ; icon TMOS บน tile ดำ; ไม่มีปุ่มย้อนกลับ/icon ตา
- ปิด spinner ของ AuthPrompt และเพิ่ม boot cover เป็นโลโก้ TMOS บนดำ
  เพื่อกลบจอจุดสามจุดของ GDM ระหว่างรอ greeter
- ตรวจด้วย QEMU cold boot: GDM ขึ้นที่ 1920×1012, ไม่มี JS error,
  password 12 ตัวอักษรล็อกอินสำเร็จ (`session opened for user test`)

## 13) อัปเดตสถานะ 2026-11-22 (ข้อความรหัสผิด + แก้ handler leak)

- เพิ่มข้อความแจ้งรหัสผิดที่ตำแหน่ง placeholder `Password`:
  เปลี่ยนเป็น `Incorrect password` สีส้ม `#ff8a1e` ตัวหนา 44px กึ่งกลาง
  แล้วกลับเป็น `Password` เมื่อเริ่มพิมพ์รหัสใหม่
- ตรวจจับรหัสผิดผ่าน signal `verification-failed` ของ `prompt._userVerifier`
  เพราะรหัสผ่านใช้ preemptive retry ทำให้ `AuthPrompt` ไม่ emit `failed`
- แก้บั๊กหลักที่ทำให้พิมพ์แล้วค้าง: `tmosStylePasswordEntry()` เคย
  `connect()` handler ใหม่ทุกครั้งที่ถูกเรียก (7 ตัวต่อครั้ง) ทำให้จำนวน
  handler เพิ่มแบบทวีคูณทุกตัวอักษร; แยกเป็น `tmosApplyPasswordStyle()`
  ที่ไม่ connect และ hook signal ครั้งเดียวด้วย `entry._tmosStyleHooked`
- หลักฐานบนดิสก์ทดสอบ (`disk-final.raw`):
  `d1.png` ตัวแรกอยู่กลาง, `d3.png` 5 จุดยังเว้นระยะหลังรอ 5 วินาที,
  `d5.png` คลิก Confirm ด้วยเมาส์จริงแล้วขึ้น `Incorrect password`,
  `z4.png` พิมพ์ `test1654` + คลิก Confirm แล้วล็อกอินสำเร็จ
- หมายเหตุการทดสอบ: เขียน `/etc/shadow` ผ่าน debugfs ทำให้ SELinux label
  หาย ต้อง `ea_set ... security.selinux "system_u:object_r:shadow_t:s0\000"`
  ไม่งั้น PAM ปฏิเสธรหัสที่ถูกต้อง
- Plymouth ของ image build 08:06: `p026.png` แสดงโลโก้ TMOS สีส้มกลางจอ
  พื้นดำ ไม่มีจุดสามจุด

## 14) อัปเดตสถานะ 2026-11-22 (สีข้อความ, hover, Control Center, top bar)

### GDM greeter
- `Incorrect password` เปลี่ยนเป็นสีขาว `#f1f1f4` (เดิมส้ม)
- ปุ่ม `Confirm`: ปกติ `#ff8a1e`, hover/focus `#ff9f3f`, กด `#e26e00`
- ช่องรหัส: ปกติ `#1a1a1e` ขอบ `#2c2c32`, hover `#26262c` ขอบ `#3a3a42`,
  กด `#2c2c32` ขอบ `#ff8a1e` (ใช้ `add_style_pseudo_class` + `captured-event`)
- เลิกใช้ `translation_x` + timer 30ms ที่ทำให้จุดขยับ/เด้งหลังพิมพ์
  เปลี่ยนเป็น `ClutterText.set_line_alignment(CENTER)` จุดนิ่งและอยู่กลางทันที
- ชื่อผู้ใช้ยาว: ย่อฟอนต์ทีละ 2px (38→20) และ ellipsize ท้าย
  ทดสอบชื่อ `Somchai Jaidee The Great Long Username` แสดงเป็น
  `Somchai Jaidee The Great Long Us...` พอดีในแถว (`aa1.png`)

### Shell / Control Center
- `Super+A` ผูกใน `runtime/config/install/gnome.sh` (`toggle-application-view`)
  และ extension เพิ่ม fallback `addKeybinding` + `setCustomKeybindingHandler`
- Control Center (Quick Settings) เปิดกลางจอ: timer 50ms re-center ขณะเปิด
  เพราะ BoxPointer จัดตำแหน่งใหม่ทุกครั้งที่ content เปลี่ยน
- ธีมแบบแอป: พื้น `#0e0e11`, ปุ่ม `#1a1a1e` ขอบ `#2c2c32`,
  hover `#26262c`, เปิดอยู่ `#ff8a1e` ตัวอักษรดำ, slider ส้ม, มุมเหลี่ยม
- **ซ่อน top bar ตลอด** รวมถึงใน Overview (`_update()` ซ่อน `panelBox`)
- พบว่า extension stylesheet ไม่ถูกโหลดใน session (probe ไม่ติดสี,
  `get_custom_stylesheets()` ว่าง) จึงโหลดเองด้วย
  `St.ThemeContext...get_theme().load_stylesheet('stylesheet.css')` ใน
  `_installControlCenter()` แล้ว CSS ทั้งหมดรวม Control Center ทำงาน
- ล็อกสกรีน/polkit: `_stylePasswordEntry()` ใช้ `■` + letter-spacing 6px
  และซ่อน caret (`cc2.png`)

### หลักฐาน
- `aa1.png` ชื่อยาวพอดี, `k1`–`k5` hover/press/ข้อความขาว,
  `b1`–`b3` จุดกลาง/นิ่ง, `w3` Control Center กลางจอ+ธีม,
  `w4` สถานะปิดสวิทช์, `y4` checked ยังส้มตอน hover, `cc2` ล็อกสกรีน
- ยังไม่ได้ build image ใหม่; source ผ่าน `cc -Werror` และ preflight

### ปิด Control Center ด้วย Super+A
- popup grab กลืน keybinding ปกติ จึงเพิ่มตัวจัดการ `key-press-event`
  บน `menu.box`/`menu.actor` + `global.stage captured-event` และ
  `Main.wm.allowKeybinding(..., Shell.ActionMode.ALL)`
- ทดสอบ: กด Super+A เปิด (กลางจอ), กดซ้ำปิดได้ (`ee1.png` เปิด,
  `ee2.png` ปิด)

### TMF runtime
- ทดสอบเปิด TMF ใน session ติดตั้งจริง: backend ทำงาน (ไม่มี error banner)
  หลังเลื่อน autostart ให้รอ systemd user session 25 วินาที (`ii0.png`)
- ป้อนเมาส์/คีย์บอร์ดไปยังหน้าต่าง TMF ผ่าน QEMU usb-tablet ไม่ถึงตัวเว็บแอป
  (คลิก/คีย์ไม่ตอบสนองหลังหน้าต่างขยาย) จึงยังไม่มีหลักฐาน runtime ของ
  Copy/Move; ฝั่ง unit test ยังผ่าน 126/126

## 15) อัปเดตสถานะ 2026-11-22 (จุดกลาง, Esc, สีขาว, Super+A)

- **จุดแรกอยู่กลางทันที**: St.Entry ไม่สนใจ `ClutterText` line alignment
  จึงคำนวณ `translation_x = (areaWidth - preferredWidth)/2 + 3` (ชดเชย
  letter-spacing ท้าย) และคำนวณใหม่ทุกครั้งที่ข้อความเปลี่ยน/allocation เปลี่ยน
  → `te1.png` จุดเดียวอยู่กลาง (1280x800)
- **ระยะจุดไม่ยุบหลังพิมพ์**: re-apply glyph/letter-spacing ทุก 1 วินาที
  (ไม่มี handler leak) และปิด animation ของ shell (`St.Settings.enable_animations=false`)
  เพื่อกัน wiggle ของ `_entryArea` → `te3.png` 5 จุดยังเว้นระยะหลังรอ 5 วิ
- **Esc ไม่ย้อนกลับหน้าเลือกผู้ใช้**: `key-press-event` บน prompt/dialog
  return `EVENT_STOP` เมื่อเป็น Escape → `te4.png` ยังอยู่หน้า Password
- **Confirm ตัวอักษรสีขาว ไม่มีเงา**: inline + CSS ท้ายไฟล์
  `color:#ffffff !important; text-shadow:none` → `te5.png`, `tg0.png`
- **ไม่เงาน้ำเงิน/ดำบน UI**: `#lockDialogGroup * { text-shadow:none; icon-shadow:none }`
  และ `.tmos-shell-theme *` ใน extension stylesheet
- **Super+A เปิด Control Center กลางจอ (และปิดได้)**:
  - ผูก `toggle-application-view=['<Super>a']` ใน dconf
  - extension ต้อง `Main.wm.removeKeybinding()` ก่อน `addKeybinding()`
    เพราะ shell ลงทะเบียน binding เดิมจาก dconf ก่อน extension ทำงาน
  - ตั้ง `org.gnome.mutter overlay-key=''` กันการกด Super เดี่ยวไปเปิด Overview
    แล้วปิด popup
  - `tj1.png` เปิดกลางจอ+ธีมแอป, `tj2.png` กดซ้ำแล้วปิด
- ทดสอบบนดิสก์ติดตั้งใหม่จาก image ปัจจุบัน + patch ไฟล์ source ล่าสุด

## 16) อัปเดตสถานะ 2026-11-22 (Control Center + Screenshot UI)

- **หลอดเสียงเป็นสี่เหลี่ยม**: `-slider-handle-radius: 0`, แถบสูง 6px
  ไม่มีหัวกลม → `ua1.png`
- **เอา Dark Style ออก**: สแกน label ใน grid ของ Quick Settings แล้ว destroy
  (ไม่พึ่ง private `_darkMode`) → `ud1.png` เหลือเฉพาะ Wired
- **เพิ่มปุ่มเวลา**: tile ใหม่ใน Control Center แสดง `12:53 PM` / `Sun 22 Nov`
  อัปเดตทุก 10 วินาที → `ud1.png`
- **Desktop preview มุมเหลี่ยม**: override `WorkspaceBackground._updateBorderRadius`
  ตั้ง `rounded_clip_radius = 0` (มุมโค้ง 12px เดิมหาย)
- **Screenshot UI ธีมแอป**: panel พื้น `#0e0e11`, ปุ่ม `#1a1a1e` ขอบ `#2c2c32`,
  selected `#ff8a1e` ตัวดำ, handle เลือกพื้นที่เป็นสี่เหลี่ยมส้ม
  → `ue1.png`
- ยังไม่ได้ build image; ทดสอบบนดิสก์ติดตั้ง + patch source

## 17) Build image ใหม่ (2026-11-22)

- เริ่ม build ด้วย `./build.sh --fedora 45 --mesa mesa-26.3.0 --ffmpeg n9.0.2 \
  --libva 2.24.1 --gmmlib 22.10.2 --mirror freedif --non-interactive`
- Source ที่ build รวมทุกการแก้ในหัวข้อ 13–16 (GDM, Control Center, Screenshot UI,
  top bar, Super+A, overlay-key='')
- หลัง build จะติดตั้ง image ใหม่ลงดิสก์ทดสอบและตรวจซ้ำ:
  Plymouth logo, จุดกลาง/ระยะคงที่, ข้อความขาว, Esc, hover/press,
  Control Center (slider เหลี่ยม, ไม่มี Dark Style, ปุ่มเวลา, กลางจอ),
  Screenshot UI, Super+A เปิด/ปิด, และ desktop preview มุมเหลี่ยม

### ผล build + ตรวจบน image ใหม่ (2026-11-22)
- Build: `TMOS Fedora QEMU build: complete (1541s), exit 0`
- Image ใหม่: sha256 `d6f9894ec22433c10832b30c916d855e0d02936c4640d59840465a8d0c73247e`
- ติดตั้ง image ใหม่ลงดิสก์สะอาด (ไม่ patch ไฟล์) แล้วตรวจ:
  - Plymouth: โลโก้ TMOS ส้มบนดำ ไม่มีจุด (`p021.png`)
  - GDM: จุดแรกกลาง (`ga1`), 5 จุดระยะคงที่หลังรอ 5 วิ (`ga3`),
    Esc ไม่ย้อนหน้าเลือกผู้ใช้ (`ga4`), `Incorrect password` ขาว (`gb0`),
    Confirm ขาวไม่มีเงา
  - Control Center: กลางจอ, slider เหลี่ยมไม่มีหัวกลม,
    ไม่มี Dark Style, ปุ่มเวลา `01:37 PM / Sun 22 Nov` (`gb2`),
    Super+A กดซ้ำปิดได้ (`gb3`)
  - Screenshot UI ธีมแอป (`gc0`)
- Desktop preview มุมเหลี่ยม: ตั้ง `rounded_clip_radius = 0` แล้ว
  แต่ยังไม่ได้เก็บภาพ Overview เพราะ `overlay-key=''`
