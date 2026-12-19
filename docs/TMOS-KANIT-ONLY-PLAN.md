# แผน: Kanit ทั้งระบบ + TMOS Mono + GNOME/ระบบอังกฤษเท่านั้น + ตัดฟอนต์อื่น

สถานะ: **build ใหม่สำเร็จ (2026-11-17 07:04)** — แก้ prune เป็น `rpm -e --nodeps`, sha256 `e5d9afd352ca3994f80548120b20cb202091afd54e26a21ea5fac0d4e508be33`
อัปเดต 2026-11-17: **ข้อยกเว้น** เพิ่ม Noto Sans SC/TC (Regular+Bold) เป็น fallback จีนตัวย่อ/ตัวเต็ม; เกาหลียังเป็น tofu (kana ญี่ปุ่นแสดงได้ผ่าน glyph CJK)
วันที่: 2026-11-17
ที่มา: คำสั่งผู้ใช้ + `TMOS-FONT-AUDIT.md`

> image `3d1f8603…` (23:09) ใช้ `dnf remove` prune ฟอนต์ ทำให้ `fontconfig`
> และ GNOME ถูกถอดทั้งชุดตอนติดตั้ง; image ปัจจุบันแก้เป็น `rpm -e --nodeps` แล้ว
> ดู `tmos-current-state.md` หัวข้อ 2.1

> **สรุปรวมและ dead code ที่ลบแล้ว:** `TMOS-FONT-POLICY-SUMMARY.md`
>
> **สถานะการทำ (2026-11-16 19:10)**
>
> | งาน | สถานะ |
> |---|---|
> | Vendor Kanit 400/500/600/700 + JetBrains Mono 400/500/700 + OFL | ✅ |
> | gschema / gtk / fontconfig / configure script | ✅ |
> | `gnome.sh` prune ฟอนต์ + English-only | ✅ ใช้ `rpm -e --nodeps` (แก้ 2026-11-17) |
> | TMB prefs / fonts / CSS / launcher / locales | ✅ |
> | TMT/TMSSH → TMOS Mono + Kanit | ✅ |
> | TMC/TMF/TML/TMS/TMV/TMG weight + Consolas | ✅ |
> | patch `~/chromium-tmb/src` | ✅ |
> | tests | ✅ 138/139 + flake เดิม (`repeated Ctrl+C`) ผ่านเดี่ยว 5/5 |
> | ลบ RPM ฟอนต์ออกจาก USB payload | ⏳ เลื่อน — ต้อง build/ติดตั้งจริงก่อน (group `default-fonts-cjk-*` ยังต้องใช้ RPM ตอน install) |
> | build TMB / image | ✅ สำเร็จ 20/20 (1865s) — sha256 `e5d9afd352ca3994f80548120b20cb202091afd54e26a21ea5fac0d4e508be33` |
>
> เลือก locale แบบ **B**: `LANG=C.UTF-8` + `LANGUAGE=en` (ไม่เพิ่ม `glibc-langpack-en`)

---

## 0) เป้าหมาย

1. **GNOME / GDM / ระบบ = ภาษาอังกฤษเท่านั้น**
2. **ฟอนต์ UI ทั้งระบบ = Kanit** (Regular / Medium / SemiBold / Bold)
3. **ฟอนต์ monospace 1 ตัว = TMOS Mono** (อิง JetBrains Mono, หน้าตาคล้าย Kanit)
   ใช้เฉพาะแอปที่ต้องใช้ mono (terminal, TUI, code)
4. **ไม่มีฟอนต์อื่นใน image** — Noto Thai, Noto CJK, Cantarell, Noto Sans VF,
   Droid Sans, Source Code Pro, URW base35, DejaVu/Liberation (ถ้ามี)
5. **หน้าเว็บภาษาจีน/ญี่ปุ่น/เกาหลี/อาหรับ/อินเดีย = กล่อง tofu** (ยอมรับ)
6. **ภาษาไทยยังแสดงได้** เพราะ Kanit มี glyph ไทย

---

