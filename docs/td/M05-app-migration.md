# TD Phase M0.5 — App migration (native C) — runs in parallel

สถานะ: ยังไม่เริ่ม (ทำขนานกับ M1–M7, **ต้องจบก่อน M8**)
อ้างอิง: แผนหลักข้อ 6 · [README เฟส](README.md)

## เป้าหมาย (Goal)

ย้ายแอปใน `App/` และ `Server App/` ที่ใช้ nodejs มาเป็น **native C ทั้ง UI + backend** โดย **หน้าตาเหมือนเดิม** และลบ nodejs ออกได้

## ขอบเขต (In scope)

| แอป | ปัจจุบัน | เป้าหมาย |
|---|---|---|
| TMC, TMF, TMG, TML, TMS, TMT, TMV | web UI + node server | native C **backend** + **web UI เดิมเปิดใน TMA** |
| Server App: TMSystem, TMGit | node | native C |
| **TMB** | Chromium (TMA) | **คงไว้** เป็นแอป C++ เดียว |
| TMT pty_helper / TMS media | C | คง |
| TMA | shell framework ของ TMB | คงเฉพาะส่วน build |

- แต่ละแอปทำเป็น **โมดูล** ตาม pattern เดิม (`APP_VERSION`, `build.sh`, `pack.sh`, `update.sh`, `tests/`)
- UI ของทุกแอปคือ **web UI เดิม เปิดใน TMA** (Chromium shell) ตาม `tma.conf`
  ต่อแอป — ไม่มี TUI, ไม่มี ANSI, และแอป **ไม่ใช้ `libtd-widget`** (widget เป็น
  ของ shell/compositor เท่านั้น) ทำงานได้ครบทุกระบบของแอปเดิม
- คงพอร์ต 8650–8657 และ `.desktop` เดิม

## สิ่งที่ต้องมีก่อน (Prerequisites)

- TMA พร้อม (TMB runtime + `tma.conf` ของแต่ละแอป) และ web assets เดิม
- native backend ที่เสิร์ฟ `/api` ตามพอร์ตของแอป (8650–8656)
- มี snapshot ของ UI เดิมไว้เทียบ

## UI direction (แก้แผนล่าสุด 2026-12-15)

- **กลับไปใช้ TMA เหมือนเดิม**: UI ของทุกแอปคือหน้าเว็บเดิม (`App/<APP>/web`)
  เปิดใน TMA window ตาม `tma.conf` (`startup = url:http://127.0.0.1:<port>/`)
- **ไม่ใช้ `libtd-widget` สำหรับ UI แอป** และไม่มี TUI/ANSI/termios: ลบ
  `td-app-window.c`/`td-app-screens.c`/`td-widget-app.h` และ `td-<app> --ui`
  ออกแล้ว; `libtd-widget` กลับไปเป็นของ shell/compositor ตามแผน M3/M4
- งานที่เหลือคือ **native backend + web assets เดิม**: UI ไม่ต้องพอร์ตใหม่
  แต่ทุกหน้า/ทุก action ต้องมี backend route รองรับ (Node → C)
- CSS/HTML เดิมคือ source of truth ของหน้าตา; สี/เลย์เอาต์ไม่เปลี่ยน
- TMA ยังจำเป็น: `tma_ui.sh` ถูกใช้โดย build tooling และ `tma/` เป็นซอร์ส
  Chromium ของ TMB/TMS preview — **ห้ามลบ**

## UI ที่ได้ (สรุป 2026-12-15)

| ส่วน | รายละเอียด |
|---|---|
| ตัวเปิดแอป | TMA window ต่อแอป (`App/<APP>/tma.conf`, `run-<app>.sh`) |
| หน้า UI | web UI เดิมทุกหน้า/แท็บ (ดู `M05-*-ui-spec.md`) |
| Backend | native C ที่พอร์ตเดิม + JSON API |
| หน้าตา/ปุ่ม | ตาม HTML/CSS เดิม ไม่มีการออกแบบใหม่ |

## UI/TMA coverage (ตรวจกับแผน 2026-12-15)

