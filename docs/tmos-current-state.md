# TMOS: สถานะระบบและฟอนต์ปัจจุบัน

อัปเดต: 2026-11-17
สถานะ: **build ใหม่สำเร็จ (2026-11-17 18:02) — เพิ่ม Chinese fallback และ TML browse/pager**

> image `3d1f8603…` (23:09) ติดตั้ง GNOME ไม่ผ่านเพราะ prune ฟอนต์ด้วย `dnf remove`
> image ปัจจุบัน `4877e7d2…` แก้เป็น `rpm -e --nodeps`, มี Plymouth handoff fix,
> Noto Sans SC/TC fallback และ TML browse/pager แล้ว

---

## 1) Image ปัจจุบัน

| รายการ | ค่า |
|---|---|
| ไฟล์ | `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img` |
| ขนาด | 3,051,356,160 bytes (2.84 GiB) |
| sha256 | `4877e7d2b7aadfc339926d7466dfe26d499f390b33975a9151e440a70ac9128f` |
| เริ่ม build | 2026-11-17 17:28 |
| เสร็จ build | 2026-11-17 18:02 |
| เวลาใน guest | 33 นาที 54 วินาที |
| เวลารวม host | 1865 วินาที |
| ผล | ผ่าน 20/20, manifest `status: success` |
| Fedora | 45 |
| Mesa | mesa-26.3.0 |
| FFmpeg | n9.0.2 |

---

## 2) สิ่งที่แก้ในระบบปัจจุบัน

| หัวข้อ | สถานะใน image |
|---|---|
| TMB network policy | อนุญาตเฉพาะ `https` พอร์ต 443 โดยค่าเริ่มต้น; scheme/host/port อื่นต้องเพิ่มใน Allowed URL; ไม่มีข้อยกเว้น loopback |
| TMB allowlist form | ฟอร์ม compact: scheme (`https`/`http`/`wss`/`ws`) + host + port, จับคู่แบบ exact origin |
| TMB DevTools | ถอด F12, Ctrl+Shift+I/J/C/U, `IDC_DEV_TOOLS*` เป็น no-op, ไม่มี Inspect ใน context menu; frontend ไม่ถูก bundle (`devtools_bundle=false`) — ทางเข้าที่เหลือ (action menu, global menu, PWA window, `tmb://inspect`, remote debugging) ยังเป็นแผน ยังไม่ได้ทำ |
| Steam 32-bit GL | bundle เฉพาะ Steam ผ่าน wrapper `/usr/bin/steam`; เก็บ driver `radeonsi`, `iris` (Intel N100) |
| GNOME screenshot UI | panel/ปุ่มเป็น frosted ไม่ล่องหน; ซ่อนปุ่มอัดหน้าจอ; ลบเงาดำของตัวอักษร |
| TML launch overlay | แสดงทุกครั้งที่กด Start (รวม warm launch) และค้างอย่างน้อย 1000 ms |
| ฟอนต์ทั้งระบบ | Kanit สำหรับ UI/ข้อความ + TMOS Mono (JetBrains Mono) สำหรับ terminal/code |
| GNOME language | อังกฤษเท่านั้น (`LANG=C.UTF-8` + `LANGUAGE=en`) |
| ฟอนต์อื่น | prune ออกจากระบบที่ติดตั้ง เหลือ Kanit และ JetBrains Mono (ใช้ `rpm -e --nodeps` ไม่ใช่ `dnf remove`) |
| Plymouth (installed) | ใช้ native DRM ไม่บังคับ simpledrm; GRUB คง graphics mode และซ่อน cursor |
| Dead code | ลบไฟล์/บล็อกที่ไม่มีผู้อ้างถึงแล้ว (ดูหัวข้อ 5) |
| TML overlay หลัง build | image ปัจจุบันมี TML archive ใหม่แล้ว (browse/pager/install guard, sha256 `d35dd682…`) |

### 2.1 แก้เหตุติดตั้ง GNOME ไม่ผ่าน (2026-11-17)

อาการจากภาพติดตั้งจริง:

```
Installing the GNOME profile  52%  FAIL
Could not enumerate GNOME keybindings in schema:
org.gnome.settings-daemon.plugins.media-keys
```

