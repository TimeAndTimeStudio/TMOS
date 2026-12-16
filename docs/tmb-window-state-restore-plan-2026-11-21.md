# แผนงานปรับปรุงแอป TMOS

รวม 3 แผนย่อย:

1. TMB จำตำแหน่ง/ขนาดหน้าต่างเมื่อปิด-เปิดใหม่
2. ปรับปรุงความเร็วในการเปิดแอป
3. แก้ TMG CSS ไม่โหลด

วันที่: 2026-11-21
สถานะ: **แผนเท่านั้น — ยังไม่แก้โค้ด**

## 1) สิ่งที่ต้องการ

เมื่อปิด TMB แล้วเปิดใหม่ ให้กลับมาจุดเดิมโดยอัตโนมัติ:

| สิ่งที่จำ | ตัวอย่าง |
|---|---|
| จอ/มอนิเตอร์ | เปิดบนจอที่ 2 (ไม่ใช่จอหลัก) |
| Workspace | อยู่ workspace ที่ 3 |
| ขนาด | 1280×900 |
| ตำแหน่ง | มุมซ้ายบนของจอที่ 2 ที่ offset (100, 80) |
| สถานะ maximized | ถ้าปิดตอนขยายเต็มจอ ให้เปิดมาแบบขยาย |
| การย้าย/ขยายล่าสุด | ถ้าผู้ใช้ย้ายหรือขยายแล้วปิด ครั้งถัดไปต้องใช้ค่าใหม่ |

เป้าหมายคือ "เปิดมาเหมือนเดิม" ไม่ใช่แค่จำขนาด

## 2) ข้อจำกัดสำคัญ: TMB เป็น Wayland-only

TMB ถูก build แบบ Wayland เท่านั้น:

- `App/TMA/scripts/build_tmb.sh:158-163` → `ozone_platform = "wayland"`, ไม่มี X11 backend

บน Wayland ไคลเอนต์ **กำหนดตำแหน่งหน้าต่างเองไม่ได้** — `xdg_toplevel` มีแค่ขนาด ไม่มีพิกัดจอ
ใน Chromium เองก็ยืนยันว่า position ถูก ignore:

- `ui/ozone/platform/wayland/host/wayland_window.cc` → `GetBoundsInPixels()` ใส่ origin เป็นค่าที่ "make up" สำหรับ test เท่านั้น

ดังนั้น:

- **ขนาด** อาจ restore ได้ผ่าน Chromium pref/session
- **ตำแหน่ง, จอ, workspace** ต้องให้ compositor/extension จัดการ
- ทางเดียวที่ทำได้จริงบนเครื่องนี้คือ **GNOME Shell extension** (`topbar-appgrid@local`) ซึ่งเรียก `Meta.Window` ได้

## 3) สถานะปัจจุบันที่ต้องวัดก่อนแก้

TMB เปิด session restore อยู่แล้ว:

- `App/TMA/scripts/restore_session_tmb.sh`
- `App/TMA/scripts/patch-tmb-source.cjs` → `patchRestore()` ตั้ง `SessionStartupPref::LAST`

Chromium เก็บ window placement ไว้ใน profile pref:

- `chrome/browser/ui/browser_window_state.cc`
- `chrome/browser/ui/window_sizer/window_sizer.cc`

แต่บน Wayland:

- position ถูกทิ้ง
- monitor/workspace ไม่มีกลไกของ Chromium ที่ใช้ได้
- ขนาดอาจถูก restore หรืออาจถูก session/`WindowSizer` เขียนทับกัน

**ขั้นที่ 0 ของงานจริง:** ทดสอบ baseline 1 รอบ แล้วบันทึกผล

1. เปิด TMB บนจอ 2, workspace 2, ขนาด 1280×900
2. ปิดทั้งโปรแกรม
3. เปิดใหม่ → จดว่าจอ/workspace/ขนาด/ตำแหน่งกลับมาหรือไม่
4. ทำซ้ำตอน maximized

ผลที่ได้จะบอกว่าต้องแก้เฉพาะ monitor/workspace หรือต้องคุมขนาดด้วย

## 4) ทางเลือกที่พิจารณา

| ทางเลือก | ทำได้ | ข้อเสีย | สรุป |
|---|---|---|---|
| A. Chromium pref/session เดิม | ขนาด, maximized | ตำแหน่ง/จอ/workspace ไม่ได้บน Wayland | ใช้เป็น fallback |
| B. wrapper ส่ง `--window-size` / `--window-position` | ขนาด | position ถูก ignore; ไม่รู้จอ/workspace; ต้องอ่าน state จากที่อื่น | ไม่พอ |
| C. GNOME extension อ่าน/เขียน state + จัดหน้าต่าง | จอ, workspace, ตำแหน่ง, ขนาด, maximized | ต้องพึ่ง extension; timing ตอนเปิด | **เลือกทางนี้** |
| D. เปลี่ยน TMB ไป XWayland/X11 | ตำแหน่งได้ | ขัดกับสถาปัตยกรรม Wayland-only; งานใหญ่ | ไม่ทำ |
| E. ให้ GNOME จำหน้าต่างทั้งระบบ | ไม่มีกลไก built-in ที่เชื่อถือได้ | — | ไม่ใช้ |

**ข้อสรุป:** ใช้ extension เป็นเจ้าของ state และเป็นตัวจัดหน้าต่าง โดยปล่อยให้ Chromium ดูแลขนาดเริ่มต้นแล้ว extension ปรับทับให้ตรงค่าที่บันทึก

## 5) สถาปัตยกรรมที่เสนอ

```text
TMB (Wayland client)
   │  map / move / resize / maximize / workspace change
   ▼
GNOME Shell (topbar-appgrid@local)
   │
   ├─ TmbWindowState (โมดูลใหม่)
   │     ├─ ตรวจจับหน้าต่าง TMB (wm_class = "TMB")
   │     ├─ บันทึก state ลง ~/.config/tmos/tmb-window.json
   │     └─ กู้คืน state เมื่อหน้าต่างถูก map
   ▼
Meta.Window: move_to_monitor / change_workspace / move_resize_frame / maximize
```

ไม่ต้องแตะ TMB binary และไม่ต้องแตะ Chromium source สำหรับ v1

## 6) Data model

ไฟล์: `~/.config/tmos/tmb-window.json`

```json
{
  "version": 1,
  "app": "TMB",
  "windows": [
    {
      "monitor": {
        "id": "edid:DEL:AE123:XYZ123",
        "connector": "DP-1",
        "index": 1
      },
      "workspace": 2,
      "normal": { "x": 100, "y": 80, "width": 1280, "height": 900 },
      "maximized": false,
      "savedAt": "2026-11-21T12:34:56+07:00"
    }
  ]
}
```

หลักการ:

- `normal` คือ geometry ตอน **ไม่ maximized/fullscreen** เท่านั้น
- ปิดตอน maximized → เก็บ `normal` ล่าสุด + `maximized: true`
- `monitor.id` ใช้รูปแบบเดียวกับ wallpaper player:
  - `Extension/topbar-appgrid@local/wallpaper-player.js` → `monitorId()` ใช้ EDID `vendor:product:serial` ก่อน ถ้าไม่มีจึงใช้ connector
- `workspace` เก็บ index; ถ้า workspace หายไปให้ fallback
- เขียนแบบ atomic ด้วย `Gio.File.replace_contents(..., REPLACE_DESTINATION)` และโหมดไฟล์ 0600
- ไฟล์เสีย/อ่านไม่ได้ → เมินแล้วเริ่มใหม่ ไม่ทำให้ extension ล้ม

## 7) การบันทึก state

### ตรวจจับหน้าต่าง TMB

- TMB ตั้ง `StartupWMClass=TMB` (`App/TMA/scripts/install_tmb_desktop.sh`)
- Chromium ตั้ง Wayland app id เป็น `"TMB"` (`chrome/browser/shell_integration_linux.cc` → `GetProgramClassClass()` คืน `"TMB"`)
- เงื่อนไข:
  - `window.get_wm_class() === 'TMB'` (หรือ `get_gtk_application_id()` ถ้ามี)
  - `window.get_window_type() === Meta.WindowType.NORMAL`
  - ไม่ใช่ `skip_taskbar`
- ต้อง log ค่าจริงตอนทดสอบ เพราะ GNOME 50 อาจคืน class ต่างกันเล็กน้อย

### Signals ที่ฟัง

- `size-changed`
- `position-changed`
- `workspace-changed`
- `notify::maximized-horizontally`
- `notify::maximized-vertically`
- `unmanaging` (ปิดหน้าต่าง → flush ค่าสุดท้าย)

### กติกา

- debounce 500 ms ก่อนเขียนไฟล์ (ย้าย/ขยายรัว ๆ ไม่เขียนทุก pixel)
- ระหว่าง maximized/fullscreen **ห้ามทับ `normal`**
- ระหว่างกู้คืน ให้ตั้ง flag `restoring` แล้วไม่บันทึกช่วงนั้น
- เก็บเฉพาะหน้าต่างหลักก่อน (normal window แรก); หลายหน้าต่างเป็น phase หลัง

## 8) การกู้คืน state

ลำดับเมื่อหน้าต่าง TMB ถูก map:

1. รอให้หน้าต่าง map จริง + มี compositor actor
2. รออีก ~150–250 ms ให้ Chromium จัดขนาดเริ่มต้นเสร็จ
3. หา workspace เป้าหมาย:
   - `get_workspace_by_index(saved.workspace)`
   - ถ้าไม่มี และเป็น dynamic workspace → `append_new_workspace(false, timestamp)` จนถึง index (จำกัดจำนวน)
   - ถ้ายังไม่ได้ → ใช้ workspace ปัจจุบัน
4. `window.change_workspace(workspace)`
5. หา monitor:
   - จับ `monitor.id` กับรายการจอปัจจุบัน
   - ถ้าไม่เจอ → จับด้วย connector
   - ถ้าไม่เจออีก → ใช้ primary monitor
