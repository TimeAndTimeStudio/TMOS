# M0.5 — TMC screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMC (แอปแรกที่ย้าย) — **เริ่มโค้ด native แล้ว
(2026-12-13)** ในโมดูล `App/TD/modules/td-tmc` (catalog + DNF mirror models;
ยังไม่มี UI/HTTP/wallpaper)
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMC/`
(web: `web/*.html`, `web/css/*.css`, `web/js/*.js`; backend: `src/*.js`, `src/*.cjs`)

เป้าหมายของเอกสารนี้: แปลง UI/ฟีเจอร์จาก HTML/CSS/JS เป็นสเปกที่วาดด้วย
`libtd-widget` + `libtd-text` ได้ โดยหน้าตาเหมือนเดิม (มุมฉาก ไม่มีเงา ฟอนต์ Kanit)

---

## 1. Shared design tokens (ทุกหน้า)

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700 (TTF ใน `web/fonts/kanit/`), fallback system-ui |
| พื้นหลัง | `#101010` |
| การ์ด/พาเนล | `#171717` (พาเนลใหญ่), `#151515` (การ์ด/อินพุต), `#191919` (ปุ่ม/dropdown) |
| เส้นขอบ | `#303030` (การ์ด), `#292929` (บาร์), `#383838` (ปุ่ม/dropdown) |
| ตัวอักษร | `#eee` หลัก, `#aaa`/`#999`/`#888` รอง, `#777` เล็กสุด |
| สีเน้น | ส้ม `#ff7900`, hover/accent `#ff8a22`, โฟกัส `#ffa650` |
| สีอันตราย | `#ff8b8b` / `#ef8b81` / `#ff8b72`, ปุ่ม Close `#74443f`/`#2a1918`/`#f2b3aa` |
| สีสำเร็จ | `#7edaA0` (สะกดตามซอร์ส; ใช้ `#7edaa0`) |
| มุม/เงา | `border-radius: 0 !important`, ไม่มี `box-shadow` |
| topbar | สูง **76px**, fix, padding 0 42px, border-bottom 1px `#292929` |
| ปุ่มนำทาง | สูง 44px, padding 0 16px, ฟอนต์ 13px, ไอคอน SVG 17px สี `#ff8a22` |
| ช่องค้นหา | กว้าง `min(320px, 44vw)`, สูง ~44px |
| scrollbar | ซ่อนของระบบ; หน้า app list ใช้แถบ custom กว้าง 10px, thumb 6px `#555` (min 24px) |

Breakpoints เดิม (ใช้เป็น layout ย่อ): `max-width: 850px` และ `560px`
(grid ลดเป็น minmax(190px) แล้ว 160px; nav-button ซ่อน label) — native
เริ่มด้วย layout เดียว (≥850) ก่อนแล้วค่อยเพิ่ม

---

## 2. หน้า 1 — App Center (`index.html` + `app.js`)

### Layout
- `topbar` 76px: ช้าย = nav 3 ปุ่ม (Wallpapers / App servers / DNF mirror) แต่ละปุ่ม
  ไอคอน + label, ขวา = ช่องค้นหา placeholder “Search apps…”
- เนื้อหา: `inset: 76px 0 0`, padding `24px 54px 32px`, scroll แนวตั้ง
- grid: `repeat(auto-fill, minmax(220px, 1fr))`, gap 8px
- การ์ดแอป: min-height 168px, พื้น `#151515`, ขอบ `#303030`
  - พื้นที่กดเปิด: min-height 132px, padding 16px
  - ไอคอน 64×64 (ถ้ามีรูปใช้ `<img>`, ไม่มี = ตัวอักษรย่อ 2 ตัว 22px บนพื้น `#252525`)
  - ชื่อ 14px/600 ตัด 2 บรรทัด; คำอธิบาย 11px `#999` ตัด 2 บรรทัด (min-height 32px);
    หมวด 9px uppercase letter-spacing .08em
  - แถบท้าย (เฉพาะ managed app): สถานะ 11px + ปุ่ม Close (ซ่อนจนกว่ารัน)
  - สถานะสี: running `#9fc59f`, starting/stopping `#e8bc70`, unavailable `#ef8b81`
- Empty state: ไอคอนแว่นขยาย + “No apps found” + คำอธิบาย, padding 90px 0
- แถบ error ใต้ topbar (ถ้าเปิดแอปไม่สำเร็จ): ขอบ `#74443f`, พื้น `#211615`, ตัวอักษร `#f2b3aa`

### พฤติกรรม
- โหลด `/api/apps` → แสดงการ์ด; กรองด้วยคำค้น (name/comment/categories,
  case-insensitive, ตัด emoji ออกจากชื่อ), เรียงตามชื่อแบบ locale base
- คลิกการ์ด = `POST /api/launch {id}`; managed app มี single-instance + สถานะ
- สถานะ managed app (จาก `/api/services`, รีเฟรชทุก 1s เมื่อหน้าอยู่ในโฟกัส):
  `checking | unavailable | starting | running | server | stopping | stopped`
  - เปิดได้เมื่อ `stopped`/`server`; Close ได้เมื่อมี UI/launcher รัน
  - pending action มี timeout 20s; ปุ่ม “Retry status” เมื่อ unavailable
- ปุ่ม nav เปิดหน้าต่าง singleton (เดิม `window.open(url, name)`):
  `tmc-wallpapers`, `tmc-servers`, `tmc-dnf`
- คลิกขวาถูกปิด (ไม่ให้เมนู Chromium)

### API ที่ใช้
`GET /api/apps`, `GET /api/services`, `POST /api/launch`, `POST /api/services/close`
(ดู backend §6)

---

## 3. หน้า 2 — DNF Mirror (`dnf.html` + `dnf.js`)

### Layout
- topbar 76px: ช้าย `<h1>DNF mirror</h1>` 16px, ขวา ปุ่ม **Apply** (primary, disabled จน dirty)
- เนื้อหา: `inset: 76px 0 48px`, padding `28px 40px 44px`
  - heading: h1 25px “Software repository mirror”; คำอธิบาย 13px `#aaa` กว้างสุด 760px
    (อ้าง `/etc/yum.repos.d/fedora-direct.repo` และ privileged helper)
  - พาเนล: margin-top 22px, padding 18px 20px, พื้น `#171717`, ขอบ `#303030`
    - label “Mirror” 10px uppercase `#999`
    - dropdown trigger: กว้างสุด 620px, padding 13px 15px, ขอบ `#383838`, พื้น `#191919`,
      ลูกศรชี้ลง ( Chevron ) เปลี่ยนเมื่อเปิด
    - hint 12px `#888` ใต้ selector
- footer fix ล่าง: padding 12px 40px, border-top `#292929`
  - ซ้าย `status-line` (error `#ff8b8b`, ok `#7edaa0`), ขวา `applied-state` (“Last applied: …”)

### Dropdown
- เปิดเป็น overlay (fixed, z 1000), เลือกวางบน/ล่างอัตโนมัติ (ถ้าที่ด้านล่าง < 180px
  และด้านบนมากกว่า → ขึ้นบน), max-height ≤280px, กว้าง ≥260px และ clamp ในจอ
- ตัวเลือก: label + ป้าย “current” (chip ขอบ `#4a3300`, พื้น `#221a00`, สี `#ffca6b`)
- คีย์: ↑/↓/Home/End เลื่อนโฟกัส, Enter เลือก, Esc ปิด; คลิกนอกปิด

### พฤติกรรม
- โหลด `/api/dnf-mirror` → presets (id/label/selected), default, applied
- ถ้า repo ปัจจุบันไม่ตรง preset ใด → dirty=true เพื่อให้ Apply กลับไป default ได้
- เลือก preset → dirty, อัปเดต label + hint (“already active” หรือ “Switch all… ”)
- Apply → `POST /api/dnf-mirror {preset}` ผ่าน `pkexec /usr/libexec/tmos-set-dnf-mirror`
  (เขียนไฟล์ atomic) แล้ว reload state; สำเร็จโชว์ข้อความ ok, ล้มเหลวโชว์ error

### Presets (fallback embedded ในซอร์ส)
`official` (3 แหล่ง: dl.fedoraproject.org + huaweicloud + freedif),
`huawei` (mirrors.huaweicloud.com), `freedif` (mirror.freedif.org)
- โหลด config ตามลำดับ: `TMOS_MIRRORS_JSON` → `config/mirrors.json` →
  `/etc/tmos/mirrors.json` → embedded
- ไฟล์ repo: `[fedora]` + `[updates]`, baseurl ต่อ releasever/basearch, gpgcheck=1

---

## 4. หน้า 3 — App Servers (`servers.html` + `servers.js`)

### Layout
- topbar 76px: ช้าย `<h1>App servers</h1>` 16px, ขวา ปุ่ม **Refresh**
- เนื้อหา: `inset: 76px 0 0`, padding `24px 42px 40px`
  - intro 12px `#999`: “Live status for each app's local server and window. Stop closes both.”
  - status line 11px (error `#ff8b72`)
  - list: grid gap 8px
  - การ์ดบริการ: grid 4 คอลัมน์ `minmax(100px,1fr) minmax(140px,1.3fr) minmax(120px,1fr) auto`,
    gap 16px, padding 15px 18px, พื้น `#171717`, ขอบ `#303030`
    - ชื่อแอป 14px/600
    - บล็อก “Server” และ “App window”: label 10px uppercase `#888`,
      state 12px `#aaa` + จุด 7px `#555` (รัน = `#ff7900`), PID 10px `#777`
    - error 11px `#ff8b72` (เมื่อ unavailable)
    - ปุ่ม **Kill** (เดิม label “Kill”, aria “Kill … server and app window”)
- Empty/กรรมวิธี unavailable แสดงใน status line

### พฤติกรรม
- `/api/services` ทุก 2s (และเมื่อกลับมาโฟกัส); สร้าง/อัปเดตการ์ดตาม id
- state: Server `Running`/`Stopped`, window `Running`/`Closed`, หรือ `Unavailable`
- Kill → `POST /api/services/stop {appId}` (หยุด systemd unit ก่อน แล้วค่อย kill
  window/launcher; ป้องกัน PID reuse ด้วย uid + starttime + path)
- ปุ่ม Kill disabled เมื่อไม่มีอะไรรันหรือ unavailable

---

## 5. หน้า 4 — Wallpapers (`wallpaper.html` + `wallpaper.js`)

### Layout
- topbar 76px: กลาง = tabs **Desktop / Lock Screen / GDM** (ปุ่ม padding 9px 14px,
  selected ขอบ `#ff7900` ตัวอักษร `#ff8a22`), ขวา ปุ่ม **Add wallpaper** + input file (ซ่อน)
- เนื้อหา: `inset: 76px 0 0`, padding `28px 40px 100px`
  - heading: h1 25px “Wallpapers” + คำอธิบายตาม target (§5.1)
  - display list: grid gap 10px, margin-top 20px
    - การ์ดจอ: grid `minmax(120px,1fr) minmax(200px,2fr) 140px`, gap 14px, padding 14px,
      พื้น `#171717`, ขอบ `#303030`
      - ชื่อจอ 14px + geometry “W × H” 11px `#888`
      - dropdown เลือก wallpaper (รวม “Use system wallpaper”) — trigger padding 9px 14px
      - dropdown fit: Fill screen (`cover`) / Fit entire image (`contain`) / Stretch (`stretch`)
    - ถ้าไม่มีจอ: ข้อความ empty (`state.displayError` หรือ “GNOME has not reported… ”),
      ปุ่ม Apply disabled (desktop/lock)
  - library heading: h2 17px “Wallpaper library” + จำนวน 12px `#888`
  - grid รูป: `repeat(auto-fill, minmax(220px,1fr))`, gap 12px
    - การ์ด: padding 8px, พื้น `#171717`, ขอบ `#303030`, selected ขอบ `#ff7900`
    - preview aspect-ratio 16/9 object-fit cover พื้น `#080808`
      (image = `<img>`, video/animated = `<video muted loop autoplay playsinline>`)
    - ชื่อ 12px, รายละเอียด 10px `#999` (“Image” / “Video · muted · loops” /
      “Animated GIF · muted · loops”)
  - footer fix: ซ้าย status 12px `#aaa`, ขวา ปุ่ม Apply (ข้อความเปลี่ยนตาม target)
- Dropdown wallpaper/fit ใช้ overlay แบบเดียวกับ DNF: เปิดบน/ล่างอัตโนมัติ,
  ↑/↓/Home/End/Esc, sync ค่ากับ select เดิม

### 5.1 Target tabs
| target | คำอธิบาย | ปุ่ม Apply |
|---|---|---|
| desktop | “Desktop wallpaper. Each monitor can use a different image.” | Apply to Desktop |
| lock | “Lock screen (Super+L). With no selection here it uses the GDM wallpaper; changes apply at the next lock.” | Apply to Lock Screen |
| gdm | “GDM uses its own wallpapers, separately from Desktop and Lock Screen. Changes take effect at the next GDM start.” | Apply to GDM |
- “Apply” = ส่ง assignments ของจอที่เลือก; desktop ต้องรอ confirm จากระบบ ≤10s
  (`applied.revision` ตรง + ทุกจอ applied); lock/gdm เขียน config อย่างเดียว

### พฤติกรรม/ข้อมูล
- `GET /api/wallpapers` → items, config, displays, displayError, applied, gdm, lock
- `POST /api/wallpapers/import?name=…` (binary body) → เพิ่มเข้า library
  (จำกัด 1 GiB, ตรวจ SVG ไม่ให้ script/foreignObject/on*/javascript:, probe วิดีโอด้วย ffprobe,
  จำกัด 40MP, sha256 เป็น id)