สาเหตุ:

- `fontconfig` มี `Requires: font(:lang=en)`
- มีเพียง `default-fonts-core-sans` ที่ให้ capability นี้
- สคริปต์ prune เดิมเรียก `dnf remove ... default-fonts-* google-noto-* …`
- dnf จึงมอง `fontconfig` เป็น dependent แล้วลบ `fontconfig` ต่อ
- ผลคือ GTK, GNOME Shell, `gnome-settings-daemon`, GDM ถูกลบตามทั้งชุด
- ขั้น keybindings จึงหา schema `media-keys` ไม่เจอและ `exit 1`

การแก้:

| ไฟล์ | สิ่งที่แก้ |
|---|---|
| `runtime/config/install/gnome.sh` | เปลี่ยน prune เป็น `rpm -e --nodeps --allmatches` (ลบเฉพาะแพ็กเกจฟอนต์ ไม่ลาก dependent) |
| `runtime/config/install/gnome.sh` | หลัง prune ตรวจว่า `fontconfig`, `gdm`, `gnome-shell`, `gnome-settings-daemon` ยังอยู่ ถ้าหายให้ fail ทันที |
| `runtime/config/install/gnome.sh` | รัน `glib-compile-schemas` ก่อน enumerate และข้าม schema ที่ไม่มีพร้อม warning แทนการ `exit 1` |

หมายเหตุ: `rpm -e --nodeps` ทำให้ RPM DB มี dependency ของ `fontconfig` ที่ไม่มีผู้ให้ (ตั้งใจ) แต่ระบบที่ติดตั้งยังทำงานครบ; ทางเลือกที่สะอาดกว่าคือสร้าง RPM `tmos-fonts` ที่ Provide `font(:lang=en)` แล้วค่อยใช้ dnf — ยังไม่ได้ทำ

### 2.2 Plymouth จอดำช่วง handoff (2026-11-17)

สาเหตุ:

- จอภาพถูกเคลียร์เป็นดำตอน GRUB/kernel เข้ามาแทน EFI framebuffer
- ทั้งระบบที่ติดตั้งและ live installer ถูกบังคับให้ใช้ `plymouth.use-simpledrm`
- เมื่อ `amdgpu`/`i915` โหลดทับ simpledrm, `/dev/fb0` หาย → Plymouth วาดไม่ได้ชั่วขณะ → จอดำ
- ธีม TMOS เป็นพื้นดำอยู่แล้ว จึงเห็นเป็นหน้าจอดำจนกว่า logo จะถูกวาด

การแก้:

| จุด | สิ่งที่แก้ |
|---|---|
| `/etc/default/grub` ของระบบที่ติดตั้ง | เพิ่ม `GRUB_GFXMODE=auto`, `GRUB_TERMINAL_OUTPUT=gfxterm`, `vt.global_cursor_default=0` |
| kernel cmdline ของระบบที่ติดตั้ง | เอา `plymouth.use-simpledrm` ออก ให้ Plymouth ใช้ native DRM |
| `plymouthd.conf` ของระบบที่ติดตั้ง | เอา `UseSimpledrm=1` ออก |
| live installer | เอา `plymouth.use-simpledrm` ออกจาก cmdline และ `UseSimpledrm=1` ออกจาก `plymouthd.conf` ด้วย; initramfs บังคับ `amdgpu i915 xe` + firmware อยู่แล้ว |

ข้อจำกัด: ช่วง firmware logo → GRUB → kernel ยังมีจอดำสั้น ๆ ตามเวลาที่ GRUB เคลียร์จอและโหลด initramfs; การทำให้เป็นศูนย์ต้องใช้ GRUB background เป็นภาพเดียวกับ Plymouth หรือเปลี่ยนไป EFI stub boot

### ตำแหน่ง tab-modal dialog (อยู่ใน image ล่าสุดแล้ว)

