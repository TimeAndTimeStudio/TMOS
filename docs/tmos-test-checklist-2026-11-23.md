# TMOS — Test Checklist (VM + N100) — 2026-11-23

> สถานะ: **อัปเดตข้อตัดสินรอบแก้ไข (2026-11-23)** — GDM/sudo ใช้ glyph สี่เหลี่ยม `■`
> ข้อมูลทดสอบจริง: `/home/timeandtime/Mounts/TMOSs` (disk ที่ติดตั้งบน N100)

## 0) ขอบเขต
ทดสอบ 5 กลุ่ม:
1. Plymouth / เวลาบูต (โลโก้ขึ้นช้า)
2. GDM password field (ชิดกัน / ไม่ center / confirm แล้วห่างกัน)
3. sudo / polkit password (ต้องเป็นสี่เหลี่ยมให้ตรงกับ GDM)
4. TMS screen capture (จับได้แค่มุม + บั๊ก)
5. VM regression (build 49) + first-boot check

### 0.1 ข้อตัดสินล่าสุด (2026-11-23) — ใช้แทนข้อความเก่าที่เขียนว่าจุดกลม
- **GDM password glyph ต้องเป็นสี่เหลี่ยม `■` (U+25A0)** ไม่ใช่จุดกลม
  (ก่อนหน้านี้สรุปผิดว่าให้เปลี่ยนเป็นจุดกลม — ยกเลิกข้อนั้น)
- ระยะห่างระหว่าง glyph ต้องคงที่ **6 px ทุกสถานะ** (focus / typing /
  confirm / error) — ห้ามเปลี่ยนจาก 29 px เป็น 23 px หลัง Confirm
- กลุ่ม glyph ต้องอยู่กลางช่องรหัส (center ±2 px) ไม่ชิดซ้าย
- **หน้า sudo / polkit ยืนยันรหัสต้องใช้สี่เหลี่ยม `■` เหมือน GDM**
  (GNOME default เป็นจุดกลม — ต้อง override ให้เป็นสี่เหลี่ยม)
- GDM ต้องขึ้นหน้าจอเต็มที่ทันที ไม่มี fade/zoom animation ตอนเปิด
- clock box ใน Super+A ต้องกดไม่ได้และไม่ hover
- Super+A กดซ้ำต้องปิด Control Center ไม่เปิดซ้ำ
- timezone ล็อก `Asia/Bangkok` (UTC+7)

---

## 1) Baseline ที่มีอยู่แล้ว (จาก TMOSs)

### เครื่องจริง
- GPU: Intel `0x8086:0x46d1` (Alder Lake-N / N100), driver `i915`
- จอ: `eDP-1` 1920×1080 @ 60.001 Hz
- Kernel: `7.3.4-300.fc45.x86_64`
- RPM: `tmos-intel-mesa-26.3.0`, `tmos-intel-media-26.3.5.22.10.2`,
  `tmos-libva-2.24.1`, `tmos-ffmpeg-9.0.2`, `tmos-tms-kms-1.0.0-16`
- VA-API: Intel iHD 26.3.5, H.264 High/EncSlice — **PASS**
- TMV export บน N100 — **PASS** (105,901 bytes)
- TMS KMS `--list`: เจอ `eDP-1 1920×1080@60`
- TMS KMS `--capture` จาก first-boot service: **FAIL**
  `Polkit authorization is required to capture the display`
  (service เป็น root ไม่มี active session; จากเดสก์ท็อป polkit auth สำเร็จ 2 ครั้งใน journal)
- TMS log: `KMS broker closed the connection` ตอน shutdown/logout
- Plymouth/boot:
  ```
  firmware 7.932s + loader 8.988s + kernel 0.722s + initrd 13.738s + userspace 21.488s = 52.869s
  graphical.target 21.488s (userspace)
  ```
- แจ้งเตือนเล็กน้อย: `tmos-branding.service` เป็น `activating` (WARN) ตอน first boot
- เวลาของเครื่องใน log คือ 10:01+07 แต่เวลาจริงตอนติดตั้ง ~17:00 → **ตรวจ RTC/timezone ด้วย**

### Build/Image
- Image ล่าสุด: build 49
  `26b247378318e5354c5df1df5ad33dc647275e24cae7272946aa2778f47c1484`
- First-boot check ในเครื่องนี้เป็นเวอร์ชันแก้ hostname แล้ว (`uname -n`)
- ผล first-boot check: `pass=4 fail=1 skip=1` (fail เฉพาะ TMS capture จาก service)

---

## 2) เตรียม environment

### 2.1 VM (build 49)
1. ติดตั้ง GNOME + VM GPU จาก image build 49
2. ล็อกอิน user `test`
3. รันตรวจพื้นฐาน:
   ```bash
   sudo /usr/libexec/tmos-first-boot-check --force
   sudo cat /var/log/tmos-first-boot-check.log
   ```
4. คาดหวังบน VM:
   - GPU/VA-API: FAIL/SKIP (virtio ไม่มี AMD/Intel)
   - TMS KMS: `displays: []`
   - TMV export: failed (VAAPI)
   - session: PASS
5. เก็บ: log ข้างต้น + `journalctl -b --no-pager > /tmp/journal-vm.txt`

### 2.2 เครื่องจริง N100
1. บูต TMOS บน N100 ล็อกอิน `test`
2. เก็บ baseline:
   ```bash
   timedatectl
   cat /etc/hostname
   uname -r
   rpm -q tmos-intel-mesa tmos-intel-media tmos-libva tmos-ffmpeg tmos-tms-kms
   cat /sys/class/drm/card*-eDP-1/modes
   ```
3. ถ้าต้องย้าย log ออก ให้เมานต์ดิสก์ที่เครื่องอื่น (เหมือน `/home/timeandtime/Mounts/TMOSs`)

