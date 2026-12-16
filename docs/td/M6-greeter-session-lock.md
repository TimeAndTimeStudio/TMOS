# TD Phase M6 — Greeter, Session & Lock screen

สถานะ: กำลังทำ (slice 1 — lock/login geometry + lock state model; slice 2 — greeter user list + selection; slice 3 — td-session plan + lifecycle; slice 4 — wallpaper player model; slice 5 — wallpaper config parse; slice 6 — td.desktop session entry; slice 7 — td-lock `--dump` bring-up; slice 8 — polkit agent + prompt model; slice 9 — display-manager systemd unit model; slice 10 — wallpaper config file loader; slice 11 — polkit agent D-Bus codec; slice 12 — td-greeter `--dump` bring-up; slice 13 — lock overlay UI in td-shell (real layer surface + seat unlock); slice 14 — Super+L + idle locks + seat modifiers; slice 15 — td-session actually starts/stops components (env + ready-path); slice 16 — greeter UI as a layer-shell login screen (QEMU gate); slice 17 — greeter login hands off to td-session; slice 18 — PAM auth path (dlopen) with documented fallback; 2026-12-15 — boot→greeter→login→shell + desktop wallpaper + logout→greeter→login ซ้ำ จริงใน QEMU image (demo account, fallback auth): `td-greeter.service` → `td-desktop-login` → `td-session --desktop --logout-file`, 34 checks))
อ้างอิง: แผนหลักข้อ 4.6.4 · [README เฟส](README.md) · ต่อจาก [M5](M5-config-settings.md)

## เป้าหมาย (Goal)

แทน GDM ทั้งหมด: boot → greeter → login → shell และ lock/unlock ที่หน้าตาตรงสเปก

## ขอบเขต (In scope)

- `td-session`: session manager (start/stop component, export env `XDG_CURRENT_DESKTOP=TD`, ผูก `systemd --user`)
- `td-greeter`: หน้าจอ login (แทน GDM), user list, wallpaper โหมด gdm
- `td-lock`: lock screen (Super+L) ตามสเปก 4.6.4 (entry 440×82, ปุ่มส่ง `#ff8a1e` 440×50, glyph 44px letter-spacing 6px, ไม่มี caret)
- integration กับ `DisplayManager`/logind + `wayland-sessions/td.desktop`
- wallpaper player (โหมด gdm/lock/desktop) 4.6.5
- polkit authentication agent

## ไม่รวม (Out of scope)

- การถอด GNOME ออกจาก image (M8)

## สิ่งที่ต้องมีก่อน (Prerequisites)

- M5 ผ่าน
- `td-compositor` รันแบบ greeter (คนละ instance/seat) ได้

## งาน (Tasks)

- [~] `td-session` lifecycle + env + systemd --user target — plan + lifecycle
  model เสร็จ (`libtd-core/src/td-session.c`: `td_session_plan_*` default plan
  compositor/shell/settingsd/tray/portal + env + FSM inactive→starting→running→
  stopping→stopped; `td-session --dump` พิสูจน์ไบนารีจริง); ยังไม่ผูก systemd
  --user จริง/ไม่ spawn component
- [~] `td-greeter` UI + auth (PAM) + user switch — user-list model เสร็จ
  (`libtd-widget/src/td-greeter.c`: row 100px + chip 110px + ชื่อ 38px,
  `td_greeter_add_user`/`count`/`username_at`/`display_at`/`avatar_at`/`label_at` +
  selection) + ไบนารีจริง `td-greeter --dump` สร้าง user list + เลือกแถว พิสูจน์ได้;
  ยังไม่มี UI จริง/PAM/auth
- [~] `td-lock` UI ตามสเปก + unlock flow — geometry + lock state model เสร็จ
  (`libtd-widget/src/td-lock.c`: 440×82 entry / 440×50 button / glyph 44px +
  spacing 6 / user row 100 + chip 110 + username 38, `td_lock_layout`, lock
  state + masked entry + `td_lock_submit`) + ไบนารีจริง `td-lock --dump` สร้าง
  layout + เดิน lock state (lock→type→submit ผิด/ถูก) พิสูจน์ได้; ยังไม่มี UI
  จริง/PAM
- [~] wallpaper player + config `/etc/tmos/wallpapers/*.json` — โมเดล wallpaper
  + parse config + โหลดไฟล์เสร็จ (`libtd-widget/src/td-wallpaper.c`: mode
  gdm/lock/desktop + scheme dark/light + still/animated 30 FPS/≤1280×720 +
  per-monitor override + `td_wallpapers_pick` + `td_wallpapers_parse` +
  `td_wallpapers_load_file` อ่านไฟล์จริง); ยังไม่วาดภาพจริง/decode
- [~] polkit agent (prompt เหลี่ยม โทน apps) — โมเดล prompt + คิวคำขอเสร็จ
  (`libtd-widget/src/td-polkit.c`: style radius 0/no caret/no scrim + ช่องรหัส
  20em + จุดเหลี่ยมกึ่งกลาง (`td_polkit_dots`) + คิว request/answer FIFO) +
  codec D-Bus (`libtd-dbus/src/td-polkit.c`: parse BeginAuthentication/
  CancelAuthentication + build/parse RegisterAuthenticationAgent); ยังไม่ผูก D-Bus
  polkit จริง/ไม่มี UI
- [~] display-manager service + `td.desktop` session entry — โมเดล entry + unit
  เสร็จ (`libtd-core/src/td-session.c`: `td_session_desktop_entry`/`_get`/
  `_validate` + `td_session_desktop_file()="td.desktop"`, `DesktopNames=TD`;
  `td_display_manager_service_file()="td-greeter.service"` +
  `td_display_manager_service_unit`/`_validate`); ยังไม่มี service unit จริง/
  ติดตั้งไฟล์

