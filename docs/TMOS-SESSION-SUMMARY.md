# สรุปงาน: TMB network policy + DevTools removal + Steam 32-bit GL

อัปเดต: 2026-11-16
สถานะรวม: **image ใหม่ build สำเร็จ (2026-11-17 07:04)** — แก้ installer font prune + Plymouth handoff (sha256 `e5d9afd3…`)

---

## 1) TMB: นโยบายเครือข่ายใหม่ (มติผู้ใช้)

| หัวข้อ | มติ |
|---|---|
| ค่าเริ่มต้นอนุญาต | **`https` พอร์ต 443 เท่านั้น** |
| `wss` 443 | ❌ ต้องเพิ่มเอง (ไม่ auto-allow) |
| `http` / `ws` / `wss` ทุกพอร์ต | ❌ ต้องเพิ่มเอง (แม้พอร์ต 443) |
| `https` พอร์ตอื่น | ❌ ต้องเพิ่มเอง |
| ข้อยกเว้น loopback | ❌ **ไม่มี** (127.0.0.1 / localhost ก็ต้องเพิ่มเอง) |
| การจับคู่ | exact `scheme` + `host` + `port` (https ≠ http, wss ≠ ws) |
| Path / query | ❌ ไม่มี — เก็บเป็น origin |
| IPv6 | ❌ ไม่รองรับ (โดเมน + IPv4 เท่านั้น) |
| Seed allowlist | ❌ ไม่มี — เริ่มว่าง |
| ระบบแจ้งเตือน | คงปิดเหมือนเดิม (ไม่แตะ) |
| Host system | ❌ ห้ามแก้ `/opt/tmos/apps/tmb`, `~/.config/time-mini-browser/**` |

ลำดับการตัดสิน (single gate หลังปิด HTTPS-Only):
```
allow = (scheme == https && port == 443)
     || (scheme+host+port ตรง allowlist)
else  -> cancel ERR_UNSAFE_PORT ("TMB allows only HTTPS on port 443 ...")
```

หน้า Settings → Allowed URL (compact, แถวเดียว):
`[scheme ▾ https/http/wss/ws] [host หรือ IPv4] [port] [Add]` + status + list + Remove

---

## 2) ไฟล์/สถานะ

| ไฟล์ | สถานะ |
|---|---|
| `App/TMB/scripts/port_policy_tmb.sh` | ✅ เขียนใหม่แล้ว (default-deny, exact origin, handler validation, compact TS UI) — mtime 2026-11-16 16:23 |
| `App/TMB/assets/tmb/settings_pages.html` | ✅ compact form แล้ว (`#tmbPortScheme` select + `#tmbPortHost` + `#tmbPortNumber`) |
| `App/TMB/scripts/local_security_tmb.sh` | ✅ ปิด HTTPS-Only/HTTPS-First (`false`) + sed flip tree เดิมแล้ว |
| `App/TMB/scripts/remove_devtools_tmb.sh` + `tmb-remove-devtools.cjs` | ✅ สร้างแล้ว + เรียกจาก `finalize_minimal_tmb.sh` และ `build_tmb.sh` |
| `tests/test-tmb-network-policy.cjs` | ✅ เพิ่มแล้ว (7 tests) + อัปเดต `test-tmb-locked-settings-page.cjs` |

### DevTools removal (เป้าหมาย)
1. `chrome/browser/ui/accelerator_table.cc` → `kDevToolsAcceleratorMap` ให้ว่าง (F12, Ctrl+Shift+I/J/C, Ctrl+U)
2. `chrome/browser/ui/browser_command_controller.cc` → `IDC_DEV_TOOLS*` (บรรทัด ~1148-1165) เปลี่ยนเป็น no-op
3. `chrome/browser/renderer_context_menu/render_view_context_menu.cc` → ลบ `IDC_CONTENT_CONTEXT_INSPECTELEMENT` (~บรรทัด 1836)
4. คง `devtools_bundle = false` ใน `build_tmb.sh` (~บรรทัด 291) ไว้

---

## 3) Steam 32-bit GL (ทำเสร็จแล้ว — อยู่ใน image ล่าสุด)