| แอป | UI เดิม (เปิดใน TMA) | Backend/พอร์ต | สถานะ |
|---|---|---|---|
| TMC | App Center, DNF mirror, Servers, Wallpapers | `td-tmc` 8650 | native models + API |
| TMF | browse/copy/move/archive/disks/viewer/chooser | `td-tmf` 8651 | native fs models + API |
| TMG | project/editor/TSL/explorer/build-run/tools | `td-tmg` 8652 | models + API |
| TML | Instances/tabs/Servers/Settings/Account/Modrinth | `td-tml` 8653 | models + API |
| TMS | capture/scrcpy/RTMP/record/overlay/mic/TTS | `td-tms` 8654 | models + API |
| TMT | PTY/ANSI/grid/mouse/selection | `td-tmt` 8655 | PTY models + API |
| TMV | media/preview/inspector/timeline | `td-tmv` 8656 | models + API |

กติกา: UI ทุกหน้าต้องเปิดได้ใน TMA; action ที่ backend ยังไม่มี route ต้องแสดง
error จริง (ห้าม fake) และต้องเพิ่ม route ใน backend ไม่ใช่แก้ UI

## งาน (Tasks)

- [x] สรุป UI/ฟีเจอร์ของแต่ละแอป (จาก HTML/CSS) เป็นสเปกหน้าจอ
  - [x] TMC → [`M05-tmc-ui-spec.md`](M05-tmc-ui-spec.md) (4 หน้า: App Center, DNF, Servers, Wallpapers)
  - [x] TMV → [`M05-tmv-ui-spec.md`](M05-tmv-ui-spec.md) (editor: media/preview/inspector/timeline + animation)
  - [x] TMT → [`M05-tmt-ui-spec.md`](M05-tmt-ui-spec.md) (terminal: PTY/ANSI/glyph grid/mouse/selection)
  - [x] TMS → [`M05-tms-ui-spec.md`](M05-tms-ui-spec.md) (stream studio: capture/scrcpy/RTMP/record/overlay/mic/TTS)
  - [x] TMF → [`M05-tmf-ui-spec.md`](M05-tmf-ui-spec.md) (file manager: browse/copy/move/archive/disks/viewer/chooser)
  - [x] TMG → [`M05-tmg-ui-spec.md`](M05-tmg-ui-spec.md) (game IDE: editor/TSL/explorer/build-run/tools/Spotify)
  - [x] TML → [`M05-tml-ui-spec.md`](M05-tml-ui-spec.md) (launcher: instances/servers/mods/Modrinth/auth/skin/java)
  - [x] TMSystem → [`M05-tmsystem-ui-spec.md`](M05-tmsystem-ui-spec.md) (server console: files/disks/startup/firewall/settings/terminal)
  - [x] TMGit → [`M05-tmgit-ui-spec.md`](M05-tmgit-ui-spec.md) (git server: repos/upload/history/files/releases/settings)
