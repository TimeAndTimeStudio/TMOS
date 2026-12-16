# M0.5 — TML screen & feature spec (native C target)

สถานะ: สเปกหน้าจอ/ฟีเจอร์ของ TML (Time Mini Launcher) — ยังไม่เริ่มโค้ด native
อ้างอิง: [M05-app-migration.md](M05-app-migration.md) · ซอร์สเดิม `App/TML/`
(`web/index.html`, `web/css/style.css`, `web/js/app.js`, `src/server/routes.js`,
`src/minecraft/*`, `src/mods/*`, `src/instance/*`, `src/modrinth/*`,
`src/java/*`, `src/auth/*`, `src/download/*`)

TML คือ Minecraft launcher + server manager: สร้าง/นำเข้า instance, เลือกเวอร์ชัน
Minecraft + Fabric, ติดตั้ง/อัปเดต mod/resource pack/shader จาก Modrinth, จัดการ
Java runtime (Microsoft), ล็อกอิน Microsoft (device code), สกิน, รันเกม,
สร้าง/รัน server (EULA, console, commands, server.properties), export/import zip

---
## 1. Design tokens

| หัวข้อ | ค่า |
|---|---|
| ฟอนต์ | Kanit 400/500/600/700, base 14px/1.5 |
| พื้นหลัง | `--bg #0e0e11`, sidebar `--bg-1 #141417`, surface `--bg-2 #1a1a1e`, `--bg-3 #222226` |
| เส้นขอบ | `--border #2c2c32`, soft `#222226` |
| ตัวอักษร | `--text #f1f1f4`, `--muted #9c9ca6` |
| สีเน้น | `--accent #ff8a1e`, dim `#e26e00`, light `#ffc061` |
| อันตราย/เตือน | `--danger #ff7a6e`, `--warn #ffd166` |
| มุม | 0 ทุกจุด (`--radius 0`); เงาเฉพาะ modal (`0 10px 30px #0009`) |
| mono | ui-monospace (log/console/ตัวเลข) |

---
## 2. Layout

`.app` → **sidebar | main** (เหมือน TMF/TMS)

### 2.1 Sidebar
- label “LAUNCHER”: **Instances**, **Servers**, **Settings**, **Accounts**
  (ไอคอน SVG 16px, active = พื้น `--bg-3` + accent)
- **Instances** quick switcher (แสดงเมื่อมี instance): รายการ instance ลัด
- sidebar foot: pill เวอร์ชัน (`v—`), pill บัญชี (`SIGN IN` / ชื่อผู้เล่น),
  ปุ่ม **SKIN** (แสดงเมื่อล็อกอิน)

### 2.2 Instances view
- หัว “Instances” + ปุ่ม **Create Instance**, **Import Instance** (primary)
- `instance-grid`: การ์ด instance (ไอคอน, ชื่อ, เวอร์ชัน/loader, last played,
  play time, ปุ่ม PLAY) — ซ่อนเมื่อว่าง
- empty state: “No instances yet” + Create/Import

### 2.3 Servers view
- หัว “Servers” + **Create Server**, **Import Server**
- การ์ด server (สถานะ Stopped/Running, ไอคอน, ชื่อ, loader/เวอร์ชัน)
- empty: “No servers yet” (ติดตั้งไฟล์ตอน START ครั้งแรก)

### 2.4 Instance detail
หัว: ไอคอน (คลิกเปลี่ยน/ลบ, PNG/JPG/GIF/WebP ≤2 MB), back link,
ชื่อ + subtitle, actions **PLAY**, **OPEN FOLDER**, **EXPORT**, **DELETE**

แท็บ: **OVERVIEW**, **START** (server เท่านั้น), **MODS**, **RESOURCES**,
**SHADERS**, **UPDATES**, **SETTINGS**

- OVERVIEW: ตาราง facts (เวอร์ชัน, loader, java, path ฯลฯ) + **Client log**
  (`CLEAR`) — console ของ client
- START (server): pill สถานะ, facts, แบนเนอร์ **ACCEPT EULA**, console สด,
  ช่อง command + Send, CLEAR
- MODS/RESOURCES/SHADERS: sub-nav **INSTALLED | GET**
  - INSTALLED: count pill, **CHECK UPDATES** (SHA-1 กับ Modrinth), **UPDATE ALL**,
    progress bar, ช่องค้นหา installed, list (ชื่อ/เวอร์ชัน/ปุ่มลบ)
  - GET: search form (Modrinth, ว่าง = popular), error line, results grid
    (ไอคอน, ชื่อ, คำอธิบาย, ปุ่ม install + version picker)