---

## 3) Test A — Plymouth / เวลาบูต

### Steps
1. ปิดเครื่องแล้วบูตใหม่
2. อัดวิดีโอ 120–240 fps (มือถือ/capture card) ตั้งแต่กดเปิดถึงหน้า login
3. บันทึกเวลา (วินาที) ของ:
   - ภาพแรกจาก firmware/GRUB
   - **โลโก้ TMOS ปรากฏครั้งแรก**
   - โลโก้อยู่นิ่งจนถึงเฟรมสุดท้าย
   - เฟรมดำ (ถ้ามี) ระหว่างโลโก้ → login
   - login prompt/GDM ปรากฏ
4. เก็บ log:
   ```bash
   systemd-analyze
   systemd-analyze blame | head -20
   systemd-analyze critical-chain
   journalctl -b -o short-monotonic | grep -Ei "plymouth|i915|simpledrm|drm|firmware"
   cat /etc/plymouth/plymouthd.conf
   ```
5. ตรวจเวลาเครื่อง:
   ```bash
   timedatectl
   sudo hwclock --show
   ```
6. ตรวจ initramfs:
   ```bash
   lsinitrd /boot/initramfs-$(uname -r).img | grep -E "i915|amdgpu|simpledrm|plymouth" | head
   ```

### Pass criteria
- โลโก้ขึ้นภายในเวลาที่กำหนด (ระบุฐาน: เทียบ build ก่อนหน้า/เครื่องอื่น)
- ไม่มีช่วงดำหลายเฟรมระหว่างโลโก้ → login (ยอมรับได้ไม่เกิน 1 เฟรม transition)
- ระบุได้ว่าเวลาส่วนใหญ่หายไปที่ phase ไหน (firmware/loader/kernel/initrd/userspace)

### ต้องเก็บ
- ไฟล์วิดีโอ + ตารางเวลาเฟรม
- `systemd-analyze`/`blame`/`critical-chain`
- `journalctl` ที่กรองแล้ว
- ค่า `timedatectl` (สงสัย RTC เพี้ยน)

### หมายเหตุ (ยังไม่แก้)
- initrd 13.7s และ userspace 21.5s สูงกว่าปกติ; ต้องดูว่า i915/firmware โหลดใน initramfs
  หรือ systemd unit ใดทำให้ช้า

---

## 4) Test B — GDM password field

### อาการที่ต้องยืนยัน
- พิมพ์รหัสแล้วตัวอักษร/จุด **ชิดกัน**
- กลุ่มรหัส **ไม่ center** กับช่อง/จอ
- กด confirm แล้ว **ห่างกัน** (spacing เปลี่ยน)
- ตัวอักษรเป็น **สี่เหลี่ยม** (`■`) ไม่ใช่จุด

### Steps
1. logout ไปหน้า GDM (หรือล็อกหน้าจอ)
2. ถ่ายภาพ/อัดวิดีโอในสถานะ:
   - ช่องว่าง (before focus)
   - focus แล้ว ยังไม่พิมพ์
   - พิมพ์ 1 ตัว
   - พิมพ์ 4 ตัว
   - พิมพ์ 8 ตัว
   - กด Enter/confirm (ระหว่าง spinner)
   - หลัง login สำเร็จ
   - ใส่รหัสผิด 1 ครั้ง (error state)
3. ทำซ้ำที่ scale 100% / 125% (ถ้ามี) และจอ 1920×1080
4. วัดจากภาพ:
   - bbox ของกลุ่มจุด: center x เทียบ center จอ (คลาดได้ ≤ 2 px)
   - ระยะห่างระหว่างจุด (center-to-center) ก่อน/หลัง confirm ต้องเท่ากัน
   - จำนวนจุดต้องตรงกับจำนวนตัวอักษร
5. เก็บไฟล์ที่เกี่ยวข้อง:
   ```bash
   sudo cat /usr/share/tmos/gdm-shell-gdm/loginDialog.js
   sudo grep -n "password\|entry\|tmos-gdm" /usr/share/tmos/gdm-custom.css | head -40
   journalctl -b -u gdm --no-pager | tail -50
   ```

### Pass criteria
- กลุ่มจุด center กับช่อง (±2 px)
- ระยะห่างคงที่ทุกสถานะ (focus/typing/confirm/error) = 6 px
- จำนวนจุดถูกต้อง
- glyph ต้องเป็น **สี่เหลี่ยม `■` (`U+25A0`)** ตรงตามดีไซน์

### จุดที่ทำให้เพี้ยน (แก้ในรอบนี้)
- `loginDialog.js` ตั้ง `password_char = '\u25A0'` — **คงไว้**
- letter spacing 6 px ถูกใส่ด้วย `Pango.attr_letter_spacing_new(6 * Pango.SCALE)`
  แล้วถูก reset ตอน Confirm → เปลี่ยนไปใช้ CSS `letter-spacing: 6px`
  บน entry แทน เพื่อให้ค่าคงที่ทุก state
- การ center ใช้ `entry.width` + `notify::allocation` + `translation_x`
  ซึ่งคำนวณได้ 0 ตอน entry ยังไม่ allocate → เปลี่ยนไปใช้
  `ClutterText.x-align = CENTER`

---

## 5) Test C — sudo / polkit password

### อาการ/ดีไซน์ที่ต้องยืนยัน
- หน้า sudo/polkit ยืนยันรหัสต้องแสดง **สี่เหลี่ยม `■`** เหมือน GDM
- ต้องไม่ใช่จุดกลม `●` ของ GNOME default

### Steps
1. เปิด Terminal ใน TMOS
2. รัน:
   ```bash
   sudo -k
   sudo -v
   ```