## หลักฐานที่ทำแล้ว (slice 18 — PAM authentication)

- `libtd-widget` (`td-auth`): `td_auth_create(service, mode)` +
  `td_auth_check(user, password, fallback)` ผ่าน PAM จริงแบบ
  `dlopen("libpam.so.0")` (ไม่มี hard dependency ตอน build;
  override ด้วย `TD_AUTH_PAM_LIB`) — ใช้ `pam_start/pam_authenticate/
  pam_acct_mgmt/pam_end` + conversation ที่ส่งรหัสผ่านให้ prompt
  - mode: `auto` (PAM ก่อน, fallback เฉพาะเมื่อ PAM *unavailable*),
    `pam` (PAM เท่านั้น), `fallback` (dev/CI)
  - ผลลัพธ์: ok / fail / locked (`PAM_ACCT_EXPIRED`, `PAM_MAXTRIES`,
    `PAM_PERM_DENIED`) / unavailable / error; `td_auth_backend()` = pam /
    fallback / unavailable
  - PAM ตอบ fail จะไม่ retry ด้วย fallback (กันการ bypass)
- `td-shell --panel`: config `lock.backend` (auto/pam/fallback) →
  ปลดล็อกด้วย `td_auth_check(user=lock.user, ...)`; แสดง `ACCOUNT LOCKED` /
  `AUTH UNAVAILABLE` / `WRONG PASSWORD N`; log
  `lock: auth backend=...` + `lock: unlock ok user=... backend=...`
- `td-greeter --ui`: `TD_AUTH_BACKEND` (default auto) → login ด้วย
  `td_auth_check` ของผู้ใช้ที่เลือก; log `greeter: auth backend=...`,
  `greeter: login ok user=... backend=...` / `login fail ... result=...`
- เทสต์: `libtd-widget/test-auth` + fake libpam (`tests/aux/fake-pam.c`):
  ok/bad/locked/maxtries/unavail, fallback เฉพาะ unavailable, ไม่ fallback
  เมื่อ PAM fail, mode pam/fallback, NULL args; lock/greeter fixtures ใช้
  `backend=fallback` (CI) หรือ PAM ปลอมตามกรณี
- fixture: `libtd-widget` 40 PASS, `td-shell` 37 PASS, `td-greeter` 3 PASS;
  `make verify` exit 0: 27 modules, **238 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-pam.log`): `lock: auth backend=fallback`,
  `lock: unlock ok user=TDTEST backend=fallback attempts=0`,
  `greeter: auth backend=fallback`,
  `greeter: login ok user=TDTEST backend=fallback attempts=0`,
  `lock gate: PASS`, `greeter gate: PASS` (8/8 gates)

หมายเหตุ: QEMU initramfs ไม่มี libpam → ทดสอบ path fallback ตามที่ออกแบบ;
path PAM จริงพิสูจน์ด้วย fake libpam ใน fixture (ไม่แตะบัญชีระบบ) และยังไม่มี
PAM service file `/etc/pam.d/td-lock`/`td-login` ใน image

## หลักฐานที่ทำแล้ว (slice 17 — greeter → td-session handoff)

- `td-greeter --ui ... [--session CMD]` (default `td-session --run`):
  เมื่อ login สำเร็จจะ spawn session แบบ detached (`setsid`) ผ่าน
  `/bin/sh -c CMD` พร้อม env ของผู้ใช้/เซสชัน:
  `USER`/`LOGNAME`=<user>, `XDG_CURRENT_DESKTOP=TD`,
  `XDG_SESSION_TYPE=wayland`, `XDG_SESSION_DESKTOP=td`,
  `XDG_SESSION_CLASS=user`; greeter ไม่รอ (session อยู่ต่อหลังหน้าล็อกอินปิด)
- ตรวจ first word ของ CMD (path/PATH + X_OK) ก่อน fork; ไม่มี → log
  `greeter: session skipped (missing ...)` แล้วยัง login สำเร็จ/exit 0
- log: `greeter: session spawn user=<u> pid=<pid> cmd=<CMD>`
- เทสต์ `td-greeter/test-greeter-ui` เพิ่ม: fake session script เขียน
  `$USER $XDG_CURRENT_DESKTOP $XDG_SESSION_TYPE` ลง marker → ยืนยัน
  `bob TD wayland` (ผู้ใช้ที่เลือกด้วย Down) และ greeter exit 0; รอบที่สองใช้
  `--session /nonexistent/...` → login สำเร็จ exit 0 และไม่ spawn
- fixture: `td-greeter` 3 PASS ×3; `make verify` exit 0: 27 modules,
  **237 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-handoff.log`): `greeter: login ok user=TDTEST attempts=0`
  → `greeter: session spawn user=TDTEST pid=526 cmd=td-session --run ...` →
  `session: start[0] compositor` … `session: started shell pid=528` …
  `session: running 3 component(s)`;
  `greeter gate: PASS (overlay login -> td-session handoff, session components
  started)`; gate อื่นผ่านครบ 8 ตัว

หมายเหตุ: auth ยังเป็น config password stub (ไม่ใช่ PAM); greeter ไม่ได้รอ
ผลของ session และยังไม่มี logind/systemd --user

## หลักฐานที่ทำแล้ว (slice 16 — greeter UI)