- UPDATES: รายการอัปเดตที่ตรวจพบ + update ทีละตัว/ทั้งหมด
- SETTINGS: ชื่อ, memory min/max, extra JVM args (ค่า default จาก Mojang),
  server port (server), facts (id/loader/java), SAVE;
  `server.properties` editor (ทุกคีย์เป็น text field, SAVE/RELOAD) สำหรับ server

### 2.5 Create view
- back link, หัว “Create Instance” / “Create Server”
- form: ชื่อ, Minecraft version (dropdown + filter), Loader version
  (Fabric dropdown + filter), error line, CANCEL/CREATE
- note: Fabric จาก `maven.fabricmc.net` / `meta.fabricmc.net`, vanilla จาก
  `piston-meta.mojang.com`

### 2.6 Settings view
- **Launcher** table: version, data/instances/cache dir, java runtime
- server config form: Host, Port, Log level (dropdown), SAVE
- **Data directory**: ย้ายทุกอย่างไปโฟลเดอร์ใหม่ (มีผลหลังรีสตาร์ต)
- **Java Runtime**: dropdown รายการ Microsoft runtime + facts
  (version/released/status) + SELECT/DELETE + progress
- **Accounts**: offline name (3–16 ตัว a–z A–Z 0–9 _), Microsoft sign-in
- **Server** facts: endpoint, uptime, node, platform

### 2.7 Modals / overlays
| Modal | เนื้อหา |
|---|---|
| Confirm | หัวข้อ/ข้อความ, Cancel/ยืนยัน |
| Import Instance/Server | เลือกไฟล์ `.zip`, manifest summary, นามสกุลปลายทาง, ยืนยัน |
| Export Instance | ชื่อไฟล์/โฟลเดอร์ปลายทาง, ยืนยัน |
| Microsoft Account | device code (คัดลอกได้), link, waiting, error; signed-in facts + SIGN OUT |
| Skin | canvas 3D 440×400, CHOOSE FILE (PNG), model Classic/Slim, UPLOAD, RESET |
| Choose a version | รายการเวอร์ชัน + side warning + Cancel |
| DISCONNECTED | หน้าเต็มจอเมื่อ server ขาดการเชื่อมต่อ |
| Launch overlay | stage/check list (metadata/client/libraries/logging/assets/java/spawn) + progress |

---
## 3. พฤติกรรม / คีย์ลัด

| การทำงาน | รายละเอียด |
|---|---|
| refresh | poll สถานะทุก 15s (instances/servers), สถานะ launch ทุก 3s |
| create | name + MC version + Fabric loader → `POST /api/instances|servers` |
| launch | `POST /api/instances/:id/launch` + poll progress; overlay stages; กันซ้ำ |
| server | install → start/stop → console poll + command; EULA accept; properties |
| mods | list installed, search Modrinth, install/delete, check updates (SHA-1), update all |
| removed | เก็บรายการไฟล์ที่ลบ → restore ได้ |
| import/export | zip (manifest) ผ่าน `/api/instances/:id/export` และ import handler |
| auth | device-code flow → `POST /api/auth/device|login`, session, sign out |
| skin | GET/POST/DELETE `/api/minecraft/skin` (PNG), image ผ่าน `/image` |
| java | list/download/delete Microsoft runtimes + progress |
| icon | POST/DELETE `/api/instances/:id/icon` (≤2 MB) |
| data dir | ย้ายข้อมูลทั้งชุด (`/api/config`) |

---
## 4. Backend / API surface (ต้องมีใน native)