| ไฟล์ | สถานะ |
|---|---|
| `build/build-steam32-gl.sh` (ใหม่) | ✅ แตก lib จาก RPM i686 → bundle 73.5 MB, prune driver เหลือ `radeonsi/iris/crocus`, ตัด llvmpipe/swrast/vmwgfx/virtio |
| `build/build-usb.sh` | ✅ เรียก bundle ก่อน createrepo + ลบ RPM ต้นทางออกจาก snapshot |
| `runtime/config/install/gnome.sh` | ✅ `/usr/lib/steam/bin_steam.sh` + `/opt/tmos/steam32-gl` + wrapper `/usr/bin/steam` (env 4 ตัว) |
| `tt-install-target` | ✅ คัดลอก/ตรวจ/ลบ bundle ใน target |
| `build/verify-usb.sh` | ✅ ตรวจ bundle + wrapper env (progress 65) |
| `config/packages/gnome-profile.txt` | ✅ เพิ่ม 18 roots i686 (build inputs) |
| `tests/test-steam32-gl.cjs` | ✅ 5 tests |

ผลทดสอบ: **113/113 pass** (มี flake `repeated Ctrl+C` แก้ด้วยการ kill orphan `/tmp/tmos-cli-renderer-*` แล้วรัน `--test-concurrency=1`)

ข้อจำกัดที่รับทราบ: `libgallium` เป็น megadriver ~59MB → prune ได้แค่ symlink; QEMU ไม่มี llvmpipe → ต้องทดสอบ Steam UI บน HW จริง (RX 6600 / N100 / i5 gen3)

---

## 4) ขั้นตอน (สถานะ)

1. ✅ แก้ `App/TMB/assets/tmb/settings_pages.html` → ฟอร์ม compact (scheme select + host + port)
2. ✅ แก้ `App/TMB/scripts/local_security_tmb.sh` → ปิด HTTPS-Only/HTTPS-First + sed flip ของเดิม
3. ✅ สร้าง `remove_devtools_tmb.sh` + wire เข้า `finalize_minimal_tmb.sh` และ `build_tmb.sh`
4. ✅ เพิ่ม/แก้ tests → 120 tests, 119 pass + 1 flake เดิม (`repeated Ctrl+C` ผ่านเมื่อรันเดี่ยว)
5. ✅ patch `~/chromium-tmb/src` แล้ว (throttle/handler/form/routes/prefs/devtools) + ตรวจ marker ครบ
6. ✅ build TMB: `build_tmb.sh --jobs 8` (194s, exit 0) → `package_tmb.sh` → `App/TMB/pack.sh browser`
   archive: `TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (235,681,329 B, 2026-11-16 16:35)
7. ✅ build image รอบ 26 สำเร็จ — `tmos-1.0.0-x86_64.img` 3.0 GiB (18:37)
   sha256 `2b8f953a260c36e892c5fac73e320740f129da74c3cce54ed5da9e5a574baac8`
8. ⏳ ทดสอบ runtime บน image ที่ติดตั้งใหม่:
   - `https://example.com` ✅ / `http://example.com` ❌ / `https://x:8443` ❌
   - เพิ่ม `http / 82.26.104.228 / 8085` → เปิดได้
   - `http://127.0.0.1:8085` ❌ จนกว่าเพิ่ม
   - redirect ไป origin ที่ไม่อนุญาต → บล็อก
   - F12 / Ctrl+Shift+I / right-click Inspect → ไม่มีอะไรเกิดขึ้น

คำสั่ง build ที่ใช้:
```
./build.sh --fedora 45 --mesa mesa-26.3.0 --ffmpeg n9.0.2 --libva 2.24.1 \
  --gmmlib 22.10.2 --mirror official --non-interactive
```

---

## 5) อธิบาย dev servers (Vite / Expo / Jupyter / local API)

Dev server คือโปรแกรมที่รันอยู่บนเครื่องเราเพื่อให้พัฒนาเว็บ/แอป แล้วเปิดดูผ่านเบราว์เซอร์
พอร์ตพวกนี้เป็นค่าเริ่มต้นของเครื่องมือ ไม่ใช่พอร์ตมาตรฐานของเว็บ

| บริการ | พอร์ตเริ่มต้น | ทำอะไร | protocol ที่ใช้ |
|---|---|---|---|
| **Vite** | 5173 | dev server + HMR ของ frontend (Vue/React/Svelte/vanilla); เสิร์ฟไฟล์แก้ไขสด ๆ ไม่ต้อง build | HTTP + **WebSocket** (HMR) |
| **Expo / Metro** | 8081 | bundler ของ React Native/Expo; เสิร์ฟ JS bundle ให้ emulator/มือถือ และ hot reload | HTTP + **WebSocket** (HMR/dev menu) |
| **Jupyter** | 8888 | notebook server (Python) เปิดหน้าเว็บแก้โค้ด/รัน cell; คุย kernel ผ่าน WebSocket | HTTP + **WebSocket** (`/api/kernels/*/channels`) |
| **local API** | 8000, 8080, 3000, 5000… | backend ที่รันบนเครื่อง (FastAPI/Flask/Express/Spring) ให้ frontend เรียก; พอร์ตแล้วแต่ framework | HTTP (ถ้ามี realtime = WebSocket) |