- `td-greeter --ui [--socket NAME] [--user name[:display]]... [--password P]`:
  layer-shell client (OVERLAY เต็มจอ, keyboard EXCLUSIVE) วาดด้วย `td_greeter`
  model: title TD, แถวผู้ใช้ 44 px + chip 110 px (ขอบ accent ที่แถวที่เลือก),
  ช่องรหัส 440×82 (masked dots), ปุ่ม SIGN IN 440×50 และบรรทัดแดง
  `WRONG PASSWORD N`; Up/Down หรือคลิกแถวเพื่อเลือก, พิมพ์/backspace/Enter หรือ
  คลิกปุ่มเพื่อ submit เทียบ `greeter.password` (config stub)
- login สำเร็จ: ถอด layer, log `greeter: login ok user=<name> attempts=N`,
  process exit 0 (ให้ session/logind รับช่วงต่อ); ผิด: attempts++ + คงหน้าจอ
- `td-greeter` เพิ่ม dep `libtd-wayland` + `wayland-client` และ vendor
  layer-shell/xdg-shell XML ในโมดูล
- เทสต์ `td-greeter/test-greeter-ui`: overlay map, pixel accent/ขาว, Down เปลี่ยน
  selection (frame hash), รหัสผิด → บรรทัดแดงและยัง map, รหัสถูก → client exit 0
- fixture: `td-greeter` 3 PASS ×3; `make verify` exit 0: 27 modules,
  **237 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-greeter.log`): `greeter: users=1 selected=TDTEST`,
  `greeter: login ok user=TDTEST attempts=0`,
  `greeter gate: PASS (overlay login via seat, client exit 0)`;
  gate อื่นผ่านครบ (lock/session/chromium/hotplug/latency/integration)

หมายเหตุ: auth ยังเป็น config password stub (ไม่ใช่ PAM) และยังไม่มี
user enumeration จริง/รับช่วงต่อไปยัง td-session หลัง login

## หลักฐานที่ทำแล้ว (slice 15 — td-session start/stop จริง)

- `libtd-core` (`td-session-run.c`): `td_session_run_start()` ตรวจ required
  executables ก่อน (path/PATH + X_OK) แล้ว fork `/bin/sh -c <exec>` แบบ
  detached พร้อม export env ของ plan (`XDG_CURRENT_DESKTOP=TD`,
  `XDG_SESSION_TYPE=wayland`, …) ใน child; optional ที่ไม่มี binary = ข้าม;
  required หาย = ไม่เริ่มอะไรเลย (`TD_ERR_NOTFOUND`) และหยุดของที่เริ่มแล้ว
  (`td_session_run_stop()`: SIGTERM ย้อนลำดับ + รอ + SIGKILL),
  `td_session_run_poll()` reaps children ที่จบเอง
- `td_session_run_start_ready(run, path, timeout_ms)`: หลัง start แต่ละตัวรอ
  ให้ path (socket ของ compositor) โผล่ ก่อนเริ่มตัวถัดไป — จำเป็นจริง:
  ก่อนหน้านี้ shell ต่อ Wayland ไม่ทันแล้วตายทิ้ง (`panel cannot connect`)
- `td-session --run [--seconds N] [--add name=exec] [--env k=v]
  [--wait-path P]`: ใช้ default plan หรือ plan ที่กำหนด, log
  `session: start[i] …`, `session: env …`, `session: started <name> pid=`,
  `session: stop[pos] …`, `session: stopped N (alive=0)`
- เทสต์ `libtd-core/test-session-run`: start ตามลำดับ + env ใน child,
  duplicate start = BUSY, stop ย้อนลำดับ (ตรวจว่าได้ SIGTERM ครบทั้งคู่),
  required หาย = ไม่ spawn อะไร, optional หาย = ข้าม, poll reap `/bin/true`,
  ready-path handshake + timeout case
- fixture: `libtd-core` 6 PASS; `make verify` exit 0: 27 modules,
  **236 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-session3.log`): `session: start[0] compositor` →
  `start[1] shell` → `start[2] fake`, `session: env XDG_CURRENT_DESKTOP=TD`,
  `td-shell: panel up (1920x24 …)` (ต่อ compositor ได้จริง),
  `session: stopped 3 (alive=0)`,
  `session gate: PASS (compositor->shell->fake, XDG_CURRENT_DESKTOP=TD,
  reverse teardown)`; gate อื่นผ่านครบ (chromium/lock/hotplug/latency/
  integration)

หมายเหตุ: ยังไม่ผูก `systemd --user`/logind จริง และ ready-path เป็นไฟล์
socket (ไม่ใช่ D-Bus readiness); PAM ยังไม่ต่อ

## หลักฐานที่ทำแล้ว (slice 14 — Super+L + idle lock + seat modifiers)

- `libtd-wayland`: `td_wl_server_seat_modifiers(srv, dep, lat, lock, group)`
  ส่ง `wl_keyboard.modifiers` ไปยัง client เดียวกับ `seat_key` (grab owner →
  layer keyboard owner → focused window → broadcast) + flush ทันที
- `td-shell --panel`: เก็บ modifier state (`kbd_modifiers`) และจับ
  **Mod4+L** (Super+L, keycode 46) → เปิด lock overlay ทันที
  (`lock: locked via super+l`); config `lock.idle-seconds` (default 0 = ปิด)
  → ถ้าไม่มี input ครบเวลาจะล็อกเอง (`lock: locked via idle`);
  init `g_last_activity_ms` ตอน start กันล็อกทันที
- `td-compositor --inject-super-l`: ก่อนชุดรหัสผ่านรอบแรก ยิง Mod4+L ผ่าน
  seat (ใช้คู่กับ `--inject-lock`) เพื่อทดสอบบน QEMU ที่ไม่มีคีย์บอร์ดจริง