| กลุ่ม | Endpoints |
|---|---|
| auth | `POST /api/auth/device|login`, `GET/DELETE /api/auth/session` |
| skin | `GET/POST/DELETE /api/minecraft/skin`, `GET /api/minecraft/skin/image` |
| instances | `GET/POST /api/instances`, `GET/PATCH/DELETE /api/instances/:id`, `POST …/open-folder|launch|stop|export|import`, `GET …/console|launch-progress|default-jvm-args` |
| icon | `GET/POST/DELETE /api/instances/:id/icon` |
| servers | `GET/POST /api/servers`, `GET /api/servers/:id`, `GET/PATCH …/properties`, `GET …/status|console`, `POST …/install|start|stop|eula|command|import` |
| mods/packs/removed | `GET/POST/DELETE /api/instances/:id/mods|packs`, `POST …/removed|removed/restore`, `GET …/removed` |
| updates | `POST /api/instances/:id/check`, `GET …/check-progress` |
| modrinth | `GET /api/modrinth/search|project/:id|project/:id/versions`, `POST /api/modrinth/projects` |
| fabric/java | `GET /api/fabric/loaders`, `GET /api/java/runtimes`, `GET …/:name/progress`, `POST …/:name/download`, `DELETE …/:name` |
| minecraft | `GET /api/minecraft/manifest|versions|versions/:id` |
| meta | `GET /api/health|config|routes|sources`, `PATCH /api/config` |

Backend เดิมพึ่ง: HTTPS ไป Mojang/Modrinth/Fabric/Microsoft, ดาวน์โหลดไฟล์ใหญ่ +
SHA-1, แตก zip, อ่าน/เขียน JSON, spawn Java, อ่าน console (pipe), image (icon/skin)

---
## 5. การ map ไปเป็น native C + ช่องว่าง

| องค์ประกอบ | native |
|---|---|
| sidebar/grid/tabs/forms | `td_scene` + widget |
| instance card/ไอคอน | ต้องมี image decode (PNG/JPG/GIF/WebP) |
| console/log | `libtd-text` + ring buffer, auto-scroll |
| dropdown + filter | widget ใหม่ (มี `td_popup_rect` เป็นฐาน) |
| modals | popup/modal layer |
| skin 3D | ต้องมี 3D/texture (Vulkan) หรือแสดง 2D net + ตัวอย่าง |
| launch progress | state machine + progress bar |
| server console | pipe/PTY + ส่งคำสั่ง |

ช่องว่างใหญ่:
1. **HTTPS/TLS client** (Mojang, Modrinth, Fabric, Microsoft OAuth) — ยังไม่มีใน TD
2. **Zip/archive** (import/export, mods) — ต้องใช้ libarchive หรือ helper
3. **Image decode** (icon/skin) — PNG ขั้นต่ำ
4. **Java runtime management** — ดาวน์โหลด/แตกไฟล์/ตรวจ version
5. **Microsoft OAuth device code** — ต้องมี JSON + HTTPS + เวลา
6. **Process/console** — spawn Java, อ่าน stdout/stderr, ส่ง stdin

> TML เป็นแอปที่พึ่ง network มากที่สุด; UI ทำได้ด้วย widget ที่มี แต่ backend
> ต้องตัดสินใจเรื่อง TLS/HTTP client และ zip ก่อน

---
## 6. Feature checklist

- [x] Instances/Servers list + create/import/export/delete + ไอคอน
- [x] Instance detail: overview, client log, mods/resources/shaders, updates, settings
- [x] Launch progress overlay + stop; server install/start/stop/EULA/console/commands
- [x] `server.properties` editor + memory/JVM args + port
- [x] Modrinth search/install/delete + SHA-1 update check + update all
- [x] Java runtime list/download/delete + progress
- [x] Microsoft device-code sign-in + session + sign out; offline name
- [x] Skin upload/reset (Classic/Slim) + image endpoint
- [x] Settings: launcher facts, host/port/log level, data-dir move
- [ ] ภาพเปรียบเทียบ UI เดิม vs native (ต้องมี native ก่อน)

---

## 9. ความคืบหน้า native (2026-12-13)

โมดูล `App/TD/modules/td-tml` (prog, dep `libtd-core`) — pure models:

| ส่วน | สถานะ | ที่อยู่ |
|---|---|---|
| instance id/name/memory/meta/extra args | ✅ ported | `td_tml_instance_*` / `_memory_*` |
| Java runtime name/major/pick | ✅ ported | `td_tml_java_*` |
| Modrinth ref/limit/hashes | ✅ ported | `td_tml_modrinth_*` / `_sha1_valid` / `_sha512_valid` |
| Microsoft device-code start/poll/expiry | ✅ ported | `td_tml_device_*` |
| downloads/hash verification/install execution | ⬜ | ต้องมี downloader + fs |
| auth token exchange/skin/world/server | ⬜ | ต้องมี HTTPS client |
| HTTP API + UI | ⬜ | ต้องมี HTTP + `libtd-widget` |
