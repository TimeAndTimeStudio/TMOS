# Agent context (read this first)

Owner: Time And Time Studio · Repo: `/home/timeandtime/Documents/EDIT/TMOS` · Remote: TimeAndTimeStudio/TMOS (GPL-3.0-or-later)

## Communication rules
- **Reports: short English** (bullets, evidence, token-efficient).
- **Questions / discussion: Thai.**
- Never claim hardware results from QEMU. Hardware stays `NOT RUN` until run.

## Current state (2026-12-17)
- **Full QEMU build green**: `./build.sh` exit 0, 21/21, 1913 s
  (`docs/td/evidence/qemu-build-2026-12-17-r44.md`). No preflight bypass.
  - mirror lock `freedif`; 12 vCPU guest; Fedora 45 target
  - owner lock now selects mesa 26.3.2 / ffmpeg n9.1 / libva 2.24.1 /
    gmmlib 22.10.2 / intel-media 26.3.5; conflicting args are refused
  - verify-usb checks the TD media path (GNOME blocks gated, not skipped)
  - image `TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img` sha256
    `01dbc675…89e4`; ships `/usr/share/licenses/tmos/LICENSE` (GPL-3.0-or-later)
- Media cache `TMOS-data/work/media/host-45` is complete with **target-release**
  artifacts imported from the guest (`build/media-import.sh`); host Fedora 44
  builds are refused (LLVM 22 vs 23). Next run should skip media compiles.
- Hardware acceptance (AMD RX 6600 / Intel N100): **NOT RUN**.
- Steam: restored as a self-contained bundle (commit `ee9b824`): the official
  launcher archive + `steam32-gl` + bundled Xwayland under `/opt/tmos`; the
  `/usr/bin/steam` wrapper exports the bundle paths only. No system-wide
  XWayland/i686 packages (`verify-usb` rejects leaks). See
  `docs/td/STEAM-BUNDLE-PLAN.md`.
- Installer: restored and now verified end-to-end in QEMU. The official
  `installation-smoke` reached "Installation complete" (rc=0) and
  `installed-system-smoke` passed (rc=0): TD stack running, ports 8251–8258 +
  8650 with `200 {"ok":true}`, hostname/machine-id/logind healthy.
  Evidence: `docs/td/evidence/qemu-install-2026-12-18.md`.
  Known non-TD QEMU failures: `auditd`/`audit-rules`, `chronyd`.
- Steam now ships (launcher + 32-bit GL + bundled Xwayland under `/opt/tmos`);
  no system XWayland/i686 Mesa. Final release image
  `sha256 8ce1b58c…9446` (non-serial installer).

## Superseded state (2026-12-16)
- QEMU chain green: **r35 85/85** (`docs/td/evidence/qemu-chain-2026-12-16-r35.log`)
  - `engine-tmc-cards` (TMC page via libtd-web: articles=9), `static-tmf..tmv`, negative designed-fail, acceptance qemu=1.
- libtd-web: HTML/CSS/JS engine (P0–P4 core) + JSON + loopback fetch; `td_web_js_run_document` runs all page scripts in one scope.
- App servers (C) serve static UI: tmf/tms/tml/tmt `web/`, tmv `public/`; health 200.
- Open: class + switch parsers landed. TMT advances 439 -> 1245 (next edge).
  TMF segfaults in call_function: node->kids invalid (call_function ~line 1063
  of td-web-js-eval.c) -> a V_FUNC value holds a bad node/pointer. Next:
  func values now carry a magic word (corrupt values error instead of crashing);
  requestAnimationFrame no longer recurses immediately. TMF still dumps core.
  Next: run the -g lib under gdb if installable, else bisect TMF scripts.
- Blocked on user: USB build (`./build.sh` + sudo), AMD RX 6600, Intel N100.

## Key commands
```
cd App/TD && make                     # build all modules
bash tools/module-test.sh modules/libtd-web
bash tools/qemu-m8-desktop.sh --full --keep
D=$PWD/../../TMOS-data/output/apps   # bundles
TD_WEB_RUN=1 TD_WEB_BASE=http://127.0.0.1:8834 \
  modules/libtd-web/build/td-web-page $D/TMF/tmf-1.0.0/web/index.html 1000
```
Host app servers: `TD_<APP>_WEB_DIR=... td-<app> --serve <port>` (tmf 8254, tms 8256, tml 8257, tmv 8255, tmt 8252, tmc 8650).
- TMG was removed from the product on 2026-12-18 (no app, module, service,
  launcher entry, bundle or docs); port 8258 is no longer used.

## Rules of engagement
- Do not edit `tools/*.sh` while a QEMU gate is running.
- Serialize builds with image composition.
- QEMU-first; hardware after user grants access.
- Keep `docs/td/STATUS-2026-12-16.md` and this file updated; evidence in `docs/td/evidence/`.
## Known issue — DO NOT FIX YET (owner asked to remember)

`td-web-view` (the new libtd-web app window) launches on GNOME Wayland and stays
connected (Wayland socket fd, no log errors) but the window shows **black**.
Owner instruction: remember it and do not work on it yet. Investigate later:
buffer format/attach, initial configure size, or the painter drawing outside the
committed damage.
