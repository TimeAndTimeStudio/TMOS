# M0.5 — TMG screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMG (Time Mini Game) — เริ่มโค้ด native แล้ว
(2026-12-14: project/command models + TME build execution; ยังไม่มี UI/TSL compiler)
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMG/`
(`public/index.html`, `public/style.css`, `public/app.js`, `public/editor.js`,
`public/explorer.js`, `public/preview.js`, `public/spotify*.js`, `server/router.js`,
`TSL/` (ภาษา), `TME/` (engine), `tool/{pixel,map,tileset}/`)

TMG คือ game IDE: เมนู File/Edit/Run/View/Tool/Help, แก้โค้ด TSL พร้อม syntax/
autocomplete/signature/diagnostics, explorer/preview, build/run/stop เกม,
output/console/profiler, pixel editor + tile map/tileset tools, Spotify

---

## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700, base 16px |
| พื้นหลัง | `--bg-primary #1e1e1e`, secondary `#252526`, tertiary `#333333` |
| hover/active | `--bg-hover #2a2d2e`, `--bg-active #37373d`, input `#3c3c3c` |
| เส้นขอบ | accent `#ff8c00` (เน้น), dark `#3c3c3c` |
| ตัวอักษร | `--text-primary #d4d4d4`, secondary `#969696`, muted `#6a6a6a` |
| สีเน้น | `--accent #ff8c00`, hover `#ffb03b`, dim `rgba(255,140,0,.15)` |
| สถานะ | error `#f44747`, warning `#cca700`, success `#6a9955` |
| 선택 | `rgba(38,79,120,.6)` |

---

## 2. Layout

`.app` (grid): menubar → main-content → bottom panel → status bar

### 2.1 Menubar
- File: Save, Build Settings, Close Project
- Edit: Undo, Redo, Find, Replace
- Run: Run, Stop, Restart, Build
- View: Toggle Sidebar (Ctrl+B), Toggle Bottom Panel (Ctrl+J), TSL/TME/API/Usage Docs
- Tool: Pixel Editor, Tile Map, Tile Set
- Help: About TMG
- dropdown เปิดบน hover/click, มี divider, kbd hint

### 2.2 Main content
**ซ้าย: Editor panel**
- แท็บไฟล์ (`#editor-tabs`), ปุ่มปิด/สลับ
- editor: line numbers, syntax overlay (`<pre>`), `<textarea>` โปร่งใส,
  highlight match, image preview (zoom −/100%/+ /Fit) สำหรับไฟล์รูป
- docs view (เปิดเอกสารในแท็บ), placeholder “Open a file to start editing”
- find widget (ลอย): Find/Replace, count/position, Next/Prev/Replace/Replace All/close
- autocomplete widget + signature widget (ลอย)

**ขวา: Right panel**
- tabs **Explorer | Preview**
- explorer: tree ไฟล์, ปุ่ม New File/New Folder, hot reload toggle,
  preview popout; empty “No project opened”
- preview: iframe (`preview-frame`) / placeholder

**resize handles**: แนวนอน (ซ้าย/ขวา) และแนวตั้ง (bottom panel)

### 2.3 Bottom panel
- tabs **Output | Console | Profiler** + Clear
- output log (ขั้นตอน build/run), console log, profiler tree

### 2.4 Status bar
- project path, cursor pos, canvas size, zoom, rotation (tool status)
- Spotify: play/pause, next, device, volume, connect status, favorite, music, logout
- clock

### 2.5 Start screen
- การ์ด TMG + **Open Project** / **New Project** (แสดงเมื่อไม่มีโปรเจกต์)

---

## 3. ฟีเจอร์

| กลุ่ม | รายละเอียด |
|---|---|
| Project | new/open/close, build settings, browse folder, recent/delete, auto-save state (`/api/state`) |
| Editor | tabs, syntax TSL, autocomplete/signature, diagnostics, find/replace, save, image preview |
| Build/Run | `/api/build`, `/api/process/run|stop`, `/api/game/start|stop|status`, output/console/profiler |
| TSL | parser/lexer/generator, diagnose/check/check-all, symbols |
| TME API | completion/signature/hover/items (`tme-api`), `tsl-api` |
| Tools | Pixel Editor, Tile Map, Tile Set (หน้าแยกใน `tool/`) |
| Preview | iframe preview, popout window, assets |
| Spotify | OAuth login (`spotify-login.html`), player controls, status bar |
| Files | list/read/write/create/folder/upload/rename/delete, raw |
| Perf | `/api/perf/snapshot|stream`, processes list/kill |

