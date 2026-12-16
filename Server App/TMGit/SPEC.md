# TMGit — Development Specification

| | |
|---|---|
| **Document status** | Draft v1.0 — planning only, no implementation exists yet |
| **Date** | November 15, 2026 |
| **Project name** | TMGit (`tmgit`) |
| **Stack** | Node.js · HTML/CSS/JavaScript · Git CLI · local filesystem (no database) |

---

## 1. Project Overview

TMGit is a minimal web application, run on the user's own machine, that manages **local Git repositories through a browser**. It does not emulate Git; every repository is a real directory with a real `.git` folder, and every action is performed by invoking the **Git CLI**. A repository created here can be opened with any other Git tool at any time.

The application exposes exactly **three features**:

| # | Feature | One-line description |
|---|---|---|
| 1 | **Create Repository** | Create a new local repository (`git init`) and list available repositories. |
| 2 | **Upload** | Upload files and folders into a repository, preserving structure; each upload becomes one commit with an optional message. |
| 3 | **Revert** | Show commit history, pick a previous version, restore the files to it, and record that as a **new** commit so history is never rewritten. |

Everything else is deliberately out of scope (see §2.2).

---

## 2. Goals and Limitations

### 2.1 Goals

- **G1.** Operate directly on local repositories (`.git`) via the Git CLI; no Git library, no database.
- **G2.** Make the three core features usable by someone who does not know Git commands.
- **G3.** Never destroy history. Every state the repository has been in stays reachable.
- **G4.** Keep the codebase small: two runtime dependencies, roughly a dozen source files, no build step.
- **G5.** Reuse the visual language of the reference UI (§3) so the interface is cohesive and does not need a design from scratch.
- **G6.** Be safe by default: loopback-only, no shell execution, strict path handling (§12).

### 2.2 Non-goals (explicitly NOT implemented)

Branch management · Merge · Clone · Pull / Push · Remote repositories · GitHub integration · User accounts / authentication · Collaboration · File editor · Issue tracking.

Also excluded because they were not requested, so they must not creep in: deleting or renaming repositories, file browsing/preview, diffs, downloading files, tags, stash, rebase, Git configuration UI, search, settings pages.

### 2.3 Known limitations (accepted by design)

| Limitation | Reason / handling |
|---|---|
| Empty folders are not preserved | Git cannot track empty directories; browsers also do not include them when selecting a folder. Folder structure is preserved for every folder that contains at least one file. |
| Uploads always target the repository root | Keeps the feature small. A dropped/selected folder keeps its own name as the top-level directory. |
| Re-uploading identical content creates no commit | Git has nothing to record. The API reports `committed: false`. |
| Single-user, single-process | No locking across multiple server processes. Operations are serialized per repository inside one process. |
| Operations require a clean working tree | If someone edits files outside the app, the app refuses to upload/revert (`REPO_DIRTY`) rather than risk overwriting their work. |
| Repositories must have at least one commit | Repos created by the app always do. Externally placed repos without commits return `REPO_NO_COMMITS`. |
| Repositories are stored under the app's `data/repos/` directory | The app does not browse arbitrary paths on disk. |

---

## 3. UI/UX Reference Analysis

### 3.1 Access and inspection method

- **Reference:** https://github.com/TimeAndTimeStudio/Mod
- **Access result:** The repository **was accessible** and was cloned (`git clone --depth 1`) for inspection on November 15, 2026.
- **What was read:** `README.md`, `claim-map.html`, `src/main/resources/timesmp-web/index.html` (complete), `css/app.css` (complete, 431 lines), and `js/app.js` (2,258 lines — helpers, API wrapper, router, shell rendering, dialogs, tabs, list/form/table pages in full; the map canvas, trend-chart and admin pages were only inspected by function name because they are domain-specific and not reusable here).
- **What was NOT done (limitation):** the reference UI was **not run or rendered in a browser** and no screenshots were taken. Visual descriptions below are derived from reading its HTML/CSS/JS, not from seeing it on screen. Phase 1 therefore includes a step to open the ported shell side-by-side with the reference's CSS tokens to confirm visual parity.

### 3.2 What the reference actually is

The repository is a **Fabric Minecraft server mod** (Java 25, Gradle). It embeds a small web UI, "Time SMP", served by the mod itself on `127.0.0.1`. The UI lives in `src/main/resources/timesmp-web/`:

| File | Size | Notes |
|---|---|---|
| `index.html` | 48 lines | App shell only; content is rendered by JS. |
| `css/app.css` | 431 lines (~21 KB) | Hand-written, no framework. Header comment: *"Dark only, black + orange, square."* |
| `js/app.js` | 2,258 lines (~122 KB) | Single ES module, no framework, no build step. |
| `img/`, `favicon.png` | — | Project-specific branding (not reused). |
| `icons/items/` | 1,558 PNGs | Minecraft item icons (not reused). |

Its domain (economy, map, auctions, Thai-language copy) is irrelevant. Only its **visual system, component patterns, and front-end architecture** are reused.

### 3.3 Design tokens to reuse (read from `app.css`)

| Token | Value |
|---|---|
| Background `--bg` | `#0A0A0A` |
| Surface `--surface` / `--surface-2` | `#111` / `#181818` |
| Line / border `--line` | `#232323` |
| Text `--text` | `#F2F2F2` |
| Muted `--muted` | `#808080` |
| Accent `--accent` | `#FF4D00` (hover `#FF6A2A`; text on accent `#0A0A0A`) |
| Danger (badges) | `#E53E3E` |
| Sans font | **Space Grotesk** 400/600, fallback `system-ui, sans-serif` |
| Mono font | **JetBrains Mono** 400, fallback `ui-monospace, monospace` |
| Font sizes | 11 / 14 / 16 / 20 px, display `clamp(28px, 6vw, 44px)` |
| Shape | `border-radius: 0` everywhere (square corners), 1px borders, no shadows |
| Spacing rhythm | 8 / 16 / 24 / 32 / 48 px |
| Container | `.wrap`: max-width 1120px, 16px side padding |
| Breakpoints | `≤640px` mobile · `≥641px` desktop · `≥1024px` wide |
| Motion | 150ms color/border transitions; `prefers-reduced-motion` disables all |
| Theme | Dark only (`color-scheme: dark`, `data-theme="dark"`) |

### 3.4 Layout and component patterns to reuse

| Pattern in reference | How it works | Use in TMGit |
|---|---|---|
| **Shell** | Sticky 56px header (`#hdr`) with nav on the left and status/user on the right; `<main id="view" tabindex="-1">`; footer; skip-link; `#toast`; `<dialog id="confirm">` | Same shell. Right side shows Git version instead of balance/user. |
| **Page head** | `.page-head`: mono muted uppercase *eyebrow* + large `h1` (600 weight, −0.03em tracking) + muted hint | Every page starts with it. |
| **Section label** | Mono 11px uppercase, 0.08em tracking, muted | Section titles ("Create repository", "Commit history"). |
| **Buttons** | `.btn.primary` (orange fill), `.secondary` (surface + line border), `.ghost`, `.danger`; 48px tall on mobile, 40px ≥641px | Primary = main action; secondary = cancel/choose. |
| **Fields** | `.field` with mono uppercase label above a square input; focus = accent border, no glow; 16px input font (prevents iOS zoom) | Repository name, commit message. |
| **Inline form row** | `.row` flex-wrap form (e.g. wallet transfer) with `.err` paragraph underneath | Create-repository form. |
| **List rows** | `.rows` with `.item` (title 16px/600, muted meta line, right-side mono label); whole-row link variant (`rowLink`) | Repository list, commit list, selected-file preview. |
| **Tabs** | `.tabs` underline tabs, selected = accent text + 2px accent underline, built by `tabbed()` | Repository page: **Upload** / **History**. |
| **Stats** | `.stats` grid (2 cols, 4 at ≥1024) of `.stat` (20px value + mono caption) | Upload summary (files / folders / size). |
| **Badges** | `.badge` mono uppercase, 1px border; `accent`, `danger`, `muted` | `CURRENT`, `REVERT`, `INITIAL`. |
| **Confirm dialog** | `<dialog>` + `<form method="dialog">`, promise-returning `confirmDialog()`; becomes a bottom sheet at ≤640px | Revert confirmation. |
| **Toast** | Fixed bottom, 3.2s, `error` variant has accent border | Success / error feedback. |
| **Loading / empty / error** | `skeleton()` blocks → `emptyState()` or `errorState()` with a **Retry** button, orchestrated by `fill()` | All data loads. |
| **Sticky mobile actions** | `.sticky-actions` pins the submit row above the bottom bar at ≤640px | Upload submit row. |
| **Routing** | Hash router: `PAGES` map + `render()` on `hashchange`; resets scroll, moves focus to `#view`, sets `document.title` | Same approach (§6.2). |
| **DOM building** | `el(tag, attrs, ...children)` helper; text always via `textContent`/text nodes (never `innerHTML`) | Ported unchanged in spirit; this is also the XSS defence (§12). |
| **API wrapper** | `api(method, path, body)` throwing `Error` with `.status`/`.data`, reading `data.message` | Ported; error JSON shape chosen to match (`{code, message}`). |

