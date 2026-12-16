# สรุปนโยบายฟอนต์ TMOS และการลบ dead code

วันที่: 2026-11-16
อัปเดต: 2026-11-17 — เพิ่ม Chinese fallback แบบ minimal (Noto Sans SC/TC Regular+Bold)
สถานะ: **build สำเร็จแล้ว (2026-11-17 18:02)** — image 3,051,356,160 bytes (2.84 GiB), sha256 `4877e7d2b7aadfc339926d7466dfe26d499f390b33975a9151e440a70ac9128f`

---

## 1) สรุปนโยบาย

| ส่วน | ฟอนต์ |
|---|---|
| GNOME / GDM / ระบบ | ภาษาอังกฤษเท่านั้น (`LANG=C.UTF-8` + `LANGUAGE=en`) |
| UI / ข้อความทั่วไป | **Kanit** (Regular 400, Medium 500, SemiBold 600, Bold 700) |
| Terminal / TUI / code / fixed-width | **TMOS Mono** (ไฟล์ JetBrains Mono 400/500/700) |
| ฟอนต์อื่นในระบบ | ตัดออกทั้งหมด |
| ไทย | แสดงได้ด้วย Kanit |
| จีนตัวย่อ (Simplified) | **Noto Sans SC** (Regular + Bold, fallback) |
| จีนตัวเต็ม (Traditional) | **Noto Sans TC** (Regular + Bold, fallback) |
| ญี่ปุ่น (kana/kanji) | แสดงผ่าน glyph CJK ของ Noto Sans SC (ตัวย่อ) |
| เกาหลี | tofu (ไม่มี Hangul) |
| อาหรับ อินเดีย | tofu |
| Emoji | tofu (ไม่มีฟอนต์ emoji) |

TMOS Mono ใช้ชื่อ família `JetBrains Mono` ในระบบ และ alias `TMOS Mono`
ใน CSS/fontconfig สำหรับแอปที่ต้องการชื่อแบรนด์

---

## 2) ไฟล์ที่ลบ (dead code / dead asset)

| ไฟล์ | เหตุผล |
|---|---|
| `runtime/config/gnome/usr/share/glib-2.0/schemas/zz_tmos-noto.gschema.override` | แทนที่ด้วย `zz_tmos-kanit.gschema.override` |
| `runtime/config/gnome/etc/fonts/conf.d/99-tmos-noto.conf` | แทนที่ด้วย `99-tmos-kanit.conf` |
| `runtime/config/gnome/usr/libexec/tmos-configure-noto-fonts` | แทนที่ด้วย `tmos-configure-kanit-fonts` |
| `App/TMT/web/fonts/NotoSansMono.ttf` | ไม่มี CSS/JS อ้างถึงหลังเปลี่ยนเป็น TMOS Mono |
| `App/TMT/web/fonts/NotoSansThai-Regular.ttf` | ไทยใช้ Kanit แทน |
| `App/TMSSH/web/fonts/NotoSansMono.ttf` | ไม่มี CSS/JS อ้างถึงหลังเปลี่ยนเป็น TMOS Mono |
| `App/TMSSH/web/fonts/NotoSansThai-Regular.ttf` | ไทยใช้ Kanit แทน |
| `App/TMA/noto-font-inventory.txt` | ไฟล์ JSON audit ที่ไม่มีโค้ดใดอ้างถึง |
| `runtime/config/gnome/usr/libexec/__pycache__/` | ไฟล์ `.pyc` ที่ generate ขึ้นมา ไม่ควรอยู่ใน repo |
| `gnome.sh` block `i18n/SUPPORTED` + `sed th_TH` | เป็น no-op เพราะ image ไม่มีไฟล์นี้ |

---

## 3) Dead code ที่ลบในสคริปต์