6. คำนวณพิกัด global:
   - `x = monitor.x + offsetX`
   - `y = monitor.y + offsetY`
   - clamp ให้อยู่ใน work area ของจอ
7. `window.move_to_monitor(index)`
8. `window.move_resize_frame(false, x, y, width, height)`
9. ถ้า `maximized` → `window.maximize(Meta.MaximizeFlags.BOTH)`
10. ปลด flag `restoring` หลังผ่านไป ~500 ms

### กันปัญหาทับกัน

- ใช้ `Meta.later_add(Meta.LaterType.BEFORE_REDRAW, ...)` หรือ `GLib.timeout_add` ตาม pattern ที่ extension ใช้อยู่ (`gnome-compat.js` มี `scheduleMetaLater`)
- กู้คืน "ครั้งเดียวต่อหน้าต่าง" ต่อ session
- ถ้า extension เพิ่ง enable แล้วมีหน้าต่าง TMB อยู่ก่อน **ไม่ย้ายย้อนหลัง** เพื่อไม่ให้หน้าต่างกระโดด; เริ่มบันทึกอย่างเดียว

## 9) การระบุ "จอไหน"

ใช้ `monitorId()` เดิมจาก `wallpaper-player.js`:

```js
// แนวคิดเดิมที่มีอยู่แล้ว
const output = global.backend.get_monitor_manager()
    .get_logical_monitors()[index].get_monitors()[0];
// ใช้ edid:vendor:product:serial ก่อน, fallback connector
```

ข้อควรระวัง:

- logical monitor ที่รวมหลาย output → ใช้ output ตัวแรก
- เปลี่ยนสาย/เปลี่ยนพอร์ต → EDID ยังตรงแต่ connector เปลี่ยน → ยังหาจอเจอ
- จอเดียวกันแต่เปลี่ยน resolution/scale → เก็บเป็น logical pixel; clamp ตอนกู้คืน
- ถอดจอ → fallback primary และ clamp ไม่ให้หลุดจอ

## 10) Workspace

- เก็บ `workspace.index()` ณ เวลาบันทึก
- GNOME 50 ใช้ dynamic workspaces เป็นค่าเริ่มต้น → workspace อาจถูกยุบเมื่อว่าง
- ตอนกู้คืน:
  - ใช้ index เดิมถ้ามี
  - ถ้าไม่มี ให้สร้างจนถึง index (สูงสุด เช่น 4) หรือ fallback workspace 0/ปัจจุบัน
- ไม่สลับหน้าจอผู้ใช้ไปที่ workspace นั้นโดยไม่จำเป็น — ย้ายเฉพาะหน้าต่าง

## 11) Edge cases

| กรณี | พฤติกรรม |
|---|---|
| ไม่มีไฟล์ state | เปิดแบบปกติของ Chromium |
| ไฟล์ JSON เสีย | เมิน, เริ่มใหม่, log เตือน |
| ปิดตอน maximized | เปิดมา maximized บนจอ/workspace เดิม |
| ปิดตอน fullscreen | ไม่ restore fullscreen; ใช้ normal + maximized ที่บันทึกไว้ |
| ย้ายจอแล้วปิด | ครั้งถัดไปเปิดจอใหม่ |
| ถอดจอที่บันทึกไว้ | เปิดจอหลัก + clamp ขนาด |
| เปลี่ยน resolution/scale | clamp เข้า work area |
| หน้าต่างถูก tile ครึ่งจอ | v1 เก็บเป็น geometry ปกติ; ไม่ restore tile mode |
| หลายหน้าต่าง TMB | v1 จัดการหน้าต่างแรก; ที่เหลือใช้ค่า default |
| extension เพิ่ง enable | ไม่ย้ายหน้าต่างที่เปิดอยู่ก่อนแล้ว |
| ผู้ใช้ลากหน้าต่างระหว่างบันทึก | debounce + อ่านค่าล่าสุดก่อนเขียน |
| TMB ถูก kill | state ล่าสุดที่ debounce เขียนไว้ยังใช้ได้ |

## 12) ไฟล์ที่จะเพิ่ม/แก้

### เพิ่ม

- `Extension/topbar-appgrid@local/tmb-window-state.js`
  - คลาส `TmbWindowStateController`
  - ฟังก์ชันบริสุทธิ์สำหรับคำนวณ/validate:
    - `sanitizeState(value)`
    - `resolveMonitor(saved, monitors)`
    - `clampRectToWorkArea(rect, workArea)`
    - `monitorRelativeRect(rect, monitor)`
- `tests/test-tmb-window-state.cjs`
  - ทดสอบ pure logic + ตรวจว่า extension ผูก controller จริง

### แก้

- `Extension/topbar-appgrid@local/extension.js`
  - import และสร้าง controller ใน `enable()`
  - เรียก `destroy()` ใน `disable()`
- `build/preflight-tests.sh`
  - เพิ่ม test ใหม่ในลิสต์ `node --test`
- `build/verify-usb.sh`
  - ตรวจว่าไฟล์ `tmb-window-state.js` ถูกติดตั้งใน image
  - ตรวจ marker สำคัญใน extension
- `Extension/topbar-appgrid@local/metadata.json`
  - bump version เมื่อปล่อยจริง

### ไม่แก้ใน v1

- TMB binary / Chromium source
- `App/TMA/scripts/package_tmb.sh`
- desktop entry

## 13) แผนดำเนินการ

### Phase 0 — Baseline

- ทดสอบพฤติกรรมปัจจุบันตามข้อ 3
- บันทึกผลลงเอกสารนี้ (เพิ่มหัวข้อ "ผล baseline")

### Phase 1 — Pure state module + tests

- เขียน `tmb-window-state.js` เฉพาะ logic ที่ไม่ผูก GI
- เขียน unit test:
  - parse/sanitize
  - monitor matching: id → connector → primary
  - clamp: จอเล็กกว่า, เปลี่ยน scale, พิกัดติดลบ
  - maximized ต้องไม่ทับ normal
- ยังไม่ผูกกับ extension

### Phase 2 — บันทึกอย่างเดียว

- ผูก controller เข้า extension
- เปิด TMB, ย้าย/ขยาย/สลับจอ/สลับ workspace
- ตรวจไฟล์ JSON ว่าค่าตรง
- ยังไม่ restore

### Phase 3 — กู้คืนหน้าต่างเดียว

- เพิ่ม restore ตอน map
- ทดสอบจอเดียว + สองจอ + workspace
- วัดว่าไม่มีหน้าต่างกระโดดให้เห็นเกิน 1 ครั้ง

### Phase 4 — Maximized + topology fallback

- ปิดตอน maximized
- ถอดจอ/เปลี่ยน resolution
- ตรวจ clamp และ fallback

### Phase 5 — Build + image

- `bash build/preflight-tests.sh`
- build image ใหม่
- ตรวจว่า extension + ไฟล์ใหม่เข้า `media.squashfs`
- ทดสอบบน image จริง

### Phase 6 — Optional

- หลายหน้าต่าง TMB
- tile mode (ซ้าย/ขวา)
- จำ workspace ของแต่ละหน้าต่าง

## 14) Acceptance criteria

- เปิดบนจอ 2 workspace 3 ขนาด 1280×900 offset (100,80) → เปิดใหม่ได้ค่าเดิม (±2 px)
- maximized → เปิดมา maximized จอ/workspace เดิม
- ย้าย/ขยายแล้วปิด → ครั้งถัดไปใช้ค่าใหม่ ภายใน 1 วินาทีหลังหยุดลาก
- ถอดจอที่บันทึกไว้ → เปิดจอหลัก, ไม่หลุดขอบจอ
- ไฟล์ state หาย/เสีย → เปิดได้ปกติ ไม่มี error loop
- จอเดียว → พฤติกรรมไม่แย่กว่าเดิม
- ไม่มีหน้าต่างกระโดดไปมากว่า 1 ครั้งตอนเปิด
- `build/preflight-tests.sh` ผ่าน

## 15) ความเสี่ยง

| ความเสี่ยง | ผล | มาตรการ |
|---|---|---|
| Chromium เขียนทับขนาดหลัง extension จัด | ขนาดไม่ตรง | restore หลัง settle + อาจ patch `WindowSizer` ใน phase หลัง |
| `wm_class` ไม่ใช่ `TMB` จริง | ไม่จำเลย | log ค่าจริงก่อน, fallback หลายรูปแบบ |
| extension โหลดช้ากว่าหน้าต่าง | restore ไม่ทัน | ถ้าหน้าต่าง map ก่อน enable ให้บันทึกอย่างเดียว |
| dynamic workspace ถูกยุบ | เปิดผิด workspace | fallback + สร้าง workspace ตามต้องการ |
| ผู้ใช้ลากหน้าต่างตอน restore | หน้าต่างกระโดด | ตรวจ `restoring` flag และยกเลิก restore ถ้าผู้ใช้เริ่มลาก |
| หลายจอชื่อซ้ำ/EDID ว่าง | จับจอผิด | ใช้ connector + index เป็น fallback |

## 16) สิ่งที่ไม่ทำใน v1

- ไม่จำ tab/URL เพิ่ม (TMB มี session restore อยู่แล้ว)
- ไม่บังคับ fullscreen
- ไม่จัดการ tile mode
- ไม่รองรับหลายหน้าต่างพร้อมกันแบบสมบูรณ์
- ไม่แตะ Chromium/TMB binary

## 17) คำถามที่ต้องตัดสินใจก่อนลงมือ

1. ถ้าจอที่บันทึกไว้ถูกถอด ควรเปิดจอหลักหรือจอที่ active อยู่?
2. ถ้าปิดตอน fullscreen ควรเปิด normal หรือ maximized?
3. ต้องการจำหลายหน้าต่าง TMB หรือเอาเฉพาะหน้าต่างแรก?
4. ต้องการให้จำ workspace หรือให้เปิดบน workspace ปัจจุบันเสมอ?