- `POST /api/wallpapers/desktop|lock|gdm` → บันทึก assignment (normalize displayId/id/fit)
- `GET /api/wallpapers/file/<sha256>` → เสิร์ฟไฟล์ (รองรับ Range)
- คลิกการ์ดรูป = ตั้งให้จอที่โฟกัส (หรือจอแรก) + highlight selected

---

## 6. Backend / API surface (ต้องมีใน native)

| Endpoint | หน้าที่ |
|---|---|
| `GET /api/apps` | ค้น `.desktop` จาก XDG data dirs, parse Name/Comment/Icon/Exec/Categories, blacklist, iconUrl, managedAppId |
| `GET /api/services` | สถานะ server/UI/launcher/lock ต่อแอป (จาก `/proc`, lock files) |
| `POST /api/services/stop` | หยุด server (systemd --user) + window/launcher (validate PID) |
| `POST /api/services/close` | ปิดเฉพาะหน้าต่างแอป |
| `GET /api/icons/<id>` | เสิร์ฟไอคอนจาก icon theme (svg/png/…) |
| `POST /api/launch` | spawn ตาม Exec (argv parse + field codes), managed single-instance |
| `GET/POST /api/dnf-mirror` | preset + เขียน repo ผ่าน pkexec helper |
| `GET /api/wallpapers` | catalog/config/displays/applied/gdm/lock |
| `POST /api/wallpapers/import` | import ไฟล์ wallpaper |
| `GET /api/wallpapers/file/<id>` | เสิร์ฟ wallpaper (Range) |
| `POST /api/wallpapers/desktop|lock|gdm` | บันทึก/apply wallpaper |