- [ ] ย้ายทีละแอป: ย้าย backend → C, แล้วผูก UI ผ่าน TMA กับ web assets เดิม
  - [~] TMC → โมดูล `td-tmc` (2026-12-13): App Center `.desktop` catalog +
        DNF mirror presets/classify/repo render + launch planning (Exec argv,
        terminal wrap, managed id, `Path` resolve) + blacklist JSON + Wayland
        socket fallback + wallpaper model (safeName/ext/normalizeConfig/fit/
        allowed-root) + desktop environment (runtime/session/Wayland/bus) +
        process identity/close-plan + /proc snapshot/services/locks +
        SHA-256/catalog JSON/SVG scan + spawn (stderr/timeout) + wallpaper
        atomic save/revision + detached spawn/services เป็น C ล้วน + native JSON
        HTTP API (apps/launch executes/blacklist/mirrors/wallpapers/services)
        + 11 exec tests (รวม TERM/KILL จริง); ยังไม่มี UI/ffprobe/ไอคอน/systemd stop
  - [~] TMGit → โมดูล `td-tmgit` (2026-12-13): repo name/path validation,
        upload limits/message, git argv builders, repo operations (init/add/
        commit/HEAD ls-tree/create) + JSON HTTP API (`--serve`; health/repos/
        summary/history/files/upload/multipart/releases/assets/archive) +
        5 exec tests; ยังไม่มี HTML UI
  - [~] TMT → โมดูล `td-tmt` (2026-12-13): headless VT core (grid/UTF-8/C0/
        ESC/CSI/OSC/SGR/alt-screen/modes) + main-screen scrollback history +
        selection text + PTY spawn/read/write/resize/wait + session registry
        (t1..tN, non-blocking read, resize limits, close) + portal launch
        queue (50 entries, 30s TTL, FIFO claim) + loopback JSON API
        (health/config/launch/terminal CRUD/input/resize) + SSE `/stream`
        (base64 data, `id:` = output byte offset, Last-Event-ID/?since=
        resume, exit event) + poll-based multiplexing (input/resize while a
        stream is open, 32 streams) + 5 exec tests;
        ยังไม่มี terminal widget/mouse selection/clipboard/UI
  - [~] TMSystem → โมดูล `td-tmsystem` (2026-12-14): firewall port specs,
        service table, startup entry validation, session names + tmux argv +
        `lsblk -P` disk inventory (ซ่อน system disk ผ่าน mount/`PKNAME`
        subtree, partitions uuid/fstype/mount/swap, fstab automount marker) +
        `/dev` path/action/visible-device guards + privileged action argv plans
        (mount/unmount/format/rename/partition/reset) + fork/exec execution +
        atomic fstab automount rewrite (marker/escaping/uid-gid-umask guards) +
        `--helper` root entry point (stdin key=value, tool allowlist, own
        `lsblk` inventory, sudo/setuid caller-uid pinning, fixed paths/env,
        no_new_privs, fake-tool self-test) + files-root path jail/listing/
        file read + startup `startup.json` store and tmux execution +
        enable/disable, live `has-session` detection (409 when running),
        stop, `capture-pane` output and boot pass (skip disabled/running) +
        loopback files/startup JSON API (Host/Origin guards) + create/
        save/mkdir/rename/delete/upload (bounded multipart, staged atomic
        writes, symlink-safe recursive delete) + 3 tests; ยังไม่มี UI และยังไม่มี
        sudoers/polkit drop-in ที่ติดตั้งจริง
  - [~] TMF → โมดูล `td-tmf` (2026-12-13): path containment, copy names,
        archive kind/folder/compression/member safety, fs classes +
        device/uuid/fstype checks, real filesystem execution (list/mkdir/
        touch/rename/copy with collision names + symlink preservation/
        recursive remove, ownership guards) + recursive search + file-kind
        classification + atomic zip/tar.gz create/extract with member and
        staged-tree safety + 6 exec tests; loopback files HTTP API (8254,
        จำกัดใน `/run/tmos/var/tmf/root` ต่อ boot) ติดตั้งเป็น unit จริงและ
        ตรวจจากในระบบที่บูตแล้ว; ยังไม่มี progress/cross-device transfer,
        disks I/O, file viewer, UI
  - [~] TMV → โมดูล `td-tmv` (2026-12-13): timeline clip end/duration/overlap,
        attribute ranges, freeze clamps, VAAPI export argv + 3 exec tests;
        loopback validate HTTP API (8255) รายงาน `encode:false` เพราะ image
        ไม่มี FFmpeg; ยังไม่มี import/render/export jobs/UI
  - [~] TMS → โมดูล `td-tms` (2026-12-13): RTMP/VAAPI/stream config,
        capture/publisher/recorder/remux/transcode argv, phone/scrcpy, overlay,
        recording probe + 3 exec tests; loopback settings/plan HTTP API (8256)
        คืน argv ที่จะรันจริงและรายงาน `encode:false`/`scrcpy:false`;
        ยังไม่มี workers/execution/UI
  - [~] TML → โมดูล `td-tml` (2026-12-13): instance/memory/meta/args, Java
        name/major/pick, Modrinth refs/limits/hashes, device-code state +
        3 exec tests; loopback launcher HTTP API (8257) รายงาน
        `download:false`/`auth:false`/`java:false` เพราะ image ไม่มี JDK/
        downloader/token exchange; ยังไม่มี downloads/install/auth exchange/UI
  - [~] TMG → โมดูล `td-tmg` (2026-12-13): project path/rename/root, TME
        build-output/build/run argv, TSL build/check/run argv, tool whitelist,
        TME CLI discovery + real `build` execution (project cwd, fixed argv,
        poll-drained bounded capture) + 4 exec tests; loopback IDE HTTP API
        (8258) ให้ path/argv model และรายงาน `tme:false`/`build:false`/
        `run:false`/`tsl:false` โดยไม่มี route ที่ spawn process;
        ยังไม่มี compiler/fs/UI
