# TMSystem (Time Mini System) — Development Specification v1.3

| | |
|---|---|
| **Document status** | Draft v1.3 — planning only, no implementation exists yet |
| **Date** | November 16, 2026 |
| **Project name** | TMSystem — *Time Mini System* (`tmsystem`) |
| **Supersedes** | `TMSystem-SPEC-v1.2.md` (and v1.1, v1.0) |
| **Terminal** | **TMT** (`Time Mini Terminal`) — absorbed into this repository (§0, §4.1) |
| **Stack** | **Node.js built-in modules only (no npm packages)** · plain HTML/CSS/JavaScript · tmux system tool (startup runner only) · local filesystem (no database) |
| **Primary platform** | Linux server (macOS for development — **the terminal feature is Linux-only**, §2.3). Windows not supported in v1. |

---

## 0. Changes

**v1.3 (this version) — TMT absorbed, two icons**

| Decision | v1.2 | v1.3 |
|---|---|---|
| Terminal | Link out to the existing web terminal via `TERMINAL_URL` (+ optional `TERMINAL_URL_TEMPLATE`) | **TMT is copied into this repository and run by TMSystem.** `TMT/src` + `TMT/web` (+ `bin`, `APP_VERSION`) are copied to `tmt/`, the original `TMT/` folder is deleted after the copy is verified. TMSystem serves TMT's frontend at **`/terminal`** and proxies TMT's API under **`/tmt/*`** (§4.1, §7, §8.4) |
| Config | `TERMINAL_URL`, `TERMINAL_URL_TEMPLATE` | **Removed.** Replaced by `TMT_URL` (base of the TMT backend, default `http://127.0.0.1:8655`) |
| Header link | Shown only when `TERMINAL_URL` is set | Always shown: **Terminal ↗** → `/terminal` (same origin, new tab) |
| Icons | Single `favicon.svg` ported from TimeGit | **Two supplied SVGs**: the version **with a background** is the title icon (`public/favicon.svg`); the version **without a background** is used inside the page (`public/img/logo.svg`) |
| Frontend code | Only TimeGit-derived code | Plus a **verbatim copy of TMT's frontend** under `tmt/web/`, with four documented edits in `js/app.js` (§4.1) |

**v1.2 changes, still in force:** `node:` built-ins only (no npm packages, no `node_modules`, no install step); `node:http` + hand-written router/static server; uploads as per-file raw `PUT` into a session + one `commit`.

**v1.1 changes, still in force:** the existing web terminal is used (TMSystem only reuses it); there is no login.

> *tmux is an operating-system program, not an npm package, and is still required by the startup runner. If it must go as well, see the fallback in Appendix A.*

**Migration status (performed 2026-11-16, before any other implementation):**
`TMT/src`, `TMT/web`, `TMT/bin` and `TMT/APP_VERSION` were copied to `tmt/` (29 files) and the original `TMT/` folder was **deleted with no archive kept**, on the owner's explicit instruction. Verification carried out before the deletion:
- `diff -r` of `src/` and `web/`, and of `bin/pty_helper` + `APP_VERSION` → byte-identical;
- the copy started standalone (`TMT_PORT=8699`): `GET /api/health` → `status: ok`, `pty.available: true`, `/` and `/css/style.css` → 200;
- a real PTY session was created through the copy, `echo TMT-COPY-OK-$((6*7))` returned `TMT-COPY-OK-42` over the SSE stream, session deleted;
- the same checks repeated **after** the deletion → still healthy;
- no file in the repository references `TMT/` any more.

What was deliberately **not** copied: `.git` (history belongs to the upstream TML repository), `tests/`, `build.sh`, `pack.sh`, `update.sh`, `install-deps.sh`, `run-tmt.sh`, `TMT.desktop`, `tmb.conf`, `validate-web-bundle.cjs` — none are needed at runtime (`config.json` is read from the data directory, not from the project root).

---

## 1. Project Overview

TMSystem is a small web control panel for one server. It adds three things next to the terminal the administrator already has:

| # | Feature | Summary |
|---|---|---|
| 1 | **File manager** | Browse a managed folder; **upload** files and folders; **rename**; **delete**. |
| 2 | **Startup commands** | **Add / remove** commands that are started automatically **when the machine boots**, each in its own persistent terminal session. |
| 3 | **Terminal access** | A header link and per-entry **Open in terminal** buttons open **`/terminal`** — a page served by TMSystem that runs **TMT's own frontend** against **TMT's own backend** (copied into `tmt/` and started by TMSystem). Opening, running programs in, leaving, returning to and adding/closing terminals stays TMT's job. |

UI: the TimeGit design (dark, square, orange accent) for pages 1–2; **`/terminal` is TMT's own UI** (§3.5).

> ⚠️ **No login means the network is the only protection.** Anyone who can reach TMSystem's port can delete files, add boot-time commands (= run code on the machine at every boot) **and drive a shell through the TMT proxy (§11.2)**. §11 explains the defaults that keep this acceptable (loopback only, explicit opt-in for anything else) and what you must do if you expose it.

---

## 2. Goals and Limitations

### 2.1 Goals
- **G1.** Manage files in one managed root folder: list, upload, rename, delete.
- **G2.** Boot-time commands that are easy to add/remove and visible afterwards (state, last output, attach command).
- **G3.** Reuse the existing terminal (**TMT**) without writing terminal code: its frontend and backend are copied in and run by TMSystem; no code is written for a terminal emulator, PTY or session manager.
- **G4.** Same look and feel as TimeGit for the Files and Startup pages.
- **G5.** Safe given the no-login choice: loopback by default, request guards against hostile web pages, strict path handling, a jailed proxy to the terminal backend.
- **G6.** Tiny: **zero dependencies**, about fourteen small server files, no front-end framework or build step.