- เทสต์ `td-shell/test-shell-lock`: หลัง unlock ครั้งแรก ยิง modifiers+`L`
  → overlay กลับมา (visible=2), ปลดล็อกอีกครั้งแล้วปล่อย idle 1 s
  (`lock.idle-seconds = 1`) → overlay ล็อกเอง
- fixture: `td-shell` 37 PASS ×3; `make verify` exit 0: 27 modules,
  **235 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-superl2.log`): panel log
  `lock: locked via super+l` → `lock: unlock ok attempts=0` →
  `lock: locked via idle`, `lock gate: PASS (Super+L lock, password unlock,
  idle relock)`; `chromium gate: PASS (… live reload)`, `latency PASS`,
  `hotplug PASS`, `integration PASS (fds stable)`

หมายเหตุ: idle เป็นวินาที (ยังไม่ผูก power policy ของ td-settingsd) และ auth
ยังเป็น config password stub (ไม่ใช่ PAM)

## หลักฐานที่ทำแล้ว (slice 13 — lock overlay UI ใน td-shell)

- `td-shell --panel --lock-at-start`: สร้าง layer surface OVERLAY เต็มจอ
  (`td-lock`, keyboard interactivity EXCLUSIVE) ใช้ `td_lock_layout()` ตามสเปก:
  user row + chip, entry 440×82 (ขอบ accent, masked glyph เป็นจุด, ไม่มี caret),
  ปุ่ม UNLOCK 440×50 (accent + ตัวอักษรเข้ม), บรรทัด `ENTER PASSWORD` และ
  `WRONG PASSWORD N` (แดง) เมื่อพยายามผิด
- คีย์บอร์ดผ่าน seat จริง: พิมพ์ → `td_lock_type`, backspace → `td_lock_backspace`,
  Enter/KP_Enter → `td_lock_submit` เทียบกับ `lock.password` (config stub;
  PAM ยังไม่ต่อ); สำเร็จ → ถอด layer ออก + log `lock: unlock ok`, ผิด →
  attempts++ + repaint; คลิกปุ่ม UNLOCK ก็ submit ได้
- config: `lock.password` (default `td`) และ `lock.user` (default `TIME`)
  โหลดผ่าน store เดียวกับ theme/clock (live reload มีผลกับ user ด้วย)
- เทสต์ `td-shell/test-shell-lock` (ใหม่): lock overlay map (visible=2),
  pixel ขอบ/ปุ่ม accent + ตัวอักษรขาว, พิมพ์ผิด + Enter → overlay ยังอยู่และ
  มีบรรทัดแดง, backspace + พิมพ์ `td` + Enter → overlay ถอด (visible=1)
- `td-compositor --inject-lock`: ยิง `t`,`d`,`Enter` ผ่าน seat ทุก 1.5 s (สูงสุด
  3 ครั้ง) สำหรับ bring-up บน QEMU (ไม่มีคีย์บอร์ดจริง)
- fixture: `td-shell` 37 PASS; `make verify` exit 0: 27 modules,
  **235 tests**, `check-deps: OK (32 artifacts)`
- QEMU (`/tmp/qemu-m6-lock2.log`): `layer: 5 surface(s), visible=2`,
  `inject-lock: sent=6`, panel log `lock: locked attempts=0` →
  `lock: unlock ok attempts=0`, `lock gate: PASS`;
  `chromium gate: PASS (… live reload)`, `latency PASS`, `hotplug PASS`,
  `integration PASS (fds stable)`

หมายเหตุ: auth ยังเป็น config password stub (ไม่ใช่ PAM), ยังไม่มี Super+L
จาก shell และยังไม่ผูกกับ logind/session lock state

## หลักฐานที่ทำแล้ว (slice 1 — lock/login geometry + lock state)

เพิ่มโมเดล pure สำหรับหน้าจอ lock/login (สเปก 4.6.4) ใน `libtd-widget`

- `libtd-widget/src/td-lock.c` (ใหม่) + API ใน `td-widget.h`:
  - ค่าคงที่ตามสเปก: `TD_LOCK_ENTRY_W`=440, `TD_LOCK_ENTRY_H`=82,
    `TD_LOCK_BUTTON_H`=50, `TD_LOCK_GLYPH_PX`=44, `TD_LOCK_GLYPH_SPACING`=6,
    `TD_LOCK_USER_ROW_H`=100, `TD_LOCK_USER_CHIP`=110, `TD_LOCK_USERNAME_PX`=38,
    `TD_LOCK_GAP`=12; `td_lock_glyph_advance` = 44+6 = 50 (letter-spacing)
  - `td_lock_layout(w,h,&boxes)`: user row (100) เหนือ entry (440×82) แล้ว button
    (440×50) ใต้ entry (ห่าง `TD_LOCK_GAP`), จัดกลางจอ (clamp ไม่ให้ติดลบ)
  - lock state: `td_lock` + `create/destroy`, `td_lock_phase_of`/`is_locked`,
    `td_lock_lock`/`unlock`, `td_lock_type` (UTF-8, ปฏิเสธ 0/surrogate/>U+10FFFF
    + over-long), `td_lock_backspace`/`clear`/`length` (นับ glyph ไม่ใช่ byte),
    `td_lock_submit(expected)` (ถูก → ปลดล็อก + reset attempts, ผิด → คงล็อก +
    attempts++, clear entry), `td_lock_attempts`
- `libtd-widget/tests/test-lock.c` (ใหม่): constants, layout (1920×1080 + จอเล็ก
  + validation), state machine, Thai glyph (1 glyph, backspace ลบทั้ง glyph),
  rejection, submit ถูก/ผิด, over-long (NOMEM), NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 29 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **104 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **104/104 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI จริง/PAM auth หรือ blur/wallpaper โหมด lock

## หลักฐานที่ทำแล้ว (slice 2 — greeter user list)

เพิ่มโมเดล pure สำหรับรายชื่อผู้ใช้หน้า login (สเปก 4.6.4: row 100px, chip 110px,
ชื่อ 38px) ใน `libtd-widget`

- `libtd-widget/src/td-greeter.c` (ใหม่) + API ใน `td-widget.h`:
  - `td_greeter` + `create/destroy`
  - `td_greeter_add_user(username, display_name, avatar)`: username จำเป็น
    (ว่าง/NULL = `TD_ERR_INVALID`), display_name/avatar เป็น NULL ได้ (เก็บเป็น "");
    username ซ้ำ = แทนที่ในตำแหน่งเดิม
  - `td_greeter_count`, `td_greeter_username_at`/`display_at`/`avatar_at`
    (คืน NULL เมื่อเกินช่วง), `td_greeter_label_at` (display name หรือ username
    เมื่อ display ว่าง)
  - selection: `td_greeter_selected` (-1 = ไม่มี), `td_greeter_select` (เกินช่วง =
    `TD_ERR_NOTFOUND`, ไม่เปลี่ยนค่าเดิมเมื่อพลาด)
- `libtd-widget/tests/test-greeter.c` (ใหม่): เพิ่มผู้ใช้ (มี/ไม่มี display+avatar),
  label fallback, แทนที่ username ซ้ำ, selection + validation, NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 30 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **105 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **105/105 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI จริง/PAM auth/PAM user enumeration (ใช้ user list ที่ป้อนเข้าไป)

## หลักฐานที่ทำแล้ว (slice 3 — td-session plan + lifecycle)

เพิ่มโมเดล pure สำหรับ session manager (แผน 4.5.1/4.6.4) ใน `libtd-core` แล้วให้
ไบนารีจริง `td-session` ใช้ตอน bring-up

- `libtd-core/src/td-session.c` (ใหม่) + API ใน `td-core.h`:
  - `td_session_plan` + `create/destroy`
  - `td_session_plan_default`: แผน desktop เริ่มตามลำดับ compositor → shell →
    settingsd → tray → portal (required ทั้งหมด), idempotent
  - component: `td_session_plan_add` (name/exec จำเป็น, ชื่อซ้ำแทนในที่),
    `count`, `name_at`/`exec_at`/`required_at`, `stop_pos` (teardown = ย้อนลำดับ)
  - env: `td_session_plan_set_env`/`env`/`env_count`/`env_key_at`/`env_value_at`,
    `td_session_plan_default_env` (`XDG_CURRENT_DESKTOP=TD`,
    `XDG_SESSION_TYPE=wayland`, `XDG_SESSION_DESKTOP=td`, `XDG_SESSION_CLASS=user`)
  - lifecycle FSM: `td_session_plan_state`/`start`/`ready`/`stop`/`finish`
    (inactive→starting→running→stopping→stopped; ผิดลำดับ = `TD_ERR_BUSY`),
    `td_session_state_name`
- `libtd-core/tests/test-session.c` (ใหม่): default plan/order, stop order,
  add/replace, env defaults/set/replace/append, FSM ครบทุก transition + ผิดลำดับ,
  state names, validation, NULL safety
- `td-session/src/main.c` (เขียนใหม่): `--dump` สร้าง plan + env แล้วเดิน FSM
  ทั้งวงจร print `start[i]`/`stop[i]`/`env`/`state` (exit != 0 เมื่อ FSM ผิด);
  `--version`; default = stub line
- `td-session/tests/test-session-plan.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) ตรวจลำดับ start/stop, env, และ state ครบ 5 สถานะ
- รัน `libtd-core` tests 5 ครั้ง: 5 PASS; `td-session` tests 5 ครั้ง: 2 PASS
- `make verify`: exit 0, 18 modules, **107 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **107/107 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ spawn component จริง/ผูก `systemd --user`/`logind` (มีแต่โมเดล)

