# Native app UI — reuse libtd-web and td-web-view

Status: active (2026-12-19)
Goal: give the TD app servers a real window without reviving node/TMA or
reimplementing the app UIs.

## Decision

Reuse what already exists:

| Existing piece | Reused as |
|---|---|
| `libtd-web` (`td_web_load`, CSS, JS subset, painter) | HTML/CSS/JS engine |
| `td-web-view` | xdg-shell window that renders a page |
| App bundles `web/` or `public/` | UI assets already shipped on the media |
| `td-tmc/tmf/tml/tms/tmt/tmv` | native backend/API (unchanged) |
| `td-shell` Overview | launcher, now spawns `td-web-view` |
| `td-compositor` | window compositor |

No new UI toolkit and no node runtime.

## Launch path

1. Overview resolves the app card to its id (`TMC` → `tmc`).
2. It looks for, in order:
   - `/opt/tmos/apps/<id>/web/index.html`
   - `/opt/tmos/apps/<id>/public/index.html`
   - `/opt/tmos/apps/<id>/index.html`
3. It spawns:
   `td-web-view --run --title <NAME> <page>`
4. `td-web-view` loads the document with `td_web_load`, runs page scripts with
   the libtd-web JS interpreter and paints into its own xdg window.

The retired `run-<id>.sh` (node + TMA) is not used.

## What already works

- Static HTML/CSS painting and the bundled bitmap text.
- Local relative assets (`web/`, `public/` trees are installed under
  `/opt/tmos/apps/<id>/`).
- Script execution for the libtd-web JS subset (`--run`).
- Window creation through the compositor.

## Gaps to close (in this order)

1. **Input**: keyboard/pointer events are not forwarded to the page yet;
   `td-web-view` has no focused form handling. Add a small input bridge:
   keys → focused element, pointer → hit-tested box.
2. **Scrolling**: page overflow needs a scroll offset and wheel keys.
3. **Fetch/API**: pages call their backend on `127.0.0.1`; expose a minimal
   fetch shim backed by the C server APIs (TMC 8650 etc.) or bind the page to
   the server's existing loopback endpoints.
4. **Window policy**: title bar, resize, close, one window per app, focus
   switching through the compositor.
5. **Fallback**: if a page is missing, show a dark “no UI bundle” card with the
   app name instead of silently doing nothing.
6. **Tests**: extend `test-shell-panel` to assert `launch: web ...`; add a
   `td-web-view` render test for each app's `index.html`.

## App map

| App | Page | Backend port |
|---|---|---|
| TMC | `web/index.html` | 8650 |
| TMF | `web/index.html` | 8254 |
| TML | `web/index.html` | 8257 |
| TMS | `web/index.html` | 8256 |
| TMT | `web/index.html` | 8252 |
| TMV | `public/index.html` | 8255 |
| TMB | `tmb` binary (Chromium) | — |

TMB stays its own binary; it is not a libtd-web page.

## Phases

- **P1 (now)**: Overview spawns `td-web-view` for TM* cards; static page shows.
- **P2**: input + scroll in `td-web-view`.
- **P3**: fetch shim to the app servers; TMC/TMF/TMT usable.
- **P4**: multi-window focus/close via compositor.
- **P5**: tests and removal of the legacy `run-*.sh` desktop Execs.

## Non-goals

- Reviving node/TMA.
- Reimplementing app UIs in C widgets.
- Full Chromium features (WebGL, EME) in libtd-web.