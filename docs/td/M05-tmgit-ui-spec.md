# M0.5 — TMGit screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMGit — **โค้ด native ครบส่วน UI แล้ว (2026-12-14)**
ในโมดูล `App/TD/modules/td-tmgit`: name/path validation, upload limits, git argv,
repo operations, JSON HTTP API, multipart/releases/archive downloads และ
**embedded HTML UI** (`src/td-tmgit-ui.c`) ที่เสิร์ฟ `GET /`, `/index.html`,
`/assets/app.css`, `/assets/app.js` แบบ exact-path (ไม่มี filesystem lookup)
พร้อม CSP/`X-Frame-Options: DENY`/`nosniff`/`no-store`, 404 traversal, 405 non-GET,
403 Host ไม่ผ่าน — ยังไม่มี release/upload progress events และ service unit
จริง (ยังไม่ใช่ฮาร์ดแวร์จริง; หลักฐานเป็น fixture/QEMU)
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `Server App/TMGit/`
(`public/index.html`, `public/css/app.css`, `public/js/main.js`,
`public/js/pages/{repos,repo,upload,history,files,releases,settings}.js`,
`server/{routes,git,repos,files,releases,upload,multipart}.js`,
`SPEC.md`, `PHASES.md`, `RELEASES_PLAN.md`)

TMGit คือ Git server หน้าเว็บ: สร้าง repo, อัปโหลดไฟล์ (drag/drop หรือเลือก),
commit, ดู history + restore, จัดการไฟล์/โฟลเดอร์, releases + assets, เปลี่ยน
storage directory — ใช้ git CLI เป็น backend

---
## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| สไตล์ | dark only, ดำ + ส้ม, เหลี่ยม (ตาม SPEC §3.3/§3.4) |
| ฟอนต์ | **Space Grotesk** (UI), **JetBrains Mono** (hash/path/log) |
| พื้นหลัง | `--bg #0A0A0A`, surface `#111`, `--surface-2 #181818` |
| เส้นขอบ | `--line #232323` |
| ตัวอักษร | `--text #F2F2F2`, muted `#808080` |
| สีเน้น | `--accent #FF4D00` |
| อันตราย | `--danger #E53E3E` |
| ขนาด | `--fs-1 11px` … `--fs-5 clamp(28px,6vw,44px)` |
| มุม/scrollbar | 0; scrollbar 8px, thumb `#3A3A3A` → accent บน hover |

---
## 2. Layout

### 2.1 Shell
- header: โลโก้ + “TMGit” (ลิงก์ `#repos`) + nav ขวา **Settings**
- main `.wrap#view` (focus ได้), toast มุมจอ
- `<dialog id="confirm">` (title/body/Cancel/Confirm)

### 2.2 Repositories (`#repos`)
- eyebrow “Repositories”, h1 “Repositories”, hint
  “Create and manage local Git repositories.”
- section **Create repository**: field Name + **Create** + error line
- section **Available repositories**: list การ์ด repo (ชื่อ, commit count,
  ขนาด, วันที่), คลิกเข้า `#repo/<name>/upload`; ปุ่มลบ
- empty: “No repositories yet”

### 2.3 Repository (`#repo/<name>/<tab>`)
- head: eyebrow “Repositories”, h1 ชื่อ repo, badge commit count
- tabs: **Upload | History | Files | Releases**
- **Upload**: dropzone (ลาก/เลือกไฟล์/โฟลเดอร์, preview list + ขนาด),
  commit message (optional), **Upload & commit**, progress (per-file + total),
  error; ถ้าไม่ commit จะเป็น draft upload
- **History**: commit list (subject, short hash, author, date, badges
  Current/Revert/Initial), **Load more**, ปุ่ม restore ต่อ commit → confirm →
  `POST /revert` (สร้าง commit ใหม่ทับ, history เดิมคงอยู่)
- **Files**: GitHub-style folder browse (breadcrumb), list folder/file
  (จำนวนไฟล์ + ขนาด), search bar, rename/delete folder, เปิดไฟล์,
  สร้างโฟลเดอร์; ทุก mutation สร้าง commit
- **Releases**: list release (tag, title, body, assets + ขนาด/ดาวน์โหลด),
  **New release** (tag/title/description), edit, delete, restore ไปที่ tag,
  upload/delete asset, archive ดาวน์โหลด

### 2.4 Settings (`#settings`)
- eyebrow + h1 “Settings”
- **Storage location**: input path + Save (ย้าย data dir, ตรวจ path)
- **Delete repositories**: รายการ repo + ปุ่มลบ (confirm)

### 2.5 404
- eyebrow “404”, h1 “Page not found”, back to repositories

---
## 3. พฤติกรรม