## หลักฐานที่ทำแล้ว (slice 4 — wallpaper player model)

เพิ่มโมเดล pure สำหรับ wallpaper player (สเปก 4.6.5) ใน `libtd-widget`

- `libtd-widget/src/td-wallpaper.c` (ใหม่) + API ใน `td-widget.h`:
  - ค่าคงที่: `TD_WALLPAPER_FPS`=30, `TD_WALLPAPER_DECODE_W`=1280,
    `TD_WALLPAPER_DECODE_H`=720
  - enum: `td_wallpaper_kind` (still/animated), `td_wallpaper_mode`
    (gdm/lock/desktop), `td_wallpaper_scheme` (dark/light) + `*_name`/`*_parse`
    (case-insensitive)
  - `td_wallpaper_within_decode_limit`: still ผ่านเสมอ, animated ต้อง ≤1280×720
  - `td_wallpapers` + `create/destroy`; `td_wallpapers_add` (name/path จำเป็น,
    ชื่อซ้ำแทนในที่, animated เกิน budget = `TD_ERR_INVALID`) + accessors
  - `td_wallpapers_pick(mode, scheme)`: exact match ก่อน แล้ว fallback เป็นรายการ
    แรกของ mode นั้น, ไม่มี = -1
  - per-monitor override: `td_wallpapers_assign`/`assigned`/`for_monitor`
    (-1 = clear; index เกินช่วง = `TD_ERR_NOTFOUND`, ค่าติดลบอื่น = `TD_ERR_INVALID`)