| หัวข้อ | สถานะ |
|---|---|
| ตำแหน่ง | ย้ายจากขอบล่างของ toolbar ไปอยู่กลางพื้นที่แสดงเว็บ (margin 24px) |
| ไฟล์ที่แก้ | `chrome/browser/ui/views/frame/tab_modal_dialog_host.cc` |
| สคริปต์ | `App/TMB/scripts/tab_modal_position_tmb.sh` |
| Test | `tests/test-tmb-tab-modal-position.cjs` ผ่าน 2/2 |
| Build | อยู่ใน image 23:09 แล้ว |

---

## 3) นโยบายฟอนต์

### 3.1 ฟอนต์ที่ใช้

| ส่วน | ฟอนต์ |
|---|---|
| GNOME / GDM / ข้อความทั่วไป | Kanit 11 |
| GNOME titlebar | Kanit Bold 11 |
| Terminal / TUI / code | JetBrains Mono 11 (alias `TMOS Mono`) |
| TMB UI / tab / omnibox / custom titlebar | Kanit |
| TMB fixed-width / code | JetBrains Mono |
| TMT / TMSSH terminal | TMOS Mono + Kanit fallback |
| TMA CLI | TMOS Mono ตาม terminal |
| Installer TTY / GRUB | ฟอนต์เดิมของ kernel/GRUB (ใช้ TTF ไม่ได้) |

### 3.2 ไฟล์ใน repo

| ไฟล์ | บทบาท |
|---|---|
| `App/TMV/public/fonts/kanit/Kanit-Regular.ttf` | Kanit 400 |
| `App/TMV/public/fonts/kanit/Kanit-Medium.ttf` | Kanit 500 |
| `App/TMV/public/fonts/kanit/Kanit-SemiBold.ttf` | Kanit 600 |
| `App/TMV/public/fonts/kanit/Kanit-Bold.ttf` | Kanit 700 |
| `App/TMV/public/fonts/mono/JetBrainsMono-Regular.ttf` | mono 400 |
| `App/TMV/public/fonts/mono/JetBrainsMono-Medium.ttf` | mono 500 |
| `App/TMV/public/fonts/mono/JetBrainsMono-Bold.ttf` | mono 700 |
| `runtime/config/gnome/usr/share/fonts/tmos/kanit/` | ฟอนต์ระบบ Kanit |
| `runtime/config/gnome/usr/share/fonts/tmos/mono/` | ฟอนต์ระบบ JetBrains Mono |
| `runtime/config/gnome/usr/share/glib-2.0/schemas/zz_tmos-kanit.gschema.override` | ค่า GNOME font/mono/titlebar |
| `runtime/config/gnome/etc/xdg/gtk-3.0/settings.ini` | `gtk-font-name=Kanit 11` |
| `runtime/config/gnome/etc/xdg/gtk-4.0/settings.ini` | `gtk-font-name=Kanit 11` |
| `runtime/config/gnome/etc/fonts/conf.d/99-tmos-kanit.conf` | `<reset-dirs/>` เหลือ kanit + mono |
| `runtime/config/gnome/usr/libexec/tmos-configure-kanit-fonts` | ตรวจ `fc-match` และรายการ family |

### 3.3 ค่าที่ติดตั้งจริง

- `/usr/share/fonts/tmos/kanit/Kanit-{Regular,Medium,SemiBold,Bold}.ttf`
- `/usr/share/fonts/tmos/mono/JetBrainsMono-{Regular,Medium,Bold}.ttf`
- `/etc/fonts/conf.d/99-tmos-kanit.conf`
  - `sans-serif`, `serif`, `system-ui` -> Kanit
  - `monospace` -> JetBrains Mono
  - alias ชื่อเก่า `Noto Sans*`, `Cantarell`, `Adwaita*` -> Kanit/JetBrains Mono
- `font-name='Kanit 11'`
- `monospace-font-name='JetBrains Mono 11'`
- `titlebar-font='Kanit Bold 11'`

### 3.4 Locale และภาษา

- `/etc/locale.conf`: `LANG=C.UTF-8`, `LANGUAGE=en`
- `/usr/share/i18n/SUPPORTED` ไม่มีใน image; บล็อก `sed th_TH` ที่เป็น no-op ถูกลบแล้ว
- TMB: `intl.selected_languages = en-US`, `intl.accept_languages = en-US,en`, launcher `--lang=en-US`
- TMB locales เหลือ `en-US` และ `en-GB`
- พิมพ์ภาษาไทยได้ปกติ:
  - Kanit มี glyph ไทย
  - keyboard layout `th` ยังอยู่ใน `xkeyboard-config`
  - locale ไม่ได้บล็อก Unicode input