| ไฟล์ | สิ่งที่ลบ/แก้ |
|---|---|
| `runtime/config/install/gnome.sh` | ลบบล็อก `if [[ -f /usr/share/i18n/SUPPORTED ]]` ทั้งบล็อก |
| `App/TMA/scripts/performance_fonts_tmb.sh` | ลบบล็อกฟอนต์ Noto เดิม และเขียนบล็อก Kanit + JetBrains Mono แบบ canonical บล็อกเดียว |
| `App/TMA/scripts/dialogs_languages_tmb.sh` | เปลี่ยนค่าภาษาจาก `th,en-US` เป็น `en-US` |
| `App/TMA/scripts/inspect_tmb_package.cjs` | เปลี่ยนชื่อ check และค่าที่ตรวจเป็น `en-US` |
| `App/TMT/web/js/app.js` | preload `TMT Noto Mono/Thai` เป็น `TMOS Mono` + `Kanit` |
| `App/TMSSH/web/js/app.js` | preload `TMT Noto Mono/Thai` เป็น `TMOS Mono` + `Kanit` |

---

## 4) สิ่งที่เก็บไว้และไม่ใช่ dead code

| ไฟล์/โค้ด | เหตุผล |
|---|---|
| `App/TMV/public/fonts/kanit/*.ttf` | ต้นทางฟอนต์สำหรับ TMB และแอป |
| `App/TMV/public/fonts/mono/*.ttf` | ต้นทาง TMOS Mono |
| `runtime/config/gnome/usr/share/fonts/tmos/{kanit,mono}` | ฟอนต์ระบบที่ fontconfig โหลด |
| `performance_fonts_tmb.sh` ส่วน migration `Noto` | ใช้กับ Chromium tree รุ่นเก่าที่ยังมีบล็อกเดิม |
| `dialogs_languages_tmb.sh` ส่วน migration `th,en-US` | ใช้กับ tree รุ่นเก่า |
| `99-tmos-kanit.conf` alias `Noto Sans*`, `Cantarell`, `Adwaita*` | ตั้งใจ remap ชื่อฟอนต์เก่าไป Kanit/JetBrains Mono |
| `runtime/config/gnome/usr/share/fonts/tmos/mono/*.ttf` | ไม่มีชื่อไฟล์อ้างตรงใน CSS แต่ถูกโหลดผ่าน `<dir>` ของ fontconfig |

---

## 5) ไฟล์ฟอนต์ที่ติดตั้งจริง

| โฟลเดอร์ | ไฟล์ |
|---|---|
| `usr/share/fonts/tmos/kanit` | `Kanit-Regular.ttf`, `Kanit-Medium.ttf`, `Kanit-SemiBold.ttf`, `Kanit-Bold.ttf`, `OFL.txt` |
| `usr/share/fonts/tmos/mono` | `JetBrainsMono-Regular.ttf`, `JetBrainsMono-Medium.ttf`, `JetBrainsMono-Bold.ttf`, `OFL.txt` |
| `usr/share/fonts/tmos/cjk` | `NotoSansSC-Regular.otf`, `NotoSansSC-Bold.otf`, `NotoSansTC-Regular.otf`, `NotoSansTC-Bold.otf`, `OFL.txt` (~28 MB) |

`99-tmos-kanit.conf`:
- `<reset-dirs />`
- `<dir>/usr/share/fonts/tmos/kanit</dir>`
- `<dir>/usr/share/fonts/tmos/mono</dir>`
- `<dir>/usr/share/fonts/tmos/cjk</dir>`
- `sans-serif`, `serif`, `system-ui` -> Kanit
- `monospace` -> JetBrains Mono
- `lang=zh` -> Noto Sans SC; `lang=zh-tw|zh-hk|zh-hant` -> Noto Sans TC (fallback)
- alias ชื่อเก่า เช่น `Noto Sans`, `Noto Sans Thai`, `Noto Sans Mono`, `Cantarell`, `Adwaita Sans/Mono`

### 5.1 วิธี prune ที่ปลอดภัย

`gnome.sh` ใช้:

```bash
rpm -e --nodeps --allmatches "${installed_font_packages[@]}"
```

**ห้ามใช้ `dnf remove` กับรายการฟอนต์นี้** เพราะ:

- `fontconfig` มี `Requires: font(:lang=en)`
- มีเพียง `default-fonts-core-sans` ที่ให้ capability นี้
- dnf จะลบ `fontconfig` และ dependent ทั้งหมด (GTK, GNOME Shell, GDM,
  `gnome-settings-daemon`) ตามไปด้วย
- อาการที่เห็น: ติดตั้ง GNOME ไม่ผ่านที่ขั้น keybindings เพราะ schema
  `org.gnome.settings-daemon.plugins.media-keys` หายไป

หลัง prune มีการตรวจว่า `fontconfig`, `gdm`, `gnome-shell`,
`gnome-settings-daemon` ยังติดตั้งอยู่ ถ้าไม่ใช่ให้ fail ทันที

---

## 6) การใช้งานฟอนต์ในแอป

| แอป | UI | Terminal / code |
|---|---|---|
| TMB | Kanit | JetBrains Mono |
| TMC | Kanit | monospace ระบบ |
| TMF | Kanit | monospace ระบบ |
| TMG | Kanit | monospace ระบบ |
| TML | Kanit | monospace ระบบ |
| TMS | Kanit | monospace ระบบ |
| TMV | Kanit | monospace ระบบ |
| TMT | Kanit | TMOS Mono |
| TMSSH | Kanit | TMOS Mono |
| TMA CLI | ฟอนต์ terminal | TMOS Mono |

---

## 7) Locale และการพิมพ์ไทย

- locale: `LANG=C.UTF-8` + `LANGUAGE=en`
- `/usr/share/i18n/SUPPORTED` ไม่มีใน image (ตรวจ RPM glibc ทั้งหมดแล้ว)
- การพิมพ์ไทยยังทำงานปกติ:
  - Kanit มี glyph ไทย
  - keyboard layout `th` ยังอยู่ใน `xkeyboard-config`
  - locale ไม่ได้บล็อก Unicode input
- ข้อจำกัด: ไทยใน terminal ของ TMT/TMSSH จะ fallback เป็น Kanit ซึ่งไม่ monospace
  ทำให้คอลัมน์อาจไม่ตรง แต่ตัวอักษรแสดงครบ

---

## 8) การตรวจสอบ

คำสั่งที่ใช้ตรวจ dead asset:
```bash
find App runtime -type f \( -name '*.ttf' -o -name '*.otf' \) ...
find . -name '__pycache__' -o -name '*.pyc'
grep -rn 'NotoSansMono.ttf|NotoSansThai-Regular.ttf|tmos-configure-noto-fonts' ...
```

ผลทดสอบ:
- `tests/test-tmos-font-policy.cjs`: ผ่าน 12 tests
- ชุดทั้งหมด: 164 tests
- ผ่าน 163 (รอบ build เสร็จใหม่ ๆ ไม่มี flake)
- flake เดิม 1 รายการ (`test-cli-renderer.cjs` repeated Ctrl+C) ผ่านเมื่อรันเดี่ยว

---

## 9) สิ่งที่ยังไม่ทำ

- ลบ RPM ฟอนต์ออกจาก USB payload (group `default-fonts-cjk-*` ยังต้องใช้ตอน install ก่อน prune)
  (group `default-fonts-cjk-*` ต้องใช้ RPM ตอนติดตั้งก่อน prune)
- ยังไม่ได้ทดสอบ `fc-match` บนระบบที่ติดตั้งจริง

---

## 10) ไฟล์ที่เกี่ยวข้อง

| ไฟล์ | บทบาท |
|---|---|
| `TMOS-KANIT-ONLY-PLAN.md` | แผนและสถานะการเปลี่ยนฟอนต์ |
| `TMOS-FONT-AUDIT.md` | audit ฟอนต์เดิมและเหตุผล |
| `TMOS-TMB-DEVTOOLS-REMOVAL-PLAN.md` | แผนถอด DevTools |
| `TMOS-SESSION-SUMMARY.md` | ประวัติงานและ build |
| `tests/test-tmos-font-policy.cjs` | test บังคับนโยบายฟอนต์ |