3. พิมพ์รหัสช้าๆ สังเกต:
   - glyph ที่ขึ้นต้องเป็น **สี่เหลี่ยม `■`**
   - ระยะห่างคงที่ ไม่เปลี่ยนตอน confirm
   - ข้อความ prompt แสดงผลถูกต้องหรือไม่
4. ทดสอบ locale:
   ```bash
   echo $LANG
   LANG=th_TH.UTF-8 sudo -k; LANG=th_TH.UTF-8 sudo -v
   ```
5. ทดสอบ polkit dialog (เช่น เปิด TMC → เปลี่ยน wallpaper ไป GDM,
   หรือ `pkexec true`) และตรวจ glyph ในช่องรหัส
6. ตรวจ config:
   ```bash
   sudo grep -R "pwfeedback\|Defaults" /etc/sudoers /etc/sudoers.d 2>/dev/null
   sudo visudo -c
   ```
7. ถ้าเป็นเรื่องฟอนต์ ให้ทดสอบ glyph:
   ```bash
   printf '● • * ■\n'
   fc-list | head
   ```
8. เก็บภาพหน้าจอตอนพิมพ์

### Pass criteria
- sudo/polkit แสดง **สี่เหลี่ยม `■`** (`U+25A0`) ตรงกับ GDM
- ระยะห่าง glyph คงที่ทุกสถานะ
- ไม่มีสี่เหลี่ยม/tofu ที่เกิดจากฟอนต์ขาด glyph (ต้องแยกจาก `■` ที่ตั้งใจ)

### จุดที่แก้ในรอบนี้
- extension `_stylePasswordEntry` ต้องตั้ง `set_password_char('\u25A0')`
  และใช้ CSS `letter-spacing: 6px` แทน Pango attributes
- ต้องครอบทั้ง lock screen, sudo/polkit prompt และ GDM greeter

---

## 6) Test D — TMS screen capture (จับได้แค่มุม + บั๊ก)

### อาการที่ต้องยืนยัน
- TMS preview/capture แสดงเพียงมุมหนึ่งของจอ
- มี error/หลุดกลางทาง

### ขั้นเตรียมจอทดสอบ
1. ตั้ง wallpaper เป็น **test pattern** ที่มี marker 4 มุม + ตารางพิกัด
   (หรือเปิดภาพ full-screen ที่มีตัวเลข/สีต่างกัน 4 มุม)
2. ยืนยันโหมดจอ:
   ```bash
   cat /sys/class/drm/card*-eDP-1/modes
   cat /sys/class/drm/card*-eDP-1/status
   # GNOME scale/transform
   gdbus call --session --dest org.gnome.Mutter.DisplayConfig \
     --object-path /org/gnome/Mutter/DisplayConfig \
     --method org.gnome.Mutter.DisplayConfig.GetCurrentState
   ```
3. ตรวจ KMS จาก session ผู้ใช้ (สำคัญ: ต้องมี polkit agent):
   ```bash
   export XDG_RUNTIME_DIR=/run/user/$(id -u)
   /opt/tmos/apps/tms/tools/tms-kms-client --list
   id=$(/opt/tmos/apps/tms/tools/tms-kms-client --list \
        | sed -n 's/.*"id":"\([0-9a-f]*\)".*/\1/p' | head -1)
   /opt/tmos/apps/tms/tools/tms-kms-client --capture "$id" \
     > /tmp/tms-capture-$(date +%s).json
   ```
   - ต้องมีหน้าต่าง polkit ให้ใส่รหัส (`auth_self`)
   - เก็บ JSON: `width/height/planeCount/planes[].width/height/offset`
4. เปิด TMS → เลือกจอ → เริ่ม preview/stream
5. ถ่ายภาพหน้า TMS + ภาพ preview และเทียบกับ test pattern
6. ทดสอบซ้ำ:
   - เปลี่ยนไปมาระหว่าง full-screen/window
   - เปิด/ปิด preview หลายครั้ง
   - เริ่ม/หยุด stream 3 รอบ
   - ระหว่าง preview ให้สลับหน้าต่าง/ย่อ-ขยาย
7. เก็บ log:
   ```bash
   cat ~/.tms-stream/logs/tms.log
   journalctl --user -u tmos-tms-server -b --no-pager | tail -100
   journalctl -u tms-kms-broker -b --no-pager | tail -100
   journalctl -b --no-pager | grep -Ei "tms|kms|polkit|drm|i915" | tail -100
   ```

### Pass criteria
- ภาพ preview ครอบคลุม **ทั้งจอ** (ตรง test pattern ทุกมุม)
- ไม่มี crop/offset/scale ผิด (โดยเฉพาะ eDP 1920×1080)
- `--capture` JSON: `width×height` ตรงกับโหมดจอ และ plane offset/size ครอบคลุมพื้นที่
- เริ่ม/หยุด/สลับหน้าต่างได้โดยไม่หลุด (ไม่มี `broker closed` ระหว่างใช้งานปกติ)

### ข้อมูลที่ต้องเก็บ
- `tms-capture-*.json`
- ภาพ test pattern + ภาพ preview
- `~/.tms-stream/logs/tms.log`
- journal ของ broker/server
- ค่า scale/transform จาก Mutter
- ระบุว่ารอบไหน polkit auth ผ่าน/ไม่ผ่าน

### จุดที่สงสัย (ยังไม่แก้)
- polkit policy: `allow_active=auth_self` → capture จาก user session ต้องมี agent
  (first-boot service เป็น root ไม่มี session จึง FAIL — ไม่ใช่บั๊กของ TMS UI)
- KMS plane/crop/scale: `tms-kms-client` รายงาน `planes[].width/height` และ offset;
  ต้องเทียบกับ framebuffer/mode จริง
- TMS log แสดง `KMS broker closed the connection` ตอน shutdown — ต้องแยกจากกรณีใช้งานปกติ

---

## 7) Test E — VM regression (build 49)