### ตัวอย่างคำสั่งที่ทำให้เกิดพอร์ต
```bash
npm run dev          # Vite  → http://localhost:5173
npx expo start       # Expo  → http://localhost:8081
jupyter notebook     # Jupyter → http://localhost:8888/?token=...
uvicorn app:app --port 8000   # FastAPI local API
```

### ผลของนโยบาย TMB ใหม่ (default-deny)
เดิมพอร์ต loopback ใช้ได้เพราะ Chromium ยกเว้น localhost จาก HTTPS-Only
ตอนนี้ **ไม่มีข้อยกเว้น loopback** → ต้องเพิ่มเองทุกตัวใน Settings → Allowed URL
(รูปแบบ: scheme + host/IPv4 + port, จับคู่แบบ exact)

| ต้องการเปิด | ต้องเพิ่ม |
|---|---|
| `http://localhost:5173` | `http` + `localhost` + `5173` |
| Vite HMR (`ws://localhost:5173`) | `ws` + `localhost` + `5173` (อีก entry) |
| `http://localhost:8081` (Expo) | `http` + `localhost` + `8081` |
| Expo HMR WebSocket | `ws` + `localhost` + `8081` |
| `http://127.0.0.1:8888` (Jupyter) | `http` + `127.0.0.1` + `8888` |
| Jupyter kernel channels | `ws` + `127.0.0.1` + `8888` |
| local API | `http` + `127.0.0.1` + พอร์ตจริง (เช่น `8000`) |

### ในเครื่อง TMOS ตอนนี้มีอะไรแล้วบ้าง
| เครื่องมือ | มีใน image ไหม | หมายเหตุ |
|---|---|---|
| `node` | ✅ | แพ็กเกจ `nodejs` อยู่ใน gnome profile |
| `npm` / `npx` | ❌ | Fedora แยกแพ็กเกจ `npm` และยังไม่อยู่ใน profile → `npm run dev` ใช้ไม่ได้จนติดตั้ง |
| `python3` | ✅ | มาจาก base/payload |
| **Vite** | ❌ | ต้อง `npm i -D vite` ก่อน |
| **Expo** | ❌ | ต้อง `npm i expo` + Android tooling |
| **Jupyter** | ❌ | ไม่มีแพ็กเกจ jupyter ใน payload |
| **local API** | ❌ | ยังไม่มีจนผู้ใช้ติดตั้ง (python3 พร้อมสำหรับ FastAPI/Flask) |

> แม้ติดตั้งแล้ว TMB ใหม่ยังบล็อกพอร์ตเหล่านี้จนกว่าจะเพิ่มใน Settings → Allowed URL
> (ไม่มีข้อยกเว้น loopback) และถ้าเป็น HMR/kernel ต้องเพิ่ม `ws` แยกอีก entry

### ข้อควรรู้
- `localhost` กับ `127.0.0.1` เป็นคนละ host ใน allowlist — ต้องเพิ่มตาม URL ที่พิมพ์จริง
- ถ้ารันด้วย `--host 0.0.0.0` แล้วเปิดผ่าน IP เครื่อง (เช่น `192.168.1.10:5173`) ให้เพิ่ม host เป็น IP นั้นแทน
- ถ้า dev server เปิด HTTPS เอง (เช่น `vite --https` พอร์ต 5173) ยังต้องเพิ่ม `https` + host + `5173` (ไม่ใช่ 443 จึงไม่ผ่านอัตโนมัติ)
- พอร์ต 443 แบบ `https` เท่านั้นที่ผ่านโดยไม่ต้องเพิ่ม

## 6) ข้อควรระวัง

- TMB source tree (`~/chromium-tmb/src`) เป็น git แต่ modified 4,109 ไฟล์ — **ห้าม `git checkout`** ไฟล์ที่ patch แล้ว นอกจากจะรัน `setup_tmb.sh` ใหม่ทั้งชุด
- อย่าแตะ `/opt/tmos/apps/tmb` (v1.0.0, 2026-10-21) และโปรไฟล์ TMB ของ host
- allowlist 13 รายการในโปรไฟล์ host เป็นของเดิม ห้ามแก้ (ใช้ทดสอบเฉพาะ image ใหม่)