## 1) ข้อเท็จจริงจากการตรวจ

| เรื่อง | สถานะ |
|---|---|
| `/etc/locale.conf` | `LANG=C.UTF-8` อยู่แล้ว → GNOME อังกฤษโดย default |
| `glibc-langpack-en` | **ยังไม่มีใน payload** — มีแค่ `glibc-minimal-langpack` (C/C.UTF-8) |
| `LANG=en_US.UTF-8` | ต้องมี `glibc-langpack-en`; ถ้าไม่เพิ่มให้ใช้ `C.UTF-8` + `LANGUAGE=en` |
| TMB language lock | `intl.selected_languages = "th,en-US"` → ต้องเปลี่ยนเป็น `en-US` |
| Fontconfig | `99-tmos-noto.conf` ใช้ `<reset-dirs/>` จำกัดเฉพาะโฟลเดอร์ Noto → เปลี่ยนเป็น Kanit + Mono |
| แพ็กเกจฟอนต์ที่ติดตั้ง | `google-noto-sans-thai-fonts`, `google-noto-sans-cjk-fonts` (RPM 81 MB) |
| ฟอนต์ที่ GNOME group อาจดึง | Cantarell, Noto Sans VF, Droid Sans, Source Code Pro, URW base35, default-fonts |
| แพ็กเกจ GNOME หลัก | ไม่มีตัวไหน `Requires` ฟอนต์เฉพาะ (ตรวจ gnome-shell, gdm, nautilus, gtk, ptyxis) |
| `langpacks-*` | ไม่มี `langpacks-th` ใน payload |
| Kanit | มีไทย + Latin + เวียดนาม/โปแลนด์/เช็ก; **ไม่มี** box-drawing, block, `✓`, CJK, emoji |
| Mono ที่มีบน host | DejaVu Sans Mono / Liberation Mono / Noto Sans Mono CJK — มี box drawing ครบ |

### `glibc-langpack-en` คืออะไร

Fedora แยกข้อมูล locale ของ glibc ออกเป็นแพ็กเกจย่อย `glibc-langpack-<ภาษา>`:

| แพ็กเกจ | ให้อะไร |
|---|---|
| `glibc-minimal-langpack` (มีอยู่) | `C`, `POSIX`, `C.UTF-8` เท่านั้น |
| `glibc-langpack-en` (ยังไม่มี) | `en_US.UTF-8`, `en_GB.UTF-8`, `en_AU.UTF-8` ฯลฯ |

ถ้าตั้ง `LANG=en_US.UTF-8` โดยไม่มี langpack นี้ → locale ไม่ถูกสร้าง
แอปจะ fallback เป็น C/POSIX (บางโปรแกรมเตือน) จึงต้องเลือก:

- **A (แนะนำ):** เพิ่ม `glibc-langpack-en` ใน `gnome-profile.txt` +
  `desktop_packages` แล้วตั้ง `LANG=en_US.UTF-8` (ขนาดเล็ก ~1–2 MB)
- **B (ไม่เพิ่มแพ็กเกจ):** คง `LANG=C.UTF-8` + `LANGUAGE=en`
  ข้อความอังกฤษเหมือนกัน แต่รูปแบบวันที่/ตัวเลขเป็นแบบ C

---

## 2) การเปลี่ยนแปลงรายไฟล์

### 2.1 Locale / GNOME English