- `libtd-widget/tests/test-wallpaper.c` (ใหม่): constants, names, parse,
  decode-limit, registry + accessors, pick (exact/fallback), reject animated
  ใหญ่เกิน, duplicate replace, per-monitor assign/replace/clear/validation,
  NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 31 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **108/108 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ parse ไฟล์ `/etc/tmos/wallpapers/*.json` และยังไม่ decode/วาดภาพ
จริง (มีแต่โมเดลเลือกภาพ)

## หลักฐานที่ทำแล้ว (slice 5 — wallpaper config parse)

เพิ่มตัว parse config wallpaper (`/etc/tmos/wallpapers/<name>.json`) ใน
`libtd-widget` ต่อจากโมเดล wallpaper

- `libtd-widget/src/td-wallpaper.c`: `td_wallpapers_parse(ws, json, len)`
  - รับได้ทั้ง array ระดับบนสุด `[ {...}, {...} ]` และ object
    `{"wallpapers":[ ... ]}` รวมถึง object เดี่ยว 1 รายการ
  - field ต่อ object: `name`/`path` (จำเป็น), `mode`/`scheme`/`kind`
    (code, ไม่ใส่ = desktop/dark/still), `width`/`height` (int); key ที่ไม่รู้จัก
    ถูกข้าม, รองรับ escape พื้นฐาน (`\"` `\\` `\/` `\n` `\t` `\r` `\b` `\f`)
  - เพิ่ม entry ทีละ object เมื่อ parse ครบ; animated เกิน 1280×720 ถูกปฏิเสธ;
    คืน `TD_ERR_INVALID` (syntax/schema) หรือ `TD_ERR_NOMEM`; array ว่าง/object ว่าง
    = OK
- `libtd-widget/tests/test-wallpaper.c`: เพิ่มชุดทดสอบ parse (array + unknown
  key + escape, defaults, object wrapper, single object, empty array/object,
  error: `[`, ไม่มี name/path, mode ผิด, animated ใหญ่เกิน, `42`, trailing, ว่าง,
  NULL)
- รัน `libtd-widget` tests 5 ครั้ง: 31 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **108/108 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี loader ที่อ่านไฟล์จริง/เลือกไฟล์, ยังไม่ decode/วาดภาพเคลื่อนไหว

## หลักฐานที่ทำแล้ว (slice 6 — td.desktop session entry)

เพิ่มโมเดล `[Desktop Entry]` สำหรับ session (แผน G4: `wayland-sessions/td.desktop`)
ใน `libtd-core`

- `libtd-core/src/td-session.c` + `td-core.h`:
  - `TD_SESSION_ID`="td", `TD_SESSION_DESKTOP_NAME`="TD", `TD_SESSION_EXEC`="td-session"
  - `td_session_desktop_file()` = "td.desktop"
  - `td_session_desktop_entry(out, cap, len)`: serialize `[Desktop Entry]`
    (Name=TD, Comment, Exec=td-session, Type=Application, DesktopNames=TD);
    buffer เล็ก = `TD_ERR_IO` แต่ยัง set `*len` เป็นความยาวที่ต้องใช้
  - `td_session_desktop_get(text, len, key, &val, &vlen)`: อ่านค่าจาก section
    `[Desktop Entry]` เท่านั้น (key ก่อน section ถูกมองข้าม), ไม่เจอ = `TD_ERR_NOTFOUND`
  - `td_session_desktop_validate(text, len)`: ต้องมี Name/Exec ไม่ว่าง,
    Type=Application, DesktopNames มี TD (รองรับ `;`-separated)
- `libtd-core/tests/test-session.c`: เพิ่มชุดทดสอบ entry (serialize/validate,
  buffer เล็ก + needed length, get/replace, key ก่อน section, DesktopNames list,
  reject Name/Exec/Type/DesktopNames ผิด, NULL)
- รัน `libtd-core` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **108/108 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี systemd unit/service จริงหรือขั้นตอนติดตั้งไฟล์ลง image

## หลักฐานที่ทำแล้ว (slice 7 — td-lock `--dump` bring-up)

ให้ไบนารีจริง `td-lock` ใช้โมเดล lock/login ตอน bring-up

- `td-lock/src/main.c` (เขียนใหม่): โหมด `--version`; `--dump [--width W]
  [--height H]` สร้าง layout (`td_lock_layout`) แล้ว print กล่อง entry/button/
  user-row/chip + `glyph-advance`, จากนั้นสร้าง `td_lock`, ล็อก, พิมพ์ 3 glyph
  (print แค่จำนวน glyph ไม่ใช่ข้อความ), submit ผิด (`attempts` เพิ่ม, คงล็อก) แล้ว
  submit ถูก (ปลดล็อก) print state; ขนาดผิด (0) = exit != 0; default (ไม่ใส่ flag)
  = stub line เดิม
- `td-lock/tests/test-lock-dump.c` (ใหม่): exec ไบนารีจริง (`TD_TEST_MODULE_DIR`)
  ตรวจ layout 1920×1080 (entry 740,524 440x82 / button 740,618 440x50 / user-row
  740,412 440x100 / chip 740,412 110x100 / glyph-advance 50), layout 800×600
  (re-centre), state locked → entered 3 → auth wrong=fail attempts=1 → auth
  right=ok attempts=0 → state unlocked, ขนาด 0 ถูกปฏิเสธ, `--version`
- รัน `td-lock` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **109 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **109/109 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI จริง/PAM auth (มีแต่ layout + state model ที่ไบนารีใช้)

## หลักฐานที่ทำแล้ว (slice 8 — polkit agent + prompt model)