ข้อกำหนด backend: ตรวจ Origin (`http://127.0.0.1:8650`), Content-Type JSON สำหรับ POST,
raio body limit, atomic write (temp + rename, mode 0600/0700), ไม่เชื่อ path จาก client

---

## 7. การ map ไปเป็น native C (libtd-widget / libtd-text)

| องค์ประกอบเว็บ | native |
|---|---|
| topbar/nav/ปุ่ม | `td_scene` node + ปุ่ม (rect + label + icon) ใน `libtd-widget` |
| ข้อความ Kanit | `libtd-text` (TTF raster) + cache ต่อ glyph |
| grid การ์ด | layout คำนวณเอง (auto-fill columns, gap) → node ต่อการ์ด |
| dropdown overlay | popup rect (มี `td_popup_rect`/`td_layout_*` แล้วจาก M7 slice 85) |
| scroll | state scroll offset + clip; แถบ custom วาดเอง |
| ไอคอน SVG | rasterize ตอน build/ครั้งแรก (ยังไม่มี SVG rasterizer ใน `libtd-text` — ต้องเพิ่มหรือใช้ PNG) |
| รูป/วิดีโอ wallpaper | ต้องมีตัว decode (image) / วิดีโอ — ยังไม่มีใน pure layer (hardware/render gate) |
| สถานะ/ข้อมูล | backend model ใน C (อ่าน `/proc`, `.desktop`, JSON config) |