### 3.5 Deliberate deviations from the reference

| Reference element | Decision | Why |
|---|---|---|
| Thai copy, `th-TH` locale | English copy; dates via the browser's default locale | Specification is English; no i18n needed. |
| Google Fonts `<link>` | **Self-host** the two fonts (OFL-licensed) under `public/fonts/`, same families and weights | App is local and must work offline with zero external requests. |
| Bearer-token login, `localStorage` token | None | No accounts (restriction). |
| Bottom tab bar, full-screen menu sheet | Dropped | Only one top-level page; repository tabs already use `.tabs`. |
| Custom dropdown, map canvas, item icons, pick-grid, trend chart | Dropped | Not needed by the three features. |
| `el()` forces every `<input>` to `type="text"` | Remove this override | The upload UI needs `type="file"`. |
| 2,258-line single `app.js` | Split into small ES modules (§5) | Maintainability. |
| `fetch` for all calls | `XMLHttpRequest` for the upload call only | `fetch` cannot report upload progress. |
| Project branding (name, logo, favicon) | Original minimal favicon and name | Not reusing another project's brand assets. |

### 3.6 Licensing note

The reference is **MIT-licensed** (© 2026 TimeAndTimeStudio). Copied or closely adapted CSS/JS must keep an attribution comment at the top of the file (e.g. `/* Adapted from TimeAndTimeStudio/Mod (MIT) */`).

---

## 4. System Architecture

```
┌──────────────────────────── Browser ────────────────────────────┐
│  index.html + ES modules (hash router, el() DOM helper)         │
│  Pages: Repositories · Repository ▸ Upload | History            │
└──────────────┬──────────────────────────────────────────────────┘
               │ HTTP (JSON; multipart for upload) — 127.0.0.1 only
┌──────────────▼───────────── Node.js server ────────────────────┐
│  Express 5                                                      │
│   ├─ security middleware (Host / Origin / custom header)        │
│   ├─ static files  → public/                                    │
│   └─ /api routes   → services                                   │
│  repos service  (validate names, list/create, per-repo lock)    │
│  upload service (busboy → staging dir → validate → move)        │
│  git module     (execFile/spawn wrapper; the ONLY place that    │
│                  runs `git`)                                    │
└──────────────┬──────────────────────────────────────────────────┘
               │ child_process (no shell)
┌──────────────▼──────────────────────────────────────────────────┐
│  Git CLI  →  data/repos/<name>/.git  + working tree             │
│  data/tmp/<uuid>/   (upload staging, deleted after each request)│
└─────────────────────────────────────────────────────────────────┘
```

**Principles**

1. **The filesystem is the database.** The list of repositories is the list of directories in `data/repos/` that contain `.git`. History comes from `git log`. Nothing else is persisted.
2. **One module talks to Git.** `server/git.js` is the only file that spawns processes; all arguments are passed as arrays.
3. **Thin routes, small services.** Routes parse/validate input and call a service; services contain the logic.
4. **Per-repository serialization.** Mutating operations (upload apply phase, revert) run through an in-memory per-repo queue.
5. **Static front end.** No bundler, no framework, no transpilation. The browser loads ES modules directly.

**Runtime baseline:** Node.js 22 LTS or newer (development environment: v22), Git ≥ 2.30 (command sequences in §9 and §11 were verified against Git 2.43.0; the server checks `git --version` at startup and refuses to start if Git is missing or older than 2.30).

**Dependencies (runtime, exactly two)** — versions checked against the npm registry on the date of this document:

| Package | Version | Purpose |
|---|---|---|
| `express` | `^5.3.0` | HTTP routing and static files (v5 forwards async handler rejections to the error middleware, so no wrapper is needed). |
| `busboy` | `^1.6.0` | Streaming `multipart/form-data` parser (needed for large uploads without buffering in memory). |

Dev tooling: Node's built-in `node:test` runner only. Dependency versions must be re-verified at implementation time.

---

## 5. Directory Structure

```
tmgit/
├─ package.json            # scripts: start, test; 2 dependencies
├─ README.md               # run instructions + security note (written in Phase 5)
├─ .gitignore              # node_modules/, data/
├─ server/
│  ├─ index.js             # entry: load config, check git, ensure dirs, clean tmp, listen
│  ├─ config.js            # env-driven settings + defaults + limits
│  ├─ app.js               # Express app: middleware order, static, /api mount, 404, errors
│  ├─ security.js          # Host allow-list, Origin check, custom-header check, response headers
│  ├─ errors.js            # AppError class, error codes table, error-handling middleware
│  ├─ git.js               # runGit(), identity/env, higher-level ops: init, status, log, commit, revert
│  ├─ repos.js             # name validation, list/get/create, per-repo lock
│  ├─ upload.js            # multipart parsing, staging, path validation, apply + rollback
│  └─ routes.js            # /api route definitions
├─ public/
│  ├─ index.html           # shell (adapted from reference index.html)
│  ├─ css/app.css          # tokens + only the reference components that are used
│  ├─ fonts/               # Space Grotesk (400, 600) and JetBrains Mono (400), woff2
│  ├─ img/favicon.svg      # original minimal icon
│  └─ js/
│     ├─ main.js           # boot, hash router, shell rendering
│     ├─ ui.js             # el(), clear(), toast(), skeleton/empty/error states, fill(), confirmDialog(), tabbed(), formatters
│     ├─ api.js            # api() wrapper + uploadWithProgress() (XHR)
│     └─ pages/
│        ├─ repos.js       # Repositories page (create form + list)
│        ├─ repo.js        # Repository page: header + tabs
│        ├─ upload.js      # Upload tab
│        └─ history.js     # History tab (+ revert flow)
├─ test/
│  ├─ helpers.js           # temp data dir, start server on ephemeral port, git assertions
│  ├─ repos.test.js
│  ├─ upload.test.js
│  ├─ revert.test.js
│  └─ security.test.js
└─ data/                   # created at runtime, git-ignored
   ├─ repos/<name>/        # one real Git repository per directory
   └─ tmp/                 # upload staging (emptied on startup)
```

**Configuration (environment variables, all optional)**

| Variable | Default | Meaning |
|---|---|---|
| `PORT` | `3000` | Listen port. |
| `HOST` | `127.0.0.1` | Bind address. Changing it is an explicit opt-in to network exposure (see §12). |
| `DATA_DIR` | `./data` | Root for `repos/` and `tmp/`. |
| `MAX_FILE_MB` | `100` | Per-file size limit. |
| `MAX_TOTAL_MB` | `500` | Per-upload total size limit. |
| `MAX_FILES` | `5000` | Per-upload file count limit. |
| `GIT_TIMEOUT_MS` | `60000` | Timeout for a single Git command. |
| `ALLOWED_HOSTS` | *(empty)* | Extra Host header values permitted when `HOST` is not loopback. |

---

## 6. Frontend Design

### 6.1 Pages and wireframes

Routes (hash-based, no server-side routing needed):

| Hash | Page |
|---|---|
| `#repos` *(default)* | Repositories: create form + list |
| `#repo/<name>/upload` | Repository ▸ Upload tab (default tab for `#repo/<name>`) |
| `#repo/<name>/history` | Repository ▸ History tab |
| anything else | 404 page ("Page not found" + link to `#repos`) |

**Shell (all pages)**

```
┌────────────────────────────────────────────────────────────┐
│ TMGit     Repositories                      git 2.43.0   │  sticky 56px header
├────────────────────────────────────────────────────────────┤
│  (page content, max-width 1120px)                          │
├────────────────────────────────────────────────────────────┤
│ TMGit                                Runs on this machine│  footer
└────────────────────────────────────────────────────────────┘
```

**Repositories page**

```
REPOSITORIES                                   (mono eyebrow)
Repositories                                   (h1)
Create and manage local Git repositories.      (hint)

CREATE REPOSITORY                              (section label)
[ NAME                      ] [ Create ]       (.row; helper: letters, digits, . _ -)
(inline error text)

AVAILABLE REPOSITORIES
─────────────────────────────────────────────
 demo-site                                Open
 12 commits · Upload: 3 files · Nov 15, 14:02
─────────────────────────────────────────────
 notes                                    Open
 1 commit · Initial commit · Nov 14, 09:31
─────────────────────────────────────────────
```

Empty state: "No repositories yet — create your first one above."