---

## 7) ประวัติ build รอบ 26 (2026-11-16)

| รอบ | ผล | สาเหตุ |
|---|---|---|
| 1 (16:36) | ❌ 4/20 | guest SSH teardown exit 255 (`systemd-run` unit LoadState=not-found) — race ที่มีอยู่ก่อน |
| 2 (16:39) | ❌ 18/20 | `verify-usb` ต้องการ `steam32-gl/lib/libX11-xcb.so.1` ซึ่งไม่อยู่ใน bundle (มีใน Steam runtime) → แก้เป็น `libstdc++.so.6` แล้ว |
| 3 | ⛔ หยุดตามสั่ง | ผู้ใช้สั่งหยุดเพื่อแก้ GNOME screenshot UI ก่อน |
| 4 (17:22) | ❌ 18/20 | `verify-usb: progress accounting mismatch for packages (64/65)` — ตั้ง total เกินไป 1 (เพิ่ม advance จริง 1 แต่แก้ total +2) → แก้เป็น 64 |
| 5 (17:53) | ❌ 4/20 | guest SSH 255 หลัง `dnf install nodejs` (ติดตั้งสำเร็จ แต่ connection ขาดตอน teardown) — ซ้ำกับรอบ 1 |
| 6 (18:01) | ❌ 4/20 | `guest_ssh` bug: `$?` หลัง `if` ที่ไม่มี else คืน 0 → เช็ค node ผ่านทั้งที่ไม่มี node → guest build ตาย `node: command not found` |
| 7 | ✅ **สำเร็จ** | ผ่าน 20/20 (2035s) — image 3.0 GiB, checksum OK |
| 8 (19:32) | ✅ **สำเร็จ** | ผ่าน 20/20 (2370s) — image 2.9 GiB (3,025,141,760 bytes), sha256 `3c568c020a504f2a62454db374b2432ab2d48ac4a23a971b1747a84d51e75064` |
| 9 (22:38) | ✅ **สำเร็จ** | ผ่าน 20/20 (1880s) — tab-modal กลางหน้าเว็บ, sha256 `3d1f8603906753a0459b6834b1b01efbc3483324f99c9dcf2d1c14dca1b6b10c` |
| 10 (2026-11-17 06:33) | ✅ **สำเร็จ** | ผ่าน 20/20 (1865s) — installer font prune + Plymouth handoff, sha256 `e5d9afd352ca3994f80548120b20cb202091afd54e26a21ea5fac0d4e508be33` |

บทเรียน: การแทนที่สตริงใน verify-usb ครั้งก่อนล้มเหลวเงียบ ๆ (ไม่มี assert) — ตรวจด้วย `grep` ทุกครั้งหลังแก้

---

## 8) GNOME screenshot UI + shell theme (2026-11-16)

### ปัญหา
ธีม shell ของ TMOS (`Extension/topbar-appgrid@local/stylesheet.css`) ทำให้พื้นหลังทุกอย่างโปร่งใส
รวมถึง `.screenshot-ui-panel` และปุ่ม `.button` → หน้าจอแคปหน้าจอของ GNOME มีปุ่มโหมดแคป/
เปิด-ปิด cursor/ปุ่ม Capture แทบมองไม่เห็น และตัวอักษรมีเงาดำ (`text-shadow: 0 0 4px #000000`)

### แก้แล้ว
| ไฟล์ | การเปลี่ยนแปลง |
|---|---|
| `Extension/topbar-appgrid@local/stylesheet.css` | • เอา `.screenshot-ui-panel` ออกจากกลุ่มโปร่งใส<br>• เพิ่ม frosted fill (gradient โปร่งแสง + border + shadow) ให้ panel/ปุ่มโหมด/pointer toggle/capture/close<br>• ลบ `text-shadow` ดำทั้งไฟล์ (11 จุด → none) |
| `Extension/topbar-appgrid@local/extension.js` | • `_disableScreencastButton()` override `_syncCastButton` + ซ่อน `_castButton`<br>• `_restoreScreencastButton()` คืนค่าเมื่อ disable |
| `build/verify-usb.sh` | ตรวจว่า extension ซ่อนปุ่มอัดหน้าจอ + stylesheet มี frosted fill + ไม่มี text-shadow ดำ |
| `tests/test-tmos-shell-theme.cjs` | 6 tests ครอบคลุมทั้งหมด |