ช่องว่างที่ต้องตัดสินใจ/เพิ่มภายหลัง (ไม่ทำในสเปกนี้):
1. **SVG rasterizer** สำหรับไอคอน (หรือแปลงเป็น PNG ตอน build)
2. **Image decode** (PNG/JPEG/WebP) สำหรับ wallpaper thumbnail — ต้องใช้ codec;
   ยังไม่มีการอนุมัติแพ็กเกจ
3. **หน้าต่างย่อย** (wallpaper/servers/dnf) — native จะเป็น view/tab ในหน้าต่างเดียว
   หรือหลายหน้าต่างผ่าน compositor; ต้องเลือก (เดิม singleton `window.open`)
4. **พอร์ต 8650** — native app ไม่ต้องมี HTTP server; แต่แผนกำหนด “คงพอร์ตเดิม”
   → ต้องตกลงว่าจะคง HTTP API ไว้ให้ client อื่น หรือเลิกใช้
5. **Video wallpaper** — ต้องมีตัวเล่นวิดีโอ (ปัจจุบัน ffprobe อย่างเดียว)

### 7.1 ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmc` (prog, dep `libtd-core`) — พอร์ตเฉพาะ logic ที่ pure
และทดสอบได้ก่อน (ยังไม่มี UI/HTTP):

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| `.desktop` catalog (filter/locale/escape/recursive id) | ✅ ported | `td_tmc_desktop_parse` / `td_tmc_desktop_id` |
| CLI host (`--desktop-catalog`, `--mirror`, `--mirror-plan`, `--classify`, `--launch-plan`, `--blacklist`, `--wayland`, `--wallpaper-*`, `--display-id`, `--path-within`) | ✅ | `modules/td-tmc/src/main.c` |
| DNF presets + classify + repo render | ✅ ported | `td_tmc_mirror_*` |
| Exec parse + launch plan + managed id (`app(s)/<id>/run-<id>.sh`) | ✅ ported | `td_tmc_exec_parse` / `td_tmc_launch_plan` / `td_tmc_managed_id` |
| blacklist JSON (array of strings) | ✅ ported | `td_tmc_blacklist_parse` / `_contains` |
| Wayland socket fallback (`wayland-<digits>`) | ✅ ported | `td_tmc_pick_wayland` |
| desktopEnvironment (runtime dir/session type/Wayland/bus address) | ✅ ported | `td_tmc_build_desktop_env` |
| process identity (app table/node/UI/launcher) + close-window plan | ✅ ported | `td_tmc_identify` / `td_tmc_close_window_plan` |
| detached spawn + `/api/services` + real stop | ✅ | `td_tmc_spawn_detached` / `td-tmc-http.c` |
| wallpaper config normalize (safeName/ext/id/displayId/fit/catalog lookup) | ✅ ported | `td_tmc_safe_name` / `td_tmc_wallpaper_normalize` / `td_tmc_path_within` |
| wallpaper: sha256 + catalog JSON + SVG scan + atomic save/revision ✅; import/probe | ⬜ ต้องมี ffprobe |
| services: identify/close-plan/`/proc` snapshot/locks | ✅ ported | `td_tmc_services_snapshot` / `td_tmc_stop_plan` / `td_tmc_lock_held` |
| actual stop (`SIGTERM`/`SIGKILL`, revalidate + scope guard) | ✅ | `/api/services/stop` |
| `systemctl --user stop` | ⬜ | ต้องมี systemd integration |
| spawn (blocking + detached) | ✅ ported | `td_tmc_spawn` / `_spawn_detached` |
| native JSON HTTP API (apps/launch/blacklist/mirrors/wallpapers) | ✅ | `td-tmc-http.c`, `--serve` |
| UI (4 หน้า) | ⬜ `libtd-widget` + image decode |
| HTTP 8650 / systemd service | ⬜ native loopback JSON มีแล้ว; ยังไม่ผูก 8650/หน่วยบริการ |