| ไฟล์ | การแก้ |
|---|---|
| `config/packages/gnome-profile.txt` | เพิ่ม `glibc-langpack-en` (ถ้าเลือก A) |
| `runtime/config/install/gnome.sh` | เพิ่ม `glibc-langpack-en` ใน `desktop_packages` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` (~825) | `LANG=en_US.UTF-8` + `LANGUAGE=en` (หรือ `C.UTF-8` + `LANGUAGE=en` ถ้าเลือก B) |
| `runtime/config/gnome/.../zz_tmos-*.gschema.override` | เพิ่ม `org.gnome.system.locale region='en_US.UTF-8'` (ถ้าเลือก A) |
| `runtime/config/install/hide-gnome-system-rows.js` | เพิ่ม `language_row` ในรายการซ่อน (optional; ต้องไม่ throw ถ้ารุ่นนั้นไม่มี row) |
| `App/TMB/scripts/dialogs_languages_tmb.sh` | `intl.selected_languages = "en-US"`, `intl.accept_languages = "en-US,en"` |
| `App/TMB/scripts/inspect_tmb_package.cjs` (~48) | แก้ assertion เป็น `en-US` / `en-US,en` |
| `App/TMB/scripts/package_tmb.sh` (launcher) | เพิ่ม `--lang=en-US` ก่อน `"$@"` |
| `App/TMB/scripts/package_tmb.sh` (locales) | เก็บเฉพาะ `en-US.pak` / `en-GB.pak` (ลบที่เหลือ) |
| `/usr/share/i18n/SUPPORTED` | **ไม่มีไฟล์นี้ใน image** (ตรวจ RPM glibc ใน payload แล้ว) — บล็อก `sed th_TH` ที่เป็น no-op ถูกลบออกแล้ว; อังกฤษบังคับด้วย `LANG`/`LANGUAGE` |

### 2.2 ระบบฟอนต์ GNOME

| ไฟล์ | การแก้ |
|---|---|
| `runtime/config/gnome/usr/share/glib-2.0/schemas/zz_tmos-noto.gschema.override` | **เปลี่ยนชื่อ** เป็น `zz_tmos-kanit.gschema.override`:<br>`font-name='Kanit 11'`<br>`document-font-name='Kanit 11'`<br>`monospace-font-name='JetBrains Mono 11'`<br>`titlebar-font='Kanit Bold 11'` |
| `runtime/config/gnome/etc/xdg/gtk-3.0/settings.ini` | `gtk-font-name=Kanit 11` |
| `runtime/config/gnome/etc/xdg/gtk-4.0/settings.ini` | `gtk-font-name=Kanit 11` |
| `runtime/config/gnome/etc/fonts/conf.d/99-tmos-noto.conf` | **ลบ** แล้วสร้าง `99-tmos-kanit.conf`:<br>`<reset-dirs />`<br>`<dir>/usr/share/fonts/tmos/kanit</dir>`<br>`<dir>/usr/share/fonts/tmos/mono</dir>`<br>alias `sans-serif`/`serif`/`system-ui`/`Adwaita Sans`/`Cantarell`/`Noto Sans` → **Kanit**<br>alias `monospace`/`Adwaita Mono`/`Noto Sans Mono`/`TMOS Mono` → **JetBrains Mono**<br>alias `Noto Sans Thai` → **Kanit** (Thai fallback) |
| `runtime/config/gnome/usr/libexec/tmos-configure-noto-fonts` | **ลบ** แล้วสร้าง `tmos-configure-kanit-fonts`:<br>– `fc-cache -f`<br>– `fc-match` sans/serif = `Kanit`, mono = `JetBrains Mono`<br>– `fc-list` families ต้องเป็น `{Kanit, JetBrains Mono}` เท่านั้น<br>– เขียน `/usr/share/tmos/system-fonts.txt` |
| `runtime/config/install/gnome.sh` | – ลบ Noto 2 ตัวออกจาก `desktop_packages`<br>– หลัง group install: prune ฟอนต์อื่น (§2.6)<br>– เรียก `tmos-configure-kanit-fonts` |
| `runtime/config/gnome/usr/share/fonts/tmos/kanit/` | **เพิ่ม** Kanit 4 weight + `OFL.txt` |
| `runtime/config/gnome/usr/share/fonts/tmos/mono/` | **เพิ่ม** JetBrains Mono (Regular/Medium/Bold) + `OFL.txt` |

### 2.3 ฟอนต์ที่ต้องเพิ่ม

| ฟอนต์ | ไฟล์ | สถานะ |
|---|---|---|
| Kanit Regular (400) | `Kanit-Regular.ttf` | มีแล้ว |
| Kanit Medium (500) | `Kanit-Medium.ttf` | **เพิ่ม** |
| Kanit SemiBold (600) | `Kanit-SemiBold.ttf` | **เพิ่ม** |
| Kanit Bold (700) | `Kanit-Bold.ttf` | **เพิ่ม** |
| **TMOS Mono** (JetBrains Mono) | `JetBrainsMono-Regular.ttf`, `-Medium.ttf`, `-Bold.ttf` | **เพิ่ม** (OFL 1.1) |

แหล่ง: Google Fonts / JetBrains GitHub (vendor เข้า repo ไม่โหลดตอน runtime)

**ทำไมเลือก JetBrains Mono:**
- geometric + ปลายเส้นโค้ง + x-height สูง → ใกล้ Kanit ที่สุดในกลุ่ม mono ยอดนิยม
- มี box-drawing, block element, ลูกศร, powerline → TUI/terminal ใช้ได้
- ไม่มีไทย → ไทย fallback ไป Kanit (ยังอ่านได้ แต่ไม่ monospace)
- ถ้าตรวจแล้ว box drawing ไม่ครบ → fallback เป็น Fira Mono หรือ DejaVu Sans Mono

### 2.4 TMB

| ไฟล์ | การแก้ |
|---|---|
| `App/TMB/scripts/performance_fonts_tmb.sh` | standard/sans/serif/cursive/fantasy/math = `Kanit`; **fixed = `JetBrains Mono`**; Thai ทุก kind = `Kanit` |
| `App/TMB/scripts/package_tmb.sh` | copy `Kanit-*.ttf` ทุก weight + `JetBrainsMono-*.ttf` |
| `App/TMB/assets/tmb/flags_theme.css` | `font-family: 'Kanit', sans-serif`; `code/pre` = `'JetBrains Mono', monospace` |
| `App/TMB/assets/tmb/flags_experiment_theme.css` | `font-family: 'Kanit', sans-serif` |
| `App/TMB/assets/tmb/new_tab.html` | `font-family: Kanit, sans-serif` |
| `App/TMB/scripts/package_tmb.sh` | `--lang=en-US` + prune locales (§2.1) |

### 2.5 แอปอื่น

| แอป | การแก้ |
|---|---|
| TMC / TMF / TML / TMS / TMV | UI = Kanit (เพิ่ม weight 500/600/700) |
| TMG | เอา `Consolas` ออก → `Kanit, sans-serif` |
| **TMT** | UI = Kanit; **terminal = `TMOS Mono` (JetBrains Mono)** + fallback Kanit; bundle mono weights |
| **TMSSH** | UI = Kanit; **terminal = `TMOS Mono`** + fallback Kanit; bundle mono weights |
| `build/network-access.template.html` | body = `Kanit`; `code` = `TMOS Mono`, fallback `monospace` |

### 2.6 การ prune ฟอนต์ออกจาก image

1. ติดตั้ง GNOME ตามปกติ (ไม่ใช้ `--exclude` เพราะ group ต้อง resolve ได้ครบ)
2. หลังติดตั้ง GNOME: เลือกแพ็กเกจฟอนต์ด้วยชื่อ
   `google-noto*`, `abattis-cantarell*`, `adobe-source-code-pro*`,
   `google-droid*`, `urw-base35*`, `default-fonts*`, `dejavu*`, `liberation*`
3. ลบด้วย `rpm -e --nodeps --allmatches` **เท่านั้น**
   - ห้ามใช้ `dnf remove`: `fontconfig` มี `Requires: font(:lang=en)` ซึ่งมีเพียง
     `default-fonts-core-sans` ที่ให้ capability นี้
   - `dnf remove` จะลบ `fontconfig` → GTK → GNOME Shell → GDM →
     `gnome-settings-daemon` ทั้งชุด และติดตั้ง GNOME จะ FAIL
4. ตรวจหลังลบว่า `fontconfig`, `gdm`, `gnome-shell`,
   `gnome-settings-daemon` ยังอยู่ ถ้าไม่ใช่ให้ fail ทันที
5. `fc-cache -f` (ใน `tmos-configure-kanit-fonts`)
6. **เลื่อน:** ลบ RPM ฟอนต์ออกจาก payload — group `default-fonts-cjk-*`
   ยังต้องใช้ RPM ตอน `dnf group install` ก่อน prune; ต้อง build + ติดตั้งจริง
   แล้วจึงค่อยตัดออกจาก payload (ปัจจุบันตัดเฉพาะระบบที่ติดตั้งแล้ว)
7. `<reset-dirs/>` เป็นด่านสุดท้าย: เหลือแค่ 2 โฟลเดอร์ (kanit, mono)

### 2.7 CLI / TUI

| ไฟล์ | การแก้ |
|---|---|
| `build/cli_core.c` | **คง UTF-8 borders ได้** เพราะ JetBrains Mono มี box drawing; เก็บ ASCII fallback (`utf8=false`) ไว้เป็น safety |
| `App/TMB/scripts/tma_ui.sh` | ใช้ box drawing ได้ (มาจาก mono) |
| `tests/test-cli-renderer.cjs` | ตรวจว่า border ที่คาดหวังยังตรง; เพิ่มกรณี terminal ใช้ mono |

> ถ้า JetBrains Mono ไม่มี glyph ใดครบ → เปิด ASCII fallback อัตโนมัติ
> หรือเปลี่ยน mono เป็น Fira Mono / DejaVu Sans Mono

---

## 3) ผลลัพธ์ที่ยอมรับ

| ส่วน | ผล |
|---|---|
| ไทย (เว็บ/แอป) | ✅ Kanit |
| อังกฤษ/ยุโรป/เวียดนาม | ✅ Kanit |
| จีน/ญี่ปุ่น/เกาหลี | ❌ tofu |
| อาหรับ/ฮีบรู/อินเดีย/ลาว/เขมร/พม่า | ❌ tofu |
| Emoji สี | ❌ tofu |
| GNOME/GDM UI | อังกฤษ + Kanit |
| Terminal / TUI / code | JetBrains Mono (box drawing ครบ, คอลัมน์ตรง) |
| ไทยใน terminal | Kanit (อ่านได้ แต่ไม่ตรงคอลัมน์) |
| Installer TTY / GRUB | ฟอนต์เดิม (TTF ไม่ได้) |
| เว็บที่ฝัง webfont เอง | ยังแสดงได้ผ่าน `https:443` |

---

## 4) ความเสี่ยง + ทางเลือก

| ความเสี่ยง | รายละเอียด | ทางเลือก |
|---|---|---|
| JetBrains Mono ไม่มี box glyph | ยังไม่ได้ทดสอบบนเครื่องนี้ | ตรวจ `fc-scan` ก่อน; fallback Fira Mono / DejaVu Sans Mono |
| ไทยใน mono ไม่ตรงคอลัมน์ | JetBrains Mono ไม่มีไทย → Kanit (proportional) | ยอมรับ หรือจำกัดข้อความไทยใน terminal |
| `dnf remove` ลาก GNOME | ถ้ามี package require ฟอนต์ | `--assumeno` ก่อน + `<reset-dirs/>` เป็นหลัก |
| GNOME hardcode Cantarell/Adwaita | CSS/GTK ระบุชื่อตรง | alias ไป Kanit |
| `en_US.UTF-8` ไม่มี | ต้องเพิ่ม langpack-en | เลือก A (เพิ่ม) หรือ B (C.UTF-8) |
| สัญลักษณ์หาย | `✓` ใน Kanit ไม่มี | mono มีให้ใช้ใน TUI/code |

---

## 5) ขั้นตอนลงมือ

1. Vendor Kanit 400/500/600/700 + JetBrains Mono 400/500/700 + OFL
2. เพิ่ม `runtime/config/gnome/usr/share/fonts/tmos/{kanit,mono}/`
3. เปลี่ยน gschema override + gtk ini + fontconfig + configure script
4. แก้ `gnome.sh` + `gnome-profile.txt` + prune list (+ `glibc-langpack-en` ถ้าเลือก A)
5. แก้ TMB (prefs/fonts/CSS/launcher/locales)
6. แก้แอปอื่น (TMT/TMSSH mono, TMG stack, weights)
7. ตรวจ `cli_core.c` ว่า UTF-8 borders ใช้ mono ได้
8. เขียน/แก้ tests → ผ่านทั้งหมด
9. `build_tmb.sh --jobs 8` → `package_tmb.sh` → `pack.sh browser`
10. `./build.sh --fedora 45 ...`
11. ติดตั้ง image → ตรวจ runtime

---

## 6) การตรวจสอบ

```bash
fc-list : family | sort -u                  # Kanit + JetBrains Mono เท่านั้น
fc-match -f '%{family[0]}\n' sans-serif     # Kanit
fc-match -f '%{family[0]}\n' serif          # Kanit
fc-match -f '%{family[0]}\n' monospace      # JetBrains Mono
fc-match -f '%{family[0]}\n' 'monospace:lang=th'  # Kanit (fallback)
gsettings get org.gnome.desktop.interface font-name          # 'Kanit 11'
gsettings get org.gnome.desktop.interface monospace-font-name # 'JetBrains Mono 11'
gsettings get org.gnome.desktop.wm.preferences titlebar-font  # 'Kanit Bold 11'
locale                                       # LANG=en_US.UTF-8 (A) หรือ C.UTF-8 (B), LANGUAGE=en
```

### Runtime matrix

| ทดสอบ | ผลที่ต้องได้ |
|---|---|
| GNOME Settings / Nautilus / Ptyxis | UI อังกฤษ + Kanit |
| Terminal / `tm-os` | JetBrains Mono, box drawing ครบ, คอลัมน์ตรง |
| TMT / TMSSH | UI Kanit, terminal mono |
| หน้าเว็บไทย | Kanit ครบ |
| หน้าเว็บอังกฤษ | Kanit ครบ |
| หน้าเว็บจีน/ญี่ปุ่น/เกาหลี | tofu |
| Emoji | tofu |
| TMB UI | อังกฤษ + Kanit; code = mono |
| TMB devtools | ไม่มีทางเข้า |

### Tests ที่ต้องอัปเดต/เพิ่ม

- `App/TMB/scripts/inspect_tmb_package.cjs` (ภาษา + font fixed)
- `tests/test-cli-renderer.cjs` (border/ASCII fallback)
- เพิ่ม `tests/test-tmos-font-policy.cjs`:
  - gschema: font = Kanit, mono = JetBrains Mono
  - gtk ini = Kanit
  - fontconfig reset-dirs = kanit + mono
  - ไม่มี Noto ใน `gnome-profile.txt`
  - `package_tmb.sh` copy Kanit ทุก weight + mono

---

## 7) Rollback / เวลา

| ขั้น | เวลา |
|---|---|
| Vendor Kanit + Mono + แก้ config | 40–50 น. |
| แก้ TMB/แอป/CLI + tests | 30–40 น. |
| TMB build + package | 3–6 น. |
| Image build | ~34 น. |
| ติดตั้ง + runtime test | 30 น. |

**Rollback:** สำรองไฟล์ไป `/tmp/opencode/kanit-backup-<ts>/`
เก็บ RPM Noto ไว้จนยืนยันผล (ถ้าลบออกจาก payload ต้อง build ใหม่)

---

## 8) สิ่งที่แผนนี้ "ไม่ทำ"

- ไม่บล็อก webfont ที่เว็บโหลดเอง
- ไม่แตะฟอนต์ kernel console ของ installer และ GRUB
- ไม่แปล UI ของ TMC/TMF/TMG/TML/TMS/TMV เป็นอังกฤษ
- ไม่ลบ `fontconfig` / `freetype` / `harfbuzz`
- ไม่ rename ไฟล์ JetBrains Mono เป็น Kanit — ใช้ชื่อ `TMOS Mono` เป็น alias/CSS family
