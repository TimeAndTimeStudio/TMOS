# แผน: ถอด DevTools ออกจาก TMB ระดับโค้ด

สถานะ: **แผนเท่านั้น — ยังไม่ลงมือ (รอคำสั่ง)**
วันที่: 2026-11-16
อ้างอิง: `TMOS-SESSION-SUMMARY.md` §1, §4

---

## 0) นิยาม "เอาออกระดับโค้ด"

หมายถึง:

1. ไม่มีทางเรียก DevTools ได้จากทุกพาธที่คอมไพล์และรันอยู่ใน TMB
   (คีย์ลัด, เมนู, context menu, action/toolbar, global menu, PWA window, WebUI)
2. ไม่มี frontend bundle และ inspector overlay ถูกแพ็กเข้าเครื่อง
3. ไม่มี remote debugging server เริ่มทำงาน แม้ผู้ใช้ส่ง switch มา

**ไม่รวม (โดยเจตนา):** การลบไลบรารี `chrome/browser/devtools/*` ทั้งก้อน
เพราะ `devtools_window.h` ถูก include โดย download bubble, tabs API,
extensions และอีกหลายสิบไฟล์ — ต้อง refactor ใหญ่ + full rebuild
(ดูทางเลือก B ใน §3)

---

## 1) สถานะที่ทำแล้ว (image รอบ 7)

| รายการ | หลักฐาน |
|---|---|
| `devtools_bundle = false` | `App/TMB/scripts/build_tmb.sh` |
| F12 / Ctrl+Shift+I/J/C/U ไม่ลงทะเบียน | `accelerator_table.cc` |
| `IDC_DEV_TOOLS*` เป็น no-op | `browser_command_controller.cc` |
| right-click ไม่มี Inspect | `render_view_context_menu.cc` |
| เมนู More tools ถูกลบ | `App/TMB/scripts/*` (ชุด finalize) |

ยังเหลือพาธที่เรียก DevTools ได้จริงในโค้ด (ดู §2)

---

## 2) ช่องที่ยังเหลือ + จุดแก้