ค่าเริ่มต้นที่เสนอ: จอหลัก, normal, หน้าต่างแรก, จำ workspace

---

# ส่วนที่ 2 — แผนปรับปรุงความเร็วในการเปิด Chromium Apps (ยกเว้น TMB)

## 18) เป้าหมายและตัวชี้วัด

นิยาม "เปิดเร็ว" เป็น 3 ค่า:

| ตัวชี้วัด | ความหมาย |
|---|---|
| Cold start | เวลาตั้งแต่คลิกไอคอนจนเห็นหน้าแรก ครั้งแรกหลังบูต |
| Warm start | เวลาเปิดครั้งถัดไปที่ page cache ยังร้อน |
| Time to interactive | หน้าที่กดใช้งานได้จริง ไม่ใช่แค่เห็นสีพื้น |

ต้องวัดก่อนแก้ทุกครั้ง และเก็บ baseline แยกตามแอป

**ขอบเขตของส่วนนี้:** เฉพาะแอปที่ใช้ TMA/content_shell ได้แก่ TMC, TMF, TMG, TML, TMS, TMT, TMV, TMSSH
**TMB ไม่อยู่ในขอบเขต** — ไม่แตะ build flags, session restore, extensions หรือ launcher ของ TMB ในส่วนนี้

## 19) วิธีวัด

### Chromium Apps (TMC/TMF/TMG/TML/TMS/TMT/TMV/TMSSH)

- วัด timeline 4 ช่วง:
  1. กดไอคอน → launcher เริ่ม
  2. launcher → server พร้อม (health ผ่าน)
  3. server พร้อม → หน้าต่าง app ถูกสร้าง
  4. หน้าต่าง → page ready (`performance.mark('app-ready')`)
- ใช้ `strace -c -f` และ `perf stat` กับรอบ cold เพื่อดู I/O และ syscall ที่กินเวลา
- วัดซ้ำ 3 ครั้ง: cold (drop cache), warm, warm หลัง server ถูก prestart
- เก็บผลแยกแอป เพราะ TMC/TMF/TMT โหลดโมดูลมากกว่า TMG

**ผลวัดเบื้องต้นแล้ว:**

- TMG server (`node App/TMG/server/server.js`) ใช้ ~107 ms (warm, 3 ครั้ง)
- ยังไม่ได้วัด cold start / first paint ของ GUI

**ข้อสังเกตสำคัญ:** launcher ปัจจุบันเรียก `node -e fetch` เพื่อเช็ก health
ซึ่ง spawn Node ใหม่ทุกครั้ง (RAM ชั่วคราว ~50 MB และเวลา ~50–100 ms)
นี่เป็น overhead ที่ตัดได้ทันทีโดยใช้ `curl` หรือ Bash `/dev/tcp`

## 20) สาเหตุที่พบและมาตรการ

### A. ทำก่อน — ต้นทุนต่ำ เสี่ยงต่ำ

1. **แก้ permission ของไฟล์ใน bundle**
   - พบว่า TMG มีไฟล์ `600 root:root` ใน image ทำให้ CSS โหลดไม่ได้ (ดูส่วนที่ 3)
   - ไฟล์ที่อ่านไม่ได้ทำให้ทั้ง startup และฟีเจอร์พัง
   - ต้อง normalize mode ทุก bundle ก่อนติดตั้ง

2. **Prewarm page cache ตอนบูต**
   - แอปและ asset อยู่ใน USB/squashfs → การอ่านครั้งแรกช้า
   - เพิ่ม systemd oneshot (หลัง `graphical.target`) อ่านไฟล์สำคัญของ TMB/TMG/TMF ลง `/dev/null`
   - ใช้ `Nice=19`, `IOSchedulingClass=idle` ไม่ให้แย่ง boot
   - เลือกเฉพาะไฟล์ใหญ่: binary, `*.pak`, `icudtl.dat`, `*.so`, CSS/JS หลัก, ฟอนต์

3. **สร้าง font cache ล่วงหน้า**
   - TMB/TMG ใช้ Kanit + JetBrains Mono จาก bundle
   - รัน `fc-cache -f` ให้ font dir ของแอประหว่างติดตั้ง
   - ลดเวลาสแกนฟอนต์ครั้งแรก

4. **Cache static assets ให้ถูกต้อง**
   - ปัจจุบัน `router.js` ส่ง `Cache-Control: no-cache` ทุกไฟล์ → โหลดใหม่ทุกครั้ง
   - เปลี่ยนเป็น:
     - `ETag` + `Last-Modified` → 304 เมื่อไม่เปลี่ยน
     - หรือ `max-age` สูงพร้อม content hash ในชื่อไฟล์
   - ทำ precompress `.br`/`.gz` ตอน pack แล้วเสิร์ฟตาม `Accept-Encoding`

5. **เริ่ม server กับ app พร้อมกัน**
   - `run-tmg.sh` รอ health ก่อนเปิด app (~100–300 ms)
   - เปลี่ยนเป็นเปิด app ทันทีด้วยหน้า loading ที่ poll `/api/health`
   - หรือเปิดทั้งสองพร้อมกันแล้วให้หน้าเว็บ retry

6. **Lazy-load module ฝั่ง server**
   - `router.js` require โมดูลหนักทั้งหมดตั้งแต่ต้น (build, TSL compiler, TME API, game runner)
   - เปลี่ยนเป็น require ตอนใช้ครั้งแรก
   - คาดว่าลดเวลา server start ได้อีก 30–80 ms

7. **ลดงาน blocking ในหน้าแรก**
   - เพิ่ม `defer` ให้ script ที่ไม่จำเป็นต่อ first paint
   - inline CSS critical เฉพาะส่วนบน
   - ย้าย script เครื่องมือ (`syntax.js`, `spotify.js`) ไปโหลดหลัง app-ready

8. **ลด overhead ของ launcher**
   - แทนที่ `node -e fetch ...` ใน `run-*.sh` ด้วย `curl -fsS --max-time 1` หรือ Bash `/dev/tcp`
   - แทนการ parse JSON ด้วย Node ทุกครั้งด้วย `grep`/`sed` หรือ precompute ค่าที่ต้องตรวจตอน pack
   - ตัด health loop ที่ไม่จำเป็นเมื่อ server ถูก prestart ไว้แล้ว
   - ใช้ `exec "$APP"` เพื่อไม่ให้ shell ค้างเป็น parent เพิ่ม

### B. ระยะกลาง — ต้องออกแบบเพิ่ม

1. **Resident server ตอน login (รายละเอียดในส่วนที่ 4)**
   - เปิด server ของทุกแอป (ยกเว้น TMB) ตอน user session เริ่ม ผ่าน systemd user service
   - เปิดแอปแล้วเชื่อมทันที ไม่ต้องรอ spawn node
   - ปิดหน้าต่างแอปแล้ว server ต้องไม่หยุดตาม
   - หยุดเองได้จากหน้า TMC
   - ไม่ต้องมี idle timeout โดยค่าเริ่มต้น (ผู้ใช้สั่งหยุดเองผ่าน TMC)

   ค่าใช้จ่ายจริงเมื่อ server ค้างไว้ (วัดจากเครื่องจริง ขณะ idle):

   | Server | RSS | PSS | Private dirty | Threads | CPU idle |
   |---|---:|---:|---:|---:|---:|
   | TMC | 72 MB | 32.5 MB | 22.6 MB | 11 | ~0% |
   | TMF | 71 MB | 30.2 MB | 20.0 MB | 11 | ~0% |
   | TMT | 72 MB | 31.7 MB | 21.9 MB | 11 | ~0% |
   | TMG | 52–59 MB | 18–20 MB | 11 MB | 7 | ~0% |

   สรุป: server หนึ่งตัวกินจริงประมาณ **18–33 MB (PSS)**, private 11–23 MB, CPU แทบ 0%
   ถ้าค้าง 8 ตัวพร้อมกัน ประมาณ **200–230 MB (PSS)** ไม่ใช่ผลรวม RSS เพราะหน้า shared ของ Node ถูกนับครั้งเดียว

   หมายเหตุ `Threads`: เป็น OS thread ภายใน process เดียว ไม่ใช่ process แยก
   - 1 main thread (event loop)
   - 1 `DelayedTaskSche` (ตัวจัดงานดีเลย์ของ Node)
   - 5 thread ของ V8 (GC/compiler/background)
   - 4 `libuv-worker` (thread pool สำหรับ async fs/dns/crypto; สร้างเมื่อมีการใช้งาน)
   - TMG แสดง 7 เพราะยังไม่เคยสร้าง libuv pool; TMC/TMF/TMT แสดง 11 เพราะสร้างแล้ว
   - thread ใช้ stack แบบ virtual เป็นหลัก จึงไม่กิน RAM จริง 8 MB ต่อ thread; ตัวเลข PSS คือของจริง

   เมื่อเทียบกับการทำ warm TMB instance: ตัวที่รันอยู่ตอนนี้มีหลายแท็บ 35 process รวม PSS ~2.7 GB
   ดังนั้นการค้าง server ถูกกว่าการค้าง browser มาก

2. **Node snapshot / code cache**
   - Node 22 มี `--build-snapshot` / snapshot blob
   - ทำ snapshot เฉพาะ server bootstrap ที่นิ่งแล้ว
   - ต้องวัดว่าได้ผลจริงและ bundle ยังย้ายเครื่องได้

3. **TMA build/resource tuning (เฉพาะ apps)**
   - ตรวจว่า `is_official_build=true`, `symbol_level=0`, `blink_symbol_level=0` ถูกใช้ทุกแอป
   - ตัด locale/resource ที่ไม่ใช้ใน bundle ของแต่ละแอป
   - วัดว่า `optimize_webui` และฟีเจอร์ที่ปิดอยู่มีผลกับ first paint จริงหรือไม่
   - ระวัง: ทุกอย่างต้องไม่กระทบ TMB