### 2.2 Non-goals (v1)
Writing a terminal emulator, PTY layer or session manager (TMT's code is reused as-is) · WebSocket server of our own · login, users, roles · file editor/viewer · file download · new-folder button · move/copy · chmod/chown · trash/restore · process monitoring · cron UI · built-in TLS · Windows support · keeping the absorbed TMT copy in sync with any upstream.
*Download, New folder, multi-select delete and optional authentication are the likely v2 items; nothing here blocks them.*

### 2.3 Known limitations

| Limitation | Notes |
|---|---|
| Startup runner requires **tmux** | tmux keeps boot-time commands alive independently of TMSystem and lets any terminal attach to them. |
| **The terminal (TMT) requires Linux** | TMT's entry point calls `assertLinuxPlatform()`. On macOS the `/terminal` page cannot start; Files and Startup keep working (§7). |
| **The terminal requires a C compiler** | TMT builds its `pty_helper` on first use. Without `cc`, TMT runs but sessions cannot start and the page shows TMT's own error. |
| The absorbed TMT copy is a **snapshot** | It is no longer synced with any other checkout; there is no upstream to pull from (§13, Phase 4). |
| Terminal sessions live in the **TMT child process** | They survive TMSystem restarts (the child is detached and never killed by TMSystem) but not a machine reboot — unlike tmux startup sessions, nothing recreates them. |
| Persistence of terminals opened in the **original** TMT app is out of scope | The original `TMT/` folder is deleted in Phase 4; only TMSystem's copy remains. |
| Startup sessions do not survive a machine reboot | By design: they are recreated at the next boot by the startup entries. |
| Delete is permanent | No trash. Confirmation required. |
| Empty folders are not uploaded | Browsers do not send them. |
| No authentication | See §11. |

---

## 3. UI/UX Reference Analysis

### 3.1 Source
"UI like TimeGit" = the design system TimeGit took from https://github.com/TimeAndTimeStudio/Mod (`src/main/resources/timesmp-web/`, MIT), analysed in **TimeGit `SPEC.md` §3** by cloning and reading its HTML/CSS/JS. It was **not rendered in a browser**; visual parity is confirmed by eye in Phase 1. Copied CSS/JS keeps the MIT attribution comment.

### 3.2 Tokens (unchanged from TimeGit)

| Token | Value |
|---|---|
| Background / surfaces / line | `#0A0A0A` · `#111` / `#181818` · `#232323` |
| Text / muted | `#F2F2F2` · `#808080` |
| Accent / hover / danger | `#FF4D00` / `#FF6A2A` (text on accent `#0A0A0A`) / `#E53E3E` |
| Fonts | Space Grotesk 400/600, JetBrains Mono 400 (self-hosted woff2) |
| Shape | `border-radius: 0`, 1px borders, no shadows, dark only |
| Layout | `.wrap` ≤ 1120px, sticky 56px header, 16px gutters, breakpoints 640 / 641 / 1024 |
| Controls | 48px tap targets (40px ≥ 641px), mono 11px uppercase labels, accent focus outline |
| Motion | 150ms, `prefers-reduced-motion` honoured |

### 3.3 Components reused
Shell + skip link · page head · buttons · fields and inline `.row` forms with `.err` · `.rows`/`.item` · data table · badges · confirm `<dialog>` (bottom sheet on mobile) · toast · skeleton / empty / error+Retry via `fill()` · `el()` (text only, never `innerHTML`) · hash router · sticky mobile actions · dropzone + progress bar (from TimeGit).

### 3.4 New components

| Component | Design |
|---|---|
| **Brand logo** | The supplied SVG **without a background** (`/img/logo.svg`), 20×20, before the `TMSystem` wordmark in the header. `alt=""` (decorative; the wordmark carries the name). |
| **Title icon** | The supplied SVG **with a background** (`/favicon.svg`), linked from `<head>` on both pages. The dark square reads on light and dark browser chrome. |
| Breadcrumb | Mono muted path segments joined by `/`, each a link; last segment in `--text`. |
| File table | Name · Size · Modified · actions. Folder rows get a mono `DIR` badge, symlinks `LINK`. ≤ 640px: `.item` rows with actions under the meta line. |
| Output snapshot | `<pre>` in a `--surface` box, 1px `--line` border, JetBrains Mono 12px, max-height 40vh, scrollable, read-only. |
| Code chip | Mono text with a **Copy** ghost button (for the attach command). |

Both supplied SVGs are self-contained (no `<script>`, no external `href`, no raster data), 500×500 with `viewBox="0 0 375 375"`, artwork in `#ff751f`.

### 3.5 Deviations
English copy and browser locale; no login page or token storage; only needed CSS blocks copied; code split into small modules; XHR for upload progress; **`/terminal` is not restyled** — it ships as TMT's own page (Noto fonts, its own layout) so the copied frontend stays faithful; only its asset/API paths are rewritten (§4.1).

---

## 4. System Architecture

```
┌─────────────────────────── Browser ───────────────────────────┐
│ index.html + ES modules          tmt/web/index.html           │
│ Pages: Files · Startup           page: /terminal (TMT's own)  │
│ header: Terminal ──────────────►  └─ API base rewritten to    │
└──────┬──────────────────────────────────── /tmt/*  (§4.1) ────┘
       │ HTTP/JSON, raw PUT                 │ JSON + SSE (streamed)
┌──────▼────────────────────────────────────▼───────────────────┐
│ Node.js — node:http only, no packages                        │
│  guards: Host · Origin · custom header · limits              │
│  /api/files  /api/startup  /api/config                       │
│  /tmt/*  ────────────►  proxy to TMT_URL (allow-list, §8.4)  │
│  files.js (jail) · upload.js · startup.js · tmux.js          │
│  tmt.js (health + spawn + proxy) · audit.js                  │
│  static.js: public/ (primary) + tmt/web/ (secondary)         │
└──────┬──────────────────────────────┬─────────────────────────┘
       │ fs (jailed)                  │ spawn (detached) + execFile
┌──────▼──────────────┐      ┌────────▼─────────────────────────┐
│ FILES_ROOT/         │      │ tmt/src/index.js  (TMT backend)  │
│ (+ .tmsystem-tmp)   │      │  127.0.0.1:8655 · PTY sessions   │
└─────────────────────┘      └────────┬─────────────────────────┘
       data/: startup.json · audit.log · tmux.conf · tmt/
                                      │
                             ┌────────▼──────────┐
                             │ tmux server       │
                             │ (-L tmsystem)     │
                             │ tm-st-<entryId>   │
                             └───────────────────┘
```

**Principles:** the filesystem is the database; one module (`tmux.js`) talks to tmux and one module (`tmt.js`) talks to TMT; argument arrays only, never shell strings; thin routes, small services.

### 4.1 How TMT fits (absorbed, not linked)

TMSystem no longer links to a separately-installed terminal. It **contains** TMT:

1. **Copy** `TMT/src`, `TMT/web`, `TMT/bin`, `TMT/APP_VERSION` → `tmt/` (the original folder is deleted afterwards, §13 Phase 4). `src/` and `web/` must stay siblings because `src/terminal/session.js` loads `../../web/tmt.bashrc`.
2. **Backend** — `tmt/src/index.js` is spawned as a **detached child process** by `server/tmt.js` on first need and at boot, with a sanitized environment and `TMT_DATA_DIR=<DATA_DIR>/tmt`. TMSystem **never kills it**: terminal sessions survive a TMSystem restart, exactly as tmux sessions do. If a TMT backend already answers on `TMT_URL`, it is reused instead of spawning a second one.
3. **Frontend** — `tmt/web/` is served by TMSystem's static server as a **second jailed root**: `/terminal` → `tmt/web/index.html`, and `/css/*`, `/js/*`, `/fonts/*` fall back to `tmt/web/` when `public/` has no such file. `public/` always wins, so `public/favicon.svg` is used by both pages.
4. **API** — the browser calls **`/tmt/*`**, which TMSystem proxies to `TMT_URL` (§8.4). TMT's own routes (`/api/terminal*`, `/api/launch/*`) are never exposed at TMSystem's root, so the two `/api` namespaces cannot collide.
5. **Four edits to the copied `tmt/web/js/app.js`** (everything else in `tmt/` is byte-identical to the source it was copied from):
   | # | Change | Why |
   |---|---|---|
   | 1 | `api()` prefixes requests with `/tmt` | calls must go through the proxy |
   | 2 | the `EventSource('/api/terminal/…stream')` URL is prefixed with `/tmt` | SSE must go through the proxy |
   | 3 | the two `fetch('/api/terminal/…', {method:'DELETE'})` calls are prefixed with `/tmt` | they bypass `api()` |
   | 4 | `createSession()` reads optional `cwd` and `command` query parameters and, **when present, uses them and skips `/api/launch/claim`** | powers **Open in terminal** (§9.5) without stealing another window's queued launch |

   A `test/terminal-copy.test.js` asserts edits 1–3 are present and that no other line of the copy differs from the recorded checksums, so the copy cannot silently rot.

**Not shared:** no module of TMT is imported by TMSystem's `server/` code — the boundary is HTTP only. TMSystem writes no terminal, PTY or session code.

**Verified while planning** (Linux, tmux 3.4): `new-session -d -c <cwd>`, tagging via user options (`@tm_name`, `@tm_startup`), literal `send-keys -l` + `Enter`, `list-sessions -F` with options, `has-session`, `capture-pane -p`, `kill-session`, a dedicated server via `-L <name> -f <conf>`; the server exits when its last session ends (treated as an empty list). Detached sessions kept running when clients attached and detached.

**Verified about TMT while planning:** no npm dependencies (only `node:` and relative imports); API surface of `src/server/routes.js`; the launch queue/claim pair; `X-Frame-Options: SAMEORIGIN` + `frame-ancestors 'self'` (so an iframe was never an option); no CORS headers (so a cross-origin `fetch` was never an option); no query-string handling in its frontend; `assertLinuxPlatform()`; `web/tmt.bashrc` loaded by path from `src/terminal/session.js`.

**Not verified:** the proxy streaming SSE through `node:http`; the four `app.js` edits; spawn/reuse lifecycle; `capture-pane -S -200` exact output on the target tmux version; systemd `KillMode=process` on a real host (Phase 5); macOS behaviour; the reference/TimeGit UI was never rendered in a browser.

**Runtime baseline:** Node.js 22 LTS or newer, tmux ≥ 3.0 (tested 3.4), Linux (terminal feature), a C compiler for TMT's PTY helper.

**Dependencies: none.** No npm packages, runtime or development — this applies to the absorbed TMT code too (it has none).

| Built-in | Used for |
|---|---|
| `node:http` | HTTP server, proxy to TMT |
| `node:fs`, `node:fs/promises` | files, staging, static serving |
| `node:path`, `node:url` | path handling, URL/query parsing |
| `node:crypto` | random ids (`randomBytes`, `randomUUID`) |
| `node:stream/promises` | streaming request bodies to disk (`pipeline`) |
| `node:child_process` | `execFile` for tmux, `spawn` for the TMT backend |
| `node:os` | host name |
| `node:test`, `node:assert` | tests (`node --test`) |

The browser side is plain HTML/CSS/JS with no libraries. Self-hosted fonts (Space Grotesk, JetBrains Mono; SIL OFL) are static assets, not packages. TMT's own fonts (Noto Sans Mono, Noto Sans Thai; SIL OFL) arrive with the copy. **tmux** is an OS program used only by the startup runner.

---

## 5. Directory Structure and Configuration

```
tmsystem/
├─ package.json            # "type": "module", scripts only (start, test); NO dependencies
├─ README.md               # requirements, install (none), systemd unit, exposure warning
├─ .gitignore              # data/, files/
├─ deploy/tmsystem.service # example systemd unit (§11.5)
├─ server/
│  ├─ index.js             # boot: config → checks → dirs → listen → tmt ensure → run startup entries
│  ├─ config.js            # env settings + limits
│  ├─ app.js               # builds the request handler: guards → /api router → /tmt proxy → static → errors
│  ├─ router.js            # ~60 lines: method + pattern matching, JSON/query helpers
│  ├─ static.js            # serves public/ (primary) and tmt/web/ (secondary): MIME map, jail, no listing
│  ├─ security.js          # Host / Origin / custom-header guards, response headers
│  ├─ errors.js            # AppError + codes + central error handling
│  ├─ audit.js             # append-only JSON-lines audit log
│  ├─ files.js             # path jail (resolveSafe), list, rename, delete
│  ├─ upload.js            # upload sessions: create / put file / commit / cancel / expiry
│  ├─ tmux.js              # tmux wrapper (execFile)
│  ├─ tmt.js               # TMT backend: health, spawn/reuse, /tmt/* proxy
│  ├─ startup.js           # startup.json store + boot runner
│  └─ routes.js            # /api route table
├─ public/
│  ├─ index.html           # <link rel="icon" href="/favicon.svg">
│  ├─ favicon.svg          # supplied SVG WITH background — title icon
│  ├─ img/logo.svg         # supplied SVG WITHOUT background — header brand
│  ├─ css/app.css          # TimeGit tokens + needed components + §3.4
│  ├─ fonts/ · img/
│  └─ js/
│     ├─ main.js           # boot, hash router, header, prefill handling
│     ├─ ui.js             # el(), toast, dialogs, states, fill(), formatters
│     ├─ api.js            # api(), XHR helpers for upload progress
│     └─ pages/ files.js · startup.js
├─ tmt/                    # ABSORBED TMT — copied from TMT/, then TMT/ is deleted
│  ├─ src/                 # TMT backend (16 files), spawned as a child process
│  ├─ web/                 # TMT frontend — served at /terminal and /css,/js,/fonts
│  ├─ bin/pty_helper       # pre-built PTY helper (rebuilt on demand if missing)
│  └─ APP_VERSION
├─ test/                   # node:test: files, upload, startup, security, static, terminal-copy, tmt-proxy
├─ files/                  # default FILES_ROOT
└─ data/                   # startup.json, audit.log, tmux.conf, tmt/ (TMT's data dir)
```

| Variable | Default | Meaning |
|---|---|---|
| `PORT` | `3100` | Listen port |
| `HOST` | `127.0.0.1` | Bind address; non-loopback requires `ALLOW_REMOTE=1` |
| `ALLOW_REMOTE` | unset | Must be `1` to bind a non-loopback address (§11) |
| `ALLOWED_HOSTS` | *(empty)* | Extra accepted `Host` values (e.g. when behind a proxy/domain) |
| `TRUST_PROXY` | unset | `1` = use `X-Forwarded-For` for the IP recorded in the audit log |
| `DATA_DIR` | `./data` | State directory |
| `FILES_ROOT` | `./files` | The managed folder (created if missing) |
| `SHELL_BIN` | `$SHELL` or `/bin/bash` | Shell for startup sessions |
| `TMUX_BIN` | `tmux` | tmux executable |
| `TMT_URL` | `http://127.0.0.1:8655` | Base URL of the TMT backend. Must be `http(s)://` and loopback unless `ALLOW_REMOTE=1`. If nothing answers here at boot, TMSystem spawns `tmt/src/index.js` on this port |
| `MAX_STARTUP` | `50` | Max startup entries |
| `MAX_FILE_MB` / `MAX_TOTAL_MB` / `MAX_FILES` | `500` / `2000` / `5000` | Upload limits |
| `UPLOAD_TTL_MIN` | `60` | Idle upload sessions older than this are deleted |

Removed in v1.3: `TERMINAL_URL`, `TERMINAL_URL_TEMPLATE`.

---

## 6. Frontend Design

### 6.1 Routes and wireframes

| Hash | Page |
|---|---|
| `#files` or `#files/<encoded-relative-path>` *(default)* | Files |
| `#startup` | Startup commands |
| other | 404 |

`/terminal` is **not** a hash route: it is a real path serving TMT's own page (a separate document with its own CSS and JS).

Header: brand logo + `TMSystem` · nav **Files · Startup** · **Terminal ↗** (always present, opens `/terminal` in a new tab with `rel="noopener noreferrer"`) · right: mono muted host name. ≤ 640px: nav wraps under the brand (no bottom tab bar).

**Files**
```
FILES
Files
files / servers / minecraft                         (breadcrumb)
[ Upload files ] [ Upload folder ]    (drop files anywhere on the page)
████████░░░░ 54%  [Cancel]                          (only while uploading)
NAME                  SIZE       MODIFIED
[DIR] logs             —         Nov 15, 14:02      Rename  Delete
      server.jar     48.2 MB     Nov 14, 09:31      Rename  Delete
```
Folder rows navigate on click. Empty folder: "This folder is empty — upload files above."

**Startup**
```
STARTUP
Startup commands
Run when the machine boots, each in its own terminal session.
ADD STARTUP COMMAND
[ NAME ] [ FOLDER ] [ COMMAND                       ] [ Add ]
 minecraft   [ON] [RUNNING]            cd: servers/minecraft
 ./start.sh
 Output ▾   Open in terminal ↗   Run now   Stop   Disable   Remove
 ┌ output snapshot (last 200 lines, read-only) ─────────────┐
 │ …                                                         │
 └──────────────────────────────────────────────────────────┘
 Attach from any terminal:  tmux -L tmsystem attach -t tm-st-9c1d77ab  [Copy]
```
**Open in terminal ↗** is always shown (it opens `/terminal`, no template needed).

### 6.2 Behaviour

**Router.** Hash router as in TimeGit (`render()` on `hashchange`, scroll to top, focus `#view`, set `document.title`). Boot calls `GET /api/config` (limits, host name, `tmtAvailable`, whether tmux is available); failure → full-page error with Retry.

**Files page**
- `GET /api/files?path=…` through `fill()`; folders first, then natural name order.
- **Upload:** two hidden inputs (`multiple`, `webkitdirectory`) and drag-and-drop with recursive directory traversal (loop `readEntries()` until empty); paths are relative to the current folder. Flow (§10.1): `POST /api/uploads` → one raw `PUT` per file (4 in parallel, `XMLHttpRequest` for byte-level progress, aggregate progress bar) → `POST /api/uploads/:id/commit`. If the commit answers `409 EXISTS`, a dialog asks "N files already exist. Overwrite?" (up to 20 listed); confirming calls commit again with `overwrite=1` — the files are still staged, so nothing is re-sent. **Cancel** aborts in-flight requests and calls `DELETE /api/uploads/:id`.
- **Rename:** dialog with prefilled field; client check of §10.3 rules; server errors shown inline.
- **Delete:** confirm dialog (danger). File: "Delete 'name'? This cannot be undone." Folder: "Delete folder 'name' and everything inside it? This cannot be undone."

**Startup page**
- List via `GET /api/startup`; badges `ON/OFF` and `RUNNING` (accent) / `STOPPED` (muted).
- **Add:** inline form; success toast; list reload.
- **Run now:** `POST …/run`; `409 ALREADY_RUNNING` → toast "Already running".
- **Stop:** confirm "Stop 'name'? The program running in it will be terminated." → `POST …/stop`. The entry stays and will run again at the next boot.
- **Output ▾:** toggles the snapshot (`GET …/output`, refreshed on open and via a **Refresh** button; no polling).
- **Disable/Enable:** `PATCH`. **Remove:** confirm "Remove 'name' from startup? A session that is already running is not stopped." → `DELETE`.
- **Open in terminal:** `window.open('/terminal?cwd=' + encodeURIComponent(absCwd) + '&command=' + encodeURIComponent(attachCommand), '_blank', 'noopener')` (§9.5).
- **Prefill from a link:** opening TMSystem with `/?name=…&cwd=…&command=…#startup` opens the Add form prefilled; nothing is saved until the user presses **Add**. Query parameters are read once and removed from the URL with `history.replaceState`.

**Accessibility and security.** Skip link, focus-visible outline, `role="status"` toast, `<dialog>` for confirms, labelled inputs. All server strings (names, paths, commands, output snapshots) are inserted through `textContent` only.

---

## 7. Backend Design

| Module | Responsibility |
|---|---|
| `index.js` | Load config → verify Node/tmux → create `FILES_ROOT` and `data/` → wipe stale staging → generate `data/tmux.conf` → apply the bind rule (§11) → listen → `ensureTmt()` → `runStartupEntries()` → on `SIGINT/SIGTERM` close the HTTP server, **leave tmux sessions running** and **leave the TMT child running**. |
| `config.js` | Env parsing, defaults, refuse non-loopback `HOST` without `ALLOW_REMOTE=1`, validate `TMT_URL` (http/https, loopback unless `ALLOW_REMOTE=1`). |
| `app.js` | Builds the single request handler given to `http.createServer`: `hostGuard` → security headers → for `/api`: `originGuard` + `customHeaderGuard` (non-GET) → `router` dispatch (JSON bodies read with a 4 KB cap; raw file `PUT`s are streamed) → for `/tmt`: the same guards → `tmt.proxy` → otherwise `static` → JSON 404. Every handler runs inside `try/catch`. No CORS headers, ever. `index.js` sets `server.headersTimeout` to 60 s and `server.requestTimeout` to 30 min (large file PUTs). |
| `router.js` | Tiny router: `route(method, '/api/uploads/:id/files', handler)`, path-parameter extraction, `405` for a known path with the wrong method, helpers `readJson(req, maxBytes)` and `sendJson(res, status, body)`; query parsing with `new URL(req.url, 'http://localhost')`. |
| `static.js` | Two jailed roots: `public/` (primary) and `tmt/web/` (secondary, so `/css/*`, `/js/*`, `/fonts/*` and `/terminal` resolve to the copied TMT frontend). Decode the path once, reject NUL / `..` / backslash, `path.resolve` and require the result to stay inside its own root; `GET`/`HEAD` only; MIME map (html, css, js, svg, woff2, ttf, png, ico, json); `Cache-Control: no-cache` for html/css/js, `public, max-age=3600` otherwise; never lists directories. |
| `security.js` | §11 guards and headers. |
| `errors.js` | `AppError(status, code, message, extra)`; flat `{code, message}` JSON; stderr/paths/stacks only in logs. |
| `audit.js` | One JSON line per mutating action: `ts`, `ip`, `action`, `target`, `result`. Never logs file contents or terminal output. |
| `files.js` | `resolveSafe`, `listDir`, `renameEntry`, `deleteEntry`. |
| `upload.js` | In-memory upload sessions (`id → { dir, stagingDir, files, bytes, createdAt, busy }`); streaming `PUT` into staging; commit (validate → conflicts → backup → move → rollback); cancel; idle-session sweeper (every minute); startup wipe. |
| `tmux.js` | `execFile(TMUX_BIN, ['-L','tmsystem','-f',conf, …])` with sanitized env; 10 s timeout; "no server running" ⇒ empty list. |
| **`tmt.js`** | **Health probe `GET TMT_URL/api/health`; `ensureTmt()` spawns `node tmt/src/index.js` detached when nothing answers (sanitized env + `TMT_DATA_DIR`, `TMT_PORT`, `TMT_HOST`, `TMT_LOG_LEVEL=silent`), waits up to 10 s, never kills it; `proxy(req, res)` forwards `/tmt/*` to `TMT_URL` with an allow-list, streaming bodies and SSE.** |
| `startup.js` | `startup.json` store (atomic, 0600), validation, `runEntry`, `runStartupEntries`. |

**tmux wrapper rules.** Argument arrays only. The tmux server gets a **sanitized environment** (`PATH`, `HOME`, `USER`, `LOGNAME`, `LANG`, `LC_ALL`, `SHELL`, `TERM=xterm-256color`). Generated `data/tmux.conf`:
```
set -g mouse on
set -g history-limit 10000
set -g status off
set -sg escape-time 10
set -g default-terminal "xterm-256color"
```
Only sessions named `^tm-st-[0-9a-f]{8}$` are ever created, listed, captured or killed; any other tmux session is ignored.

**TMT child rules.** Spawned with `detached: true` and `unref()`; environment is the same sanitized set plus `TMT_HOST`, `TMT_PORT` (from `TMT_URL`), `TMT_DATA_DIR=<DATA_DIR>/tmt`, `TMT_LOG_LEVEL=silent`, `TMT_MANAGED_SERVER` **unset** (so the backend stays up while anything might attach). stdout/stderr go to `<DATA_DIR>/tmt.log`. TMSystem never sends a signal to it. A second `ensureTmt()` while one is starting is a no-op (single in-flight promise).

**Concurrency.** `startup.json` read-modify-write goes through one in-process mutex. Upload apply phases are serialised per target directory with a promise chain.

---

## 8. API Endpoint Specifications

Conventions: base `/api`; JSON; errors `{ "code", "message" }`; every non-GET request needs header `X-TMSystem-Request: 1`; relative paths use `/` and are relative to `FILES_ROOT` (`""` = root).

### 8.1 Config
`GET /api/config` →
```json
200 { "host": "myserver", "tmuxAvailable": true, "tmtAvailable": true,
      "limits": { "maxFileBytes": 524288000, "maxTotalBytes": 2097152000, "maxFiles": 5000 } }
```
`tmtAvailable` is a cached (≤10 s) result of `GET TMT_URL/api/health`.

### 8.2 Files
**`GET /api/files?path=<dir>`**
```json
200 { "path": "servers/minecraft", "parent": "servers",
      "entries": [ { "name": "logs", "type": "dir", "size": null, "mtime": "2026-11-15T14:02:11+07:00" },
                   { "name": "server.jar", "type": "file", "size": 50536448, "mtime": "…" } ],
      "truncated": false }
```
`type` ∈ `file | dir | symlink | other`; max 5,000 entries. Errors: `400 INVALID_PATH`, `404 NOT_FOUND`, `400 NOT_A_DIRECTORY`.

**Uploads — a four-call session (no multipart):**

| Endpoint | Request | Response / errors |
|---|---|---|
| `POST /api/uploads` | JSON `{ "path": "<target dir>" }` | `201 { "id": "<24 hex>", "expiresInSec": 3600 }` · `400 INVALID_PATH` · `404 NOT_FOUND` · `400 NOT_A_DIRECTORY` · `409 TOO_MANY_UPLOADS` |
| `PUT /api/uploads/:id/files?path=<relative file path>` | **Raw file bytes** as the body, `Content-Length` required | `204` · `400 INVALID_PATH` · `404 UPLOAD_NOT_FOUND` · `409 DUPLICATE_PATH \| UPLOAD_BUSY` · `411 LENGTH_REQUIRED` · `413 FILE_TOO_LARGE \| UPLOAD_TOO_LARGE \| TOO_MANY_FILES` |
| `POST /api/uploads/:id/commit?overwrite=0\|1` | — | `201 { "files": 14, "created": 12, "overwritten": 2 }` · `409 EXISTS` (session stays open; retry with `overwrite=1`) · `409 PATH_CONFLICT` · `400 NO_FILES` · `404 UPLOAD_NOT_FOUND` · `409 UPLOAD_BUSY` · `500 UPLOAD_FAILED \| ROLLBACK_FAILED` |
| `DELETE /api/uploads/:id` | — | `204` (idempotent; removes staging) |

```json
409 { "code": "EXISTS", "message": "2 files already exist.", "conflicts": ["a.txt","docs/b.md"], "total": 2 }
```

**`POST /api/files/rename`** `{ "path": "servers/a.txt", "newName": "b.txt" }` → `200 { "path": "servers/b.txt" }`. Errors: `400 INVALID_NAME | INVALID_PATH`, `404 NOT_FOUND`, `409 EXISTS`.

**`DELETE /api/files?path=<entry>`** → `200 { "deleted": true }`. Errors: `400 INVALID_PATH` (root, reserved staging folder, outside root), `404 NOT_FOUND`.

### 8.3 Startup commands
**`GET /api/startup`**
```json
200 { "entries": [ { "id": "9c1d77ab", "name": "minecraft", "cwd": "servers/minecraft", "command": "./start.sh",
                     "enabled": true, "running": true, "session": "tm-st-9c1d77ab",
                     "attachCommand": "tmux -L tmsystem attach -t tm-st-9c1d77ab",
                     "createdAt": "2026-11-15T14:02:11+07:00" } ] }
```
`running` = the session currently exists.

| Endpoint | Request | Response / errors |
|---|---|---|
| `POST /api/startup` | `{ "name", "cwd"?, "command" }` | `201 { "entry" }` · `400 INVALID_NAME \| INVALID_COMMAND \| INVALID_PATH \| NOT_A_DIRECTORY` · `409 TOO_MANY_ENTRIES` |
| `PATCH /api/startup/:id` | `{ "enabled": false }` | `200 { "entry" }` · `404 ENTRY_NOT_FOUND` |
| `DELETE /api/startup/:id` | — | `200 { "deleted": true }` · `404 ENTRY_NOT_FOUND` (a running session is **not** stopped) |
| `POST /api/startup/:id/run` | — | `201 { "entry" }` · `409 ALREADY_RUNNING` · `404 ENTRY_NOT_FOUND` · `500 TMUX_FAILED` |
| `POST /api/startup/:id/stop` | — | `200 { "stopped": true }` · `404 ENTRY_NOT_FOUND` (also when not running → `409 NOT_RUNNING`) |
| `GET /api/startup/:id/output` | — | `200 { "running": true, "text": "…last 200 lines…" }` · `404 ENTRY_NOT_FOUND` · `409 NOT_RUNNING` |

### 8.4 Terminal proxy (`/tmt/*`)
Everything under `/tmt` is forwarded to `TMT_URL` with the prefix stripped:

| TMSystem path | Forwards to |
|---|---|
| `/tmt/api/health` | `GET TMT_URL/api/health` |
| `/tmt/api/config` | `GET TMT_URL/api/config` |
| `/tmt/api/launch/claim` | `GET TMT_URL/api/launch/claim` |
| `/tmt/api/terminal` | `GET`, `POST` |
| `/tmt/api/terminal/:id` | `GET`, `DELETE` |
| `/tmt/api/terminal/:id/input` | `POST` |
| `/tmt/api/terminal/:id/resize` | `POST` |
| `/tmt/api/terminal/:id/stream` | `GET` (SSE, streamed, never buffered) |

Rules:
- **Allow-list only.** Any other path → `404 NOT_FOUND`. Methods outside the table → `405 METHOD_NOT_ALLOWED`.
- **Same guards as `/api`:** `Origin` (if present) must match and non-GET needs `X-TMSystem-Request: 1`.
- **Headers:** forward `content-type`, `accept`, `accept-language`, `last-event-id`, `cache-control`; set `host` to `TMT_URL`'s host; **drop** `cookie`, `authorization`, `x-forwarded-*` and `origin`. Response headers are forwarded except hop-by-hop ones; TMSystem adds `Cache-Control: no-store` to non-SSE responses.
- **Bodies** are streamed both ways (never buffered), so SSE and terminal input stay live.
- **Failures:** TMT unreachable → `503 TMT_UNAVAILABLE`; TMT answers non-2xx → forwarded as-is with its body; upstream socket error mid-stream → the client response is ended.
- The proxy is **read-only with respect to TMSystem's state**: it cannot touch `FILES_ROOT`, `startup.json` or tmux.

`GET /` and static assets come from `public/` (and `tmt/web/` for terminal assets). Unknown `/api/*` or `/tmt/*` → `404 NOT_FOUND`; wrong method → `405 METHOD_NOT_ALLOWED`.

---

## 9. Startup Command Details

### 9.1 Data
`data/startup.json`:
```json
{ "version": 1,
  "entries": [ { "id": "9c1d77ab", "name": "minecraft", "cwd": "servers/minecraft",
                 "command": "./start.sh", "enabled": true, "createdAt": "2026-11-15T14:02:11+07:00" } ] }
```
- `id`: 8 random lowercase hex chars; tmux session name `tm-st-<id>` (deterministic).
- `name` ≤ 40 chars, no control characters.
- `cwd`: relative to `FILES_ROOT` (default `""`) **or** an absolute path; must be an existing directory (`resolveSafe` for relative values; absolute values are accepted because the command itself can already go anywhere).
- `command`: 1–2000 chars, **single line** (no `\n`, `\r`, NUL).
- Writes are atomic (temp file → `rename`), mode `0600`.

### 9.2 Running an entry (`runEntry`)
| Step | Action |
|---|---|
| 1 | `has-session -t tm-st-<id>` → exists ⇒ **skip** (boot run is idempotent). |
| 2 | `new-session -d -s tm-st-<id> -x 120 -y 30 -c <abs cwd> <SHELL_BIN>` |
| 3 | `set-option -t … @tm_name <name>` and `@tm_startup <id>` |
| 4 | `send-keys -t … -l -- <command>` then `send-keys -t … Enter` |

The command is typed into a normal interactive shell, so the session stays open after the command ends and its output remains available. If step 3 or 4 fails, the session is killed and `TMUX_FAILED` is returned.

### 9.3 When "boot" happens
Machine boots → **systemd starts TMSystem** (§11.5) → after `listen`, `runStartupEntries()` runs every enabled entry **sequentially**; an error in one is logged and audited and does not stop the others.

### 9.4 Stop, output, remove
- **Stop** = `kill-session` for that entry only.
- **Output** = `capture-pane -p -t <session> -S -200` (plain text, last 200 lines). Output can contain secrets printed by the command; it is shown only on explicit request and is never logged.
- **Remove** deletes only the entry.

### 9.5 Integration with the terminal (TMT)
- **Link:** the header **Terminal ↗** always points to `/terminal` (same origin, new tab, `rel="noopener noreferrer"`).
- **Open in terminal:** builds `/terminal?cwd=<absolute cwd>&command=<attach command>` and opens it in a new tab. The copied frontend uses those parameters directly (§4.1, edit 4) and skips the launch queue, so no other TMT window can steal the request.
- **Attach command:** always shown as a copyable chip; it works in any terminal on the machine because TMSystem uses a dedicated tmux server socket (`-L tmsystem`).
- **Prefill link (into TMSystem):** `http(s)://<tmsystem>/?name=…&cwd=…&command=…#startup` opens the Add form prefilled (§6.2). Building that URL from inside the terminal UI is not part of v1.

---

## 10. File Upload and File Handling

### 10.1 Upload protocol (why not multipart)
Without packages, `multipart/form-data` would have to be parsed by hand — a boundary-scanning streaming parser that is easy to get subtly wrong and security-sensitive. Because TMSystem controls both the browser code and the server, uploads use a simpler protocol built only from `node:http` request streams:

1. `POST /api/uploads` `{ path }` → server validates the target directory, creates a session and a staging folder, returns `id`.
2. For each file: `PUT /api/uploads/:id/files?path=<rel>` with the file as the **raw request body** (`xhr.send(file)`). The server streams it straight to disk.
3. `POST /api/uploads/:id/commit` → validation, conflict check, apply (§10.5).
4. `DELETE /api/uploads/:id` to cancel at any time.

Trade-off: one HTTP request per file (clients run 4 in parallel over keep-alive connections on the local machine; 5,000 small files is acceptable). Benefit: no custom parser, per-file size checks before any byte is read, byte-accurate progress, and an overwrite retry that does not re-send files.

### 10.2 Receiving a file (`PUT`)
1. Look up the session (`404 UPLOAD_NOT_FOUND` if unknown/expired); a session that is committing rejects PUTs (`409 UPLOAD_BUSY`).
2. Require a valid `Content-Length` (`411 LENGTH_REQUIRED`); reject immediately, **before reading the body**, if it exceeds `MAX_FILE_MB` (`413 FILE_TOO_LARGE`), would push the session over `MAX_TOTAL_MB` (`413 UPLOAD_TOO_LARGE`) or `MAX_FILES` (`413 TOO_MANY_FILES`). The size is reserved in the session counters.
3. Validate the `path` query value (§10.3) and reject a path already present in this session (`409 DUPLICATE_PATH`).
4. `pipeline(req, createWriteStream(<staging>/<index>, { flags: 'wx' }))` with a byte counter; staging file names are counters, never client names. If more bytes arrive than declared or than the limit, destroy the stream, delete the partial file, release the reservation (`413`/`400`). After the stream ends the received size must equal `Content-Length`, otherwise delete and `400 INVALID_REQUEST`.
5. If the client disconnects mid-file (`close` before `end`), delete the partial file and release the reservation.
6. Staging lives in **`<FILES_ROOT>/.tmsystem-tmp/<session id>/`** (inside the root ⇒ same filesystem; the name is reserved, hidden from listings and refused by every endpoint).
7. Sessions are limited to 5 concurrent (`409 TOO_MANY_UPLOADS`). A sweeper deletes sessions idle longer than `UPLOAD_TTL_MIN` together with their staging folders; the whole `.tmsystem-tmp` folder is wiped at startup.

### 10.3 Validation
**Upload paths** → `400 INVALID_PATH` if empty, > 1024 chars, any segment > 255, NUL/control characters, a backslash, leading `/`, an empty / `.` / `..` segment, or the reserved staging name. Duplicate paths → `400 DUPLICATE_PATH`.
**Entry names** (rename) → `400 INVALID_NAME` unless 1–255 chars, no `/`, `\`, NUL/control characters, not `.`/`..`, not the reserved name.

### 10.4 The path jail (`resolveSafe`)
1. Normalise as POSIX; reject `..`, NUL and absolute paths.
2. `abs = join(realRoot, rel)`.
3. For read/create: `realpath` the deepest **existing** ancestor and require it to be `realRoot` or start with `realRoot + sep`.
4. Rename/delete use `lstat` and **never follow the entry itself**; a symlink is renamed/removed as a link.
5. Uploads refuse to write through a symlinked parent; uploaded content is always a regular file.
6. The root can be listed but never renamed or deleted.

### 10.5 Applying an upload (`commit`)
The session is marked `busy` for the duration; further PUT/commit calls get `409 UPLOAD_BUSY`.
1. Validate everything first. A directory where a file is needed, or a file where a directory is needed → `409 PATH_CONFLICT`. No files in the session → `400 NO_FILES`.
2. Existing target files and `overwrite != 1` → `409 EXISTS` (list included); nothing is written and **the session stays open** so the client can retry with `overwrite=1`.
3. Create parent directories; move each overwritten file into the session's `backup/` folder.
4. `fs.rename` each staged file into place (copy + unlink on `EXDEV`).
5. On any failure: remove the files placed in this request, restore from `backup/`, return `500 UPLOAD_FAILED` (`ROLLBACK_FAILED` if restoring fails; audited).
6. On success or failure (except the retryable `EXISTS`/`PATH_CONFLICT` answers) the session and its staging folder are deleted.

### 10.6 Delete and rename
Delete: `fs.rm(abs, { recursive: true, force: false })` on the lstat'ed entry; permanent; audited. Rename: same directory only; target must not exist (`409 EXISTS`); audited.

### 10.7 Limits
| Limit | Default | Error |
|---|---|---|
| Per file | 500 MB | `413 FILE_TOO_LARGE` |
| Per upload | 2000 MB | `413 UPLOAD_TOO_LARGE` |
| Files per upload | 5,000 | `413 TOO_MANY_FILES` |
| Listing | 5,000 entries | `truncated: true` |
| Concurrent upload sessions | 5 | `409 TOO_MANY_UPLOADS` |
| Idle session lifetime | 60 min (`UPLOAD_TTL_MIN`) | `404 UPLOAD_NOT_FOUND` |

---

## 11. Security Considerations

### 11.1 Threat model (no login)
TMSystem has **no authentication by decision**. Anything that can open a TCP connection to its port — and any web page open in the administrator's own browser — is the "user". Consequences: file delete/overwrite, **persistent command execution (startup entries)** and **an interactive shell through the TMT proxy** are available to whoever reaches the port. The controls below make the default setup safe for a single person on one machine, and make exposure a deliberate act.

### 11.2 Controls

| Threat | Mitigation |
|---|---|
| Network exposure | Binds `127.0.0.1` by default. A non-loopback `HOST` is **refused** unless `ALLOW_REMOTE=1`; with it set, the server prints a warning banner at start ("no authentication — restrict access at the network level"). |
| Hostile web page in the admin's browser sending requests to `localhost` (CSRF) | For every non-GET `/api` **and `/tmt`** request: `Origin` (if present) must equal the server's own origin **and** header `X-TMSystem-Request: 1` is required. A cross-origin page cannot add that header without a preflight, and no CORS headers are ever sent. |
| DNS rebinding | `Host` allow-list: `localhost`, `127.0.0.1`, `[::1]` with the port, plus `ALLOWED_HOSTS` → `403 FORBIDDEN_HOST`. |
| Clickjacking / framing | `frame-ancestors 'none'`. |
| **The terminal proxy = shell access** | `/tmt/*` is an allow-listed, prefix-stripped forward to one fixed loopback base URL (`TMT_URL`) — never a user-controlled host, so no SSRF. `cookie`/`authorization`/`x-forwarded-*` are dropped. Non-GET needs the custom header. It exposes only TMT's documented routes. **It still lets anyone at the port drive a shell as the service user** — this is stated plainly in the README alongside the no-login warning. |
| Command / argument injection | `execFile` with argument arrays for tmux; TMT is spawned with an argument array (`['tmt/src/index.js']`), never a shell string; names validated by pattern; commands reach a shell only through `send-keys -l` into a session TMSystem created; tmux targets limited to `tm-st-<8 hex>`. |
| Path traversal / symlink escape (file API) | `resolveSafe`, `lstat` for rename/delete, no writes through symlinked parents, reserved staging name blocked. |
| Static-file path traversal (two roots) | `static.js` decodes once, rejects NUL / `..` / backslash / absolute paths, resolves and requires the result to start with `public/`+sep **or** `tmt/web/`+sep; `GET`/`HEAD` only; no directory listing; dedicated tests. `public/` is checked first, so TMSystem's own files always win over the copy. |
| Secrets leaking into sessions | Sanitized environment for both the tmux server and the TMT child; keep secrets out of TMSystem's environment. |
| Privilege | Run as a **dedicated unprivileged user**, never root. Startup commands and TMT terminals inherit that user's rights. |
| Resource exhaustion | Upload limits enforced before reading a body and again while streaming; concurrent-session cap and idle expiry; `MAX_STARTUP`; JSON body 4 KB; `headersTimeout` 60 s; 10 s tmux timeout; 10 s TMT spawn/health timeout; SSE responses are streamed, never buffered. |
| XSS | `textContent` only; CSP `default-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'`; `X-Content-Type-Options: nosniff`; `Referrer-Policy: no-referrer`; `Cache-Control: no-store` on `/api` and `/tmt`. |
| Unsafe links | `/terminal` links use `rel="noopener noreferrer"`; the prefill query is only read, never reflected into markup. |
| State tampering | `startup.json` created `0600`, atomic writes; `data/` owned by the service user only; the TMT child's data lives in `data/tmt/`. |
| Accountability | Audit log (JSON lines): upload, rename, delete, startup add/remove/enable/disable/run/stop, boot runs, TMT spawn/reuse, with client IP. Not logged: file contents, command output, terminal output. Rotate with `logrotate`. |

### 11.3 If you expose it beyond localhost
Because TMSystem cannot protect itself, protect the path to it: SSH tunnel or VPN (Tailscale/WireGuard), firewall allow-list, or a reverse proxy that adds authentication (basic auth / SSO) **and** TLS in front. Set `ALLOW_REMOTE=1` (or keep TMSystem on loopback behind the proxy), `ALLOWED_HOSTS` for the public name, and `TRUST_PROXY=1` for correct audit IPs. **Remember that the TMT backend then becomes reachable through the proxy** — it has no authentication of its own either. A later version can add optional built-in authentication without changing the API shape.

### 11.4 Startup-specific risk
A startup entry is persistent code execution at every boot. It is visible in the UI, recorded in the audit log, can be disabled without deleting, and runs as the unprivileged service user.

### 11.5 Example systemd unit (`deploy/tmsystem.service`, delivered in Phase 5)
```
[Unit]
Description=TMSystem
After=network.target

[Service]
User=tmsystem
WorkingDirectory=/opt/tmsystem
Environment=PORT=3100 FILES_ROOT=/srv/tmsystem/files DATA_DIR=/var/lib/tmsystem
ExecStart=/usr/bin/node server/index.js
Restart=on-failure
KillMode=process

[Install]
WantedBy=multi-user.target
```
`KillMode=process` matters: with the default `control-group`, stopping or restarting the unit would also kill the tmux server and **the TMT backend** (same cgroup) and every session they hold. Phase 5 must test this on a real host; if systemd still reaps them, start them via `systemd-run --user --scope`.

---

## 12. Error Handling

### 12.1 Contract
`{ "code": "<CODE>", "message": "<safe message>" }`. Unexpected failures → `500 INTERNAL` with a generic message and a request id; details go to the server log only.

### 12.2 Codes

| Code | HTTP | When |
|---|---|---|
| `INVALID_REQUEST` | 400 | Malformed JSON/query, body length not matching `Content-Length` |
| `INVALID_PATH` / `INVALID_NAME` | 400 | Path/name rules (§10.3), jail violation, symlinked parent |
| `NOT_A_DIRECTORY` | 400 | Listing or `cwd` that is not a directory |
| `NO_FILES` / `DUPLICATE_PATH` | 400 | Upload without files / repeated path |
| `INVALID_COMMAND` | 400 | Empty, > 2000 chars, multi-line, NUL |
| `FORBIDDEN_HOST` / `FORBIDDEN_ORIGIN` | 403 | Host / Origin / custom-header guard failed |
| `NOT_FOUND` | 404 | Path or endpoint missing |
| `ENTRY_NOT_FOUND` | 404 | Unknown startup entry |
| `UPLOAD_NOT_FOUND` | 404 | Unknown or expired upload session |
| `UPLOAD_BUSY` | 409 | Session is being committed |
| `TOO_MANY_UPLOADS` | 409 | Concurrent upload-session cap reached |
| `LENGTH_REQUIRED` | 411 | File `PUT` without a valid `Content-Length` |
| `METHOD_NOT_ALLOWED` | 405 | Wrong method |
| `EXISTS` | 409 | Rename target / upload targets already exist (`conflicts` for uploads) |
| `PATH_CONFLICT` | 409 | File vs directory clash |
| `ALREADY_RUNNING` / `NOT_RUNNING` | 409 | Session state doesn't allow the action |
| `TOO_MANY_ENTRIES` | 409 | `MAX_STARTUP` reached |
| `FILE_TOO_LARGE` / `UPLOAD_TOO_LARGE` / `TOO_MANY_FILES` | 413 | Upload limits |
| `UNSUPPORTED_MEDIA_TYPE` | 415 | Wrong Content-Type |
| `TMUX_FAILED` / `TMUX_NOT_AVAILABLE` | 500 / 503 | tmux command failed / tmux missing |
| `TMT_UNAVAILABLE` | 503 | TMT backend unreachable or refused to start |
| `UPLOAD_FAILED` / `ROLLBACK_FAILED` | 500 | Apply phase failed / cleanup failed (manual check) |
| `INTERNAL` | 500 | Anything else |

### 12.3 Failure and recovery

| Operation | Failure | Recovery |
|---|---|---|
| Upload | limit / abort / validation | Staging removed; nothing in `FILES_ROOT` changes |
| Upload | mid-apply | Placed files removed; overwritten files restored from `backup/` |
| Run entry | tmux step fails | Session killed; `TMUX_FAILED` |
| Boot | one entry fails | Logged + audited; others continue; session (if created) stays open showing the error |
| TMSystem crash | stale staging | Wiped at next start; startup sessions keep running |
| tmux missing | at boot | Files work; Startup page shows a notice; `runEntry` returns `TMUX_NOT_AVAILABLE` |
| TMT backend | not running | `ensureTmt()` spawns it; if it still does not answer → `/tmt/*` returns `503 TMT_UNAVAILABLE` and `/terminal` shows TMT's own error state. **Files and Startup are unaffected** |
| TMT backend | unsupported platform (macOS) or no C compiler | Logged once; `tmtAvailable: false`; `/terminal` explains what is missing |
| TMT backend | dies while TMSystem runs | Next `/tmt/*` request re-runs `ensureTmt()`; sessions held by the dead process are lost (documented limitation) |

Client side (TimeGit patterns): inline `.err` for forms, error toast for actions, `errorState` + Retry for loads, offline/online toasts.

---

## 13. Development Phases

Five sequential phases; do not start one until the previous one's acceptance criteria pass.

### Phase 1 — Foundation and UI shell
**Objective:** A guarded server and a TimeGit-styled shell.

**Tasks**
1. `package.json` (`type: module`, scripts `start`/`test` only, **no `dependencies` or `devDependencies`**), `.gitignore`. There is nothing to install.
2. `config.js` (incl. bind rule and `TMT_URL` validation), `errors.js`, `audit.js`, `security.js`, `router.js`, `static.js` (both roots), `app.js`, `index.js` (tmux check, dirs, staging wipe, `tmux.conf`), `GET /api/config`.
3. Port the TimeGit shell: `index.html`, `app.css`, fonts, favicon, attribution comment.
4. **Install the two supplied icons:** `public/favicon.svg` = the SVG **with** the background (title icon, `<link rel="icon">` in `index.html`); `public/img/logo.svg` = the SVG **without** the background (header brand, 20×20 before the wordmark).
5. `ui.js`, `api.js`, `main.js` (router, header with **Terminal ↗**, prefill-query handling stub), 404 page.
6. Visual comparison of the shell with TimeGit/reference tokens (reference inspected statically only).

**Expected results:** `node server/index.js` (or `npm start`) serves the empty shell on `http://127.0.0.1:3100`; the tab icon has a background, the header logo does not.

**Acceptance criteria**
- Non-loopback `HOST` without `ALLOW_REMOTE=1` → refuses to start with a clear message; with it → starts and prints the warning banner.
- Foreign `Host`, foreign `Origin`, or a `POST` without `X-TMSystem-Request` → `403`; no CORS headers on any response.
- `TMT_URL=javascript:…` or non-http(s) values are rejected at startup.
- Zero external network requests; correct layout at 375 / 768 / 1280 px; tokens match §3.2.
- The app starts on a fresh clone with no install step: no `node_modules`, and every `import` in `server/` is a `node:` module or a relative path.
- `static.js` cannot be tricked into serving files outside its two roots (`/../`, `%2e%2e/`, `..%2f`, backslashes, NUL, absolute paths all → 400/404).
- `/favicon.svg` is the backgrounded icon; `/img/logo.svg` is the transparent one; both are `image/svg+xml`.

### Phase 2 — File manager: browse and upload
**Objective:** List folders and upload files/folders safely.

**Tasks**
1. `files.js`: `resolveSafe`, `listDir` (order, types, truncation).
2. `upload.js`: upload sessions, raw-body streaming to staging with `Content-Length` checks, validation, `EXISTS`/`overwrite`, apply with backup and rollback, cleanup.
3. Routes `GET /api/files` and the four upload-session routes (§8.2).
4. `pages/files.js`: breadcrumb, table (rows on mobile), pickers + drag-and-drop folder traversal, 4-way parallel PUT with aggregate progress, Cancel, overwrite dialog.
5. Tests: jail (traversal, symlink escape), listing, upload matrix.

**Expected results:** Browse folders; upload files and whole folders with structure preserved; overwrite only after confirmation.

**Acceptance criteria** *(as v1.2)*
- Uploading `photos/2026/a.jpg` + `photos/b.jpg` into `servers/` creates exactly those paths.
- `..`, absolute, backslash, reserved-name, symlinked-parent and duplicate paths are rejected; `FILES_ROOT` unchanged; staging gone.
- Existing targets without `overwrite=1` → `409 EXISTS` with the list; with it, files are replaced; a forced mid-apply failure restores the originals.
- A 1 GB upload completes with bounded memory; Cancel leaves no partial files.
- 2,000 small files upload correctly with accurate aggregate progress; an idle session is deleted after `UPLOAD_TTL_MIN` with its staging folder.
- A PUT whose body is longer or shorter than its `Content-Length`, or whose declared size exceeds a limit, is rejected and leaves no staged bytes.
- `.tmsystem-tmp` never appears in listings and cannot be addressed.

### Phase 3 — File manager: rename and delete
**Objective:** Finish feature 1.

**Tasks**
1. `files.js`: `renameEntry`, `deleteEntry` (lstat-based), audit entries.
2. Routes `POST /api/files/rename`, `DELETE /api/files`.
3. UI: Rename dialog, Delete confirm, reload, error display.
4. Tests: name rules, collisions, symlinks, root protection.

**Acceptance criteria** *(as v1.2)*
- Rename to an existing name → `409 EXISTS`; to `a/b`, `..`, empty, > 255 chars → `400 INVALID_NAME`; nothing changes on failure.
- Deleting a symlink removes only the link; its target (even outside the root) is untouched.
- Deleting/renaming the root, the staging folder or paths outside the root is refused.
- Folder delete removes the subtree after confirmation; every rename/delete is in `audit.log`.

### Phase 4 — Startup commands and the terminal (TMT)
**Objective:** Feature 2 and 3: boot-time commands, and `/terminal` running absorbed TMT.

**Tasks**
1. `tmux.js` (wrapper, sanitized env) and `startup.js` (store, validation, `runEntry`, `runStartupEntries()` called after `listen`).
2. Routes: `GET/POST /api/startup`, `PATCH/DELETE /api/startup/:id`, `POST …/run`, `POST …/stop`, `GET …/output`.
3. `pages/startup.js`: list, add form, enable/disable, run now, stop, output snapshot, attach-command chip with Copy, **Open in terminal ↗**, remove confirm; prefill-from-URL (§6.2).
4. **Absorb TMT:**
   a. *(Completed 2026-11-16)* `TMT/src`, `TMT/web`, `TMT/bin`, `TMT/APP_VERSION` were copied to `tmt/` (29 files), verified byte-identical, tested live with a real PTY session, and `TMT/` deleted.
   b. Make the four `app.js` edits (§4.1) and add `test/terminal-copy.test.js` to pin them.
   c. `tmt.js`: health probe, `ensureTmt()` (sanitized env, detached spawn, reuse-if-alive, never kill), the `/tmt/*` proxy with allow-list and streaming SSE.
   d. `static.js` second root + `GET /terminal`.
   e. Header **Terminal ↗** → `/terminal`; **Open in terminal** → `/terminal?cwd=…&command=…`.
5. Tests with a real tmux on a private socket: validation, idempotent boot run, failure isolation, persistence, output capture, stop; plus proxy tests against a stub TMT and one real spawn.

**Expected results:** Add `./start.sh` in `servers/minecraft`; after a TMSystem restart (or a reboot with the unit installed) a session `tm-st-<id>` exists with the command running. Opening **Terminal ↗** shows a working terminal; **Open in terminal** on an entry opens a terminal already attaching to that entry's tmux session.

**Acceptance criteria**
- With the tmux server stopped and TMSystem restarted, every enabled entry gets its session; disabled entries are skipped.
- Restarting only TMSystem (tmux running) creates **no duplicates**; **Run now** on a running entry → `409 ALREADY_RUNNING`.
- One failing entry does not stop the others; the failure is logged and audited.
- Multi-line / empty / > 2000-char commands and bad folders are rejected; `startup.json` is `0600` and survives a kill mid-write.
- Removing an entry does not stop its running session; **Stop** does.
- The output snapshot shows the last 200 lines as plain text (a `<script>` string renders as text).
- The attach command copied from the UI works in an ordinary terminal.
- TMSystem never lists, captures or kills tmux sessions that are not `tm-st-<8 hex>`.
- **`/terminal` loads its HTML/CSS/JS/fonts from TMSystem (no request to any other origin) and creates a working session.**
- **A TMSystem restart leaves the TMT backend and its sessions running; a second TMSystem start does not spawn a second TMT backend.**
- **`/tmt/anything-not-on-the-allow-list` → 404; a POST without `X-TMSystem-Request` → 403; `curl http://127.0.0.1:3100/tmt/api/terminal` behaves exactly like calling TMT directly.**
- **The copied `tmt/` matches the manifest except for the four documented `app.js` lines; the original `TMT/` folder is gone and nothing references it.**
- On a non-Linux host the terminal feature reports itself unavailable while Files and Startup still work.

### Phase 5 — Hardening, deployment, documentation
**Objective:** Make it safe to run on a real server; no new features.

**Tasks**
1. `security.test.js`: Host/Origin/custom-header guards (including `/tmt`), CSRF-style cross-origin POSTs blocked, bind-rule test, header assertions, injection-style names, path-jail fuzz, static two-root traversal.
2. `deploy/tmsystem.service`; on a Linux host verify boot start, startup entries running after reboot, the TMT backend surviving `systemctl restart tmsystem`, and that `KillMode=process` keeps tmux **and TMT** alive (apply the `systemd-run` fallback if needed).
3. README: requirements (Node, tmux, Linux + C compiler for the terminal), install, config table (incl. `TMT_URL`), non-root user setup, **prominent no-login warning that also mentions shell access through `/tmt`**, exposure options of §11.3, how to stop the TMT backend manually, log rotation.
4. Audit: no dependencies and no `node_modules` anywhere (including `tmt/`); only `node:` imports in `server/`; no external requests; audit log covers every mutating action.
5. Run the full checklist (§14) on Linux plus a macOS smoke test (Files + Startup only).

**Acceptance criteria**
- All automated tests pass; every §14 item is checked.
- Fresh Linux VM: install → enable unit → reboot → TMSystem is up, startup sessions exist, `/terminal` works — using only the README.
- `package.json` lists no dependencies; a grep over `server/` and `public/js/` finds no third-party import; a fresh clone runs with `node server/index.js` and no install step.
- No non-goal (§2.2) is reachable.

---

## 14. Testing Checklist

Automated tests use `node:test`, a temporary `DATA_DIR`/`FILES_ROOT`, a private tmux socket and real processes (no mocks of tmux or the filesystem). **(M)** = manual.

### 14.1 Access guards
- [ ] Foreign `Host` → 403; foreign `Origin` → 403; missing `X-TMSystem-Request` on POST/PATCH/DELETE → 403 (**for `/api` and `/tmt`**)
- [ ] A cross-origin HTML form POST to any `/api` or `/tmt` POST endpoint is blocked; a cross-origin `PUT`/`DELETE` without the custom header is blocked
- [ ] Static server: `/../`, `%2e%2e/`, `..%2f`, backslash, NUL and absolute paths cannot read outside `public/` **or `tmt/web/`**; unknown file → 404; correct MIME types; directory requests are not listed; `public/` wins over `tmt/web/` for the same path
- [ ] No CORS headers on any response, including `OPTIONS`
- [ ] Non-loopback `HOST` refused without `ALLOW_REMOTE=1`; banner shown with it
- [ ] `TMT_URL` with a non-http(s) scheme, or a non-loopback host without `ALLOW_REMOTE=1`, rejected at startup

### 14.2 Files
- [ ] List: sorting, types (file/dir/symlink), truncation at 5,000, empty folder
- [ ] Jail: `..`, absolute, NUL, backslash, encoded traversal, symlink pointing outside, symlinked parent → rejected
- [ ] Upload: single, many, nested folders; structure preserved; drag-and-drop folder with > 100 entries **(M)**
- [ ] Conflicts: `EXISTS` list, overwrite path, `PATH_CONFLICT`, duplicate path
- [ ] Limits: per-file, total, count; abort mid-upload; staging always removed
- [ ] Upload sessions: unknown session → 404; duplicate path → 409; missing `Content-Length` → 411; body longer/shorter than declared → rejected with partial file removed; PUT/commit while committing → 409; 6th session → 409; idle session expired; `commit` → `EXISTS` keeps the session and a retry with `overwrite=1` succeeds without re-sending
- [ ] Forced mid-apply failure restores overwritten files
- [ ] Rename: success, collision, invalid names, symlink renamed as a link
- [ ] Delete: file, folder tree, symlink (target untouched), root/staging refused
- [ ] Audit lines for upload/rename/delete

### 14.3 Startup commands
- [ ] Add/remove/enable/disable persist across restarts; file mode `0600`; atomic write survives a killed process
- [ ] Validation: empty, > 2000 chars, newline, NUL, missing/non-directory cwd, absolute cwd OK
- [ ] Boot run with the tmux server stopped creates all enabled sessions and runs the commands
- [ ] TMSystem-only restart → no duplicates; **Run now** on running entry → 409
- [ ] One failing entry does not block others
- [ ] **Stop** kills only that entry's session; foreign tmux sessions untouched
- [ ] Output snapshot: last 200 lines, plain text, hostile content rendered as text
- [ ] Sessions do not see TMSystem's own secret env vars
- [ ] Prefill link opens the Add form without saving; the query string is removed afterwards **(M)**
- [ ] Attach command works from an ordinary terminal **(M)**

### 14.4 Terminal (TMT)
- [ ] `tmt/` copy matches the manifest except for the four documented `app.js` lines
- [ ] The original `TMT/` folder is deleted and no file references it **(M)**
- [ ] `ensureTmt()` spawns the backend when absent, reuses a live one, never spawns two, never kills it
- [ ] The TMT child gets only the sanitized environment + `TMT_*` vars (no TMSystem secrets)
- [ ] `/terminal` loads with zero requests to any other origin; favicon/logo resolve from `public/`
- [ ] Proxy: allow-list (unknown path → 404, wrong method → 405), header filtering (`cookie`/`authorization` dropped), 503 when TMT is down, SSE streams without buffering (a slow output stream stays live)
- [ ] A real terminal session: create → type → output → resize → close **(M)**
- [ ] `Open in terminal` opens `/terminal?cwd=…&command=…` in a new tab and the attach command runs **(M)**
- [ ] TMSystem restart leaves TMT and its sessions alive; TMT exit does not take TMSystem down
- [ ] On macOS / without a C compiler: feature reports unavailable, rest of the app works **(M)**

### 14.5 UI / UX **(M)**
- [ ] Dark, square, orange, fonts and spacing match §3.2; no external requests
- [ ] Title icon shows the **backgrounded** SVG; the header brand shows the **transparent** SVG
- [ ] 375 / 768 / 1280 px layouts; table → rows on mobile; dialogs → bottom sheet on mobile
- [ ] Loading, empty, error+Retry states reachable; confirm dialogs for delete / stop / remove
- [ ] Keyboard-only and screen-reader pass; reduced motion respected
- [ ] Chrome, Firefox, Safari (folder picker and drag-and-drop)

### 14.6 Deployment
- [ ] Service runs as a non-root user; `data/` not readable by others
- [ ] Response headers: CSP, nosniff, Referrer-Policy, no-store on `/api` and `/tmt`
- [ ] `systemctl restart tmsystem` keeps startup sessions **and** TMT sessions alive with the provided unit

---

## 15. Completion Criteria

TMSystem is complete when:

1. **Files:** the managed folder can be browsed; files and folders upload with structure preserved (with overwrite confirmation); entries can be renamed and deleted (with confirmation); nothing outside `FILES_ROOT` can be touched through the file API.
2. **Startup:** commands can be added and removed (and disabled); they run in persistent tmux sessions when the machine boots; a TMSystem-only restart never duplicates them; each entry's state, output and attach command are visible.
3. **Terminal:** `/terminal` is served by TMSystem and runs the absorbed TMT frontend against the absorbed TMT backend, which TMSystem starts and reuses; the header link and **Open in terminal** reach it; the original `TMT/` folder is gone with nothing referencing it; TMSystem contains no terminal, PTY or session code of its own.
4. **UI:** recognisably TimeGit's design (§3) for Files and Startup, English, dark-only, responsive and keyboard-accessible; the backgrounded icon is the title icon and the transparent one is used inside the page.
5. **Security:** every control in §11 is implemented and tested (including the `/tmt` proxy); the default configuration is loopback-only; the README states plainly that there is no authentication, that the proxy grants shell access, and how to restrict access.
6. **Technology:** Node.js **built-in modules only** (no npm packages, no `node_modules`, no install step — in `server/`, `public/` and `tmt/` alike), plain HTML/CSS/JS without a build step, tmux for startup sessions, no database.
7. **Quality:** all automated tests pass, every box of §14 is checked, and a fresh Linux machine can be set up from the README alone.
8. **Scope:** none of the §2.2 non-goals is present.

---

## Appendix A — Decision Log

| Decision | Choice | Reason |
|---|---|---|
| Terminal | **Absorb TMT** (copy `src`+`web`+`bin`+`APP_VERSION` into `tmt/`, delete `TMT/`) and run it under TMSystem | The terminal must work "through TMSystem" at TMSystem's own URL; TMT has no npm dependencies of its own, so the copy costs nothing at install time |
| Terminal page | `public/` + `tmt/web/` served as two static roots; page at `/terminal` | Keeps TMT's own HTML/CSS/fonts untouched (only 4 JS lines change) while TMSystem's files always win |
| Terminal API | Dedicated `/tmt/*` proxy with an allow-list instead of forwarding into `/api` | No route collision with TMSystem's `/api/config`; one guard rule; no SSRF (fixed base URL); SSE streams through |
| Why not an iframe | TMT sends `X-Frame-Options: SAMEORIGIN` and `frame-ancestors 'self'` | Verified — embedding was never possible without editing TMT |
| Why not a plain link | TMT's frontend ignores query strings and TMT sends no CORS headers | Verified — a link cannot pass a command, and a cross-origin `fetch` cannot be read |
| TMT child lifecycle | Spawn detached, reuse if alive, **never kill** | Terminal sessions survive TMSystem restarts, exactly like tmux sessions; systemd `KillMode=process` already implies this |
| Login | None (explicit decision) | Compensate with loopback default, `ALLOW_REMOTE` opt-in, strict Origin/Host/custom-header checks (now covering `/tmt`), and documented network-level protection |
| Startup runner | Detached tmux sessions on a dedicated server (`-L tmsystem`) | Survive TMSystem restarts; attachable from any terminal |
| Boot hook | systemd starts TMSystem; TMSystem starts entries and the TMT backend | One mechanism; idempotent via `has-session` and the TMT health probe |
| Command execution | `send-keys -l` into an interactive shell | Session stays open to show results; no shell-string building |
| Icons | Two supplied SVGs: backgrounded → title icon, transparent → in-page brand | A dark square reads on light browser chrome; a transparent mark sits correctly on the dark UI |
| `cwd` for startup entries | Relative to `FILES_ROOT` or absolute | The command can leave any folder anyway; jail rules still apply to relative values |
| Upload overwrite | Explicit confirmation with backup/rollback | No history to fall back on |
| Staging location | `FILES_ROOT/.tmsystem-tmp` | Same filesystem ⇒ atomic `rename`; reserved name hidden and blocked |
| Delete | Permanent, confirmed | Trash is extra scope |
| Dependency policy | No npm packages at all | Explicit requirement; applies to the absorbed TMT code too |
| Upload protocol | Session + raw per-file `PUT` + commit | Avoids a hand-written multipart parser; enables early size rejection and re-commit without re-upload |
| HTTP framework | ~60-line router + ~40-line static server | Everything the API needs without Express; handlers wrapped in `try/catch` |

**Fallback if tmux must also be avoided (not designed in detail, not verified):** run each startup command with `child_process.spawn(shell, ['-c', command], { cwd, detached: true, stdio: ['ignore', logFd, logFd] })` + `unref()`, record the PID in `data/pids.json`, write output to `data/logs/<id>.log`, show the log tail instead of `capture-pane`, and stop with `process.kill(-pid)`. Trade-offs: no interactive attach, and PID reuse after a reboot must be guarded against.

---

## Appendix B — Verified vs not verified

**Verified while planning (Linux, tmux 3.4):** the tmux command sequences in §9 (create with cwd, tagging options, literal send-keys + Enter, list format, has-session, kill-session, `capture-pane -p`), dedicated server via `-L`/`-f`, sessions surviving client attach/detach.

**Verified about TMT while planning (from its source & live copy test):** zero npm dependencies (only `node:` and relative imports); the full API surface of `src/server/routes.js`; the launch queue/claim pair; that its frontend never reads query parameters; the four `app.js` call sites that need the `/tmt` prefix; `X-Frame-Options: SAMEORIGIN` + `frame-ancestors 'self'` (no iframe); no CORS headers (no cross-origin fetch); `assertLinuxPlatform()`; `web/tmt.bashrc` loaded by path from `src/terminal/session.js` (so `src/` and `web/` must stay siblings); a C compiler is required for `bin/pty_helper`; `bin/pty_helper` is already built in this checkout; `TMT_MANAGED_SERVER` auto-shutdown behaviour; **the copy in `tmt/` was verified standalone via `node tmt/src/index.js` with live PTY session execution on 2026-11-16 before and after `TMT/` deletion.**

**Not verified:** the proxy streaming SSE through `node:http`; the four `app.js` edits in practice; the spawn/reuse/never-kill lifecycle; `capture-pane -S -200` exact output on the target tmux version; systemd `KillMode=process` behaviour on a real host (Phase 5); macOS behaviour (terminal is expected to be unavailable there); the reference/TimeGit UI was never rendered in a browser (inspected from source only).
