# TD app UI reference — web UI in TMA (current plan)

Decision (2026-12-15, latest): the app UI is the **existing web UI opened in
TMA**, not a TUI and not a libtd-widget window.  `libtd-widget` is used only by
the shell/compositor (M3/M4); app UIs do not link or paint with it.

- App window: TMA (`App/<APP>/tma.conf`, `run-<app>.sh`) pointed at
  `http://127.0.0.1:<port>/` (TMC 8650, TMF 8651, TMG 8652, TML 8653,
  TMS 8654, TMT 8655, TMV 8656).
- UI source of truth: `App/<APP>/web` (HTML/CSS/JS) — colours, layout and
  every page/tab stay exactly as they are.
- Backend: native C modules (`td-<app>`) must serve the same `/api` routes the
  Node server did.  A missing route shows the real error; the UI is not
  redesigned to hide it.

## Design tokens (for checking the web UI)

| App | CSS | tokens |
|---|---|---|
| TML / TMF | `App/{TML,TMF}/web/css/style.css` | bg `#0e0e11`, surface `#141417`, border `#2c2c32`, text `#f1f1f4`, muted `#9c9ca6`, accent `#ff8a1e`, accent-dim `#e26e00`, danger `#ff7a6e`, warn `#ffd166`, radius 0 |
| TMC | `App/TMC/web/css/style.css` | dark surfaces `#101010`–`#303030`, warm accents (`#241a10`, `#432321`) |
| TMG | `App/TMG/tool/pixel/style.css` | IDE palette `#1e1e1e`, `#252526`, `#2d2d30`, accent `#ff8c00`, string `#6a9955` |
| TMS | `App/TMS/web/css/style.css` | TD tokens + stream panel |
| TMT | `App/TMT/web/css/style.css` | terminal grid |
| TMV | `App/TMV/public/style.css` | 3-pane editor |

## Layout extracted from CSS

| App | main grid | sidebar/first column | base font |
|---|---|---|---|
| TMC | `repeat(auto-fill,minmax(220px,1fr))` | - | 15px |
| TMF | `220px 1fr` | 220px | default |
| TMG | editor `repeat(2,34px)` controls | - | 13px |
| TML | `260px 1fr` | 260px | 13px |
| TMS | `minmax(0,1fr) 338px` | right panel 338px | 17px |
| TMT | terminal grid | - | - |
| TMV | `235px minmax(300px,1fr) 270px` | 235px / 270px | 10px |

## Screen map (web pages served to TMA)

```
TMC  App Center, DNF mirror, Servers, Wallpapers
TMF  browse/copy/move/archive/disks/viewer/chooser
TMG  project/editor/TSL/explorer/build-run/tools
TML  Instances (+ tabs), Servers, Settings, Account, Modrinth
TMS  capture/scrcpy/RTMP/record/overlay/mic/TTS
TMT  terminals, PTY/ANSI grid, mouse/selection
TMV  media/preview/inspector/timeline/animation
```

## Non-goals

- No TUI/ANSI/termios UI and no `td-<app> --ui` window.
- No browser other than TMA for app windows (TMB stays the browser app).
- No UI redesign: fix/extend the native backend, keep HTML/CSS as-is.