เพิ่มโมเดล pure สำหรับ polkit authentication agent + prompt (แผน 4.6.6: prompt
เหลี่ยม โทน apps, ช่องรหัส 20em, จุดเหลี่ยมกึ่งกลาง, ไม่มี caret) ใน `libtd-widget`

- `libtd-widget/src/td-polkit.c` (ใหม่) + API ใน `td-widget.h`:
  - `TD_POLKIT_FIELD_EM`=20, `TD_POLKIT_DOT_PX`=10, `TD_POLKIT_DOT_GAP`=6
  - `td_polkit_prompt_style()`: radius 0 (เหลี่ยม), field_em 20, caret 0, scrim 0
  - `td_polkit_field_width(em_px)` = 20*em (em ≤ 0 → 0)
  - `td_polkit_dots(field_w, dot_px, gap_px, len, &count, &offset_x)`:
    capacity = (field_w+gap)/(dot+gap), count = min(len, capacity), offset_x
    จัดกลุ่มจุดกึ่งกลาง (จุดเหลี่ยมขนาด dot_px)
  - agent คิว FIFO: `td_polkit_agent_create/destroy`, `td_polkit_agent_request`
    (action_id/message จำเป็น, cookie ไม่ใส่ = "", id ซ้ำแทนในที่),
    `pending`/`active` (front of queue)/`action`/`message`/`cookie` (ตาม id),
    `td_polkit_agent_answer(result)` (AUTHENTICATE/CANCEL pop ตัวหน้าสุด, คืน id;
    result ผิด/คิวว่าง = -1)
- `libtd-widget/tests/test-polkit.c` (ใหม่): style, field width, dots
  (centre/clamp/empty/exact-fit/validation), queue add/duplicate-replace/order,
  lookups, answer (FIFO + invalid result + cancel), NULL safety
- รัน `libtd-widget` tests 5 ครั้ง: 32 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **110/110 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ผูก D-Bus polkit (`org.freedesktop.PolicyKit1`) จริง/ไม่มี UI จริง

## หลักฐานที่ทำแล้ว (slice 9 — display-manager systemd unit model)

เพิ่มโมเดล systemd unit สำหรับ display-manager (แผน G4: `td-greeter.service`)
ใน `libtd-core` พร้อม generalize ตัวอ่าน INI ให้เลือก section ได้

- `libtd-core/src/td-session.c` + `td-core.h`:
  - refactor ตัวอ่าน INI (`kv_iter`/`ini_get`) ให้รับชื่อ section (เดิมฟิกซ์
    `[Desktop Entry]`); `td_session_desktop_get` ยังทำงานเหมือนเดิม (section
    `Desktop Entry`), พฤติกรรมเดิมผ่านเทสต์ครบ
  - `TD_DISPLAY_MANAGER_SERVICE`="td-greeter.service",
    `td_display_manager_service_file()`
  - `td_display_manager_service_unit(out, cap, len)`: serialize unit
    ([Unit] Description/After, [Service] Type/ExecStart=/usr/bin/td-greeter/
    Restart, [Install] WantedBy=graphical.target); buffer เล็ก = `TD_ERR_IO` แต่
    ยัง set `*len`
  - `td_display_manager_service_validate(text, len)`: ต้องมี [Unit] Description,
    [Service] ExecStart, [Install] WantedBy ไม่ว่าง
- `libtd-core/tests/test-session.c`: เพิ่มชุดทดสอบ unit (serialize/validate,
  buffer เล็ก + needed length, section-scoped lookup, reject ขาด Unit/Service/
  Install, NULL) — เทสต์ desktop entry เดิมยังผ่าน (พิสูจน์ refactor ไม่ทำพัง)
- รัน `libtd-core` tests 5 ครั้ง: 5 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **110/110 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มีไฟล์ unit จริงใน image/ขั้นตอนติดตั้ง/เปิด service

## หลักฐานที่ทำแล้ว (slice 10 — wallpaper config file loader)

เพิ่มตัวโหลดไฟล์ config wallpaper จริงใน `libtd-widget` (ต่อจาก `td_wallpapers_parse`)

- `libtd-widget/src/td-wallpaper.c` + `td-widget.h`:
  - `td_wallpapers_load_file(ws, path)`: อ่านไฟล์ (fopen/fread, cap 1 MiB) แล้วส่ง
    เนื้อหาให้ `td_wallpapers_parse`; คืน `TD_OK` / `TD_ERR_IO` (เปิด/อ่านไม่ได้) /
    `TD_ERR_INVALID` (parse ผิดหรือไฟล์ใหญ่เกิน) / `TD_ERR_NOMEM`
- `libtd-widget/tests/test-wallpaper.c`: เพิ่มชุดทดสอบ loader (เขียนไฟล์ temp ด้วย
  `mkstemp` แล้วโหลดสำเร็จ + ตรวจ entry, ไฟล์ parse ผิด = `TD_ERR_INVALID`, ไฟล์
  ไม่มี = `TD_ERR_IO`, NULL args = `TD_ERR_INVALID`)
- รัน `libtd-widget` tests 5 ครั้ง: 32 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **110/110 PASS** ไม่มี leak

หมายเหตุ: ยังไม่เลือกไฟล์ตาม color-scheme จากทั้งไดเรกทอรี/ยังไม่ decode/วาดภาพจริง

## หลักฐานที่ทำแล้ว (slice 11 — polkit agent D-Bus codec)

เพิ่ม codec D-Bus สำหรับ polkit authentication agent ใน `libtd-dbus` (คู่กับโมเดล
prompt ใน `libtd-widget`)