1. ติดตั้ง VM target จาก build 49
2. ล็อกอิน + รัน first-boot check (`--force`) → ต้องได้ log เดียว + marker
3. ทดสอบ TMC เปิดแอป 7 ตัว:
   ```bash
   curl -s http://127.0.0.1:8650/api/apps
   ```
   - คาดหวัง: TMF/TMG/TML/TMT/TMSSH ทำงาน; TMS/TMV ต้องมี VA-API (VM จะ fail)
4. เก็บ: first-boot log, `journalctl -b`, สถานะ process

### Pass criteria
- first-boot check เขียน `/var/log/tmos-first-boot-check.log` + marker
- VM แสดงผลตามข้อจำกัด (ไม่มี AMD/Intel VA-API) อย่างชัดเจน
- ไม่มี regression ใหม่ (เช่น boot ค้าง/service fail ที่ไม่คาด)

---

## 8) Test F — First-boot check / RTC

```bash
sudo /usr/libexec/tmos-first-boot-check --force
sudo cat /var/log/tmos-first-boot-check.log
cat /var/lib/tmos/first-boot-check/complete
timedatectl
sudo hwclock --show
```
- ตรวจ `hostname=` ต้องเป็นชื่อเครื่องจริง (ไม่ใช่ `unknown`)
- ตรวจ `started_at` ตรงกับเวลาจริง — ถ้าไม่ตรง ให้บันทึก offset (สงสัย RTC)

---

## 9) เก็บหลักฐานรวม (คัดลอกออก)
```bash
mkdir -p /tmp/tmos-report
sudo cp /var/log/tmos-first-boot-check.log /tmp/tmos-report/
sudo journalctl -b --no-pager > /tmp/tmos-report/journal.txt
systemd-analyze > /tmp/tmos-report/boot-summary.txt
systemd-analyze blame > /tmp/tmos-report/boot-blame.txt
cp ~/.tms-stream/logs/tms.log /tmp/tmos-report/
cp /tmp/tms-capture-*.json /tmp/tmos-report/ 2>/dev/null || true
ls -l /tmp/tmos-report
```
แล้วคัดลอก `/tmp/tmos-report` ไป USB หรือเมานต์ดิสก์ที่เครื่องอื่น
(เช่น `/home/timeandtime/Mounts/TMOSs`)

---

## 10) ตารางบันทึกผล

| # | Test | เครื่อง | ผล (PASS/FAIL) | หลักฐาน | หมายเหตุ |
|---|---|---|---|---|---|
| A | Plymouth โลโก้/เวลา | N100 |  |  |  |
| A | Plymouth โลโก้/เวลา | VM |  |  |  |
| B | GDM password center/spacing | N100 |  |  |  |
| B | GDM password glyph (ต้องเป็น ■) | N100 |  |  |  |
| C | sudo/polkit glyph (ต้องเป็น ■) | N100 |  |  |  |
| D | TMS capture เต็มจอ | N100 |  |  |  |
| D | TMS capture JSON/planes | N100 |  |  |  |
| D | TMS start/stop/สลับหน้าต่าง | N100 |  |  |  |
| E | TMC 7 apps | VM |  |  |  |
| E | first-boot check | VM |  |  |  |
| F | hostname/RTC | N100 |  |  |  |

---

## 11) สรุปสิ่งที่ยังไม่แก้ (รอผลทดสอบ)
- Plymouth: ยังไม่ทราบสาเหตุที่ logo ช้า/initrd 13.7s
- GDM: แก้ letter spacing ให้คงที่ด้วย CSS, center ด้วย `x-align`, คง glyph `■`
- sudo/polkit: ต้อง override เป็น `■` ให้ตรงกับ GDM
- TMS capture: ต้องได้ JSON/plane + ภาพ preview เพื่อยืนยัน crop/scale
- RTC/timezone: ล็อก `Asia/Bangkok` + ตรวจ offset ของ RTC
---

## 12) ผลรันใน VM (2026-11-23) — รอบแรก

### สภาพแวดล้อม
- ติดตั้ง GNOME + VM GPU จาก build 48 (UI stack เดียวกับ build 49;
  build 49 เปลี่ยนเฉพาะสคริปต์ first-boot check)
- framebuffer 1280×800, จับภาพด้วย QMP ทุก ~59 ms

### 12.1 Plymouth / handoff
```
TianoCore splash   +2.760 s
TMOS logo          +4.032 s   (ช้ากว่า TianoCore 1.272 s)
logo ค้างจนถึง      +7.790 s   (แสดง 3.758 s)
จอดำ                +7.790 → +8.447 s  = 0.657 s  (10 เฟรม)
GDM wallpaper      +8.447 s
```
- **ยืนยัน: มีช่วงดำ ~0.66 s ระหว่างโลโก้ Plymouth กับ GDM ใน VM**
- ภาพ: `docs/evidence/2026-11-23-vm/plymouth-logo.png`,
  `plymouth-black-gap.png`, `gdm-wallpaper.png`

### 12.2 GDM password — วัดจากภาพ
| สถานะ | จำนวน glyph | bbox x | group center | spacing |
|---|---|---|---|---|
| ว่าง (hint "Password") | 5 (hint) | 922–1109 | 1015.5 | 38.2 |
| พิมพ์ 1 ตัว | 1 | 839–859 | 849.0 | – |
| พิมพ์ 4 ตัว | 4 | 800–907 | 853.5 | 29.0 |
| พิมพ์ 8 ตัว | 8 | 800–1023 | 911.5 | **29.0** |
| กด Enter/confirm | 8 | 800–981 | 890.5 | **23.0** |

- ช่องรหัสอยู่ที่ x 790–1235 (center 1012.5) แต่ **จอ center = 640**
  → ช่องอยู่ค่อนไปทางขวา ไม่ center กับจอ