### หมายเหตุ
- GNOME St CSS ไม่มี `backdrop-filter` → ใช้ gradient โปร่งแสง + border/shadow แทนการเบลอจริง
- ปุ่ม Print ยังเปิด screenshot UI ตามเดิม (dconf ของ `gnome.sh`)
- ต้อง build image ใหม่ (หรือ copy extension + re-login) เพื่อเห็นผลบนเครื่องจริง
- ระหว่างนี้สั่ง kill screencast ที่หลงเปิดไว้แล้ว (`/usr/bin/gjs -m ... org.gnome.Shell.Screencast`)

### สถานะ build
- build image รอบ 7 สำเร็จ 2026-11-16 18:37 (รวมธีม GNOME ที่แก้แล้ว)

---

## 9) TML launch overlay (2026-11-16)

- `App/TML/web/js/app.js` → `launchWithProgress()` เก็บ `shownAt` และรอให้ครบ
  `LAUNCH_OVERLAY_MIN_VISIBLE_MS = 1000` ก่อนซ่อน overlay
  → กล่อง "Launching …" ค้างอย่างน้อย 1 วินาทีทุกครั้งที่แสดง (กัน flash เฟรมเดียว)
- เพิ่ม `tests/test-tml-launch-overlay.cjs` (1 test)
- **ยังไม่เข้า image ที่ build ล่าสุด** — ต้อง pack TML ใหม่ + build image (หรืออัปเดตแอป)

---

## 10) นโยบายฟอนต์: Kanit + TMOS Mono (2026-11-16)

> สรุปรวมและรายการ dead code ที่ลบแล้ว: `TMOS-FONT-POLICY-SUMMARY.md`

### เป้าหมาย
- GNOME / GDM / ระบบ = อังกฤษเท่านั้น (`LANG=C.UTF-8` + `LANGUAGE=en`, แบบ B)
  หมายเหตุ: `/usr/share/i18n/SUPPORTED` ไม่มีใน image; บล็อก `sed th_TH` ที่เป็น no-op ถูกลบแล้ว
- UI/ข้อความทั้งระบบ = **Kanit** (Regular/Medium/SemiBold/Bold)
- fixed-width/terminal/code = **TMOS Mono** (JetBrains Mono 400/500/700)
- ฟอนต์อื่นทั้งหมดถูกตัดออกจากระบบที่ติดตั้ง
- เว็บภาษาจีน/ญี่ปุ่น/เกาหลี/อาหรับ/อินเดีย = tofu (ยอมรับ)

### ไฟล์หลัก
| ไฟล์ | สถานะ |
|---|---|
| `App/TMV/public/fonts/kanit/Kanit-{Medium,SemiBold,Bold}.ttf` | ✅ vendored + OFL |
| `App/TMV/public/fonts/mono/JetBrainsMono-{Regular,Medium,Bold}.ttf` | ✅ vendored + OFL |
| `runtime/config/gnome/usr/share/fonts/tmos/{kanit,mono}/` | ✅ |
| `zz_tmos-kanit.gschema.override` | ✅ Kanit 11 / Kanit Bold 11 / JetBrains Mono 11 |
| `99-tmos-kanit.conf` | ✅ `<reset-dirs/>` เหลือ kanit + mono |
| `tmos-configure-kanit-fonts` | ✅ ตรวจ fc-match + family |
| `gnome.sh` | ✅ prune ฟอนต์ + `tmos-configure-kanit-fonts` |
| `gnome-profile.txt` | ✅ ไม่มี Noto |
| `tt-install-target` | ✅ `LANG=C.UTF-8` + `LANGUAGE=en` |
| TMB prefs/CSS/launcher/locales | ✅ en-US, fixed = JetBrains Mono |
| TMT/TMSSH | ✅ TMOS Mono + Kanit (ไม่มี Noto) |
| TMC/TMF/TML/TMS/TMV/TMG | ✅ Kanit 4 weight, TMG ไม่มี Consolas |
| `tests/test-tmos-font-policy.cjs` | ✅ 12 tests (รวมใน 139) |