| # | ไฟล์ | ปัญหา | การแก้ | ความเสี่ยง |
|---|---|---|---|---|
| 1 | `chrome/browser/ui/browser_actions.cc` | สร้าง action `kActionDevTools`, `kActionDevToolsConsole/Inspect/Devices/Toggle` (toolbar/menu/pinnable/command palette) | ลบ `root_action_item_->AddChild(...)` ทั้ง 5 บล็อก; เก็บ action ID ไว้ใน enum | ต่ำ — ไม่มีไฟล์อื่นอ้าง ID เหล่านี้ |
| 2 | `chrome/browser/ui/views/frame/dbus_appmenu.cc` | global menu (Linux app menu) มี 4 รายการ DevTools | ลบ 4 entries ใน `kToolsMenu` | ต่ำ |
| 3 | `chrome/browser/ui/views/apps/chrome_native_app_window_views.cc` | PWA/app window ยังมี F12/Ctrl+Shift+I/J/C + 3 case เรียก `DevToolsWindow::OpenDevToolsWindow` | ลบ 3 accelerator; เปลี่ยน 3 case เป็น `return true;` (no-op) | ต่ำ |
| 4 | `chrome/browser/ui/browser_commands.cc` | `chrome::ToggleDevToolsWindow()` ยังเรียก `DevToolsWindow` | ทำให้เป็น no-op ทั้งฟังก์ชัน (choke point) | ต่ำ |
| 5 | `chrome/browser/renderer_context_menu/render_view_context_menu.cc` | `ExecInspectElement()` / `ExecInspectBackgroundPage()` ยังเรียก DevTools; `IsDevCommandEnabled()` ยังคืน true | `IsDevCommandEnabled()` คืน false สำหรับ 3 inspect ID; ใส่ guard return ใน 2 ฟังก์ชัน | ต่ำ |
| 6 | `chrome/browser/ui/webui/chrome_web_ui_configs.cc` + `chrome_web_ui_controller_factory.cc` | ยังลงทะเบียน `InspectUIConfig` (`tmb://inspect`) + อยู่ใน network allowlist | ลบ `AddWebUIConfig(InspectUIConfig)` + include + `kChromeUIInspectHost` clause | ต่ำ |
| 7 | `chrome/browser/browser_process_impl.cc` | `CreateDevToolsProtocolHandler()` เริ่ม remote debugging ตาม switch | early return ทันทีหลัง DCHECK | ต่ำ |
| 8 | `chrome/browser/devtools/remote_debugging_server.cc` | ยังรับ `--remote-debugging-port/pipe` | defense-in-depth: `GetInstance()` คืน `kNotRequested` | ต่ำ (แต่ถ้า #7 ทำแล้วไม่จำเป็น) |
| 9 | `App/TMB/scripts/package_tmb.sh` | คัดลอก `resources/inspector_overlay` (116K) เข้า bundle | `rm -rf "$DIST/resources/inspector_overlay"` หลัง copy | ต่ำ |
| 10 | `chrome/browser/extensions/api/developer_private/developer_private_functions.cc`, `extensions/devtools_util.cc` | ยังมี API เปิด DevTools (extensions) | stub เป็น error/no-op | กลาง — ต้องเช็ค signature; TMB ไม่มี UI ติดตั้ง extension อยู่แล้ว |

---

## 3) สิ่งที่ "ไม่ลบ" และทางเลือก

### สิ่งที่ยังอยู่ในไบนารี

- `chrome/browser/devtools/devtools_window.cc`
- `DevToolsAgentHost` / protocol handler ฝั่ง content
- ตัวแปร `ENABLE_DEVTOOLS_FRONTEND` (ยังเป็น true)

เหตุผล: `devtools_window.h` ถูกอ้างจาก
`download_bubble_utils.cc`, `chrome_content_browser_client.cc`,
`browser_prefs.cc`, `extensions/api/tabs`, `developer_private`,
`contextual_tasks` ฯลฯ ถ้าตัด class ต้องแก้ปลายทางทั้งหมดและเพิ่ม stub
ความเสี่ยง build แตกสูง

### ทางเลือก

| ทาง | ทำอะไร | เวลา | ความเสี่ยง |
|---|---|---|---|
| **A (แนะนำ)** | ลบทุก entry point + remote debug + inspector resources (§2) | patch 15–20 น., build 3–6 น. | ต่ำ |
| **B (extreme)** | A + patch `content/browser/devtools/features.gni` เป็น `false` + stub caller ทั้งหมด | full rebuild 35–45 น. | สูง — `devtools_window.h` พึ่ง header ที่ถูกตัด, link อาจขาด; ต้องแก้หลายสิบไฟล์ |

> ข้อจำกัดของ B: `enable_devtools_frontend` ไม่ใช่ GN arg ที่ประกาศใน
> `declare_args` (เป็นตัวแปรใน `features.gni`) จึงต้องแก้ไฟล์ต้นทาง และ
> `devtools_window.h` ยัง include `devtools_ui_bindings.h` อยู่
> → ต้องทดลอง build อย่างน้อย 1 รอบก่อนตัดสิน

---

## 4) ขั้นตอนลงมือ (เมื่อได้รับคำสั่ง)

1. **สำรองไฟล์ที่จะแตะ** ไป `/tmp/opencode/devtools-backup-<timestamp>/`
2. ขยาย `App/TMB/scripts/tmb-remove-devtools.cjs`
   - เพิ่ม transform ทุกข้อใน §2 พร้อม marker กันรันซ้ำ
   - ใช้ helper `removeAddChildByActionId()` สำหรับ `browser_actions.cc`
3. รันกับ `~/chromium-tmb/src` แล้ว grep ตรวจว่าไม่เหลือ:
   - `kActionDevTools*` ที่ถูก register
   - `IDC_DEV_TOOLS` ใน `dbus_appmenu.cc` / `chrome_native_app_window_views.cc`
   - `InspectUIConfig` / `kChromeUIInspectHost`
4. เพิ่ม tests:
   - `tests/test-tmb-network-policy.cjs` → ตรวจ transform ใหม่
   - เพิ่ม assert ว่า `package_tmb.sh` ลบ `inspector_overlay`
5. `bash App/TMB/scripts/build_tmb.sh --jobs 8` (incremental)
6. `bash App/TMB/scripts/package_tmb.sh`
7. `cd App/TMB && ./pack.sh browser`
8. เพิ่ม `verify-usb.sh`:
   - ไม่มี `resources/inspector_overlay`
   - extension/scripts ไม่มี DevTools entry
9. `./build.sh --fedora 45 ...` (~34 นาที)
10. ทดสอบ runtime บน image ที่ติดตั้ง

---

## 5) การตรวจสอบ

### Static

```bash
grep -rn 'kActionDevTools' ~/chromium-tmb/src/chrome/browser/ui/browser_actions.cc   # 0
grep -rn 'IDC_DEV_TOOLS' ~/chromium-tmb/src/chrome/browser/ui/views/frame/dbus_appmenu.cc  # 0
grep -rn 'InspectUIConfig' ~/chromium-tmb/src/chrome/browser/ui/webui/chrome_web_ui_configs.cc  # 0
ls TMOS-data/work/apps/TMB/browser/resources/inspector_overlay  # not found
```

### Runtime matrix

| การกระทำ | ผลที่ต้องได้ |
|---|---|
| F12 | ไม่มีอะไรเกิดขึ้น |
| Ctrl+Shift+I / J / C | ไม่มีอะไรเกิดขึ้น |
| Ctrl+U | ยังดู source ได้ (ไม่ใช่ DevTools) |
| right-click → Inspect | ไม่มีรายการ |
| เมนู ⋮ | ไม่มี Developer tools / More tools |
| PWA/app window F12 | ไม่มีอะไรเกิดขึ้น |
| `tmb://inspect` | หน้า error (ไม่ใช่ inspector) |
| `tmb --remote-debugging-port=9222` | ไม่มีพอร์ตเปิด |

### Tests

- `node --test tests/*.cjs` → ต้องได้ 126/126
- `tests/test-tmb-network-policy.cjs` ต้องครอบ transform ใหม่

---

## 6) Rollback

- สคริปต์ idempotent: รันซ้ำได้ไม่พัง
- สำรองไฟล์ต้นฉบับใน `/tmp/opencode/devtools-backup-<ts>/`
- ถ้า build แตก: คืนไฟล์จาก backup → `gn gen` → build ใหม่

## 7) ประมาณเวลา

| ขั้น | เวลา |
|---|---|
| patch + test | 15–20 น. |
| TMB incremental build | 3–6 น. |
| package + pack | 1–2 น. |
| image build | ~34 น. |
| runtime test | 15–20 น. |
