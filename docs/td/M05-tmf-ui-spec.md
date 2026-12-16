# M0.5 — TMF screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMF (Time Mini File) — ยังไม่เริ่มโค้ด native
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TMF/`
(`web/index.html`, `web/css/*`, `web/js/app.js`, `web/disks.html`,
`web/viewer.html`, `web/guide.html`, `src/*`)

TMF คือ file manager: browse/preview, copy/move/rename/delete, archive/extract,
disk manager, text viewer/editor, file chooser ให้แอปอื่น

---

## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700, base 14px/1.5 — **UI ใช้ตัวหนา (`font-weight:700`) ทั้งหมด** |
| พื้นหลัง | `--bg #0e0e11`, sidebar `--bg-1 #141417`, surface `--bg-2 #1a1a1e`, `--bg-3 #222226` |
| เส้นขอบ | `--border #2c2c32`, soft `#222226` |
| ตัวอักษร | `--text #f1f1f4`, `--muted #9c9ca6` |
| สีเน้น | `--accent #ff8a1e`, dim `#e26e00`, light `#ffc061` |
| อันตราย/เตือน | `--danger #ff7a6e`, `--warn #ffd166` |
| radius/เงา | radius 0; เงาเฉพาะ modal (`0 10px 30px #0009`) |
| mono | ui-monospace (ตัวเลข/PID/hex) |

---

## 2. Layout หลัก (`index.html`)

`.app` → `.shell` = **sidebar | main**

### 2.1 Sidebar (trái)
- label “PLACES”
- quick links: Home, Documents, Music, Pictures, Videos, Downloads, Root `/`
  (ไอคอน SVG 16px, item ที่ active = พื้น `--bg-3` + สี accent)
- **Preview** panel ด้านล่าง: หัว “Preview” + ปุ่มปิด, body แสดง
  รูป/ข้อความ/เสียง/วิดีโอ/ข้อมูลไฟล์; empty = “No preview”

### 2.2 Main / browser
- **pathbar**: ปุ่ม Up, breadcrumb (คลิกแต่ละส่วนได้), ช่อง path (แก้ไขได้),
  ปุ่มค้นหา (Ctrl+F), ปุ่มสลับ list/grid, ปุ่ม Disk Manager
- **chooser filter row** (ซ่อน): ข้อความ filter + ช่อง “File name” (chooser save)
- **file table** (list): คอลัมน์ Name, Size, Owner, Created, Modified
  - row: ไอคอนตามชนิดไฟล์, ชื่อ, lock icon ถ้าไม่มีสิทธิ์, ไฮไลต์ selected,
    drag-select, click/ctrl/shift
  - **grid view**: การ์ด thumbnail (img/วิดีโอ/ไอคอน), ชื่อ, badge lock/runnable
  - loading / empty (“Empty folder”) / error box
- **horizontal scrollbar** (custom) ใต้ตารางเมื่อเนื้อหากว้างเกิน
- **toolbar ล่าง**: Open (primary), Copy Path, Terminal, Guide, spacer,
  sort select (8 แบบ), selection summary, Undo, Redo, Cancel, Delete (danger)

### 2.3 Overlays
- **context menu** (right-click): New Folder, New File, Show path, Copy path,
  Copy, Move, Paste here, Check size, Compress to ZIP/.tar.gz…, Extract Here,
  Run, Rename, Delete (แสดงตามบริบท)
- **modals**: create (folder/file), archive (ชื่อ+format), guide (iframe),
  rename, delete confirm, conflict (Keep Both / Overwrite / Cancel)
- **extract overlay**: title, progress bar + %, details (aria-live)

---

## 3. หน้าอื่น

### 3.1 Disk Manager (`disks.html` + `web/js/disks.js`)
- header “Disk Manager” + Refresh
- layout 2 คอลัมน์: **Devices** list | **รายละเอียดดิสก์**
  - disk title/subtitle, ปุ่ม **Reset to Defaults** (danger)
  - partition table: Partition, Size, Filesystem, Label, Mount Point, Auto Mount
  - horizontal scrollbar, empty “Select a disk…”
- ใช้ `src/disks.js`, `src/disk-policy.js`, `src/disk-worker.js`,
  `src/disk-actions/fstab-helper.cjs` (เขียน fstab ผ่าน helper)

### 3.2 Viewer (`viewer.html` + `web/js/viewer.js`)
- top bar: ชื่อไฟล์, meta, save status, Find (Ctrl+F), Save
- find bar: input, จำนวน match, prev/next/close
- content: text (แก้ไข+save), hex, image (zoom), video, audio, PDF?
- ใช้ `/api/fs/text`, `/api/fs/text/save`, `/api/fs/content`, `/api/fs/image-preview`

### 3.3 Guide (`guide.html`)
- หน้าคู่มือ (Overview, File Browser, shortcuts, disks, viewer ฯลฯ)
- เปิดใน modal iframe จากปุ่ม Guide

---

## 4. พฤติกรรม / คีย์ลัด

| การทำงาน | รายละเอียด |
|---|---|
| navigate | path bar/breadcrumb/quick link; จำ hash; refresh เมื่อไฟล์ภายนอกเปลี่ยน |
| search | recursive ในโฟลเดอร์ปัจจุบัน (debounce), กรองตามชื่อ |
| select | click, Ctrl+click toggle, Shift+click extend, drag-select, Ctrl+A |
| view | list/grid (จำใน localStorage), sort 8 โหมด (จำ) |
| copy/move | clipboard ใน localStorage (`tmf-clipboard-v1`), paste via `/api/fs/transfer` |
| rename | modal + history Undo/Redo (`/api/fs/rename`) |
| delete | เลือกหลายรายการ, job + progress (`/api/fs/delete-jobs`) |
| new | mkdir/touch |
| archive | ZIP / .tar.gz (เลือก format), progress; extract + progress |
| run | ไฟล์ executable/สคริปต์ (`/api/fs/run`) |
| terminal | เปิด TMT ที่โฟลเดอร์ (`/api/fs/terminal`) |
| chooser | รับคำขอจากแอปอื่น, กรองนามสกุล, save name, complete |
| preview | รูป/ข้อความ/เสียง/วิดีโอใน sidebar; เปิด viewer สำหรับไฟล์ใหญ่ |
| keys | Ctrl+F search, Ctrl+A select all, Ctrl+C/X/V, F2 rename, Delete |

---

## 5. Backend / API surface

| กลุ่ม | Endpoints |
|---|---|
| launch/window | `POST /api/launch/open`, `GET /api/launch/claim`, `GET /api/health`, `POST /api/window/ping|close` |
| config/routes | `GET /api/config`, `GET /api/routes` |
| disks | `GET /api/disks`, `POST /api/disks/action` |
| chooser | `GET /api/chooser/pending|claim-window|window-claimed|wait`, `POST /api/chooser/request|complete` |
| fs browse | `GET /api/fs/list|search|stat|dir-size|size` |
| fs content | `GET /api/fs/content|image-preview|text|thumb|video/stream|audio/stream`, `POST /api/fs/text/save` |
| audio | `POST /api/fs/audio/play|stop`, `GET /api/fs/audio/status` |
| mutate | `POST /api/fs/delete|delete-jobs|mkdir|touch|rename|copy|transfer|run|terminal` |
| archive | `GET /api/fs/archive-formats|extract/:id|archive/:id`, `POST /api/fs/extract|archive` |

Backend เดิมพึ่ง: `unzip`/`tar`/`zip`, `ffprobe`/`ffmpeg` (thumb/video/audio),
image decoding, `udisksctl`/fstab, และ process/window helpers

---

## 6. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| sidebar/table/grid/toolbar | `td_scene` + widget |
| ไอคอนไฟล์/SVG | ต้องมี SVG rasterizer หรือ PNG ชุดไอคอน |
| thumbnail รูป/วิดีโอ | ต้องมี image/video decode (หรือเรียก ffmpeg ภายนอก) |
| text/hex viewer | `libtd-text` + editor state (pure) |
| archive/extract | เรียก `zip`/`tar` ภายนอก หรือเพิ่ม libarchive |
| disk manager | เรียก `udisksctl`/helper; policy ต้องพอร์ต |
| chooser | ต้องมี IPC (เดิม HTTP/หน้าต่าง) — อาจใช้ D-Bus/portal |
| terminal | spawn `td-shell`/TMT |

ช่องว่างสำคัญ: image decode, SVG, archive lib, disk policy helper, chooser IPC

---

## 7. Feature checklist

- [x] Browse list/grid, breadcrumb/path, quick links, sort/view memory
- [x] Recursive search, multi-select, drag-select
- [x] Copy/move/cut/paste, rename + undo/redo, delete jobs
- [x] New folder/file, archive (zip/tar.gz) + extract + progress
- [x] Run executable, open terminal, copy path
- [x] Preview (image/text/audio/video), viewer + find/save
- [x] Disk manager (devices/partitions/auto-mount/reset)
- [x] Chooser protocol for other apps
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 9. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmf` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| path containment + absolute resolve | ✅ ported | `td_tmf_resolve_within` / `td_tmf_abs_path` |
| copy-name planning | ✅ ported | `td_tmf_copy_name` |
| archive kind/folder/compression/member safety | ✅ ported | `td_tmf_archive_*` |
| filesystem classes + device/uuid/fstype checks | ✅ ported | `td_tmf_fs_*` / `_device_path_valid` |
| browse/transfer/rename/remove execution | ⬜ | ต้องมี process runner + fs I/O |
| zip/tar create/extract | ⬜ | ต้องมี external tools/approval |
| disks (lsblk/udisks/format/mount) | ⬜ | ต้องมี privileged helpers |
| HTTP API + UI/viewer | ⬜ | ต้องมี HTTP + image decode |