4. **Parallel readiness**
   - ถ้า server ไม่ได้ prestart (กรณี fallback) ให้เปิดหน้าต่าง app พร้อมกับ start server
   - หน้าเว็บแสดง loading และ retry `/api/health` แทนการรอเฉย ๆ
   - ลดความรู้สึกช้าได้แม้เวลาจริงใกล้เดิม

### C. ระยะยาว — ประเมินต้นทุน/ประโยชน์

1. **Warm content_shell instance (ไม่แนะนำ)**
   - เปิดหน้าต่างแอปค้างไว้แบบซ่อนแล้วแสดงเมื่อคลิก
   - เปิดได้เกือบ instant แต่กิน RAM หลายร้อย MB ต่อแอป
   - เสี่ยงต่อ state ค้าง/หน้าค้าง และทำให้ TMC มองสถานะผิด
   - TMB ไม่อยู่ในขอบเขตนี้อยู่แล้ว

2. **เลิกใช้ HTTP server ภายใน**
   - ใช้ custom scheme + resource handler อ่านไฟล์ตรงจาก bundle
   - ตัดเวลา spawn Node และ network stack
   - งานใหญ่และกระทบสถาปัตยกรรมเดิม

3. **รวม process ของหลายแอป**
   - ไม่แนะนำ: Chromium/content_shell คนละ build/profile และเสี่ยง crash ข้ามแอป

## 21) ลำดับดำเนินการและเกณฑ์ผ่าน

| ลำดับ | งาน | เกณฑ์ผ่าน |
|---|---|---|
| 1 | แก้ permission + normalize ทุก bundle | ไม่มีไฟล์ runtime ที่ user อ่านไม่ได้ |
| 2 | วัด baseline ทุกแอป | ได้ตัวเลข cold/warm ครบ |
| 3 | ETag/precompress/static cache | เปิดครั้งที่สองไม่ดาวน์โหลดซ้ำ |
| 4 | lazy require + parallel launch | server/app พร้อมเร็วขึ้น ≥20% |
| 5 | prewarm + fc-cache | cold start เร็วขึ้น ≥15% |
| 6 | Prestart server ทุกแอปตอน login (ส่วนที่ 4) | เปิดแอปแล้วไม่ต้องรอ spawn server |
| 7 | Launcher/health-check + static cache tuning | เวลาเปิดแอปสั้นลง ≥25% จาก baseline |

ตัวเลขเป็นเป้าหมายเบื้องต้น ต้องปรับหลังวัด baseline จริง

---

# ส่วนที่ 3 — แผนแก้ TMG CSS ไม่โหลด

## 22) อาการ

เปิด TMG แล้วหน้าเว็บไม่มีสไตล์ (CSS ไม่ถูกโหลด) แต่ HTML และ JS บางส่วนยังโหลดได้

## 23) สาเหตุที่ยืนยันแล้ว

**ไฟล์ถูกติดตั้งด้วย mode `600 root:root` ทำให้ผู้ใช้ทั่วไปอ่านไม่ได้**

หลักฐานจากเครื่องจริง:

```text
$ stat -c '%a %U:%G %n' /opt/tmos/apps/tmg/public/style.css
600 root:root /opt/tmos/apps/tmg/public/style.css

$ cat /opt/tmos/apps/tmg/public/style.css
cat: ... Permission denied
```

รัน server ด้วยผู้ใช้ปกติแล้วเรียก CSS:

```text
GET /style.css        → 500
GET /app.js           → 200
GET /                 → 200
```

ไฟล์ที่กระทบใน image ปัจจุบัน:

```text
600 root:root /opt/tmos/apps/tmg/public/style.css
600 root:root /opt/tmos/apps/tmg/public/autocomplete.js
600 root:root /opt/tmos/apps/tmg/public/explorer.js
600 root:root /opt/tmos/apps/tmg/public/hot-reload.js
600 root:root /opt/tmos/apps/tmg/public/icons.js
600 root:root /opt/tmos/apps/tmg/public/preview.js
600 root:root /opt/tmos/apps/tmg/public/signature-help.js
600 root:root /opt/tmos/apps/tmg/public/usage-docs.html
```

ต้นเหตุ:

- ไฟล์ใน repo มี mode 600 ตั้งแต่ต้น
- `cp -a` และ `tar` preserve mode 600
- installer แตก tarball เป็น root → ยังเป็น `600 root:root`
- TMG รันด้วย user ปกติ → `fs.readFileSync()` ได้ EACCES → `serveStatic()` ตอบ 500

ตัว static server เองทำงานถูกต้อง: เมื่อรันจาก source ที่ผู้ใช้เป็นเจ้าของ ได้ `200 text/css` ขนาด 53,428 ไบต์

## 24) การแก้

### ระดับ repo

1. `chmod 644` ไฟล์ 8 ไฟล์ข้างต้นใน `App/TMG/public/`
2. ตรวจไฟล์อื่นทั้ง repo ที่ mode 600 แต่ควรเป็น 644:

```bash
find App -type f -name '*.css' -o -name '*.js' -o -name '*.html' | xargs -r stat -c '%a %n' | awk '$1 != 644'
```

### ระดับ pack

1. `App/TMA/scripts/prepare_app_bundle.cjs` มี `normalizeBundlePermissions()` อยู่แล้ว
   - ต้องยืนยันว่าทุก `pack.sh` เรียกใช้จริงและ appellee ทำงานหลัง copy ครบทุกไฟล์
2. เพิ่ม guard ท้าย `pack.sh` ของทุกแอป:

```bash
find "$OUT" -type d -exec chmod 755 {} +
find "$OUT" -type f -exec chmod a+r {} +
find "$OUT" -type f -perm /111 -exec chmod 755 {} +
```

3. ตรวจ mode ใน tarball ก่อน publish:

```bash
tar -tvzf "$TARBALL" | awk '$1 ~ /^-/ && substr($1,8,1) != "r" { print; bad=1 } END { exit bad }'
```

### ระดับ installer

`runtime/config/install/gnome.sh` หลังแตกแอปทั้งหมด ให้ normalize:

```bash
find "$apps_root" -type d -exec chmod 755 {} +
find "$apps_root" -type f -exec chmod a+r {} +
find "$apps_root" -type f -perm /111 -exec chmod 755 {} +
```

เหตุผล: กัน bundle เก่าหรือ bundle ที่ pack พลาด และกันแอปอื่นในอนาคต

### ระดับตรวจสอบ

1. `build/verify-usb.sh` เพิ่มตรวจ:
   - ไฟล์ใต้ `/opt/tmos/apps` ต้อง world-readable
   - `tms-desktop-capture` ควรเป็น 755 ไม่ใช่ 711
2. เพิ่ม test `tests/test-app-bundle-permissions.cjs`:
   - สแกน tarball/output ของทุกแอป
   - fail ถ้าเจอไฟล์ non-executable ที่ไม่มี world read
3. เพิ่มใน `build/preflight-tests.sh`

## 25) กรณีที่แก้ permission แล้วยังไม่โหลด

ต้องตรวจเพิ่มตามลำดับ:

1. **Port ไม่ตรง**
   - `run-tmg.sh` ตรวจ health ที่ 8652
   - `server.js` ถ้า 8652 ว่างไม่จริงจะเลื่อนไป 8653–8671
   - แต่ `tma.conf` เปิดหน้า `http://localhost:8652/` ตายตัว
   - ถ้ามี process อื่นถือ 8652 อยู่ app จะเปิดคนละ server → asset หาย
   - แนวทาง: pin port, fail fast, หรือส่ง port ที่เลือกกลับไปให้ app

2. **Cache ของ Browser**
   - ปัจจุบัน `no-cache` ควรทำให้ดึงใหม่ แต่ทดสอบด้วย hard reload

3. **CSP / network allowlist**
   - ตรวจ DevTools console ว่ามี error `Refused to load the stylesheet`
   - ปัจจุบันยังไม่พบ CSP ที่บล็อก same-origin CSS

4. **Path/ชื่อไฟล์**
   - `index.html` อ้าง `style.css` แบบ relative → `/style.css`
   - ตรวจว่าไม่มี reverse proxy หรือ base path แทรก

## 26) เกณฑ์ผ่าน TMG CSS

- ผู้ใช้ปกติเปิด TMG แล้ว CSS โหลด `200 text/css`
- DevTools ไม่มี error 404/500/blocked สำหรับ CSS
- ไฟล์ทั้ง 8 ไฟล์โหลดได้
- ฟีเจอร์ที่พึ่ง `explorer.js`, `preview.js`, `autocomplete.js` ทำงาน
- image ใหม่ผ่าน `verify-usb` โดยไม่มีไฟล์ non-world-readable
- test ใหม่ผ่านใน `preflight-tests.sh`

## 27) ลำดับงาน TMG CSS

1. `chmod 644` ไฟล์ใน repo
2. เพิ่ม normalization ใน pack + installer
3. เพิ่ม test + verify
4. rebuild TMG bundle
5. rebuild image
6. ทดสอบด้วย user ปกติ: เปิด TMG, ตรวจ CSS, ตรวจ Console
7. ตรวจแอปอื่นว่าไม่มี permission regression

---

# ส่วนที่ 4 — แผน Resident Server + Lifecycle (ทุกแอป ยกเว้น TMB)

## 28) พฤติกรรมที่ต้องการ

1. **server เปิดค้างไว้ตั้งแต่ boot** (ความหมายจริงคือตอน user session เริ่ม เพราะ server รันด้วย user และต้องมี `XDG_RUNTIME_DIR`)
2. **ปิดหน้าต่าง/ทุกหน้าแล้ว server ต้องไม่หยุดตาม**
3. **สั่งหยุด server ได้จากหน้า TMC เหมือนเดิม**
4. **ถ้า server ไม่ทำงาน แล้วเปิดแอป → launcher ต้องเปิด server ก่อนเหมือนเดิม**
5. **ปรับความเร็วในการเปิดเฉพาะ Chromium Apps ยกเว้น TMB**

## 29) สถาปัตยกรรม