- [ ] เทียบภาพกับ web UI เดิม
- [ ] แทน `tmos-*-server.service` (node) ด้วย service ของ C
- [ ] Server App (TMSystem/TMGit) → C
- [ ] ลบ nodejs + asset ที่ไม่ใช้

## ลำดับการย้าย (แนะนำ)

เริ่มจากแอปเล็ก/พึ่ง external น้อย → ใหญ่:

| ลำดับ | แอป | โมดูลเป้าหมาย | เหตุผล |
|---|---|---|---|
| 1 | TMC | `td-tmc` | เล็กสุด (~2.3k), logic ส่วนใหญ่ pure (catalog/mirror/wallpaper) |
| 2 | TMGit | `td-tmgit` | ~8.5k, ส่วนใหญ่เรียก `git` CLI |
| 3 | TMSystem | `td-tmsystem` | ~13k, UI + privileged helpers |
| 4 | TMT | `td-tmt` | ~6k, ต้องพอร์ต VT parser + PTY |
| 5 | TMF | `td-tmf` | ~13k, ต้องมี image/archive |
| 6 | TML | `td-tml` | ~36k, ต้องมี HTTPS/zip/java |
| 7 | TMV | `td-tmv` | ต้องมี FFmpeg + timeline/keyframes |
| 8 | TMS | `td-tms` | ต้องมี KMS/scrcpy/FFmpeg/overlay/TTS |
| 9 | TMG | `td-tmg` | ต้องมี TME runtime/Spotify — หนักสุด |

> ทุกโมดูลเริ่มด้วย **pure model slices + exec tests** (แบบ `td-shell`/`td-tmc`)
> แล้วจึงผูก UI ผ่าน TMA; โมดูลใหม่ต้องมี `Version`/`module.conf`/; โมดูลใหม่ต้องมี `Version`/`module.conf`/
> `build.sh`/`pack.sh`/`update.sh`/`src/`/`tests/` และ pin ใน `versions.json`

## เกณฑ์ผ่าน (Definition of Done)

- [ ] ทุกแอป (ยกเว้น TMB) เป็น native C, ไม่ใช้ node/HTML
- [ ] หน้าตาเหมือน web เดิม (เทียบภาพต่อแอป)
- [ ] ฟีเจอร์หลักทำงานครบตามเดิม
- [ ] `nodejs` ไม่ถูกเรียกที่ไหนใน runtime
- [ ] พอร์ต/`.desktop` เดิมไม่เปลี่ยน

## การทดสอบ/หลักฐาน (Tests & evidence)

- เทสต์ต่อแอป (fixture + UI)
- ภาพเทียบ UI เดิม vs ใหม่ ต่อแอป
- ตรวจว่าไม่มี dependency nodejs เหลือ

### ด่าน QEMU (M0.5 guest smoke) — ผ่าน (2026-12-13)

`App/TD/tools/qemu-m05-guest.sh` บูตเคอร์เนลโฮสต์ใน QEMU (`q35`, KVM,
`-net none`) ด้วย initramfs ที่ประกอบเอง (ไม่ต้อง root) แล้วรันไบนารีทั้ง 9 แอป
+ `td-shell` จาก `/td/lib` ของ guest:

- version/loader smoke ของทั้ง 10 ไบนารี (libtd-* โหลดจาก `/td/lib`);
- TMF: list/search/copy, สร้าง+แตก zip และ tar.gz ตรวจเนื้อหา, และ tar ที่มี
  `../evil.txt` ถูกปฏิเสธโดยไม่มีไฟล์หลุด;
- TMT: grid, scrollback history, PTY จริง (`/dev/ptmx` + devpts ใหม่) ทั้ง
  stdout และ exit code, session registry (`--session-demo`), launch queue
  (`--launch-demo`) และ JSON API บน loopback (`--serve 0` → `GET
  /api/health` = `"pty":true`);