- ตัวอักษรที่พิมพ์ **ชิดซ้าย** (เริ่ม x=800) ไม่ center ในช่อง
  (hint "Password" center 1015.5 แสดงว่าช่องรองรับการ center แต่ glyph จริงไม่ center)
- **spacing เปลี่ยนจาก 29 → 23 px หลัง confirm** (ต่าง 6 px เท่ากับ
  `Pango.attr_letter_spacing_new(6 * Pango.SCALE)`) → letter spacing หลุด/ถูก reset ตอน confirm
- glyph เป็น **สี่เหลี่ยม `■` (U+25A0)** ไม่ใช่จุด
- ภาพ: `docs/evidence/2026-11-23-vm/gdm-01-idle.png`,
  `gdm-02-one.png`, `gdm-04-eight.png`, `gdm-05-confirm.png`

### 12.3 sudo
- `/etc/sudoers` มี `Defaults !visiblepw` และ **ไม่มี `pwfeedback`**
- sudo ใน terminal จะ **ไม่ echo อะไรเลย** ขณะพิมพ์ (พฤติกรรมมาตรฐาน)
- ใน image ไม่มี `/usr/bin/script` จึงยังไม่ได้ทดสอบ pty แบบอัตโนมัติ
  (ต้องทดสอบ interactive บน N100/terminal)
- **หน้า sudo/polkit แบบ graphical** (prompt ของ GNOME) ต้องใช้ glyph
  สี่เหลี่ยม `■` ให้ตรงกับ GDM — จุดนี้แก้ที่ extension

### 12.4 TMS KMS ใน VM
- first-boot check: `{"backend":"drm-kms","displays":[]}`
- TMS/TMV ต้องมี AMD/Intel VA-API → VM เปิดไม่ได้ (FAIL ตามคาด)
- **จึงยังไม่สามารถ reproduce อาการ “จับภาพได้แค่มุม” ใน VM ได้**
  ต้องใช้ N100 + คำสั่งในหัวข้อ 6 (เก็บ JSON/plane + ภาพ preview)

### 12.5 First-boot check
- VM: `pass=1 fail=3 skip=2` (session PASS; GPU/KMS/TMV FAIL; VA-API/Plymouth SKIP)
- N100 (จาก TMOSs): `pass=4 fail=1 skip=1` (TMS capture จาก service ติด Polkit)

### สรุปจากรอบ VM
1. **Plymouth:** มีจอดำ 0.657 s ก่อน GDM — ต้องแก้ handoff/retain-splash
2. **GDM password:** ไม่ center (ทั้งช่องกับจอ) + glyph ชิดซ้าย + spacing 29→23 ตอน confirm
   + **glyph ต้องเป็น `■` ตามดีไซน์ (ไม่ใช่จุดกลม)**
3. **sudo/polkit:** ต้องแสดง **สี่เหลี่ยม `■`** เหมือน GDM (GNOME default เป็นจุดกลม)
4. **TMS capture:** VM พิสูจน์ไม่ได้ (ไม่มี KMS display); ต้องเก็บข้อมูลจาก N100

---

## 13) แผนแก้รอบนี้ (หลังอัปเดต .md)

| ไฟล์ | สิ่งที่แก้ | เทส |
|---|---|---|
| `build/tmos-build-gdm-theme.c` | คง `set_password_char('\u25A0')`, เอา Pango letter-spacing ออก, center ด้วย `set_x_align(CENTER)`, เอา fade ตอน `open()`/`_showPrompt`/banner ออก | `tests/test-gdm-login-wallpaper.cjs` |
| `runtime/config/gnome/usr/share/tmos/gdm-custom.css` | เพิ่ม `letter-spacing: 6px` ให้ password entry (ค่าคงที่ทุก state) | `tests/test-gdm-login-wallpaper.cjs` |
| `Extension/topbar-appgrid@local/extension.js` | `_stylePasswordEntry` ตั้ง `■` (lock screen + polkit), clock เป็น box ที่กดไม่ได้, guard การปิด Super+A | `tests/test-tmos-extension-password-input.cjs`, `tests/test-topbar-control-center.cjs` |
| `Extension/topbar-appgrid@local/stylesheet.css` | `letter-spacing` ของ password entry, clock tile ไม่มี hover/click | `tests/test-topbar-control-center.cjs` |
| `runtime/config/install/gnome.sh` | `/etc/timezone`, lock `automatic-timezone` | `tests/test-timezone-lock.cjs` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | เขียน `/etc/timezone` | `tests/test-timezone-lock.cjs` |
| `runtime/config/gnome/etc/polkit-1/rules.d/70-tmos-timezone-lock.rules` | ห้าม timedated เปลี่ยน timezone | `tests/test-timezone-lock.cjs` |

### ขั้นตอนตรวจหลังแก้
1. `node --test tests/test-gdm-login-wallpaper.cjs tests/test-tmos-extension-password-input.cjs tests/test-topbar-control-center.cjs tests/test-timezone-lock.cjs`
2. รัน preflight ทั้งชุด
3. build image → บูต VM → วัดภาพ GDM:
   - glyph เป็น `■`
   - ระยะห่าง 29 px ก่อน/หลัง Confirm เท่ากัน
   - กลุ่ม glyph center ในช่อง ±2 px
   - ไม่มี fade/zoom เฟรมแรก
4. ทดสอบ polkit/sudo graphical prompt: glyph ต้องเป็น `■`
5. ทดสอบ Super+A กดซ้ำปิด, clock กดไม่ได้, timezone `timedatectl` = Bangkok

---

## 14) รอบแก้ไข 2 (2026-11-23) — ผลตรวจใน VM

### 14.1 Root cause ที่ทำให้ GDM จอดำ
- `replace_once()` ใน `build/tmos-build-gdm-theme.c` เรียก `realloc()` ให้เล็กลง
  **ก่อน** `memmove()` ส่วนท้าย ทำให้ tail ที่ต้องย้ายถูกตัดหาย