| การทำงาน | รายละเอียด |
|---|---|
| create repo | ชื่อตาม `repoNamePattern`, สร้าง bare/normal repo + initial state |
| upload | multipart/JSON, จำกัด `maxFileBytes`/`maxTotalBytes`/`maxFiles`; commit message ≤ `maxMessageLength` |
| commit | เขียนไฟล์ลง worktree → `git add/commit`; ถ้าไม่เปลี่ยนไฟล์ไม่ commit |
| history | `git log` แบบ paging (limit 1–200, skip), นับ commit ทั้งหมด |
| revert | `git revert`/checkout ไฟล์จาก commit แล้ว commit ใหม่ |
| files | list/find/delete/rename/create folder (recursive), สร้าง commit |
| releases | git tag + metadata (title/body) + assets (≤ `maxReleaseAssetBytes`), archive zip |
| settings | เปลี่ยน dataDir (ย้าย repos/tmp), คง repo เดิม |
| errors | error code → ข้อความ (INVALID_REQUEST, REPO_NOT_FOUND, REPO_NO_COMMITS, …) |

---
## 4. Backend / API surface

| กลุ่ม | Endpoints |
|---|---|
| config/settings | `GET /api/config`, `GET/PUT /api/settings` |
| repos | `GET/POST /api/repos`, `GET/DELETE /api/repos/:name` |
| uploads | `POST /api/repos/:name/uploads` |
| history | `GET /api/repos/:name/commits?limit&skip`, `POST /api/repos/:name/revert` |
| files | `GET /api/repos/:name/files|file`, `DELETE …/file`, `POST …/rename|folder|rename-folder`, `DELETE …/folder` |
| releases | `GET/POST /api/repos/:name/releases`, `GET/POST/DELETE /api/repos/:name/releases/:tag`, `POST/DELETE …/assets[/:filename]`, `GET …/archive` |

Backend เดิมพึ่ง: `git` CLI (version/log/count/rev-parse/revert/stream blob),
filesystem, multipart parser, zip archive, และ Node

---
## 5. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| header/pages/tabs/list | `td_scene` + widget |
| dropzone/upload | file picker + multipart/JSON อ่านเอง |
| progress | state + progress bar |
| history/files/releases | list + confirm dialog (มี popup) |
| git operations | เรียก `git` process (เหมือนเดิม) — ไม่ต้อง implement git เอง |
| archive | zip (libarchive หรือ helper) |
| settings | ย้าย data dir + ตรวจ path |

ช่องว่าง: multipart parser, zip, และ HTTP server (ถ้าไม่คง Node) — แต่ส่วน UI
และ Git integration พอร์ตตรงได้; **ไม่ควรเขียน git protocol เอง**

> TMGit เป็นแอปที่เล็กที่สุดในกลุ่ม server app (~8.5k บรรทัด) และ logic ส่วนใหญ่
> เป็นการเรียก `git` — เหมาะเป็นตัวแรกที่ย้าย backend → C

---
## 6. Feature checklist

- [x] Repositories: create/list/delete, เข้า repo
- [x] Upload: dropzone/ไฟล์/โฟลเดอร์ + commit message + progress
- [x] History: paging, badges, restore/revert
- [x] Files: folder browse, search, rename/delete, create folder
- [x] Releases: create/edit/delete, tag, assets upload/delete/download/archive, restore
- [x] Settings: storage location, delete repositories
- [x] 404 + confirm dialog + toast
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (native UI พร้อมแล้ว ยังไม่ได้จับภาพคู่กัน)

---

## 11. ความคืบหน้า native (2026-12-14)

โมดูล `App/TD/modules/td-tmgit` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| repo name/path validation (§9.1) | ✅ ported | `td_tmgit_validate_name` / `td_tmgit_resolve_repo` |
| upload/tracked path safety | ✅ ported | `td_tmgit_validate_path` |
| config defaults (port/limits/timeout/identity) | ✅ ported | `td_tmgit_config_defaults` |
| upload size/count/message limits | ✅ ported | `td_tmgit_check_upload` / `td_tmgit_upload_message` |
| git argv (init/status/add/commit/log/rev-parse/tags/archive) | ✅ ported | `td_tmgit_args_*` |
| repo operations (init/add/commit/HEAD files) | ✅ ported | `td_tmgit_run_git` / `_init_repo` / `_add_all` / `_commit` / `_head_files` / `_create_repo` |
| JSON HTTP API (repos/summary/history/files/upload) | ✅ ported | `td-tmgit-http.c`, `--serve` |
| multipart upload + releases (tags/meta/assets) | ✅ | `td-tmgit-http.c` |
| source archive downloads (tar.gz/zip, prefix, attachment) | ✅ | `/releases/<tag>/archive` |
| HTML UI (embedded SPA: shell/repos/repo/files/history/releases/settings) | ✅ ported | `td-tmgit-ui.c`, `td-tmgit-http.c` (`GET /`, `/index.html`, `/assets/app.css`, `/assets/app.js` + CSP/XFO/nosniff/no-store) |