### ตรวจแล้ว
- `~/chromium-tmb/src` patch แล้ว: prefs / webui font / flags CSS / new_tab / DevTools
- tests ทั้งหมด **139 tests: ผ่าน 138 + flake เดิม 1** (`test-cli-renderer` repeated Ctrl+C ผ่านเมื่อรันเดี่ยว 5/5)
- build แล้วในรอบ 22:38–23:09; image ล่าสุดมี tab-modal กลางหน้าเว็บ
- ลบ RPM ฟอนต์ออกจาก USB payload ยังไม่ทำ (group `default-fonts-cjk-*`
  ต้องใช้ RPM ตอน install ก่อน prune) — รอ build + ติดตั้งจริง

---

## 11) 2026-11-17: แก้ installer failure + Plymouth handoff

### อาการ
- ติดตั้งจาก image 23:09 แล้ว GNOME profile FAIL ที่ 52%
- ข้อความ: `Could not enumerate GNOME keybindings in schema:
  org.gnome.settings-daemon.plugins.media-keys`
- boot มีจอดำช่วง firmware logo → Plymouth

### Root cause (installer)
- `fontconfig` มี `Requires: font(:lang=en)`
- มีเพียง `default-fonts-core-sans` ที่ให้ capability นี้
- `gnome.sh` เดิม prune ฟอนต์ด้วย `dnf remove`
- dnf จึงลบ `fontconfig` + GTK + GNOME Shell + GDM + `gnome-settings-daemon`
- ขั้น keybindings หา schema `media-keys` ไม่เจอและ `exit 1`

### แก้
| ไฟล์ | สิ่งที่แก้ |
|---|---|
| `runtime/config/install/gnome.sh` | prune ด้วย `rpm -e --nodeps --allmatches` |
| `runtime/config/install/gnome.sh` | ตรวจ `fontconfig`, `gdm`, `gnome-shell`, `gnome-settings-daemon` หลัง prune |
| `runtime/config/install/gnome.sh` | `glib-compile-schemas` ก่อน enumerate; ข้าม schema ที่ไม่มีแทน `exit 1` |
| `runtime/config/initrd-overlay/usr/libexec/tt-install-target` | เอา `plymouth.use-simpledrm` และ `UseSimpledrm=1` ออก; เพิ่ม `GRUB_GFXMODE=auto`, `GRUB_TERMINAL_OUTPUT=gfxterm`, `vt.global_cursor_default=0` |
| `build/build-usb.sh` | เอา `plymouth.use-simpledrm` ออก และเพิ่ม `vt.global_cursor_default=0` ใน live cmdline |
| `plymouthd.conf` (initrd/live-root/defaults) | เอา `UseSimpledrm=1` ออกทั้งสามไฟล์ |
| `tests/test-gnome-keybindings.cjs` | stub `glib-compile-schemas` |
| `tests/test-installer-boot-font-prune.cjs` | เพิ่ม regression test 3 ข้อ |

### สถานะ
- tests: 145 tests, ผ่าน 144, flake เดิม 1 (`repeated Ctrl+C` ผ่านเดี่ยว 5/5)
- build image ใหม่แล้ว 20/20 (1865s) — sha256 `e5d9afd352ca3994f80548120b20cb202091afd54e26a21ea5fac0d4e508be33`
- ตรวจใน image แล้ว: `gnome.sh` ใช้ `rpm -e --nodeps`, live cmdline ไม่มี `plymouth.use-simpledrm`, มี `vt.global_cursor_default=0`

---

## 12) 2026-11-17: TML launch box แสดงทุกครั้ง

### อาการ
- กด Start ครั้งแรก กล่อง Launching ขึ้นกลางจอ
- กดครั้งต่อไปไม่ขึ้น เพราะ launch ที่ cache อุ่นเสร็จก่อน timer 250 ms

### สาเหตุ
`launchWithProgress()` เดิมซ่อนการแสดง overlay ไว้ใน `setTimeout(..., 250)`
และ `finally` ทำ `clearTimeout(showTimer)` เมื่อ launch จบเร็ว จึงไม่เคยตั้ง
`shownAt` และไม่มีการบังคับ 1 วินาที

### แก้
- แสดง overlay ทันทีที่กด Start ทุกครั้ง
- ตั้ง `shownAt` ทันที
- คง minimum visible 1000 ms
- `tests/test-tml-launch-overlay.cjs` ตรวจว่าไม่มี delayed reveal
- refresh `output/apps/TML/tml-1.0.0.tar.gz` แล้ว (279,769,053 bytes)

### สถานะ
- tests 146 รายการ ผ่าน 145, flake เดิม 1
- image `e5d9afd3…` ยังไม่มี patch นี้; ต้อง build image ใหม่