- ข้อจำกัด: ไทยใน terminal ของ TMT/TMSSH จะ fallback เป็น Kanit ที่ไม่ใช่ monospace ทำให้คอลัมน์อาจไม่ตรง

### 3.5 ภาษาที่แสดงผลได้

| ภาษา/กลุ่ม | ผล |
|---|---|
| ไทย | แสดงได้ด้วย Kanit |
| อังกฤษและยุโรปตะวันตก | แสดงได้ด้วย Kanit |
| เวียดนาม โปแลนด์ เช็ก ตุรกี | แสดงได้ด้วย Kanit |
| จีนตัวย่อ | แสดงได้ด้วย Noto Sans SC (fallback) |
| จีนตัวเต็ม | แสดงได้ด้วย Noto Sans TC (fallback) |
| ญี่ปุ่น (kana/kanji) | แสดงผ่าน glyph CJK ของ Noto Sans SC |
| เกาหลี | tofu (ไม่มี Hangul) |
| อาหรับ ฮีบรู อินเดีย ลาว เขมร พม่า | tofu |
| Emoji | tofu |

---

## 4) การตัดฟอนต์อื่นออก

- `gnome.sh` prune แพ็กเกจฟอนต์อื่นหลังติดตั้ง GNOME
- ครอบคลุม Noto, Cantarell, URW, Droid, Source Code Pro, default-fonts, DejaVu, Liberation
- `99-tmos-kanit.conf` ใช้ `<reset-dirs/>` เป็นด่านสุดท้าย
- ระบบที่ติดตั้งเหลือ Kanit และ JetBrains Mono
- RPM ฟอนต์ยังอยู่ใน USB payload เพราะ group `default-fonts-cjk-*` ต้องใช้ตอน install ก่อน prune

---

## 5) Dead code ที่ลบแล้ว

- `App/TMB/noto-font-inventory.txt`
- `runtime/config/gnome/usr/libexec/__pycache__/`
- `zz_tmos-noto.gschema.override` (แทนที่ด้วย Kanit)
- `99-tmos-noto.conf` (แทนที่ด้วย Kanit)
- `tmos-configure-noto-fonts` (แทนที่ด้วย Kanit)
- `App/TMT/web/fonts/NotoSansMono.ttf`
- `App/TMT/web/fonts/NotoSansThai-Regular.ttf`
- `App/TMSSH/web/fonts/NotoSansMono.ttf`
- `App/TMSSH/web/fonts/NotoSansThai-Regular.ttf`
- บล็อก `i18n/SUPPORTED` + `sed th_TH` ใน `gnome.sh`

รายละเอียดทั้งหมดอยู่ใน [TMOS-FONT-POLICY-SUMMARY.md](TMOS-FONT-POLICY-SUMMARY.md)

---

## 6) การตรวจสอบหลัง build

ตรวจจาก image จริงแล้ว:

- TMB archive ใหม่ขนาด 215,968,538 bytes
- มี Kanit 4 weight, JetBrains Mono 3 weight และ Noto Sans SC/TC Regular+Bold (fallback จีน)
- TML archive ใหม่ขนาด 279,768,319 bytes
- TML มี `LAUNCH_OVERLAY_MIN_VISIBLE_MS = 1000`
- sha256 `4877e7d2b7aadfc339926d7466dfe26d499f390b33975a9151e440a70ac9128f`
- image มี `99-tmos-kanit.conf`, `zz_tmos-kanit.gschema.override`, `tmos-configure-kanit-fonts`
- image มี `/usr/share/fonts/tmos/cjk/{NotoSansSC,NotoSansTC}-{Regular,Bold}.otf`
- image ไม่มี `99-tmos-noto.conf`, `zz_tmos-noto.gschema.override`, `tmos-configure-noto-fonts`
- GTK3 ใน image ใช้ `gtk-font-name=Kanit 11`
- TMT/TMSSH ใน image มี `TMOSMono-*.ttf` และไม่มี Noto
- `hide-gnome-system-rows.js` ใน image มี `language_row`
- `repo/install/gnome.sh` ใน image ใช้ `rpm -e --nodeps --allmatches` และมี post-prune check
- `gnome.sh` ใน image มี `glib-compile-schemas` และ `Skipping unavailable GNOME keybinding schema`
- live `grub.cfg` ไม่มี `plymouth.use-simpledrm` และมี `vt.global_cursor_default=0`
- `tt-install-target` ใน live root มี `GRUB_GFXMODE=auto`, `GRUB_TERMINAL_OUTPUT=gfxterm` และ installed cmdline ไม่มี `plymouth.use-simpledrm`
- `plymouthd.conf` ของ live root ไม่มี `UseSimpledrm`