- TMGit: create/add/commit/ls-tree ผ่าน git ของ guest;
- model CLI ของ TMC (`--sha256`), TMSystem (`--service-port`, `--disks`,
  `--disk-action`, `--disk-allowed`, `--disk-plan`, `--disk-exec`,
  `--helper`, `--helper-gate`, `--path-clean`, `--files-list`, `--files-read`,
  `--files-create`, `--files-save`, `--files-mkdir`, `--files-rename`,
  `--files-delete`, `--files-upload`, `--startup-add`, `--startup-list`,
  `--startup-enable`, `--startup-run`, `--startup-output`,
  `--startup-boot`), TMV (`--duration`), TML
  (`--instance-name`), TMS (`--rtmp`), TMG (`--project-name`, `--tme-find`,
  `--build-run`);
- TMC JSON HTTP API บน loopback ของ guest (`ip link set lo up` + bash
  `/dev/tcp` → `GET /api/health` = `{"ok":true}`);
- TMT JSON API + SSE บน loopback (`POST /api/terminal` แล้ว `GET
  /api/terminal/t1/stream` → base64 output + `event: exit`);
- TMSystem files/startup บน loopback: `GET /api/files` เห็นไฟล์จริง,
  `?path=../etc` → 400, symlink ออกนอก root → 400, startup store + run
  ผ่าน tmux ปลอม (`session=tm-st-…`, argv ครบ), create/save/mkdir/rename/
  delete และ multipart upload (ไฟล์ + body ถูกต้อง, `path=../etc` → 400),
  startup enable/disable + live session detection (run ซ้ำ → already running),
  HTTP PATCH/DELETE/stop (stop ซ้ำ → 409, `running` เปลี่ยนตาม session จริง),
  `capture-pane` output (`pane:tm-st-…`) และ boot pass (ข้าม disabled/
  running, entry cwd ผิดนับ failed โดยไม่หยุด entry อื่น);
- TMG: `--tme-find` เจอ CLI ตามลำดับ candidate, `--build-run` รัน build จริง
  ใน cwd ของโปรเจกต์ (`success=1`/`exit=0`, stdout/stderr แยก, exit 7 →
  `exit=7` + CLI exit 5, ไม่มี CLI → exit 4);
- ติดตั้งลงดิสก์: guest format `/dev/vda` เป็น ext4, ติดตั้ง bin/lib ลง
  `/opt/tmos` พร้อม manifest 10 แอป, mount proc/sys/dev แล้วรันชุดทดสอบซ้ำ
  จาก installed root ผ่าน `chroot`: version ครบ 10, lib layout, TMF list,
  TMT VT, TMG build (fake TME) และ TMC HTTP health.

ผล: `[m05] RESULT PASS` 118 checks (log `/tmp/td-qemu-m05-run24.log`,
serial ที่ `/tmp/opencode/qemu-m05/serial.log`). ยังเป็น build/fixture-level
(kernel เดียวกับ initramfs; ยังไม่ boot image ที่ติดตั้งจริง) ไม่ใช่
ฮาร์ดแวร์จริง

**แผน QEMU ต่อจากนี้:** รันชุดเทสต์เต็ม (`tools/module-test.sh`) ใน guest,
รัน ASan ใน guest, ทดสอบ TMC spawn/stop และ HTTP API ครบทุก route ใน guest,
ทดสอบ TMT HTTP API + SSE ครบทุก route ใน guest (ตอนนี้ health/spawn/stream;
ต่อด้วย launch/input/resize/Last-Event-ID reconnect ระหว่างมี output), และเมื่อ
M2 พร้อมให้รัน Wayland client จริงใน QEMU/virtio-gpu (ต่อยอด `qemu-m1-guest.sh`).

## ความเสี่ยง (Risks)

| ความเสี่ยง | บรรเทา |
|---|---|
| ปริมาณ JS ~121k บรรทัด → งานใหญ่ | ทำทีละแอป, เริ่มจากแอปที่เล็ก/ใช้บ่อย |
| UI native ไม่เหมือน web เป๊ะ | ใช้ snapshot เทียบทีละหน้า |
| backend route ยังไม่มี | เพิ่ม route ใน native C backend (UI ยังเป็น web เดิม) |