- ผลคือ `loginDialog.js` มี heap garbage ปนท้ายไฟล์ →
  `malformed UTF-8 character sequence` → gnome-shell (GDM) crash
- แก้โดยจัดสรร buffer ใหม่ด้วย `malloc` + `memcpy` + `free`
- เพิ่ม `tests/test-gdm-replace-once.cjs` ทดสอบ shrink/grow/missing/ambiguous

### 14.2 GDM ไม่กลับไป user list
- เดิม `_showUserList()` ถูกเรียกหลัง reset/รหัสผิด แล้วโชว์รายชื่อผู้ใช้
- patch `_showUserList()` ให้เลือกบัญชีเดียวและเปิด password prompt ทันที
- ตรวจใน VM: ใส่รหัสผิด 8 ตัว + Enter → ยังอยู่ที่ช่องรหัส
  (ไม่กลับไปหน้ารายชื่อ) และแสดง `Incorrect password`
- วัด glyph: 21×21 px (สี่เหลี่ยม), group center **1015.5 px**
  ตรงกลางช่อง (797–1234, center 1015.5), spacing **29.0 px** คงที่
  ทั้งก่อนและหลัง Confirm

### 14.3 sudo/polkit เป็นสี่เหลี่ยมและอยู่กลาง
- polkit agent ผูก `_onInitiate` ไว้ใน `_init()` ก่อน extension ทำงาน
  → การ override prototype ไม่มีผล
- เปลี่ยนไป connect `initiate` บน instance
  (`Main.componentManager._allComponents.polkitAgent`) แทน
- ซ่อน peek icon (`show_peek_icon = false`) และแก้ padding
  จาก `12px 42px 12px 14px` เป็น `12px 14px`
  เพราะ 42px ด้านขวาทำให้จุดเยื้องซ้าย
- ตรวจใน VM: polkit แสดง `■` 8 ตัว ระยะห่างคงที่ และอยู่กลางช่อง
  - วัดจากภาพ: glyph group center = **639.0 px**, ช่อง center = 639.5 px
  - spacing = **14.0 px** ทุกสถานะ, glyph เป็น 7×7 px (สี่เหลี่ยม)
  - peek icon หายไป และไม่มีจุดเยื้องซ้ายแล้ว

### 14.4 ปุ่ม Power ไม่ทำให้ Control Center บวม/เลื่อน
- submenu เดิมของ GNOME ถูกวางใน Control Center
  → เปิดแล้ว popup สูงขึ้นและ clock เลื่อนลง
- เปลี่ยนปุ่ม power ให้เปิด `ModalDialog` แยก (`tmos-power-dialog`)
  พร้อม Cancel / Restart / Power Off
- ตรวจใน VM: กด power → Control Center ปิด, dialog กลางจอ,
  ไม่มีการเปลี่ยนขนาด/ตำแหน่งของ popup

### 14.5 ไฟล์/เทสที่เพิ่ม
- `tests/test-gdm-replace-once.cjs`
- `tests/test-topbar-control-center.cjs`
- `tests/test-timezone-lock.cjs`
- preflight เพิ่มทั้งสามไฟล์

### 14.6 Build-system fix (จำเป็นต่อการ build รอบนี้)
- Fedora mirror บางตัวส่ง directory listing เป็น absolute path
  (`href="/fedora/releases/45/Cloud/.../Fedora-Cloud-Base-Generic-45-1.4.x86_64.qcow2"`)
- `build/run-qemu-build.sh` เดิม match แบบ bare filename → หา image ไม่เจอ
- แก้ให้ตัด basename ด้วย `split("/").pop()` ก่อน match
- เพิ่ม `tests/test-cloud-listing.cjs` (absolute path + numeric sort)

### 14.7 เมนู Power รุ่นใหม่ + Log Out
- เปลี่ยนจากปุ่มแนวนอนเป็นเมนูแนวตั้ง: **Log Out / Restart / Power Off / Cancel**
- Log Out เรียก `SystemActions.activateLogout()` → GNOME แสดงหน้าต่างยืนยัน
  50 วินาที → กด Log Out → กลับไปหน้า GDM password prompt
- ตรวจใน VM: หลัง Log Out เห็น GDM login พร้อมช่องรหัสสี่เหลี่ยม
  (`docs/evidence/2026-11-23-vm/round2/103-gdm-after-logout.png`)
- ปรับความกว้างเมนูเป็น 380 px (`docs/evidence/.../105-power-menu-wide.png`)

### 14.8 Plymouth: GRUB background fills the pre-Plymouth black gap
- ตรวจ `TMOSss`: `rd.plymouth=1 plymouth.enable=1`, `UseSimpledrm=1`,
  initramfs simpledrm-only (ไม่มี i915/amdgpu firmware) — ถูกต้องแล้ว
- ช่องดำเกิดระหว่าง GRUB → kernel/initrd ก่อน Plymouth วาด
- แก้: คง `GRUB_BACKGROUND="/boot/grub2/tmos-grub.png"` (ดำ + TMOS logo)
  ทั้งใน `gnome.sh` และ `tt-install-target` แล้ว copy จาก branding
- ผลที่ต้องการ: logo TMOS แสดงต่อเนื่องจาก GRUB ถึง Plymouth ไม่มีจอดำคั่น

### 14.9 TMF mount path เดิมหลังถอด/เสียบดิสก์
- `mountDirectory()` เดิมอ่าน `readdir()` แล้วปล่อย error ดิบ
  (`ESTALE`/`EIO`) → TMF ตอบ `Internal server error`