ยังไม่มีการยืนยันภาพ/ฮาร์ดแวร์จริงของ TMC native

### 7.2 คิวงาน native ถัดไป (ตามลำดับ)

| คิว | ส่วน | รายละเอียดจากซอร์สเดิม |
|---|---|---|
| 2 | Launch planning ✅ (2026-12-13) | `parseExec` (argv ตาม Desktop Entry: quote/backslash, `%%`→`%`, `%i`→`--icon <icon>`, drop `%f %F %u %U %d %D %n %N %c %k %v` ที่ขึ้นต้น token, แทน `%c`=name/`%k`=file), terminal wrap (`$TERMINAL` หรือ `x-terminal-emulator` + `-e`), cwd = `dirname(info.file)/Path`, managed id (`run-<id>.sh` ใต้ `app(s)/<id>/`), blacklist filter → `td_tmc_exec_parse`/`td_tmc_launch_plan`/`td_tmc_managed_id` |
| 3 | Desktop environment ✅ (2026-12-13) | `XDG_RUNTIME_DIR` fallback `/run/user/<uid>`, `wayland-N` pick, `XDG_SESSION_TYPE=wayland`, `DBUS_SESSION_BUS_ADDRESS=unix:path=<runtime>/bus` → `td_tmc_build_desktop_env` |
| 4 | Services / stop plan (เกือบครบ) | identify/close-plan/`/proc` snapshot/lock states/stop order ✅; signal execution + `systemctl --user stop` ⬜ |
| 5 | Wallpaper model (เกือบครบ) | safeName/ext/normalizeConfig ✅, sha256 ✅, catalog JSON ✅, SVG scan ✅, atomic save/revision ✅; ffprobe/probe ⬜ |
| 6 | Blacklist/config IO (บางส่วน) | blacklist JSON ✅, wallpaper catalog JSON ✅; config atomic temp+rename, mode 0600/0700 ⬜ |
| 7 | Icons | icon theme discovery + size/group ranking (preferred → hicolor → others, `scalable/symbolic` ก่อน, ใกล้ 64px) — ต้องมี PNG/SVG decode สำหรับแสดงผล |
| 8 | UI + HTTP | 4 หน้าใน `libtd-widget`; ตัดสินใจคง HTTP 8650 หรือไม่ (ข้อ 4) |

---

## 8. Feature checklist สำหรับตรวจ “เหมือนเดิม”

- [x] App Center: list/filter/search, icon/initial, category, managed status + close,
      launch error, custom scrollbar, nav 3 ปุ่ม
- [x] DNF: preset list, current marker, dirty/Apply, hint, applied state, error/ok
- [x] Servers: ต่อแอป 2 บล็อก (server/window), PID, running dot, Kill, refresh 2s
- [x] Wallpapers: 3 target tabs, per-display assignment + fit, library grid,
      import, apply + confirm, empty/error states
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)
