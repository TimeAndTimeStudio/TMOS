# M0.5 — TMSystem screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TMSystem — **เริ่มโค้ด native แล้ว (2026-12-13)** ใน
โมดูล `App/TD/modules/td-tmsystem` (firewall/startup/tmux + disk inventory
models; กำลังทำ privileged execution และ UI)
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `Server App/TMSystem/`
(`public/index.html`, `public/css/app.css`, `public/js/main.js`,
`public/js/pages/{files,disks,startup,firewall,settings}.js`, `server/*`,
`TMSystem-SPEC-v1.3.md`)

TMSystem คือ server management console: จัดการไฟล์บนเครื่อง, ดิสก์ (mount/format/
partition), startup commands ใน tmux session, firewall (firewalld public zone),
ตั้งเวลา shutdown + sync เวลา UTC+7, และเปิด terminal (ฝัง TMT)

---
## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| สโลแกน | “Industrial Dark & Electric Orange” (ตาม TMGit) |
| ฟอนต์ | **Space Grotesk** 400/600 (UI), **JetBrains Mono** (ตัวเลข/path/log) |
| พื้นหลัง | `--bg #0A0A0A`, surface `#111`, `--surface-2 #181818` |
| เส้นขอบ | `--line/--border #232323` |
| ตัวอักษร | `--text #F2F2F2`, muted `#808080` |
| สีเน้น | `--accent #FF4D00`, hover `#FF6A2A`, contrast `#0A0A0A` |
| อันตราย | `--danger #E53E3E` |
| ขนาด | `--fs-1 11px` … `--fs-5 clamp(28px,6vw,44px)`, header 56px |
| มุม | 0 ทั้งหมด; scrollbar 8px (สี accent ตอน hover) |
| layout | กว้างสุด `.wrap` กลางหน้า, `--transition-speed 150ms` |

---
## 2. Layout

### 2.1 Header + home
- header 56px: โลโก้ + “TMSystem”
- main `.wrap.page`: eyebrow “Overview”, h1 “TMSystem”,
  desc “Server management console — select a tool below.”
- `.rows` การ์ดเมนู: **Files**, **Disks**, **Startup**, **Firewall**,
  **Settings**, **Terminal** (แต่ละใบมี title + subtitle, คลิกเข้า route)
- ทุกหน้า: ปุ่ม back “< Back to Overview” (eyebrow link), h1, desc, content

### 2.2 Files (`#files[/path]`)
- path bar: ปุ่ม **Up** + input path (กด Enter ไปโฟลเดอร์)
- actions: **+ New file**, **+ New folder**, **Upload files**,
  **Upload folder**; upload progress box
- list `.rows`: ต่อรายการมีชื่อ + meta (ขนาด/วันที่), ปุ่ม side ตามชนิด:
  เปิดโฟลเดอร์, download, copy path, rename, delete
- empty: “This folder is empty” + hint; loading: “Loading files”
- dialogs: create file (name + content), create folder, rename, delete confirm,
  upload progress (per-file, cancel)
- จำกัด: `maxFileBytes`, `maxTotalBytes`, `maxFiles` จาก `/api/config`

### 2.3 Disks (`#disks`)
- head: eyebrow “Storage”, h1 “Disks”, desc (non-system เท่านั้น), **Refresh**
- list ดิสก์: path (mono), model, ขนาด, transport badge; เลือกได้ (แถบ accent)
- เมื่อเลือก: รายละเอียด disk + partitions
  - mount / unmount / auto-mount, format (fs + label), partition (size, fs, label),
    rename label
- empty: “No external or secondary disks found”
- ซ่อน system disk เพื่อความปลอดภัย

### 2.4 Startup (`#startup`)
- head: h1 “Startup Commands”, desc (รันตอน boot ใน terminal session ของตัวเอง)
- form เพิ่ม: Name, Folder, Command → **Add**
- list entry: name/folder/command, สถานะ, ปุ่ม **Run now**, **Stop**,
  **Output** (toggle), **Remove**
- output box (mono, live) + error

### 2.5 Firewall (`#firewall`)
- head: h1 “Firewall”, desc
- form: Port (เช่น `8080` หรือ `3000-3010`) + Protocol (TCP/UDP) → **Allow Port**
- list rule: label/value (mono), protocol, ปุ่มลบ
- ทำงานกับ firewalld public zone

### 2.6 Settings (`#settings`)
- **Scheduled Shutdown**: presets 15/30/60/120 นาที, form “After minutes”
  (1–10080) หรือ “at time (24h)”, **Schedule Shutdown**;
  แสดงรายการที่ตั้งไว้ + เวลา (Bangkok) + เหลืออีก + **Cancel**
- **Time sync**: sync เป็น UTC+7 (Asia/Bangkok)
- facts/notice

### 2.7 Terminal modal
- dialog “Terminal Sessions” + **+ New Terminal**
- list session ที่ active (จาก TMT), เปิด/ปิด
- ถ้า tmux/TMT ไม่พร้อม → แจ้งเตือน

### 2.8 Dialogs / toast
- `<dialog id="app-dialog">` กลางจอ (title, body, Cancel/Confirm, danger ได้,
  input เดี่ยวได้)
- toast มุมจอ (success/error, 3s), toast-container

---
## 3. Backend / API surface