---

## 4. Backend / API surface

| กลุ่ม | Endpoints |
|---|---|
| state/version | `GET/POST /api/state`, `GET /api/version` |
| project | `GET /api/projects`, `POST /api/project/new|create|open|build-config|close`, `GET /api/project/build-config|current`, `POST /api/path-exists|browse` |
| files | `POST /api/files|file/read|file/save|files/read|files/write|files/create|files/folder|files/upload|files/rename|files/delete`, `GET /api/files/list|read|raw` |
| process/build | `POST /api/process/run|stop|build`, `GET /api/processes|process/:id`, `POST /api/process/:id/kill` |
| TSL/TME | `POST /api/tsl/diagnose|symbols|check|check-all`, `POST /api/tme-api/completion|signature|hover`, `GET /api/tme-api/items|tsl-api/items` |
| game/assets | `POST /api/game/start|stop`, `GET /api/game/status|assets` |
| perf | `GET /api/perf/snapshot|stream`, `POST /api/diagnostics` |

Backend เดิมพึ่ง: Node สำหรับ TSL/TME transpile, spawn เกม (WebGPU/WebGL),
Spotify Web API/OAuth, browser preview

---

## 5. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| menubar/tabs/editor | `td_scene` + widget; text editor ต้องมี caret/selection/scroll |
| syntax highlight | lexer TSL → spans (พอร์ตได้, pure) |
| autocomplete/signature | ต้องมี symbol index (พอร์ตจาก TSL) |
| explorer/preview | tree + iframe แทนด้วย texture/preview |
| bottom panel | log list + profiler tree |
| game run | ต้องมี runtime/engine (TME) — หนักมาก |
| tools (pixel/map/tileset) | วาด canvas + tool state (พอร์ตได้) |
| Spotify | HTTP/OAuth/TLS + audio playback |

ช่องว่างใหญ่: **TME engine runtime** (WebGPU/WebGL), **Spotify OAuth/audio**,
syntax editor, browser preview — TMG เป็น IDE ที่พึ่ง browser engine มาก

> แนะนำ: แยกพอร์ตเป็น (1) editor/TSL models (pure), (2) tools (canvas),
> (3) run/build (เรียก runtime เดิม) ก่อนตัดสินใจเรื่อง TME

---

## 6. Feature checklist

- [x] Menubar + dropdowns + shortcuts (Ctrl+B/J, find/replace)
- [x] Project new/open/close/build settings, start screen
- [x] Editor tabs, line numbers, syntax, image preview, find/replace
- [x] Explorer tree + file ops, preview iframe/popout
- [x] Build/run/stop, output/console/profiler, process management
- [x] TSL diagnostics/symbols, TME completion/signature/hover
- [x] Pixel editor / tile map / tile set tools
- [x] Spotify login + player status bar
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 10. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmg` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| project path safety / rename / project name | ✅ ported | `td_tmg_resolve_safe` / `_rename_name_valid` / `_project_name` |
| project-root detection | ✅ ported | `td_tmg_is_project_root` |
| TME path/build-output/build/run argv | ✅ ported | `td_tmg_tme_path` / `_build_output` / `_build_args` / `_run_args` |
| TSL command argv (build/check/run) | ✅ ported | `td_tmg_tsl_args` |
| tool whitelist | ✅ ported | `td_tmg_tool_valid` |
| TME CLI discovery + `<tme> build` execution (project cwd, bounded capture) | ✅ ported | `td_tmg_find_tme_cli` / `td_tmg_build_run` |
| TSL compiler + validator port | ⬜ | ต้องพอร์ต lexer/parser/generator |
| file-system I/O + explorer + editor | ⬜ | ต้องมี fs + widget |
| run execution + Spotify + HTTP/UI | ⬜ | ต้องมี process runner (game) + HTTP |