```text
systemd --user
  ├─ tmos-tmc-server.service      :8650
  ├─ tmos-tmf-server.service      :8651
  ├─ tmos-tmg-server.service      :8652
  ├─ tmos-tml-server.service      :8653
  ├─ tmos-tms-server.service      :8654
  ├─ tmos-tmt-server.service      :8655
  ├─ tmos-tmv-server.service      :8656
  └─ tmos-tmssh-server.service    :8657

แอปแต่ละตัว (run-*.sh)
  ├─ ตรวจ health
  ├─ ถ้าไม่ทำงาน → systemctl --user start
  ├─ ถ้า systemd ไม่มี → spawn แบบ detached (fallback)
  └─ exec app binary

หน้าต่างแอป (content_shell)
  └─ ปิดได้โดยไม่กระทบ systemd service

TMC
  ├─ อ่านสถานะจาก systemd + process scan
  ├─ Stop  → systemctl --user stop + ปิดหน้าต่าง
  └─ Start → systemctl --user start + รอ health
```

หลักการ: **server เป็นของ systemd ไม่ใช่ลูกของหน้าต่าง**

## 30) Port map และการ bind

| App | Port | หมายเหตุ |
|---|---:|---|
| TMC | 8650 | `127.0.0.1` อยู่แล้ว |
| TMF | 8651 | ตรวจ build-id/API revision |
| TMG | 8652 | **ปัจจุบัน bind ทุก interface ต้องแก้เป็น 127.0.0.1** |
| TML | 8653 | |
| TMS | 8654 | ต้องมี `TMS_KMS_PREVIEW_SOCKET`, `TMS_KMS_OVERLAY_SOCKET` |
| TMT | 8655 | `TMT_DATA_DIR`, log ผ่าน journal |
| TMV | 8656 | `TMV_DATA_DIR` |
| TMSSH | 8657 | `TMSSH_DATA_DIR` |

ข้อกำหนด:

- ทุก server bind `127.0.0.1` เท่านั้น
- ใช้ port ตายตัว; ถ้า port ถูกใช้งานอยู่ ให้ service fail แล้วรายงาน ไม่สแกนข้าม port
- launcher ต้องไม spawn server ตัวที่สองเมื่อ port ไม่ว่าง

## 31) systemd user units

ชื่อ unit: `tmos-<app>-server.service`

ตัวอย่าง TMF:

```ini
[Unit]
Description=TMOS TMF backend
Documentation=file:///opt/tmos/apps/tmf

[Service]
Type=exec
WorkingDirectory=/opt/tmos/apps/tmf
Environment=TMF_PORT=8651
ExecStart=/usr/bin/node --experimental-default-type=module /opt/tmos/apps/tmf/src/index.js
Restart=on-failure
RestartSec=2
TimeoutStopSec=15
KillMode=control-group
NoNewPrivileges=yes

[Install]
WantedBy=default.target
```

หมายเหตุต่อแอป:

- **TMC**: `src/index.js`, `TMC_PORT=8650`
- **TMG**: `server/server.js`, `TMG_PORT=8652`, `TMG_HOME=%h/.tmg-studio`
- **TML**: `src/index.js`, `TML_PORT=8653`
- **TMS**: `src/index.js`, `TMS_PORT=8654`
  - `TMS_KMS_PREVIEW_SOCKET=%t/tms-kms-preview-%U.sock`
  - `TMS_KMS_OVERLAY_SOCKET=%t/tms-kms-overlay-%U.sock`
  - ต้องมี `/usr/bin/ffmpeg` และ `tmos-tms-kms` พร้อมก่อน start
- **TMT**: `src/index.js`, `TMT_PORT=8655`, `TMT_DATA_DIR=%h/.tmt`
- **TMV**: `server.js`, `TMV_DATA_DIR=%h/.local/share/tmv`
  - ต้องมี ffmpeg/ffprobe/ffplay และ VA-API พร้อม
- **TMSSH**: `src/index.js`, `TMSSH_DATA_DIR=%h/.tmssh`

การติดตั้ง:

- เก็บ unit ใน repo ที่ `runtime/config/gnome/etc/systemd/user/`
- image build copy ทั้ง tree ไปที่ `/etc/systemd/user/`
- เปิดใช้กับทุก user ด้วย symlink ใน `/etc/systemd/user/default.target.wants/`
- หลังติดตั้ง/อัปเดต: `systemctl --user daemon-reload`
- ตรวจ syntax ด้วย `systemd-analyze verify`

ข้อควรระวัง:

- user service จะเริ่มตอน user login ไม่ใช่ก่อน login
- TMS/TMV ที่ต้องใช้ GPU/ffmpeg ควรมี `After=` dependency ที่เหมาะสมหรือ retry
- TMT/TMSSH เดิมใช้ `log_sink`; เมื่ออยู่ใต้ systemd ให้เขียน stdout ลง journal แทน

## 32) Launcher flow ใหม่

ทุก `run-*.sh` ใช้รูปแบบเดียวกัน:

```bash
ensure_server() {
  local app=$1 unit=$2 base=$3
  if health "$base"; then return 0; fi
  if systemctl --user cat "$unit" >/dev/null 2>&1; then
    systemctl --user start "$unit" || true
  else
    start_detached_fallback "$app"
  fi
  for _ in $(seq 1 100); do
    health "$base" && return 0
    sleep 0.05
  done
  return 1
}
ensure_server tmf tmos-tmf-server.service http://127.0.0.1:8651 || die "TMF server is not ready"
exec "$APP"
```

กติกา:

- `health` ใช้ `curl -fsS --max-time 1` หรือ Bash `/dev/tcp` — **ห้าม spawn `node -e fetch`**
- ถ้า systemd unit มีอยู่แต่ถูก stop ไว้ → `systemctl --user start` เปิดให้อัตโนมัติ
- ถ้า systemd ไม่มี (รันจาก source/dev) → spawn แบบ `setsid nohup` แล้วเขียน PID file
- launcher ต้อง `exec` app เพื่อไม่ทิ้ง shell parent
- ไม่มี trap ที่ไป kill server
- lock ของ UI/single-instance ยังคงอยู่ แต่ lock ของ server เปลี่ยนเป็นของ systemd

## 33) Lifecycle changes

### `App/TMA/scripts/managed_app_lifecycle.sh`

- `tmos_managed_cleanup` ต้อง **ไม่เรียก `app-process.cjs stop` แบบเหมารวม**
- เปลี่ยนเป็นหยุดเฉพาะ UI/launcher หรือไม่ทำอะไรถ้า server อยู่ใต้ systemd
- คง logic กันเปิดซ้ำ (launch lock / instance lock)

### `App/TMC/src/app-process.cjs`

- แยก target เป็น `server`, `ui`, `launcher`
- `planStopApp` ในโหมด systemd:
  - ไม่ kill server process ตรง ๆ
  - ให้ TMC เรียก `systemctl --user stop` แทน
- คง process scan ไว้เป็น fallback และใช้ปิดหน้าต่าง
- เพิ่มแอปที่ขาด: `tmf`, `tmt`, `tmssh`

### run scripts

- ลบการ kill server ตอนจบ
- TMF/TMT ที่ใช้ `nohup` อยู่แล้วให้คงพฤติกรรม detached
- TMC/TMG/TML/TMS/TMV/TMSSH เปลี่ยนจาก background child เป็น systemd หรือ detached fallback

## 34) TMC changes

### API

- `GET /api/services`
  - เพิ่ม `systemdUnit`, `systemdState`, `serverState`, `canStart`, `canStop`
  - รวมข้อมูลจาก `systemctl --user show -p ActiveState,MainPID,ExecMainStatus` กับ process scan
- `POST /api/services/start`
  - `systemctl --user start <unit>`
  - รอ health แล้วตอบผล
- `POST /api/services/stop`
  - `systemctl --user stop <unit>`
  - ปิดหน้าต่างแอปด้วย process scan (ไม่ kill server ซ้ำ)
- `POST /api/services/restart` (ทางเลือก)
- คงการตรวจ Origin และ JSON content-type

### UI

- ปุ่มเดิม “Kill” → เปลี่ยนเป็น “Stop server” หรือคงชื่อแต่ทำงานผ่าน systemd
- แสดงสถานะ:
  - `Server: Running (systemd)` + PID
  - `Server: Stopped`
  - `Server: Unavailable` + error
- เพิ่มปุ่ม Start สำหรับกรณีที่ผู้ใช้สั่งหยุดไปแล้ว
- ถ้า TMC ถูกสั่ง stop จากหน้า TMC เอง หน้าเว็บจะหายไปพร้อม server — เป็นพฤติกรรมที่ยอมรับได้

## 35) Startup improvements (เฉพาะ apps ยกเว้น TMB)

เมื่อ server เป็น resident แล้ว:

1. **ตัดเวลา spawn Node ทั้งหมด** — server พร้อมอยู่แล้ว
2. **ตัด `node -e fetch` health check** — ใช้ `curl`/`/dev/tcp` ลด ~50–100 ms ต่อ launch
3. **ลด health polling** — ตรวจครั้งเดียวแล้ว `exec` app
4. **Static cache/ETag/precompress** — โหลดหน้าเร็วขึ้นในครั้งถัดไป
5. **Lazy JS + critical CSS** — first paint เร็วขึ้น
6. **Prewarm page cache + fc-cache** — cold start หลังบูตเร็วขึ้น
7. **TMA resource tuning** — ตัด locale/PAK ที่ไม่ใช้, ตรวจ build flags
8. **ไม่ทำกับ TMB** — TMB มีแผนแยกและไม่อยู่ในขอบเขตนี้

## 36) Edge cases