| กลุ่ม | Endpoints |
|---|---|
| config | `GET /api/config` (host, tmux/tmt available, limits) |
| files | `GET /api/files`, `POST /api/files/create|mkdir|save|rename|upload`, `DELETE /api/files`, `GET /api/files/content|download` |
| uploads | `POST /api/uploads`, `PUT /api/uploads/:id/files`, `POST …/commit`, `DELETE /api/uploads/:id` |
| startup | `GET/POST /api/startup`, `PATCH/DELETE /api/startup/:id`, `POST …/run|stop`, `GET …/output` |
| firewall | `GET /api/firewall`, `POST /api/firewall/ports`, `DELETE /api/firewall/rules` |
| settings | `GET /api/settings/system`, `POST /api/settings/shutdown`, `DELETE /api/settings/shutdown`, `POST /api/settings/time/sync` |
| disks | `GET /api/disks`, `POST /api/disks/action` |

Backend เดิมพึ่ง: `tmux` (startup sessions), `firewall-cmd`, `udisksctl`/
`lsblk`/`mkfs`/`parted`/`mount` (disk-helper.cjs), `systemctl`/`shutdown`,
`timedatectl`, TMT HTTP (`/api/launch/terminal`), และ Node

---
## 4. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| header/home cards/rows | `td_scene` + widget (การ์ด/ปุ่ม/list) |
| path bar + file list | widget + เรียก filesystem ตรง (ไม่ต้อง HTTP) |
| dialogs/toast | popup/modal layer (มี `td_popup_rect`) |
| upload progress | state + progress bar |
| disks | เรียก helper เดิม (`lsblk`/`udisksctl`/`mount`) ผ่าน process |
| startup | จัดการ tmux ผ่าน process หรือทำ session เองใน C |
| firewall | เรียก `firewall-cmd` |
| shutdown/time | `systemctl`/`timedatectl` (ต้องมีสิทธิ์) |
| terminal | เปิด TMT/td-terminal |

ช่องว่าง: การเรียก privileged tools (mount/format/firewall/shutdown) ต้องมี
policy/helper เหมือนเดิม; ส่วน UI เป็น widget ธรรมดาและพอร์ตได้ตรง

> TMSystem เป็น server console ที่ UI เล็ก (~3.7k บรรทัด) แต่ผูกกับ privileged
> operations — ควรแยก “frontend” ไป native ก่อน แล้วค่อยย้าย helper เป็น C

---
## 5. Feature checklist

- [x] Home overview + 6 tools
- [x] Files: browse/path, new file/folder, upload files/folder + progress,
      download, copy path, rename, delete
- [x] Disks: list non-system, mount/auto-mount/format/partition/label
- [x] Startup: add/edit/remove, run/stop, live output (tmux)
- [x] Firewall: allow ports (tcp/udp, range), list/remove
- [x] Settings: scheduled shutdown (presets/custom/cancel), UTC+7 sync
- [x] Terminal sessions modal (TMT)
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 10. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tmsystem` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| firewall port/range + tcp/udp validation | ✅ ported | `td_tmsys_port_spec` / `td_tmsys_port_value_valid` |
| service → port table (ssh/dns/cockpit/…) | ✅ ported | `td_tmsys_service_port` |
| startup entry name/command limits | ✅ ported | `td_tmsys_entry_validate` |
| session naming + tmux argv (`-L tmsystem`) + live `has-session` probe | ✅ ported | `td_tmsys_tmux_attach/_kill/_new/_has`, `_session_running` |
| `lsblk -P` disk inventory + system-disk hiding + partitions | ✅ ported | `td_tmsys_disks_parse` |
| `/dev` path, action-set, visible-device, fstab automount guards | ✅ ported | `td_tmsys_device_path_valid` / `_disk_action_valid` / `_disk_allowed` / `_fstab_automount` |
| privileged disk action argv plans (mount/unmount/format/rename/partition/reset) | ✅ ported | `td_tmsys_disk_plan` |
| privileged plan execution + atomic fstab automount rewrite | ✅ ported | `td_tmsys_disk_execute`, `td_tmsys_fstab_update` |
| privileged entry point (`--helper`: stdin request, tool allowlist, own inventory, caller-uid pinning, fixed env) | ✅ ported | `td_tmsys_helper_run` |
| sudoers/polkit drop-in ที่ติดตั้งจริง + รัน privileged บนฮาร์ดแวร์จริง | ⬜ | ต้องมีสิทธิ์ติดตั้ง policy |
| files-root path jail + directory listing + capped file read | ✅ ported | `td_tmsys_path_clean/_resolve/_list_dir/_read_file` |
| startup store (`startup.json` v1, atomic 0600) + enable/disable + entry run/stop ผ่าน tmux (409 เมื่อรันซ้ำ) | ✅ ported | `td_tmsys_startup_*` (รวม `td_tmsys_startup_set_enabled`) |
| `capture-pane` output + boot pass (ข้าม disabled/running, cwd jail) | ✅ ported | `td_tmsys_startup_output`, `td_tmsys_startup_boot_run` |
| files/startup HTTP API บน loopback (Host/Origin guard; `PATCH`/`DELETE`/`stop`/`output`, `running` จาก tmux จริง, boot pass ตอน serve) | ✅ ported | `td_tmsys_http_serve` |
| create/save/mkdir/rename/delete HTTP + multipart upload | ✅ ported | `td_tmsys_create_file/_save_file/_mkdir/_rename_entry/_delete_entry/_write_upload` |
| file browser/editor UI | ⬜ | ต้องมี `libtd-widget` |