**Repository page ▸ Upload tab**

```
REPOSITORY                       ← Repositories
demo-site                        (h1)  [ 12 commits ]
────────────── Upload ──── History ─────────────

┌───────────────────────────────────────────┐   dropzone: 1px --line border,
│  Drop files or folders here               │   accent border on drag-over
│  [ Choose files ] [ Choose folder ]       │
└───────────────────────────────────────────┘
 FILES 14     FOLDERS 3     SIZE 2.4 MB        (.stats)
 ─ src/index.html                    3.1 KB    (.rows preview, first 100, then “+ N more”)
 ─ src/css/app.css                  21.0 KB
COMMIT MESSAGE (OPTIONAL)
[ Upload: 14 files                          ]  (placeholder shows the default)
[ Clear ]                   [ Upload & commit ]   (.sticky-actions on mobile)
████████░░░░░░░░ 52%   [ Cancel ]              (shown only while uploading)
```

**Repository page ▸ History tab**

```
 Revert "Upload: 3 files"          [REVERT] [CURRENT]
 a1b2c3d · TMGit · Nov 15, 14:02
─────────────────────────────────────────────
 Upload: 3 files                              [ Restore this version ]
 9f8e7d6 · TMGit · Nov 15, 13:40
─────────────────────────────────────────────
 Initial commit                   [INITIAL]   [ Restore this version ]
 4c3b2a1 · TMGit · Nov 14, 09:31
                 [ Load more ]
```

The `CURRENT` commit has no restore button. "Load more" appears when `total > loaded`.

### 6.2 Behaviour

**Router (`main.js`).** `PAGES`-style map keyed by the first hash segment; `render()` runs on `hashchange` and on boot: clear `#view`, scroll to top, move focus to `#view`, set `document.title` (`"<page> · TMGit"`), catch rejected page promises and show `errorState`. Repository names in the hash are `encodeURIComponent`-ed.

**Boot.** Fetch `GET /api/config` once (Git version, limits). If it fails, show a full-page error state with Retry.