- แก้:
  - ตรวจ `/proc/self/mountinfo`; path ที่ยังเป็น mountpoint เดิมถือว่าใช้ได้
  - worker `umount -l` mountpoint ค้างก่อน mount ใหม่
  - map `EIO`/`ESTALE`/`ENOTCONN` เป็นข้อความ "mount folder is stale..."
  - `readFile`/`realpath` error ถูกแปลงเป็น ValidationError
- เพิ่มเทส `App/TMF/tests/core/disks.test.js` (stale → clear message)

### 14.10 Power menu: เอา title/subtitle ออก + Cancel แบบใหม่
- เอา text `Power` และ `Log out, restart, or power off` ออก
- Cancel เป็น row เต็มความกว้างขอบส้ม (`tmos-power-cancel`)
- ซ่อน `buttonLayout` ของ ModalDialog เพื่อไม่ให้มีพื้นที่ว่างด้านล่าง
- ภาพ: `docs/evidence/2026-11-23-vm/round2/110-power-menu-final.png`

### 14.11 Power menu: ระยะขอบเท่ากัน
- Log Out อยู่บนสุด, Cancel อยู่ล่างสุด
- ระยะจากขอบบน/ล่าง/ซ้าย/ขวา = **50 px เท่ากัน**
  (content padding `32px 24px 21px` + dialog inset)
- ภาพ: `docs/evidence/2026-11-23-vm/round2/122-power-menu-final.png`

### 14.12 Build verifier: live GRUB vs target GRUB
- `tt-install-target` มี `GRUB_BACKGROUND` ของ **target** แล้ว
- verify-usb เดิม grep ทั้ง script ทำให้เข้าใจผิดว่า installer มี background
- แก้ให้ตรวจ `$work/boot/grub/grub.cfg` (GRUB จริงของ live installer) แทน

### 14.13 TMF app tarball ต้อง restage ก่อน build
- build 50 ผ่าน 20/20 แต่ tarball `repo/apps/tmf-1.0.0.tar.gz` ยังเป็นของเดิม
  (build reuse app archive) จึงยังไม่มี stale-mount fix
- รัน `TMOS_DATA_ROOT=... bash App/TMF/update.sh` แล้ว
- ตรวจ tarball: `pathIsMountpoint` = 3, `mount folder is stale` = 1
- ต้อง build image รอบใหม่เพื่อให้ tarball ใหม่เข้า image

---

## 15) Build 52 — published image (2026-11-23)

- Build: **52** (`20261123-222555-1281189`)
- Result: **20/20 complete** (18/20 verify USB, 19/20 verify returned, 20/20 publish)
- Image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`
- SHA-256: `b237259f3cd65d53f8a371d553b6e0e900538bcb288b8e55eecdcb26c9604d38`
- Targeted image checks (`/tmp/opencode/check-build52.sh`): **13/13 PASS**
  - TMF tarball in image: `pathIsMountpoint` + stale-mount message
  - power menu: Log Out, new Cancel, 380 px, equal margins
  - target GRUB background + installer `tt-install-target`
  - GDM builder: no startup fade
  - `/etc/timezone` write in target
  - published sha256 matches

### ยังค้าง (hardware)
- N100: Plymouth video capture (ยืนยัน logo ต่อเนื่อง/no black gap)
- N100: TMS KMS `--capture` ด้วย active session + Polkit agent

---

## 16) แผนแก้รอบ 3 (ยังไม่ลงมือ)

รายละเอียดเต็ม: [`docs/tmos-fix-plan-2026-11-23-round3.md`](tmos-fix-plan-2026-11-23-round3.md)

สรุป:
1. GDM ยังมี fade ของ `_entryArea/_authButton` จาก `authPrompt._fadeInElement`
   → ต้องเพิ่ม `authPrompt.js` overlay + patch `_loginScreenSessionActivated`
2. polkit จุดขยับซ้ายตอน Authenticate เพราะ state/icon เปลี่ยนความกว้าง
   text area → watch `reactive/mapped/show-peek-icon/secondary-icon`
   และบังคับ peek icon width 0
3. placeholder `Password` ของ polkit ชิดซ้าย → center hint label + CSS
4. ตรวจใน VM ด้วยการวัด bbox/center ก่อน-หลัง Authenticate

---

## 16) Build 53 — published image (2026-11-24)

- Build: **53** (`20261124-062241-11717`)
- Result: **20/20 complete**
- SHA-256: `f28ce813cb5c37b575a5e415424307bdd4ce301df8a044c508faeaefe2a5ac92`
- Image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`

### ตรวจใน image (media.squashfs)
- GDM builder: `authPrompt.js` overlay + no session fade = PASS
- GDM CSS: `letter-spacing: 6px` = PASS
- extension: `_centerPasswordHint`, `notify::show-peek-icon`, early panel hide = PASS
- `gnome.sh`: `GRUB_BACKGROUND` = PASS
- `tt-install-target`: `realtek-firmware` + `rtw8821c_fw.bin` = PASS
- TMS tarball: `first_fd` reset + web preview stability = PASS
- TMF tarball: `pathIsMountpoint` + stale message = PASS

### ยังค้าง (ไม่ใช่ regression ของ build 53)
- TMA Chromium binary: preview hold source ยังไม่เข้า binary
- screen-in-screen: ยังไม่ได้แยก preview เป็น overlay plane ที่ broker ข้าม
- Plymouth GDM handoff / live USB BGRT: อยู่ในแผน section 9/14

---

## 17) Build 54 — round 3.1 (TMA binary / capture mask / Plymouth)

### สิ่งที่ต้องผ่านใน image
- TMS tarball ใหม่: binary `tms` sha256
  `c04eddf59b6ad3b62db33c3a38e6da0888fb2cd102fae7a1c33ceace4f3f4c96`
  (build จาก source ที่มี preview hold)
- TMS media ABI `gpu_abi=4` + `read_capture_mask` +
  `tms_kms_gpu_compositor_set_capture_mask`