| กรณี | พฤติกรรม |
|---|---|
| ผู้ใช้กด Stop ใน TMC | server หยุด + หน้าต่างปิด; เปิดแอปครั้งถัดไป launcher start ให้ |
| server crash | systemd `Restart=on-failure`; launcher รอ health |
| ปิดหน้าต่างสุดท้าย | server ยังทำงาน |
| เปิดแอปซ้ำ | ใช้ server ตัวเดิม + lock UI |
| port ถูกใช้งานอยู่ | unit fail, TMC แสดง error, launcher ไม่ spawn ซ้ำ |
| systemd ไม่มี (dev) | fallback spawn detached |
| bundle อัปเดต | restart unit; ตรวจ version/API revision ก่อนใช้ |
| logout/login | user services หยุดตอน logout และเริ่มใหม่ตอน login |
| TMC ถูก stop จากตัวเอง | หน้า TMC ปิด; เปิดใหม่แล้ว start server เอง |
| RAM ไม่พอ | 8 servers ~200–230 MB PSS; ถ้าจำเป็นให้เริ่มเฉพาะบางแอป |

## 37) ไฟล์ที่ต้องเพิ่ม/แก้

### เพิ่ม

- `runtime/config/gnome/etc/systemd/user/tmos-tmc-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tmf-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tmg-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tml-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tms-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tmt-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tmv-server.service`
- `runtime/config/gnome/etc/systemd/user/tmos-tmssh-server.service`
- `App/TMA/scripts/app_server_systemd.sh` (helper: ensure/start/health)
- `tests/test-app-server-systemd.cjs`
- `tests/test-app-server-lifecycle.cjs`

### แก้

- `App/TMC/run-tmc.sh`
- `App/TMF/run-tmf.sh`
- `App/TMG/run-tmg.sh`
- `App/TML/run-tml.sh`
- `App/TMS/run-tms.sh`
- `App/TMT/run-tmt.sh`
- `App/TMV/run-tmv.sh`
- `App/TMSSH/run-tmssh.sh`
- `App/TMA/scripts/managed_app_lifecycle.sh`
- `App/TMC/src/app-process.cjs`
- `App/TMC/src/services.js`
- `App/TMC/src/index.js`
- `App/TMC/web/js/servers.js`
- `App/TMC/web/css/servers.css`
- `runtime/config/install/gnome.sh` (ติดตั้ง unit + enable + daemon-reload)
- `build/build-usb.sh` (copy unit tree)
- `build/verify-usb.sh` (ตรวจ unit/ไฟล์)
- `build/preflight-tests.sh` (เพิ่ม test)

### ไม่แก้

- TMB ทั้งหมด
- `App/TMA/scripts/build_tmb.sh`
- TMB launcher/desktop entry

## 38) แผนทดสอบและเกณฑ์ผ่าน

### Automated

- `systemd-analyze verify` ผ่านทุก unit
- test ตรวจ port map, `WantedBy=default.target`, `Restart=on-failure`
- test ตรวจว่า `tmos_managed_cleanup` ไม่ kill server
- test ตรวจว่า launcher ใช้ `curl`/`/dev/tcp` ไม่ spawn `node -e fetch`
- test ตรวจ TMC API มี start/stop และไม่ kill server ซ้ำในโหมด systemd
- `verify-usb` ตรวจ unit ถูกติดตั้งและ enable

### Manual

1. login → `systemctl --user status tmos-*-server` ต้อง active ทุกตัว
2. เปิด TMF → หน้าต่างขึ้นโดยไม่มีการ spawn Node ใหม่ (PID server เดิม)
3. ปิดหน้าต่าง TMF → server PID เดิมยังอยู่
4. เปิด TMF ใหม่ → ใช้ server เดิม เปิดเร็วขึ้น
5. TMC → Stop TMF → server หยุด, หน้าต่างปิด
6. เปิด TMF ใหม่ → launcher start server ก่อน แล้วเปิดหน้าต่าง
7. kill server ด้วยมือ → systemd restart ภายใน 2–3 วินาที
8. logout/login → server กลับมาทำงาน
9. วัดเวลาเปิดแอปเทียบ baseline ทุกตัว
10. ตรวจว่า TMB ไม่ได้รับผลกระทบ

### เกณฑ์ผ่าน

- ปิดหน้าต่างแล้ว server ยังอยู่ 100%
- เปิดแอปเมื่อ server หยุด → server ถูก start และแอปเปิดได้
- TMC Stop ได้จริงและสถานะตรง
- เปิดแอปเร็วขึ้น ≥25% จาก baseline (เป้าหมายเบื้องต้น)
- ไม่มี port conflict และทุก server bind `127.0.0.1`
- RAM เพิ่มไม่เกิน ~230 MB PSS สำหรับ 8 servers

## 39) ลำดับดำเนินการ

1. เพิ่ม systemd units + helper + ติดตั้งในเครื่องทดสอบ
2. เปลี่ยน launcher ทีละแอป (เริ่ม TMG ซึ่งง่ายสุด)
3. เปลี่ยน lifecycle ไม่ให้ kill server
4. ขยาย TMC ให้รู้จัก 8 แอป + start/stop ผ่าน systemd
5. ตัด overhead health check และทำ static cache
6. วัด baseline/หลังแก้
7. build image + ทดสอบทั้ง boot/login/logout
8. อัปเดตเอกสารและ `verify-usb`

---

# ส่วนที่ 5 — KMS capture ยังใช้ไม่ได้ (หลักฐานจาก /home/timeandtime/TEST1)

## 40) หลักฐานที่พบ

`/home/timeandtime/TEST1` คือ root filesystem ที่ mount ไว้ มี journal และ log ของ TMS:

```text
TEST1/var/log/journal/.../system.journal
TEST1/home/test/.tms-stream/logs/tms.log
```

journal ตอน boot:

```text
Nov 20 22:22:46 test tms-kms-broker[661]: KMS capture plane selection failed:
connector=393 crtc=152 crtc_fb=412 planes=18 compatible=6 active=2
exported=2 primary=1 details=[
  35{mask=1,state=152/412,props=0/0,type=1}
  65{mask=1,state=0/0,props=0/0,type=0}
  95{mask=1,state=0/0,props=0/0,type=0}
  125{mask=1,state=0/0,props=0/0,type=0}
  135{mask=1,state=0/0,props=0/0,type=0}
  145{mask=1,state=152/410,props=0/0,type=2}
]
```

`tms.log`:

```text
DRM/KMS media engine stopped unexpectedly
{"code":1,"signal":null,
 "message":"TMS KMS media: Plane metadata or DMA-BUF export failed"}
```

## 41) วิเคราะห์ตัวเลข

- `crtc=152`, `crtc_fb=412`
- plane `35` type=1 (primary) state `152/412` → ตรงกับ CRTC และ framebuffer
- plane `145` type=2 (cursor) state `152/410`
- `primary=1` และ `exported=2`

แปลว่า:

1. **หา primary plane เจอแล้ว**
2. **export DMA-BUF สำเร็จแล้ว 2 planes**
3. error ไม่ใช่ "Active primary plane was not found"

ในโค้ด `App/TMS/src/kms/tms-kms-broker.c` เงื่อนไข fail คือ:

```c
if (result || !primary || !r->plane_count)
```

เมื่อ `primary=1` และ `plane_count=2` แปลว่า `result != 0`
และข้อความ `Plane metadata or DMA-BUF export failed` ก็ตรงกับ path นี้

`result` ถูกตั้งเป็น `-1` ได้จาก:

- `export_plane()` คืน `-1` ระหว่าง export
- `plane_snapshot_unchanged()` คืน `false`

เนื่องจาก `exported=2` แปลว่า export ผ่านทั้งสอง planes ที่ active
สาเหตุที่เป็นไปได้สูงสุดคือ **`plane_snapshot_unchanged()` fail**

## 42) สาเหตุที่เป็นไปได้สูง

`plane_snapshot_unchanged()` เก็บ **ทุก property** ของ plane แล้วเปรียบเทียบค่าก่อน/หลัง export:

```c
before->property_values[i] == after->property_values[i]
```

property บางตัวเปลี่ยนทุกเฟรมหรือทุกคำขอ เช่น:

- fence (`IN_FENCE_FD`, `OUT_FENCE_PTR`)
- damage clips / blob properties
- timestamp หรือ property ชั่วคราวของ compositor

ทำให้ snapshot ที่จริงถูกต้องถูกปฏิเสธ เพราะ property ที่ไม่เกี่ยวกับภาพเปลี่ยนระหว่างอ่าน

นอกจากนี้ยังพบความไม่สอดคล้องอีกจุด:

- passแรกกรอง `cursor` ออก
- passที่สอง (`export_plane`) **ไม่ได้กรอง cursor**
- จึงเห็น `exported=2` ซึ่งรวม plane 145 (cursor)

## 43) แผนแก้

### A. ลดความเข้มของ consistency check

เปรียบเทียบเฉพาะ property ที่มีผลกับภาพ:

- `CRTC_ID`
- `FB_ID`
- `SRC_X`, `SRC_Y`, `SRC_W`, `SRC_H`
- `CRTC_X`, `CRTC_Y`, `CRTC_W`, `CRTC_H`
- `rotation`
- `alpha`
- `zpos`
- `COLOR_ENCODING`, `COLOR_RANGE`

ไม่เปรียบเทียบ:

- fence
- blob/damage
- property ที่เป็นค่าชั่วคราว

หรือถ้าต้องการคงการตรวจทั้งหมด ให้เปลี่ยนเป็น retry:

```text
อ่าน snapshot
export
อ่าน snapshot อีกครั้ง
ถ้าไม่ตรง → ลองใหม่สูงสุด 3 ครั้ง
```

### B. กรอง cursor ให้สม่ำเสมอ

- passที่สองต้องข้าม `DRM_PLANE_TYPE_CURSOR` เหมือน passแรก
- ตัดสินใจว่าต้องการ cursor ในภาพหรือไม่
  - ถ้าไม่ต้อง: ข้ามทั้งสอง pass
  - ถ้าต้องการ: export แยกและไม่นำมาเป็นเงื่อนไข fail ของ primary

### C. เพิ่ม diagnostic

เมื่อ snapshot ไม่ตรง ให้ log ว่า property ใดเปลี่ยน:

```text
plane=35 prop=IN_FENCE_FD before=... after=...
```

เพื่อยืนยันสมมติฐานและกัน regression

### D. Retry ทั้ง capture

- ลอง capture ใหม่ 2–3 ครั้งก่อนคืน error
- รอ vblank ระหว่างครั้ง
- ผู้ใช้จะไม่เห็น error ชั่วขณะจากการขยับเมาส์

## 44) ไฟล์/ทดสอบ/เกณฑ์ผ่าน

### แก้

- `App/TMS/src/kms/tms-kms-broker.c`
  - stable property list
  - cursor filter ใน export loop
  - optional retry
  - diagnostic log
- `tests/test-tms-kms-plane-selection.cjs`
  - เพิ่มเคส snapshot เปลี่ยนเฉพาะ fence
  - เคส cursor plane
  - เคส retry
- `build/build-tms-kms-rpm.sh` (ไม่ต้องแก้ logic แต่ build ใหม่)
- `build/verify-usb.sh` (ตรวจ marker)

### ทดสอบจริง

- i915 Alder Lake-N (จาก TEST1: device 46d1)
- ขยับเมาส์ระหว่าง capture
- เปลี่ยนหน้าต่าง/ภาพเคลื่อนไหว
- ตรวจ journal ว่าไม่มี `plane selection failed`
- ตรวจ TMS preview ว่าเห็นภาพจริง

### เกณฑ์ผ่าน

- ไม่มี `KMS capture plane selection failed` ใน journal
- `tms.log` ไม่มี `Plane metadata or DMA-BUF export failed`
- TMS แสดง preview ได้
- ไม่มี DMA-BUF leak (fd count stable)
- ทดสอบซ้ำ 10 ครั้งผ่านทั้งหมด

---

# ส่วนที่ 6 — GNOME extension: Apps style, สี่เหลี่ยมทั้งหมด, รหัสผ่าน, topbar menu กลางจอ

## 45) สิ่งที่ต้องการ

1. เปลี่ยนพื้นหลังทุกส่วนของ GNOME Shell จากแบบโปร่งใส เป็น **Apps style**
2. ทำ **มุมเหลี่ยมทุกส่วน** (`border-radius: 0`)
3. ช่องกรอกรหัสผ่านต้องเป็น **สี่เหลี่ยม** และมี **ระยะห่างระหว่างจุด** ชัดเจน
4. เมนู top bar เมื่อกด ให้ **อยู่ตรงกลางจอ**

## 46) สภาพปัจจุบันและสาเหตุ

### พื้นหลังโปร่งใส + มุมโค้ง

`Extension/topbar-appgrid@local/stylesheet.css` ตั้งใจใช้:

```css
background-color: transparent !important;
border-radius: 18px;
border-radius: 12px;
border-radius: 10px;
border-radius: 999px;
```

กับ popup, quick settings, dialog, entry, calendar, notification, tray และอื่น ๆ
จึงไม่ตรงกับ Apps style ที่ใช้พื้นทึบ + มุมเหลี่ยม

### ช่องรหัสผ่านไม่เป็นสี่เหลี่ยม/ไม่ห่าง

- CSS ยังใส่ `border-radius: 12px` ให้ `.login-dialog-prompt-entry`
- `.login-dialog-prompt-layout` ยัง `border-radius: 18px`
- พื้นหลังยังโปร่งใส
- `metadata.json` มีแค่:

```json
"session-modes": ["user", "unlock-dialog"]
```

**ไม่มี `"gdm"`** → extension ไม่โหลดบนหน้า login ของ GDM
ดังนั้นการตั้ง `set_password_char(0x25AA)` และ letter spacing จึงไม่มีผลบนหน้า login
(มีผลเฉพาะ unlock dialog หลัง login)

ตรวจแล้วว่า GNOME 50 มี `_passwordEntry` จริง (`libshell-18.so`)
ดังนั้นชื่อ property ไม่ใช่ปัญหา

### เมนู top bar ไม่อยู่กลางจอ

GNOME `PopupMenu`/`BoxPointer` วางเมนูตาม source actor (ปุ่มบน top bar)
extension ยังไม่มี logic ย้ายตำแหน่ง จึงเปิดชิดปุ่มเดิม

## 47) Design tokens (Apps style)

ยึดจาก CSS ของ TMC/TMF:

| บทบาท | ค่า |
|---|---|
| พื้นฐาน | `#151515` |
| พื้นผิว panel/menu | `#171717` |
| ปุ่ม/control | `#202020` |
| hover/selected | `#292929` |
| border | `#303030` / `#383838` |
| accent | `#ff7900` / `#ff8a22` |
| ข้อความหลัก | `#eee` |
| ข้อความรอง | `#aaa` / `#888` |
| radius | `0` |
| shadow | `none` |

กติกา:

- ห้ามใช้ `background-color: transparent` กับพื้นผิวที่ผู้ใช้อ่าน
- ใช้ `background-image: none`
- ทุก container/button/entry/dialog ใช้ `border-radius: 0`
- ขอบ 1px, ไม่มีเงา
- ไอคอน/ข้อความยังคงสีขาว/เทาตามเดิม

ข้อยกเว้น (ถ้าจำเป็น): รูป avatar ผู้ใช้และจุดสถานะวงกลม
ถ้าต้องการ "เหลี่ยมทุกส่วน" จริง ให้ตั้ง 0 ทั้งหมดและระบุข้อยกเว้นในเอกสาร

## 48) แผนแก้ CSS

1. เพิ่ม block กลางท้ายไฟล์:

```css
.tmos-shell-theme.tmos-shell-theme *,
.tmos-shell-theme.tmos-shell-theme *:hover,
.tmos-shell-theme.tmos-shell-theme *:focus {
    border-radius: 0 !important;
}
```

2. เปลี่ยนทุก `background-color: transparent !important` ของพื้นผิวเป็นสีตาม token
3. ลบ `border-radius` ที่ไม่ใช่ 0 ทั้งไฟล์
4. ตรวจกลุ่มต่อไปนี้ทีละกลุ่ม:
   - `.popup-menu-content`
   - `.quick-settings`
   - `.quick-toggle-menu`
   - `.popup-sub-menu`
   - `.modal-dialog`, `.prompt-dialog`
   - `.app-folder-dialog`, `.app-folder-dialog-container`
   - `.calendar`, `.message-list`, `.message`
   - `.login-dialog-prompt-layout`, `.login-dialog-prompt-entry`
   - `.login-dialog-button`, `.modal-dialog-button`
   - `.quick-toggle`, `.quick-menu-toggle`
   - `.tmos-topbar-popup`
   - tray menus / `tmos-input-source-popup`
   - notification banner / OSD
5. ตรวจว่า selector specificity ไม่ถูก GNOME theme ทับ
   - ใช้ `.tmos-shell-theme.tmos-shell-theme` นำหน้าเหมือนเดิม
6. ทดสอบว่าไม่มีพื้นหลังโปร่งใสเหลือใน surface ที่กำหนด

## 49) แผนแก้ช่องรหัสผ่าน

1. เพิ่ม `"gdm"` ใน `metadata.json`:

```json
"session-modes": ["user", "unlock-dialog", "gdm"]
```

2. ตรวจว่า GDM โหลด extension
   - system-wide `enabled-extensions` มีอยู่แล้ว
   - ตรวจ log ของ gnome-shell ตอน GDM ว่า extension ไม่ error
3. ปรับ `_stylePasswordEntry(entry)`:
   - ตั้ง `password-char` เป็น `0x25AA` (square)
   - ตั้ง Pango letter spacing เป็น **6–8 px** (เดิม 4)
   - เรียกซ้ำเมื่อ `notify::text` / `notify::password-char` เพราะ St อาจ reset attributes
   - ถ้า glyph ไม่มีในฟอนต์ ให้ fallback `0x25A0` หรือ `0x25FC`
4. ปรับ CSS:
   - `.login-dialog-prompt-layout` → radius 0, พื้น `#171717`, ขอบ `#303030`
   - `.login-dialog-prompt-entry` → radius 0, พื้น `#202020`, ขอบ `#303030`, padding 12–14px
   - เพิ่ม `letter-spacing` ถ้า St รองรับ; ถ้าไม่ ให้พึ่ง Pango
5. ทดสอบ 2 จุด:
   - หน้า login ของ GDM
   - หน้า unlock หลัง login

### 49.1) GDM page (หน้า login) — ต้องรวมเข้าไปด้วย

การเพิ่ม `"gdm"` ใน `session-modes` อย่างเดียว **ไม่พอ**
เพราะ `enable()` ปัจจุบันเรียก `requireExtensionContracts()` และแตะ object ที่มีเฉพาะ user session:

- `Main.overview._overview.controls`
- `Main.panel.statusArea`
- `Main.layoutManager.panelBox`
- `dateMenu`, `messageTray`, `tray`
- wallpaper/overview/screencast

ถ้า object เหล่านี้ไม่มีใน GDM extension จะ throw แล้วไม่โหลดทั้งตัว
ทำให้ CSS และ password styling ไม่ทำงานบนหน้า login

แผนแก้:

1. ย้าย GDM branch ไปไว้ **ก่อน** `requireExtensionContracts()`:

```js
enable() {
    if (Main.sessionMode.currentMode === 'gdm') {
        this._enableGdm();
        return;
    }
    // ... user session เดิม ...
}
```

2. `_enableGdm()` ทำเฉพาะสิ่งที่หน้า login ต้องใช้:
   - เพิ่ม class `tmos-shell-theme` ให้ `Main.layoutManager.uiGroup`
   - override `AuthPromptModule.AuthPrompt.prototype._init` เพื่อเรียก `_stylePasswordEntry`
   - ไม่แตะ overview, panel, tray, wallpaper, notification, screencast
   - ไม่เขียน Settings panel override ลง home ของ gdm
3. `disable()` ต้องรองรับโหมด GDM:
   - remove class
   - clear injection manager
   - ไม่เรียก object ที่ไม่มี