- `libtd-dbus/src/td-polkit.{h,c}` (ใหม่) + `#include` ใน `td-dbus.h`:
  - ค่าคงที่ `TD_POLKIT_SERVICE`/`_PATH`/`_AUTHORITY`/`_AGENT_IFACE`
  - `td_polkit_parse_begin(body, len, &req)`: decode method call
    `BeginAuthentication(ssa{ss}s)` → action_id/message/icon_name + details dict +
    cookie (collection cap 8)
  - `td_polkit_parse_cancel(body, len, out, cap)`: decode `CancelAuthentication(s)`
  - `td_polkit_build_register(session_id, locale, object_path, ...)`: encode
    `RegisterAuthenticationAgent((sa{sv})ss)` subject `unix-session` +
    `session-id`
  - `td_polkit_parse_register(...)`: decode กลับ (round-trip; output NULL ได้,
    buffer เล็ก = truncate)
- `libtd-dbus/tests/test-polkit.c` (ใหม่): Begin round-trip (details หลายรายการ +
  empty dict), cancel, register build+parse round-trip + truncation + validation,
  malformed/NULL
- รัน `libtd-dbus` tests 5 ครั้ง: 8 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **111 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **111/111 PASS** ไม่มี leak

หมายเหตุ: ยังไม่ต่อกับ system bus/polkit daemon จริง (codec เท่านั้น)

## หลักฐานที่ทำแล้ว (slice 12 — td-greeter `--dump` bring-up; slice 13 — lock overlay UI in td-shell (real layer surface + seat unlock); slice 14 — Super+L + idle locks + seat modifiers; slice 15 — td-session actually starts/stops components (env + ready-path); slice 16 — greeter UI as a layer-shell login screen (QEMU gate); slice 17 — greeter login hands off to td-session; slice 18 — PAM auth path (dlopen) with documented fallback; 2026-12-15 — boot→greeter→login→shell + desktop wallpaper + logout→greeter→login ซ้ำ จริงใน QEMU image (demo account, fallback auth): `td-greeter.service` → `td-desktop-login` → `td-session --desktop --logout-file`, 34 checks))

ให้ไบนารีจริง `td-greeter` ใช้โมเดล user list ตอน bring-up

- `td-greeter/src/main.c` (เขียนใหม่): โหมด `--version`; `--dump [--user
  name[:display]]...` สร้าง greeter จาก flag `--user` (ซ้ำได้) แล้ว print จำนวน
  user + แต่ละแถว (`row[i] username label=...`) และ selected (เริ่ม -1, เลือกแถว
  0 อัตโนมัติถ้ามี user); default (ไม่ใส่ flag) = stub line เดิม
- `td-greeter/tests/test-greeter-dump.c` (ใหม่): exec ไบนารีจริง
  (`TD_TEST_MODULE_DIR`) ตรวจ list ว่าง (users 0 / selected -1), 2 user
  (alice + bob:Bob B. → row/label ถูก), เลือกแถวแรก (selected 0), `--version`
- รัน `td-greeter` tests 5 ครั้ง: 2 PASS ทุกครั้ง
- `make verify`: exit 0, 18 modules, **112 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **112/112 PASS** ไม่มี leak

หมายเหตุ: ยังไม่มี UI จริง/PAM auth/user enumeration (มีแต่ user list ที่ป้อนทาง flag)

## ผลส่งมอบ (Deliverables)

- ชุด greeter/session/lock ที่แทน GDM ได้
- systemd units + session entry

## เกณฑ์ผ่าน (Definition of Done)

- [x] บูต → greeter → login → shell ได้ 100% — QEMU full image: `td-greeter.service` → `td-desktop-login` (compositor + greeter), QMP พิมพ์รหัส demo `td` + Enter → `greeter: login ok` → handoff → `td-session --desktop` → panel/wallpaper (30 checks; `docs/td/evidence/qemu-greeter-wallpaper-2026-12-15.log`); auth เป็น fallback backend (demo account) ไม่ใช่ PAM
- [x] Super+L ล็อก, ปลดล็อกได้, หน้าตาตรงสเปก 4.6.4 — `make qemu-m1` lock gate PASS (Super+L, password unlock, idle relock) + `test-shell-lock` (QEMU/fixture)
- [x] logout→greeter→login (บัญชีเดียว ตาม D12) — **ผ่านแล้ว** Super+Shift+Q → `logout: requested` → td-session stop → greeter return → login บัญชีเดิม → panel ใหม่; **ไม่มี multi-account/switch-user ตามคำสั่งผู้ใช้ 2026-12-15**; FD/socket audit ข้ามรอบ logout ยังไม่ทำ
- [~] wallpaper gdm/lock/desktop แสดงถูก (รวมเคลื่อนไหว) — **desktop** เป็นภาพจริงแล้ว (PPM 1280x800, BOTTOM layer; QEMU frame nonblack=1024000 = เต็มจอ) และ asset มาจาก `Wallpaper/TimeAndTime-Night.svg`; gdm/lock ยังเป็น palette ทึบ และยังไม่รองรับ animated
- [ ] polkit prompt ทำงาน (เช่น ติดตั้ง/เชื่อมต่อที่ต้อง auth)

## การทดสอบ/หลักฐาน (Tests & evidence)

- QEMU: full boot/login/logout/lock cycle
- hardware: lock/unlock, logout→greeter (บัญชีเดียว), wallpaper per-monitor

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| login/greeter ผูก PAM/logind ผิด → login ไม่ขึ้น | ทดสอบ QEMU ทุกครั้งที่แก้ |
| lock screen ปลดล็อกไม่ได้ | เก็บ emergency path (TTY) + เทสต์อัตโนมัติ |