- initramfs: `Theme=tmos-installer-bgrt`, `ModuleName=two-step`,
  `UseFirmwareBackground=true`, `two-step.so` + watermark ใน initramfs
- `tt-install-target`: `tmos-plymouth-retain.service` +
  `Before=plymouth-quit-wait.service gdm.service` +
  `ExecStart=-/usr/bin/plymouth quit --retain-splash`
- Wi-Fi: `realtek-firmware` + `rtw8821c_fw.bin`
- GDM/polkit: glyph 6px, hint centered, peek icon watched, no fade

### VM (QEMU, build 54)
- ติดตั้งจาก USB image ไปดิสก์ใหม่ (profile GNOME, GPU VM) แล้วบูต
- GDM: ภาพ splash → GDM ต่อเนื่อง, ไม่มี fade ของช่องรหัส
- polkit: จุดไม่ขยับเมื่อกด Authenticate, placeholder กลางช่อง
- TMS: เริ่ม capture แล้ว preview ต้องไม่เห็น TMS ซ้อนใน TMS
  (หน้าต่าง TMS ถูก mask ในภาพที่ compose)
- หมายเหตุ: BGRT (OEM logo) ตรวจได้เฉพาะเครื่องจริง N100/ASUS
  เพราะ QEMU ไม่มี BGRT

### ผล build ที่ publish (2026-11-24, final)
- Build log dir: `20261124-095242-116598` (mirror freedif)
- Result: **20/20 complete** (2007s)
- SHA-256: `6cf95931886cf54f41d00a03ab6e28c962e77f3f60433023cb355ee68e1d37d8`
- TMS shell binary ใน image:
  `5d53900044aa0d0eb464f808d44d0b168a128e6d165aeeb0cd655de8f6af6bfc`
  (154,443,056 bytes, `TMS_GPU_BRIDGE=3 preview=3 overlay=2`,
  มี `tms-capture-mask`)
- Targeted image checks: **31/31 PASS**
  (`/tmp/opencode/check-build54.sh`)

### Live USB boot (QEMU)
- framebuffer แสดง TMOS mark + `INSTALLER` จาก two-step theme
  (`/tmp/opencode/vm56-live/frame-010.png`) แล้วเข้า TUI installer
- QEMU ไม่มี BGRT จึงเห็นพื้นดำแทน OEM logo — การต่อ OEM logo
  ต้องยืนยันบน N100 จริง

### Final build (2026-11-24, GDM splash handoff + capture-mask runtime tests)
- Build: `20261124-105238-156695` → **20/20 complete** (2009s)
- SHA-256: `6702adaedd7903d77f75c99837dbc01d097db723c00c4d21b0034a1de379d8d2`
- Image checks: **35/35 PASS** (`/tmp/opencode/check-build54.sh`)

#### Plymouth → GDM บน image นี้ (ติดตั้งใหม่ + screendump 0.12s)
- splash → จอดำ **6 เฟรม ≈ 0.8s** → เฟรมแรก GDM เป็น **พื้นดำ + TMOS mark
  ตำแหน่งเดียวกับ splash** → login dialog
  (`/tmp/opencode/vm57-gap/frame-060.png`, `frame-062.png`)
- เดิมจอดำ 1.5–2s และเฟรมแรกเป็นภาพป่า 8.5 MB
- GDM ใช้ `/usr/share/tmos/gdm-splash.svg` (777 ไบต์) ทั้ง CSS และ
  extension fallback

#### Capture mask — runtime ครบทุกชั้น (ยกเว้นภาพ preview บน N100)
- TMA shell (binary ใน image) รันบน Wayland จริง แล้วเขียนไฟล์:
  `100 128 400 300 1920 1080`
  (aperture 100,100 + titlebar 28px; display 1920x1080)
- `capture-mask reader fixture passed` (อ่าน/ตรวจ display size จริง)
- `capture-mask GPU fixture passed (real composited pixels)`
  (mask ครึ่งซ้าย/ขวา, ปิด mask, อ่านพิกเซลจริง)

### หลักฐาน splash เครื่องติดตั้ง (build 64, VM GPU=Intel)
- บูตด้วย `-device virtio-vga` (simpledrm-only, initramfs ไม่มี i915/virtio_gpu)
- frame-037: **TMOS splash** (พื้นดำ + โลโก้ส้มกลางจอ) ไม่มี tribar/3 จุด
  `/tmp/opencode/vm65-gap-virtio/frame-037.png`
- frame-140: GDM wallpaper `gdm.svg` + TMOS badge
  `/tmp/opencode/vm65-gap-virtio/frame-140.png`
- หมายเหตุ: การใช้ `-device VGA` ทำให้ screendump บางช่วงเป็นดำ/ลาย
  (เป็นข้อจำกัดการจับภาพ ไม่ใช่ splash หาย)
- ธีมที่ติดตั้ง: `Theme=tmos` (script) — ตรวจใน root/initramfs แล้ว
- build 64 sha256: `aea87fe3f8aa8617b9321590d886bf716125b8c1ad108f7ce24d4917f177d4cf`

### build 65 (lock wallpaper + TMC Lock Screen tab)
- TMC: แท็บ `Lock Screen`, เก็บ `~/.config/tmc/wallpaper-lock.json`,
  POST `/api/wallpapers/lock`
- extension: `attachLockWallpapers()` ผูก wallpaper กับ
  `Main.screenShield._lockScreenGroup`; ค่าเริ่มต้น = GDM wallpaper
- เทสต์ `tests/test-lock-wallpaper.cjs` + preflight ผ่าน
- หมายเหตุ polkit runtime: ทดสอบใน VM ด้วย user unit + pkexec ไม่ขึ้น dialog
  (session/polkit agent ไม่รับในช่วงทดสอบ) → ต้องยืนยันบน N100