4. CSS ต้องครอบ surface ของ GDM:
   - `.login-dialog`
   - `.login-dialog-user-list`
   - `.login-dialog-user-list-item`
   - `.login-dialog-prompt-layout`
   - `.login-dialog-prompt-entry`
   - `.login-dialog-button`
   - `.login-dialog-not-listed-button`
   - `.login-dialog-auth-list`
   - `.login-dialog-banner`
   - `.login-dialog-logo`
5. ตรวจว่า GDM โหลด extension:
   - system-wide `enabled-extensions` มี `topbar-appgrid@local`
   - `metadata.json` มี `"gdm"`
   - เพิ่ม log marker ตอน `_enableGdm()` เช่น `log('topbar-appgrid: GDM theme enabled')`
   - ตรวจ `journalctl -u gdm` ว่าไม่มี extension error และเห็น marker
6. ทดสอบจริง:
   - logout ไป GDM → ช่องรหัสเป็นสี่เหลี่ยม จุดห่างกัน
   - ปุ่ม/กล่อง login มุมเหลี่ยม พื้นทึบ
   - login เข้า user → styling เดิมยังทำงาน
   - lock screen → styling เหมือน GDM

ข้อควรระวัง:

- GDM รันด้วย user `gdm`; อย่าเขียนไฟล์ลง home ของ gdm โดยไม่จำเป็น
- `Main.sessionMode.currentMode` ใน GDM คือ `'gdm'`
- ถ้าใช้ `Main.sessionMode.isGreeter` ให้ตรวจว่า GNOME 50 มี property นี้จริง ไม่เช่นนั้นใช้ `currentMode`
- ห้ามให้ GDM branch ไปแตะ `Main.overview` ก่อน branch

### 49.2) หน้ายืนยัน sudo / polkit

หมายเหตุ: `sudo` ใน terminal เป็นข้อความล้วน แก้ UI ไม่ได้
หน้าที่มีหน้าต่างจริงคือ **polkit authentication dialog** ที่เด้งเมื่อเรียก `pkexec`
(เช่น ปุ่มติดตั้ง/อัปเดตใน TMC/TMG)

สภาพปัจจุบัน:

- CSS มี `.prompt-dialog` แต่ยัง:
  - `background-color: transparent`
  - `border-radius: 18px`
- `.prompt-dialog-password-entry` ยัง:
  - พื้นโปร่งใส
  - `border-radius: 12px`
- extension ยัง style เฉพาะ `AuthPrompt` ไม่ได้ style `AuthenticationDialog` ของ polkit
- ช่องรหัสจึงไม่ได้ glyph สี่เหลี่ยม/ระยะห่างเหมือนหน้า login

แผนแก้:

1. import โมดูล polkit:

```js
import * as PolkitAgentModule from
    'resource:///org/gnome/shell/ui/components/polkitAgent.js';
```

2. override `AuthenticationDialog.prototype._init`:

```js
overrideMethod(this._injections,
    PolkitAgentModule.AuthenticationDialog.prototype, '_init', original =>
    function (...args) {
        const result = original.apply(this, args);
        _stylePasswordEntry(this._passwordEntry);
        return result;
    });
```

3. เรียก `_stylePasswordEntry` ซ้ำเมื่อ `notify::text` เพราะ dialog เรียก `set_text('')`
   หลายครั้งตอน retry/ผิดรหัส
4. CSS:
   - `.prompt-dialog` → พื้น `#171717`, ขอบ `#303030`, radius 0, ไม่มี shadow
   - `.prompt-dialog-password-entry` → พื้น `#202020`, ขอบ `#303030`,
     radius 0, padding 12–14px
   - `.prompt-dialog-error-label` → สี `#ff8b72`
   - `.prompt-dialog-info-label` → สี `#aaa`
   - `.polkit-dialog-user-layout` → จัดกลาง, ไม่มีพื้นโปร่งใส
   - `.user-icon` →  container สี่เหลี่ยม (ถ้าต้องการเหลี่ยมทุกส่วน)
   - `.modal-dialog-button` → พื้น `#202020`, radius 0
5. ทดสอบ:
   - รัน `pkexec /usr/bin/true` จาก user session
   - ตรวจว่าหน้าต่างเป็นสี่เหลี่ยม พื้นทึบ
   - ช่องรหัสเป็นจุดสี่เหลี่ยมและมีระยะห่าง
   - ใส่รหัสผิด → ยังจัดรูปแบบเดิม
   - ใส่รหัสถูก → dialog ปิดปกติ
   - กด Cancel → ไม่มีผลข้างเคียง
6. เพิ่ม test:
   - extension import `polkitAgent.js`
   - มี `AuthenticationDialog.prototype._init`
   - CSS มี `.prompt-dialog` และ `.prompt-dialog-password-entry` ที่ radius 0
   - ไม่มี `background-color: transparent` ใน `.prompt-dialog`

ข้อควรระวัง:

- `AuthenticationDialog` สร้าง `_passwordEntry` หลัง `super._init()`
 所以要 style **หลัง** `original.apply()` เท่านั้น
- อย่าใช้ `Main.sessionMode.currentMode === 'gdm'` กับ polkit dialog
  เพราะ polkit ทำงานใน user session
- ถ้าเป็น `sudo` ใน terminal จะไม่เห็นผล เพราะไม่ได้ผ่าน GNOME Shell

## 50) แผนจัดเมนู top bar ให้อยู่กลางจอ

เพิ่ม helper ใน `extension.js`:

```js
function centerTopbarPopup(menu) {
    const monitor = Main.layoutManager.currentMonitor;
    const box = menu.box;
    const width = box.width;
    const x = monitor.x + Math.round((monitor.width - width) / 2);
    const y = monitor.y + Main.panel.height;
    menu._boxPointer.setPosition(x, y);
}
```

แนวทาง:

1. ผูกกับ `open-state-changed` ของทุกเมนูใน `_topbarPopups`
2. เมื่อเปิด ให้รอ 1 idle frame ให้ `box.width` รู้ค่าก่อน แล้วจึงจัดกลาง
3. ถ้า `PopupMenu` reposition ทับ ให้ override `open()` เฉพาะเมนู top bar
   แล้วเรียก `centerTopbarPopup()` หลัง `super.open()`
4. ใช้ `Main.layoutManager.currentMonitor` ไม่ใช่ primary monitor
5. รองรับหลายจอ/scale
6. ถ้าเมนูมีลูกศรชี้ ให้ซ่อนหรือวางตรงกลางบนสุด เพราะไม่ผูกกับปุ่มแล้ว
7. ใช้กับ quick settings, system menu, keyboard, tray และเมนูที่เพิ่ม class `tmos-topbar-popup`

## 51) ไฟล์/ทดสอบ

### แก้

- `Extension/topbar-appgrid@local/stylesheet.css`
- `Extension/topbar-appgrid@local/extension.js`
- `Extension/topbar-appgrid@local/metadata.json`
- `tests/test-tmos-extension-password-input.cjs`
- `tests/test-tmos-shell-theme.cjs`
- `build/verify-usb.sh` (ตรวจ marker/ไฟล์)

### เพิ่ม test

- `metadata.json` มี `"gdm"`
- `extension.js` มี GDM branch **ก่อน** `requireExtensionContracts()`
- `extension.js` มี `_enableGdm()` และ log marker `GDM theme enabled`
- `extension.js` ไม่แตะ `Main.overview` ใน GDM branch
- CSS ครอบ `.login-dialog-*` ของ GDM
- CSS ไม่มี `border-radius` ที่ไม่ใช่ 0 ใน shell surfaces
- CSS ไม่มี `background-color: transparent` ใน surface ที่กำหนด
- มี `centerTopbarPopup` และผูกกับ `open-state-changed`
- มีการเรียก `_stylePasswordEntry` ซ้ำเมื่อ text เปลี่ยน
- มี override `AuthenticationDialog.prototype._init`
- CSS `.prompt-dialog` / `.prompt-dialog-password-entry` radius 0 และพื้นทึบ
- มี `0x25AA` และ letter spacing ≥ 6px

### Manual

1. GDM login: ช่องรหัสเป็นสี่เหลี่ยม จุดห่างกัน
2. Lock screen: เหมือนกัน
3. Desktop: quick settings, system menu, keyboard, tray → พื้นทึบ มุมเหลี่ยม
4. กดเมนู top bar → อยู่กลางจอ
5. ย้ายจอ/เปลี่ยน scale → เมนูยังกลางจอปัจจุบัน
6. เปิด dialog/app folder/notification → มุมเหลี่ยม พื้นทึบ
7. รัน `pkexec /usr/bin/true` → หน้ายืนยัน sudo เป็นสี่เหลี่ยม พื้นทึบ ช่องรหัสห่างกัน

## 52) เกณฑ์ผ่านและลำดับงาน

### เกณฑ์ผ่าน

- ไม่มีพื้นหลังโปร่งใสใน shell surfaces ตามรายการ
- ทุกมุมเป็น 0 (ยกเว้นข้อยกเว้นที่ระบุ)
- รหัสผ่านเป็นสี่เหลี่ยมและมีระยะห่างทั้ง GDM และ lock
- หน้ายืนยัน sudo/polkit เป็นสี่เหลี่ยม พื้นทึบ และช่องรหัสห่างกัน
- หน้า GDM โหลด extension ได้โดยไม่มี error และ CSS มีผลกับ `.login-dialog-*`
- เมนู top bar อยู่กลางจอทุกจอ
- ไม่มี extension error ใน journal
- `preflight-tests.sh` และ `verify-usb` ผ่าน

### ลำดับงาน

1. เพิ่ม design tokens + global square override
2. แปลง CSS ทีละกลุ่ม
3. เพิ่ม `gdm` + GDM-safe branch + password styling
4. เพิ่ม centerTopbarPopup
5. เพิ่ม test + verify
6. build image + ทดสอบ GDM/lock/desktop
7. อัปเดตเอกสาร