**Repositories page.**
- Submit → trim name → client-side pattern check (same regex as server) → `POST /api/repos`.
- On success: toast "Repository created", clear the field, reload the list (or navigate to the new repo's Upload tab — chosen behaviour: **stay on the page and reload the list**, so creating several repositories is quick).
- On failure: show `error.message` in the `.err` paragraph under the form (reference pattern), keep the input.
- List loaded with `fill()` (skeleton → rows | empty | error+Retry). Rows are whole-row links to `#repo/<name>/upload`. Sorted by last commit date, newest first.

**Repository page.** Loads `GET /api/repos/:name`; a 404 renders "Repository not found" with a link back. Header shows name and a commit-count badge. Tabs built with the reference `tabbed()` pattern, with the active tab mirrored into the hash so tabs are linkable and the browser Back button works.

**Upload tab.**
1. Two hidden inputs: `type="file" multiple` and `type="file" webkitdirectory`. Two visible buttons trigger them. Paths come from `file.webkitRelativePath` (folder picker) or `file.name` (file picker).
2. Drag-and-drop: read `DataTransferItem.webkitGetAsEntry()`, recursively walk directories (looping `readEntries()` until it returns an empty batch, because it returns results in chunks), strip the leading `/` from `entry.fullPath`. Dropping folder `photos` yields paths `photos/...`, the same convention as the folder picker.
3. Selected files are held in memory as `{ path, file }`. The preview shows summary stats and the first 100 paths. Selecting more adds to the selection; duplicates by path replace earlier ones; **Clear** empties it.
4. Client-side checks against `/api/config` limits (file count, per-file size, total size) disable the submit button and show an error; the server remains authoritative.
5. Submit → build `FormData` in the order defined in §10.1 → `uploadWithProgress()` (XHR) → progress bar bound to `xhr.upload.onprogress`; **Cancel** calls `xhr.abort()`.
6. Success: toast `Committed a1b2c3d · 14 files` (or `No changes — files are identical to the current version` when `committed: false`), clear the selection and message, update the commit-count badge, show a "View history" link. Failure: `.err` text + error toast; selection is kept so the user can retry.
7. The submit button is disabled while an upload is in flight (prevents double commits).

**History tab.**
- `GET /api/repos/:name/commits?limit=50&skip=0`; "Load more" requests the next page and appends.
- Each row: subject (title), `shortHash · author · date` (meta), badges: `CURRENT` (accent) if `hash === head`, `REVERT` (muted) if `revertedTo` is set, `INITIAL` (muted) if `isRoot`.
- **Restore this version** → `confirmDialog({ title: "Restore this version?", body: "Files in <repo> will be restored to a1b2c3d (“<subject>”). A new commit will be added on top; existing history is kept.", confirm: "Restore" })`. The confirm button uses the **primary** style, not `danger`, because the operation is non-destructive.
- On success: toast `Restored to a1b2c3d`, reload the first page (the new revert commit appears at the top and is marked CURRENT). On `ALREADY_AT_VERSION` / `REPO_DIRTY`: show the server message in an error toast.

**Accessibility (carried over from the reference).** Skip link; `:focus-visible` accent outline; `role="status"` + `aria-live="polite"` toast; `<dialog>` for confirmations; tabs use `role="tablist"/"tab"/"tabpanel"` and `aria-selected`; buttons ≥ 44px tap target on mobile; keyboard-operable dropzone (the two buttons); `prefers-reduced-motion` honoured.

**Security in the UI.** All server-provided strings (repository names, commit subjects, authors, file paths, error messages) are inserted with `textContent`/text nodes only. `innerHTML` is never used.

### 6.3 CSS plan

`public/css/app.css` is built by copying from the reference only: tokens, reset/base, typography, header, buttons, inputs/fields, layout (`.wrap`, `.page`, `.page-head`, `.stack`, `.row`), tabs, rows/items, empty/skeleton, stats, notice, footer, toast, dialog, badge, scrollbar styling, and the responsive/reduced-motion media queries. Removed: map, pick-grid, item icons, dropdown, tab bar, sheet, chart, table (unless needed). Added (new, ~40 lines, using the same tokens): `.dropzone`, `.dropzone.over`, `.progress`/`.progress > i`, and `@font-face` rules for the self-hosted fonts.

---

## 7. Backend Design

### 7.1 Modules

| Module | Responsibility |
|---|---|
| `index.js` | Load config → verify `git --version` ≥ 2.30 → create `data/repos` and `data/tmp` → empty `data/tmp` → start server bound to `HOST:PORT` → print the URL. Set `server.requestTimeout` to 15 minutes (Node's default would cut off long uploads). Handle `SIGINT/SIGTERM` by closing the server. |
| `config.js` | Read env, apply defaults, convert MB to bytes, export a frozen object. |
| `app.js` | Build the Express app with this **middleware order**: `hostGuard` → response security headers → `/api` guards (`originGuard`, `customHeaderGuard` for non-GET) → `express.json({ limit: "4kb" })` (JSON routes only) → static files → `/api` routes → `/api/*` JSON 404 → error middleware. `app.disable("x-powered-by")`. No CORS headers are ever sent. |
| `security.js` | See §12. |
| `errors.js` | `AppError(status, code, message)`; error table (§13); middleware that serializes `{ code, message }`, logs unexpected errors, and never leaks stderr or file-system paths to the client. |
| `git.js` | `runGit(cwd, args, { input, timeout })` and the operations in §9/§11. |
| `repos.js` | `validateName()`, `listRepos()`, `getRepo()`, `createRepo()`, `withRepoLock(name, fn)`, `resolveRepoPath(name)` (verifies the resolved path is inside `data/repos`). |
| `upload.js` | Parse multipart, stage, validate, apply, roll back (§10). |
| `routes.js` | Map endpoints (§8) to services. |

### 7.2 The Git wrapper (`git.js`)

- Uses `child_process.execFile` (or `spawn` when stdin is needed). **Never** `exec`, never a shell, never string concatenation of arguments.
- Executable from `GIT_BIN` env (default `git`).
- Always sets: `cwd` = the repository directory, `timeout` = `GIT_TIMEOUT_MS`, `maxBuffer` sized per call, and a controlled environment:

| Env variable | Value | Why |
|---|---|---|
| `GIT_TERMINAL_PROMPT` | `0` | Never block waiting for input. |
| `GIT_LITERAL_PATHSPECS` | `1` | Uploaded names containing `*`, `?`, `[` are literal file names, not globs (verified: a file named `we[i]rd*.txt` stages correctly). |
| `LC_ALL` | `C` | Stable, parseable output. |
| `GIT_CONFIG_NOSYSTEM`, `GIT_CONFIG_GLOBAL` | *(unset by default)* | Global config is allowed (e.g. a user's `core.longpaths`), but identity and critical options are forced explicitly below. |

- Always passes `-c user.name=<name> -c user.email=<email>` for commit-producing commands (defaults: `TMGit` / `tmgit@localhost`), so commits never fail because the machine has no Git identity.
- Always passes `-c core.hooksPath=<empty app-owned dir>` so hooks in a repository can never execute through the app. Commits also use `--no-verify`.
- Returns `{ stdout, stderr }`; on non-zero exit throws `GitError` (`exitCode`, `stderr`, sanitized `args`). The error middleware maps known stderr patterns (e.g. `index.lock`) to specific API errors; everything else becomes `GIT_FAILED`.

### 7.3 Concurrency

`withRepoLock(name, fn)` keeps a `Map<name, Promise>` and chains tasks, so two uploads/reverts to the same repository execute one after another. Receiving an upload body (slow) happens **outside** the lock into the staging directory; only the *apply* phase (dirty check → move → add → commit) and revert run inside it. If Git still reports an `index.lock` collision (another Git process outside the app), the API returns `REPO_BUSY` (409).

---

## 8. API Endpoint Specifications

Conventions:

- Base path `/api`. Responses are JSON (`application/json; charset=utf-8`).
- **Every non-GET request must carry the header `X-TMGit-Request: 1`** and, if present, an `Origin` that matches the server's own origin (see §12).
- Errors always use `{ "code": "<CODE>", "message": "<human-readable>" }` (the flat `message` field matches what the reference `api()` wrapper reads) with the HTTP status from §13.
- `:name` is the repository name (validated against the pattern in §9.1).
- Hashes are full 40-character lowercase hex SHA-1 strings.

### 8.1 `GET /api/config`

Returns settings the UI needs.

```json
200 OK
{
  "gitVersion": "2.43.0",
  "limits": {
    "maxFileBytes": 104857600,
    "maxTotalBytes": 524288000,
    "maxFiles": 5000,
    "maxMessageLength": 1000
  },
  "repoNamePattern": "^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$"
}
```

### 8.2 `GET /api/repos` — list repositories

Returns every directory under `data/repos/` that contains `.git`, newest activity first.

```json
200 OK
{
  "repos": [
    {
      "name": "demo-site",
      "commitCount": 12,
      "lastCommit": {
        "hash": "a1b2c3d4e5f6...(40 hex)",
        "shortHash": "a1b2c3d",
        "subject": "Upload: 3 files",
        "date": "2026-11-15T14:02:11+07:00"
      }
    }
  ]
}
```

`lastCommit` is `null` and `commitCount` is `0` for a repository with no commits. Entries that are not valid repositories (no `.git`) are skipped.

### 8.3 `POST /api/repos` — create repository

Request: `Content-Type: application/json`

```json
{ "name": "demo-site" }
```

| Result | Status | Body |
|---|---|---|
| Created | `201` | `{ "repo": { "name", "commitCount": 1, "lastCommit": {…} } }` |
| Invalid name | `400` | `INVALID_REPO_NAME` |
| Already exists (case-insensitive) | `409` | `REPO_EXISTS` |

### 8.4 `GET /api/repos/:name` — repository summary

```json
200 OK
{ "repo": { "name": "demo-site", "commitCount": 12, "head": "<40 hex>", "lastCommit": { … } } }
```

`404 REPO_NOT_FOUND` if missing.

### 8.5 `POST /api/repos/:name/uploads` — upload files/folders (creates a commit)

Request: `Content-Type: multipart/form-data`. Fields **in this order** (details in §10.1):

| Part | Type | Required | Meaning |
|---|---|---|---|
| `message` | text | no | Commit message (≤ 1000 chars). Must be the first part if present. |
| `path` | text | yes (one per file) | Relative POSIX path of the next `file` part, e.g. `src/css/app.css`. |
| `file` | file | yes (≥ 1) | File content. Always immediately preceded by its `path` part. |

```json
201 Created
{
  "committed": true,
  "fileCount": 14,
  "commit": {
    "hash": "<40 hex>", "shortHash": "a1b2c3d",
    "subject": "Upload: 14 files", "date": "2026-11-15T14:02:11+07:00"
  }
}
```

```json
200 OK        (uploaded content identical to what is already committed)
{ "committed": false, "fileCount": 14, "message": "No changes: the uploaded files are identical to the current version." }
```

Errors: `404 REPO_NOT_FOUND`, `409 REPO_NO_COMMITS`, `409 REPO_DIRTY`, `409 PATH_CONFLICT`, `400 NO_FILES | INVALID_PATH | DUPLICATE_PATH | INVALID_REQUEST | MESSAGE_TOO_LONG`, `413 FILE_TOO_LARGE | UPLOAD_TOO_LARGE | TOO_MANY_FILES`, `415 UNSUPPORTED_MEDIA_TYPE`, `500 GIT_FAILED | ROLLBACK_FAILED`.

### 8.6 `GET /api/repos/:name/commits` — commit history

Query: `limit` (1–200, default 50), `skip` (≥ 0, default 0). Newest first.

```json
200 OK
{
  "head": "<40 hex>",
  "total": 12,
  "limit": 50,
  "skip": 0,
  "commits": [
    {
      "hash": "<40 hex>",
      "shortHash": "a1b2c3d",
      "author": "TMGit",
      "date": "2026-11-15T14:02:11+07:00",
      "subject": "Revert to 9f8e7d6: Upload: 3 files",
      "isRoot": false,
      "revertedTo": "<40 hex of the restored commit, or null>"
    }
  ]
}
```

Errors: `404 REPO_NOT_FOUND`, `400 INVALID_REQUEST` (bad query values), `409 REPO_NO_COMMITS`.

### 8.7 `POST /api/repos/:name/revert` — restore a previous version

Request: `Content-Type: application/json`

```json
{ "commit": "<40-hex hash of the version to restore>" }
```

```json
201 Created
{
  "commit":     { "hash": "<new>", "shortHash": "88fd047", "subject": "Revert to 540523e: Upload: 2 files", "date": "…" },
  "restoredTo": { "hash": "<target>", "shortHash": "540523e", "subject": "Upload: 2 files" }
}
```

Errors: `400 INVALID_COMMIT`, `404 REPO_NOT_FOUND | COMMIT_NOT_FOUND`, `409 ALREADY_AT_VERSION | REPO_DIRTY | REPO_BUSY | REPO_NO_COMMITS`, `500 GIT_FAILED | ROLLBACK_FAILED`.

### 8.8 Other routes

| Route | Behaviour |
|---|---|
| `GET /` and static assets | Served from `public/` (no SPA fallback needed; routing is hash-based). |
| Any unknown `/api/*` | `404` JSON `{ code: "NOT_FOUND", message: "Unknown endpoint." }`. |
| Unsupported method on a known route | `405 METHOD_NOT_ALLOWED`. |

There are **no** endpoints for delete, rename, branches, merge, remotes, diffs, or file contents.

---

## 9. Git Operation Details

All commands run with `cwd` = the repository directory and the environment/flags from §7.2. `<G>` below means `git -c user.name=… -c user.email=… -c core.hooksPath=<empty dir>`.

### 9.1 Repository names

Pattern: `^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$`, plus: must not end with `.` or `.git`, must not be a Windows reserved device name (`CON`, `PRN`, `AUX`, `NUL`, `COM1–9`, `LPT1–9`, case-insensitive), and must be unique **case-insensitively** among existing directories (so `Demo` and `demo` cannot coexist on case-insensitive file systems). The name is used directly as the directory name; after validation the resolved absolute path must still be inside `data/repos/`.

### 9.2 Create repository

| Step | Command / action | Failure handling |
|---|---|---|
| 1 | `fs.mkdir(data/repos/<name>)` — **non-recursive**, so `EEXIST` atomically detects a duplicate | `EEXIST` → `REPO_EXISTS` |
| 2 | `git init --initial-branch=main` | remove the directory created in step 1 |
| 3 | `git config core.autocrlf false` | same |
| 4 | `<G> commit --allow-empty --no-verify -F -` with stdin `Initial commit` | same |

Rationale:
- **Initial empty commit.** It guarantees `HEAD` always exists, which keeps upload, rollback, and revert free of "unborn branch" special cases, and it makes it possible to revert all the way back to an empty repository (verified: restoring the initial empty tree removes every file and leaves a clean tree).
- **`core.autocrlf false`.** Uploaded bytes must be committed exactly as received; a machine-wide `autocrlf=true` would otherwise rewrite line endings.
- **Branch `main`.** A fixed default is needed, but branch handling is never exposed.
- Cleanup on failure only deletes the directory this request created.

### 9.3 List repositories

For each entry of `data/repos/` that is a directory containing `.git`: `git rev-list --count HEAD` and `git log -1 --format=<fmt>` (format in §11.1). If `HEAD` does not resolve, report `commitCount: 0`, `lastCommit: null` instead of failing the whole list. Sort by last commit date descending. Per-repository calls run in parallel with a small concurrency cap (e.g. 8).

### 9.4 Upload commit (apply phase, inside the repo lock)

| Step | Command / action |
|---|---|
| 1 | `git rev-parse --verify HEAD` → else `REPO_NO_COMMITS` |
| 2 | `git status --porcelain=v1 -z` → output must be empty, else `REPO_DIRTY` |
| 3 | Move validated staged files into the working tree (§10.4) |
| 4 | `git add --force --pathspec-from-file=- --pathspec-file-nul` with the NUL-separated relative paths on **stdin** (no command-line length limit; `--force` so a `.gitignore` uploaded earlier cannot silently drop files) |
| 5 | `git diff --cached --quiet` — exit `0` means nothing changed → respond `committed: false` (no commit), exit `1` means changes staged |
| 6 | `<G> commit --no-verify -F -` with the commit message on stdin (message never appears in argv, so a message starting with `-` is harmless) |
| 7 | `git rev-parse HEAD` and `git log -1 --format=<fmt>` for the response |

**Default message** when the user gives none: `Upload: <N> file` / `Upload: <N> files`.
**Message rules:** trimmed; `\r\n` normalized to `\n`; NUL bytes rejected; ≤ 1000 characters; blank → default.

**Rollback** (any failure in steps 3–6): `git reset --hard HEAD` then `git clean -fd`. Because step 2 proved the tree was clean, this returns the working tree and index exactly to the pre-upload state (ignored files are untouched by design). If rollback itself fails → `ROLLBACK_FAILED` with an instruction to inspect the repository manually; the error is logged with details.

### 9.5 Revert

See §11 for the full algorithm and rationale.

### 9.6 Commands the app will never run

`branch`, `checkout <branch>`, `switch`, `merge`, `rebase`, `cherry-pick`, `revert` (the porcelain), `clone`, `fetch`, `pull`, `push`, `remote`, `stash`, `tag`, `submodule`, `gc --prune`, `reset` to a *historic* commit (history rewrite). A test (§15) greps the route table and `git.js` call sites to enforce this.

---

## 10. File Upload Handling

### 10.1 Wire format and why

Browsers do not reliably preserve `/` in a multipart `filename`, and servers commonly strip directory components from it. The spec therefore does **not** rely on `filename`. Instead, each file is sent as two consecutive parts:

```js
const fd = new FormData();
if (message) fd.append('message', message);       // optional, first
for (const { path, file } of selection) {
  fd.append('path', path);                        // e.g. "src/css/app.css"
  fd.append('file', file, file.name);             // filename is ignored by the server
}
```

`FormData` preserves append order, so the server pairs each `file` with the most recent unconsumed `path`. A `file` without a preceding `path`, or a trailing `path` without a file, → `400 INVALID_REQUEST`.

### 10.2 Receiving (busboy, streaming)

- `Content-Type` must be `multipart/form-data`, else `415`.
- If `Content-Length` is present and exceeds `MAX_TOTAL + 1 MB` (overhead allowance) → reject immediately with `413 UPLOAD_TOO_LARGE`, before reading the body.
- Repository existence is verified **before** parsing so a large body is not consumed for a repo that does not exist.
- busboy limits: `fileSize = MAX_FILE`, `files = MAX_FILES`, `fields = MAX_FILES + 2`, `fieldSize = 4096` (enough for a path or a message of ≤ 1000 characters in UTF-8), `parts = 2 × MAX_FILES + 2`.
- Each file stream is written with `stream.pipeline` to **`data/tmp/<uuid>/<index>`** where `<index>` is a counter — client-supplied names are never used as staging file names. A map `index → relativePath` is kept.
- A running byte counter enforces `MAX_TOTAL`; when any limit trips (`limit` events / `truncated` flag), the remaining stream is drained (`resume()`), parsing stops, staging is deleted, and the matching 413 is returned.
- If the client disconnects (`req` `aborted`/`close` before completion), staging is deleted and nothing touches the repository.
- Staging is removed in a `finally` block in every case (success, error, abort). On startup `data/tmp/` is emptied to clear leftovers from a crash.

### 10.3 Path validation

Paths are kept exactly as sent (no Unicode normalization); they are only validated.

A path is rejected with `400 INVALID_PATH` if **any** of the following holds:

- empty, longer than 1024 characters, or any segment longer than 255 characters
- contains NUL or other control characters (U+0000–U+001F, U+007F)
- contains a backslash `\` (clients must send `/`), starts with `/`, or looks like a drive path (`^[A-Za-z]:`)
- contains an empty segment (`a//b`), a `.` segment, or a `..` segment
- any segment equals `.git` (case-insensitive) — this also blocks nested repositories and writes into the repository's own metadata
- on Windows hosts additionally: segments with trailing space/dot, `:` , or reserved device names

Two entries with the same path in one upload → `400 DUPLICATE_PATH`. The whole upload is validated **before anything is written to the repository**; one bad path rejects the entire upload (all-or-nothing).

### 10.4 Applying to the working tree

For each staged file, in a deterministic order:

1. Compute `target = join(repoDir, rel)`; assert via `path.relative` that it stays inside `repoDir`.
2. For every parent segment: `lstat`; if it is a symbolic link → `400 INVALID_PATH`; if it is a regular **file** where a directory is needed, or the target itself is an existing **directory** → `409 PATH_CONFLICT`. Missing directories are created with `mkdir`.
3. `fs.rename(staged, target)` (staging and repository are both under `DATA_DIR`, i.e. the same volume; if that assumption is ever broken, `EXDEV` falls back to copy + unlink). An existing regular file at the target is **overwritten** — that is how a new version of a file is uploaded.

Symlinks are never created: uploaded content is always written as regular files.

### 10.5 Limits summary

| Limit | Default | Error |
|---|---|---|
| Per file | 100 MB | `413 FILE_TOO_LARGE` |
| Per upload (total) | 500 MB | `413 UPLOAD_TOO_LARGE` |
| Files per upload | 5,000 | `413 TOO_MANY_FILES` |
| Commit message | 1,000 chars | `400 MESSAGE_TOO_LONG` |
| Path / segment | 1,024 / 255 chars | `400 INVALID_PATH` |

---

## 11. Version History and Revert Logic

### 11.1 Reading history

```
git log -n <limit> --skip <skip> --format=%H%x1f%h%x1f%an%x1f%aI%x1f%P%x1f%s%x1f%(trailers:key=Reverted-To,valueonly,separator=%x2C)%x1e HEAD --
git rev-list --count HEAD
git rev-parse HEAD
```

Fields are separated by `0x1F` and records terminated by `0x1E`, which cannot appear in subjects, so parsing is a plain `split`. `isRoot` = empty `%P`. `revertedTo` = the trailer value or `null`. (Verified: the trailer is returned for revert commits and empty for others.)

### 11.2 Meaning of "revert" in this app

"Revert to version X" means: **make the working tree and the next commit's snapshot identical to commit X, as a new commit on top of the current history.** Nothing is deleted or rewritten; commits that came after X stay in history, and the user can "revert" back to any of them later.

### 11.3 Algorithm (inside the repo lock)

| # | Step | Command | Failure |
|---|---|---|---|
| 1 | Validate input | `commit` must match `^[0-9a-f]{40}$` | `400 INVALID_COMMIT` |
| 2 | Commit exists | `git rev-parse --verify --quiet <sha>^{commit}` | `404 COMMIT_NOT_FOUND` |
| 3 | Commit is part of this history | `git merge-base --is-ancestor <sha> HEAD` | `404 COMMIT_NOT_FOUND` |
| 4 | Not already identical | compare `git rev-parse HEAD^{tree}` with `git rev-parse <sha>^{tree}` | equal → `409 ALREADY_AT_VERSION` |
| 5 | Working tree clean | `git status --porcelain=v1 -z` empty | `409 REPO_DIRTY` |
| 6 | Record old head | `OLD=$(git rev-parse HEAD)` | — |
| 7 | Create the revert commit object, parented on the current HEAD, with the *target's tree* | `<G> commit-tree <sha>^{tree} -p HEAD -F -` (message on stdin, below) → prints `NEW` | `GIT_FAILED` |
| 8 | Move the current branch to `NEW` and sync index + working tree | `git reset --hard NEW` | on failure: `git reset --hard OLD`, then `GIT_FAILED` (or `ROLLBACK_FAILED` if that also fails) |
| 9 | Return the new commit | `git log -1 --format=<fmt> NEW` | — |

**Revert commit message** (subject is the original subject, truncated to 72 chars; the trailer is what the UI uses for the `REVERT` badge):

```
Revert to <short-sha>: <original subject>

Reverted-To: <full-sha>
```

**Why `commit-tree` + `reset --hard <new commit>`** rather than the obvious alternatives:

| Alternative | Problem |
|---|---|
| `git reset --hard <sha>` | Moves the branch backwards — **rewrites history**, violating the core requirement. |
| `git checkout <sha> -- .` | Restores old files but does **not delete files added later**, so the result is not the old version. |
| `git revert <sha>..HEAD` | Creates one commit per reverted commit (or needs `--no-commit` plus manual finishing), and can stop on conflicts or empty commits; behaviour depends on history shape. |
| `read-tree -u --reset` + `commit` | Works, but has a gap if the tree is already identical and depends on index state; `commit-tree` builds the exact snapshot in one object. |

`commit-tree` produces **exactly one** new commit whose snapshot equals the target, `reset --hard` to that new commit only ever moves *forward* from the old head, and the old head is the rollback anchor. The sequence was verified in a scratch repository: files added after the target were removed, modified files returned to their old content, the new HEAD's tree hash was equal to the target's tree hash, all earlier commits remained in `git log`, and reverting to the initial (empty) commit left a clean, empty working tree (Git removes directories it empties).

### 11.4 Edge cases

| Case | Behaviour |
|---|---|
| Target is the current HEAD, or has the same tree as HEAD | `ALREADY_AT_VERSION`; UI hides the button for `CURRENT` and shows the message for identical-tree cases. |
| Target is the initial commit | Allowed; restores an empty repository (new commit with the empty tree). |
| Reverting a revert commit | Allowed; it is an ordinary commit with a tree. |
| Dirty working tree (external edits, stray untracked files) | Refused with `REPO_DIRTY`; message tells the user to commit or discard external changes first. |
| Empty directories left behind | Git removes directories it empties during `reset --hard`; stray empty directories created outside the app are not tracked and are left alone. |
| Concurrent upload and revert | Serialized by the per-repo lock; the later request sees the earlier one's result. |

---

## 12. Security Considerations

The app has **no authentication** (a stated restriction), so the security model is *"only the local user can reach it, and nothing a web page or a file name says can make it do more than the three features."*

| Threat | Mitigation |
|---|---|
| Exposure to the network | Binds to `127.0.0.1` by default (the reference mod likewise forces loopback). Changing `HOST` is an explicit opt-in; the README states there is no authentication and that the port must not be exposed publicly. |
| DNS rebinding | `hostGuard` rejects requests whose `Host` header is not `localhost`, `127.0.0.1`, or `[::1]` with the configured port (plus `ALLOWED_HOSTS`) → `403 FORBIDDEN_HOST`. |
| Cross-site request forgery from any web page the user visits (a browser can POST *multipart* to `http://localhost:3000` without a CORS preflight) | For every non-GET `/api` request: (a) if an `Origin` header is present it must equal the server's own origin, (b) the custom header `X-TMGit-Request: 1` is required — a cross-origin page cannot add it without a preflight, and the server never answers preflights (no CORS headers are sent) → `403 FORBIDDEN_ORIGIN`. |
| Command injection | `execFile`/`spawn` with argument arrays, no shell. Names, hashes and messages are validated; user text reaches Git only via **stdin** (`-F -`, `--pathspec-from-file=-`) or validated arguments. Fixed `--` separators before pathspecs where applicable. |
| Argument injection (`-`-prefixed values) | Repository names must start with a letter/digit; commit hashes must be 40 hex; commit messages go through stdin. |
| Path traversal / writing outside the repo | Name pattern; resolved-path containment checks (`path.relative` must not start with `..`); path rules in §10.3; staging names are counters. |
| Tampering with `.git` (including a nested `.git` that would turn a folder into a submodule-like repo) | Any path segment equal to `.git` (case-insensitive) is rejected. |
| Symlink escape | Symlinks are never created; before writing, every existing parent segment is `lstat`-checked and a symlink aborts the upload. |
| Malicious repository config/hooks | Hooks disabled with `core.hooksPath` pointing at an empty directory and `--no-verify`; repositories are only created by the app, under its data directory. |
| Glob/pathspec surprises from odd file names | `GIT_LITERAL_PATHSPECS=1`. |
| Resource exhaustion | Per-file, total, and count limits; streaming to disk (no in-memory buffering of uploads); JSON body limit 4 KB; Git timeout; serialized mutations. |
| XSS via repository names, commit messages, file paths | UI inserts server data only through `textContent`; response header `Content-Security-Policy: default-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'` (no inline scripts; all assets self-hosted, which is why fonts are vendored); `X-Content-Type-Options: nosniff`; `Referrer-Policy: no-referrer`; `Cache-Control: no-store` on `/api`. |
| Information leakage | Errors expose only `{code, message}`; stderr, absolute paths and stack traces are logged server-side only. |
| Data loss | History is never rewritten; clean-tree precondition; rollback on failure; all-or-nothing uploads. |

---

## 13. Error Handling

### 13.1 Error contract

Every error response: `{ "code": "<CODE>", "message": "<safe, human-readable text>" }`. Unexpected exceptions become `500 INTERNAL` with a generic message; details are logged (`console.error`) with a request id.

### 13.2 Error codes

| Code | HTTP | When | User-facing message (example) |
|---|---|---|---|
| `INVALID_REQUEST` | 400 | Malformed JSON/multipart/query, mismatched `path`/`file` parts | "The request was not understood." |
| `INVALID_REPO_NAME` | 400 | Name fails §9.1 | "Use letters, digits, '.', '_' or '-' (max 64), starting with a letter or digit." |
| `INVALID_PATH` | 400 | Path fails §10.3 or hits a symlink | "Invalid file path: <path>" |
| `DUPLICATE_PATH` | 400 | Same path twice in one upload | "The same path appears twice: <path>" |
| `NO_FILES` | 400 | Upload without files | "Select at least one file." |
| `MESSAGE_TOO_LONG` | 400 | Message > 1000 chars or contains NUL | "Commit message is too long." |
| `INVALID_COMMIT` | 400 | Revert hash malformed | "Invalid version identifier." |
| `FORBIDDEN_HOST` / `FORBIDDEN_ORIGIN` | 403 | Host/Origin/header guard fails | "Request blocked." |
| `REPO_NOT_FOUND` | 404 | Unknown repository | "Repository not found." |
| `COMMIT_NOT_FOUND` | 404 | Hash unknown or not in HEAD's history | "That version does not exist in this repository." |
| `NOT_FOUND` | 404 | Unknown `/api` route | "Unknown endpoint." |
| `METHOD_NOT_ALLOWED` | 405 | Wrong method | — |
| `REPO_EXISTS` | 409 | Duplicate name | "A repository with this name already exists." |
| `REPO_NO_COMMITS` | 409 | HEAD missing (externally created repo) | "This repository has no commits yet." |
| `REPO_DIRTY` | 409 | Uncommitted changes in working tree | "The repository has changes made outside this app. Commit or discard them first." |
| `PATH_CONFLICT` | 409 | File vs directory name clash | "'<path>' conflicts with an existing file or folder." |
| `ALREADY_AT_VERSION` | 409 | Target tree equals current tree | "The repository already matches that version." |
| `REPO_BUSY` | 409 | Git `index.lock` held by another process | "Another Git process is using this repository. Try again." |
| `UNSUPPORTED_MEDIA_TYPE` | 415 | Wrong `Content-Type` | — |
| `FILE_TOO_LARGE` / `UPLOAD_TOO_LARGE` / `TOO_MANY_FILES` | 413 | Limits exceeded | "File too large (limit 100 MB): <path>" |
| `GIT_NOT_AVAILABLE` | 503 | Git missing at runtime | "Git is not available on this machine." |
| `GIT_FAILED` | 500 | Unexpected non-zero Git exit / timeout | "Git could not complete the operation." |
| `ROLLBACK_FAILED` | 500 | Cleanup after a failure failed | "The operation failed and the repository could not be restored automatically. Check it manually." |
| `INTERNAL` | 500 | Anything else | "Unexpected server error." |

### 13.3 Failure and recovery by operation

| Operation | Failure point | Recovery |
|---|---|---|
| Create | after `mkdir`, any Git step fails | delete the new directory; return `GIT_FAILED` |
| Upload | during receive / limit / client abort | delete staging; repository untouched |
| Upload | validation fails (paths, conflicts) | nothing written to the repo; staging deleted |
| Upload | during move/add/commit | `git reset --hard HEAD` + `git clean -fd`; staging deleted |
| Revert | `commit-tree` fails | nothing changed |
| Revert | `reset --hard NEW` fails | `git reset --hard OLD`; report error |
| Server crash mid-request | stale staging | emptied on next start; Git's own `index.lock` handling reports `REPO_BUSY` if a lock file is left behind (message tells the user which repo; manual removal is documented in the README) |

### 13.4 Client-side handling (reference patterns)

| Situation | UI behaviour |
|---|---|
| Form validation / action error | Message in the `.err` paragraph under the form + error toast; user input is kept. |
| Data load failure | `errorState` with **Retry** button. |
| Network failure / server down | Error toast "Cannot reach the server"; the `offline`/`online` window events show toasts as in the reference. |
| Upload in flight | Submit disabled, progress bar and Cancel button; cancel aborts the XHR and clears progress. |

Logging: one line per request (`method path status ms`) and full detail for 5xx; request/response bodies are never logged.

---

## 14. Development Phases

Five sequential phases. Each phase ends with something demonstrable and builds only on the previous one. Do not start a phase until the previous phase's acceptance criteria pass.

### Phase 1 — Foundation and UI shell

**Objective:** A running server and a reference-styled empty application shell that all three features will plug into.

**Tasks**
1. Initialize `package.json` (`type: "module"`, scripts `start`, `test`), install `express` and `busboy`, add `.gitignore`.
2. Implement `config.js`, `errors.js`, `security.js` (Host guard, Origin + custom-header guard, response headers), `app.js`, `index.js` (Git version check, data dirs, tmp cleanup).
3. Implement `git.js` `runGit()` wrapper with the environment from §7.2 and `GitError`.
4. Implement `GET /api/config` and the JSON 404/error middleware.
5. Port the shell: `index.html`, `app.css` (tokens, base, header, buttons, inputs, layout, rows, tabs, empty/skeleton, stats, footer, toast, dialog, badge), self-hosted fonts, favicon, attribution comment.
6. Implement `ui.js` (`el`, `clear`, `toast`, states, `fill`, `confirmDialog`, `tabbed`, formatters), `api.js` (`api()`), and `main.js` (router with `#repos` placeholder and 404 page).
7. Visually compare the shell against the reference's CSS tokens (reference was inspected statically only — §3.1).

**Expected results:** `npm start` serves a dark, square, orange-accented shell at `http://127.0.0.1:3000` with header, footer, toast and dialog working; Git version shown in the header; security middleware active.

**Acceptance criteria**
- Server refuses to start with a clear message if Git is missing or older than 2.30.
- Requests with a foreign `Host` → `403`; a `POST /api/*` without `X-TMGit-Request` or with a foreign `Origin` → `403`.
- Page loads with **zero** requests to external hosts and zero console errors; layout is correct at 375px, 768px and 1280px widths.
- Colors, fonts, and spacing match the §3.3 token table.
- `el()` renders server strings as text (a test string `<img onerror=…>` appears literally).

### Phase 2 — Create Repository

**Objective:** Feature 1 end to end: create a repository and see the list.

**Tasks**
1. `repos.js`: name validation (§9.1), `resolveRepoPath`, `listRepos`, `getRepo`, `createRepo` (§9.2), `withRepoLock`.
2. `git.js`: `init`, `countCommits`, `lastCommit`, commit-format parsing.
3. Routes: `GET /api/repos`, `POST /api/repos`, `GET /api/repos/:name`.
4. `pages/repos.js`: create form with inline validation/error, list via `fill()`, empty state, row links.
5. `pages/repo.js`: repository page skeleton — header, commit badge, tabs with placeholder panels, not-found state.
6. Tests: `repos.test.js` (valid/invalid names, duplicate incl. case-insensitive, rollback when `git init` fails, listing, `.git` presence, initial commit).

**Expected results:** The user can create repositories from the browser; each appears in the list; each is a genuine Git repository with one empty initial commit on `main`.

**Acceptance criteria**
- Creating `demo` produces `data/repos/demo/.git`; running `git log` in that folder shows exactly one commit, `Initial commit`.
- `Demo` after `demo` → `REPO_EXISTS`; `../x`, `a b`, `.hidden`, `con`, a 65-character name → `INVALID_REPO_NAME`; no directory is created for rejected names.
- A repository directory whose Git step was forced to fail leaves no directory behind.
- The list updates without a page reload, is sorted by last activity, and shows count + last commit subject/date.
- The list survives a server restart (state is only the filesystem).

### Phase 3 — Upload

**Objective:** Feature 2 end to end: upload files and folders, keep structure, one commit per upload, optional message.

**Tasks**
1. `upload.js`: busboy parsing with limits and staging (§10.2), path validation (§10.3), conflict checks and move (§10.4), cleanup.
2. `git.js`: `status`, `addPaths` (stdin NUL list), `hasStagedChanges`, `commit` (stdin message), rollback helper.
3. Route `POST /api/repos/:name/uploads` including `committed: false`.
4. `pages/upload.js`: two hidden inputs + buttons, drag-and-drop folder traversal, selection preview and stats, message field, `uploadWithProgress()` (XHR) with progress and Cancel, success/error handling, double-submit protection.
5. `GET /api/repos/:name/commits` (minimum needed to show the new commit count; the full History UI comes in Phase 4).
6. Tests: `upload.test.js` (§15.2).

**Expected results:** Selecting or dropping files/folders and pressing **Upload & commit** adds them to the repository at the right paths and records exactly one commit.

**Acceptance criteria**
- Uploading a folder `photos/2026/a.jpg` + `photos/b.jpg` creates identical paths in `data/repos/<name>/` and one new commit containing exactly those paths (`git show --name-only HEAD`).
- With a message, the commit subject equals it; without one, it is `Upload: N files`.
- Re-uploading a changed file creates a commit that modifies it; re-uploading identical content creates no commit and the UI says so.
- Files named `a b.txt`, `we[i]rd*.txt`, `ünï.txt`, and a file with CRLF line endings are committed byte-identically.
- Every rejection case in §10 (`..`, absolute path, backslash, `.git/config`, `.GIT/x`, duplicate path, file-vs-directory conflict, oversize file, too many files, symlinked parent) returns the specified error **and leaves the repository unchanged** (`git status` clean, `git log` unchanged, `data/tmp` empty).
- Aborting an upload mid-way leaves no staging files and no repository change.
- A 300 MB upload completes without the Node process exceeding ~150 MB RSS (streaming works).

### Phase 4 — Version History and Revert

**Objective:** Feature 3 end to end: see history, pick a version, restore it with a new commit.

**Tasks**
1. `git.js`: `log` (format §11.1, pagination), `isAncestor`, `treeOf`, `revertToCommit` (§11.3 with rollback to `OLD`).
2. Routes: complete `GET /api/repos/:name/commits` (limit/skip/validation) and `POST /api/repos/:name/revert`.
3. `pages/history.js`: list with badges, Load more, **Restore this version** → `confirmDialog` → request → toast → reload.
4. Tests: `revert.test.js` (§15.3).

**Expected results:** The user can restore any earlier version; the repository's files match it exactly and history gains one new commit.

**Acceptance criteria**
- After uploads U1 (adds `a.txt`, `b.txt`) and U2 (changes `a.txt`, adds `c.txt`, in a subfolder), reverting to U1 yields exactly U1's files and contents (`c.txt` and its now-empty folder are gone), and `git rev-parse HEAD^{tree}` equals `git rev-parse <U1>^{tree}`.
- `git log` after the revert lists U1, U2 **and** the new revert commit (count increased by exactly one); the previous HEAD is the new commit's parent; no commit was removed (`git reflog` shows only forward moves).
- Reverting to the initial commit produces an empty repository and a clean `git status`.
- Reverting to the current version → `ALREADY_AT_VERSION`; unknown or non-ancestor hash → `COMMIT_NOT_FOUND`; malformed hash → `INVALID_COMMIT`; dirty tree → `REPO_DIRTY` with the tree untouched.
- Revert commits show the `REVERT` badge; the top commit shows `CURRENT` and has no restore button; history paginates correctly past 50 commits.
- A forced failure of `reset --hard NEW` restores the old HEAD and tree (`ROLLBACK` path tested).

### Phase 5 — Hardening, documentation, and release check

**Objective:** Make the three features robust and shippable without adding features.

**Tasks**
1. `security.test.js`: Host/Origin/custom-header guards, CSRF-style cross-origin multipart POST blocked, injection-style names/messages, CSP header present.
2. Concurrency test: parallel uploads/reverts to one repository serialize correctly; parallel work on different repositories is independent.
3. Audit: confirm no route/Git call exists for anything in §2.2 / §9.6; confirm only two runtime dependencies; confirm no external requests.
4. UI polish pass against the reference tokens: focus states, mobile layout (sticky actions), reduced motion, keyboard-only walkthrough, screen-reader labels.
5. Write `README.md`: requirements, install, run, configuration table, data location, the no-auth/loopback warning, how to clear a stale `index.lock`.
6. Run the full testing checklist (§15) on at least two operating systems among macOS/Linux/Windows.

**Expected results:** A small, documented, tested application that meets every completion criterion.

**Acceptance criteria**
- All automated tests pass; every item of §15 is checked off.
- `npm ls --omit=dev` lists only `express` and `busboy` (plus their transitive dependencies).
- Fresh clone → `npm install` → `npm start` → working app in under two minutes using only the README.
- No feature from §2.2 is reachable from the UI or the API.

---

## 15. Testing Checklist

Automated tests use `node:test` against a real server on an ephemeral port with a temporary `DATA_DIR` and real Git repositories (no mocks of Git). Manual items are marked **(M)**.

### 15.1 Create Repository
- [ ] Valid name creates `data/repos/<name>/.git`, branch `main`, one commit `Initial commit`, `core.autocrlf=false`
- [ ] Invalid names rejected: empty, 65 chars, leading `.`/`-`, spaces, `/`, `\`, `..`, trailing `.`, `x.git`, `con`, non-ASCII
- [ ] Duplicate rejected, including different letter case; nothing created on rejection
- [ ] Failed init cleans up its directory
- [ ] List shows all repositories, sorted by last activity, with count and last commit; skips non-repository folders
- [ ] Repository created by the app can be opened by plain `git log` / `git status` (clean)
- [ ] **(M)** Created repository appears in the UI immediately; empty state shown with no repositories

### 15.2 Upload
- [ ] Single file; many files; nested folders — paths identical to the source
- [ ] Folder picker and drag-and-drop (nested folders, >100 entries in one folder) both produce correct paths **(M)**
- [ ] One upload = one commit; custom message used verbatim; default message `Upload: N file(s)`
- [ ] Message edge cases: leading `-`, multi-line, 1000 chars OK, 1001 rejected, NUL rejected
- [ ] Overwriting an existing file → modified in the new commit; identical re-upload → `committed:false`, no new commit
- [ ] Byte-identical content incl. CRLF files, binary files, empty file, Unicode and space/glob characters in names
- [ ] Rejections (each leaves repo untouched, `data/tmp` empty): `..`, absolute, backslash, drive letter, empty segment, `.git` / `.GIT` segment, duplicate path, file-vs-folder conflict, symlinked parent, 100 MB+1 file, total over limit, > 5000 files, missing `path` part, wrong content type
- [ ] Client abort mid-upload cleans staging; repository unchanged
- [ ] Failure injected after move but before commit → rollback restores the exact previous state
- [ ] Dirty repository (stray file created outside the app) → `REPO_DIRTY`
- [ ] Large upload streams (memory stays bounded) and shows progress **(M)**
- [ ] Double-clicking the submit button creates only one commit **(M)**

### 15.3 Revert / History
- [ ] History newest-first; `limit`/`skip` validation; pagination past 50; total correct
- [ ] Revert to middle commit restores exact tree (tree hash equality) incl. deleting later-added files and folders
- [ ] History preserved; exactly one new commit; its parent is the previous HEAD; trailer `Reverted-To` set
- [ ] Revert to initial commit → empty repository
- [ ] Revert to HEAD / same-tree commit → `ALREADY_AT_VERSION`
- [ ] Revert of a revert commit works; reverting back "forward" to a commit that was undone works
- [ ] Malformed, unknown, and non-ancestor hashes rejected with the right codes
- [ ] Dirty tree → `REPO_DIRTY`, nothing changed
- [ ] Failure injected in `reset --hard` → old HEAD and tree restored
- [ ] Upload then revert then upload sequence leaves a consistent repository (`git fsck` clean)
- [ ] **(M)** Confirmation dialog text correct; `CURRENT`/`REVERT`/`INITIAL` badges; list refreshes after restore

### 15.4 Security and robustness
- [ ] Foreign `Host` → 403; foreign `Origin` → 403; missing `X-TMGit-Request` on POST → 403; no CORS headers in any response
- [ ] A cross-origin HTML form multipart POST to the upload endpoint is blocked
- [ ] No shell invoked (code audit: no `exec`, no `shell: true`); names/messages containing `;`, `$()`, backticks, quotes are inert
- [ ] Response headers: CSP, `nosniff`, `Referrer-Policy`, `no-store` on `/api`
- [ ] XSS strings in repository name (blocked by validation), commit message, and file path render as plain text **(M)**
- [ ] Hooks inside a repository (planted `pre-commit`, `post-commit`) do not run
- [ ] Parallel uploads/reverts on one repository serialize; no corrupted index; different repositories proceed independently
- [ ] Stale `data/tmp` content removed at startup; server starts with a clear error when Git is missing/old
- [ ] Route table and `git.js` contain none of the commands in §9.6

### 15.5 UI / UX **(M)**
- [ ] Dark theme, square corners, orange accent, Space Grotesk / JetBrains Mono used, matching §3.3
- [ ] No external network requests (DevTools Network tab); works offline
- [ ] Layouts at 375 / 768 / 1280 px: no horizontal scroll, sticky submit row on mobile, dialog becomes bottom sheet ≤ 640px
- [ ] Keyboard-only: skip link, tab order, dialog focus trap/escape, tabs, file buttons
- [ ] Screen reader: toast announced, tab roles, labelled inputs
- [ ] Loading skeletons, empty states, error + Retry states all reachable
- [ ] Reduced-motion setting disables transitions
- [ ] Browsers: current Chrome, Firefox, Safari (folder picker and folder drag-and-drop behaviour verified in each)

### 15.6 Platform
- [ ] macOS or Linux **and** Windows: create, upload (including a 255-char path), revert
- [ ] Case-insensitive file system: `Demo`/`demo` rejected; upload of `A.txt` over `a.txt` handled without corruption

---

## 16. Completion Criteria

The project is complete when **all** of the following are true:

1. **Create Repository:** a repository can be created from the browser, is a genuine Git repository (`.git` present, `main`, initial commit), and all repositories are listed.
2. **Upload:** files and folders upload with structure preserved; each upload is exactly one commit; the commit message is optional with a sensible default; failed uploads never leave partial state.
3. **Revert:** commit history is displayed; selecting a previous version restores the working tree to that exact snapshot; the result is a **new** commit; no existing commit is removed or altered.
4. **UI:** the interface visibly derives from the reference design system (§3) — tokens, shell, rows, tabs, dialog, toast, states — adapted for Git, in English, dark-only, responsive and keyboard-accessible.
5. **Technology:** Node.js backend, plain HTML/CSS/JavaScript front end with no build step, Git CLI for every Git operation, local filesystem for storage, no database; only `express` and `busboy` as runtime dependencies.
6. **Restrictions:** none of the excluded features (§2.2) exist in the UI, API, or code.
7. **Security:** every item in §12 is implemented and covered by a test or a checklist entry.
8. **Quality:** all automated tests pass, every box in §15 is checked, and a fresh machine can run the app following `README.md` alone.
9. **Size:** the code base stays small and readable — server code split into the nine modules in §5, no module trying to do more than one job.

---

## Appendix A — Decision Log

| Decision | Choice | Reason |
|---|---|---|
| HTTP framework | Express 5 + busboy | Smallest dependable pair; v5 handles async errors natively; busboy streams large uploads. |
| Initial commit | Created automatically (`--allow-empty`) | Removes unborn-branch special cases; enables reverting to "empty". |
| Revert mechanism | `commit-tree` + `reset --hard <new commit>` | One commit, exact snapshot, history-preserving, simple rollback anchor (§11.3). |
| Identical re-upload | No commit (`committed:false`) | Avoids meaningless empty commits. |
| Clean-tree precondition | Required for upload and revert | Makes rollback exact and protects external edits. |
| Upload wire format | `path` + `file` part pairs | Independent of browser/parser handling of `/` in `filename`. |
| Upload progress | XHR for that one call | `fetch` has no upload progress. |
| Fonts | Self-hosted woff2 | Offline-first local app; strict CSP; no external requests. |
| Revert wording in UI | "Restore this version" (API/spec: revert) | Clearer to non-Git users; behaviour documented in the dialog text. |
| Tab state | In the hash (`#repo/<name>/history`) | Linkable tabs and working Back button without a server router. |
| Default branch | `main`, never exposed | A name is required; branch management is a non-goal. |
| Delete repository | Not provided | Not requested; users can remove folders manually. |

## Appendix B — Reference Inspection Summary

- Repository accessed and cloned successfully; source files read as listed in §3.1.
- Not performed: running the reference UI in a browser, screenshots, interaction testing. All visual and behavioural statements about it are based on its source code.
- The reference is a Minecraft mod UI; only its design system and front-end patterns are reused, not its domain features or branding.