Tests:
- ทั้งหมด 145 tests (เพิ่ม `test-installer-boot-font-prune.cjs` 4 tests)
- ผ่าน 144
- flake เดิม 1 รายการ (`test-cli-renderer.cjs` repeated Ctrl+C) ผ่านเมื่อรันเดี่ยว 5/5

---

## 7) ยังต้องทดสอบบนเครื่องจริง

- ติดตั้ง image แล้วตรวจว่า GNOME profile ผ่าน 100% และ `gnome-settings-daemon` ยังอยู่
- ตรวจ `fc-list` เหลือ Kanit, JetBrains Mono และ Noto Sans SC/TC
- ตรวจ boot ว่า Plymouth ไม่หายไปตอน `amdgpu`/`i915` โหลด และไม่มี cursor กระพริบ
- ตรวจ GNOME ว่าเป็นอังกฤษและใช้ Kanit
- ตรวจ TMB: title/tab เป็น Kanit, `https:443` ผ่าน, พอร์ตอื่นถูกบล็อก, DevTools ไม่มีทางเข้า
- ตรวจ TML ว่ากล่อง launch ค้างอย่างน้อย 1 วินาที
- ตรวจ TMT/TMSSH ว่า terminal ใช้ TMOS Mono และพิมพ์ไทยได้
- ตรวจหน้าเว็บจีนว่าตัวย่อ/ตัวเต็มแสดงได้ และเกาหลียังเป็น tofu
- ตรวจ Steam UI บน GPU จริง
- ตรวจ GNOME screenshot UI ว่า frosted, ไม่มีปุ่มอัดหน้าจอ, ไม่มีเงาดำ
- ตรวจว่า dialog upload หลายไฟล์อยู่กลางหน้าเว็บ ไม่ทับ toolbar

---

## 8) เอกสารที่เกี่ยวข้อง

| เอกสาร | เนื้อหา |
|---|---|
| [TMOS-SESSION-SUMMARY.md](TMOS-SESSION-SUMMARY.md) | ประวัติงานและ build ทุกรอบ |
| [TMOS-KANIT-ONLY-PLAN.md](TMOS-KANIT-ONLY-PLAN.md) | แผนและสถานะการเปลี่ยนฟอนต์ |
| [TMOS-FONT-POLICY-SUMMARY.md](TMOS-FONT-POLICY-SUMMARY.md) | สรุปนโยบายฟอนต์และ dead code |
| [TMOS-FONT-AUDIT.md](TMOS-FONT-AUDIT.md) | audit ฟอนต์เดิมและเหตุผล |
| [TMOS-TMB-DEVTOOLS-REMOVAL-PLAN.md](TMOS-TMB-DEVTOOLS-REMOVAL-PLAN.md) | แผนถอด DevTools |
| [TMOS-TMB-NETWORK-POLICY-PLAN.md](TMOS-TMB-NETWORK-POLICY-PLAN.md) | แผน network policy |
| [TMOS-STEAM-32BIT-GL-PLAN.md](TMOS-STEAM-32BIT-GL-PLAN.md) | แผน Steam GL bundle |
| [TMOS-GL-STEAM-NOTES.md](TMOS-GL-STEAM-NOTES.md) | บันทึก GL/Steam |
| [TMOS-OPENGL-REWORK-PLAN.md](TMOS-OPENGL-REWORK-PLAN.md) | แผน OpenGL rework |
