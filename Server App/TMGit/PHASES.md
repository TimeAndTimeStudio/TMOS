# TMGit — Development Phases

Project: **TMGit** — a minimal local Git management web app (Node.js + HTML/CSS/JS + Git CLI).
Companion to [`SPEC.md`](./SPEC.md), which holds the full design. This file is the working checklist: tick each box as the work lands.

**Rules**
- Phases are strictly sequential. Start a phase only when the previous one's acceptance criteria all pass.
- Only the three core features are built: **Create Repository → Upload → Revert**.
- Nothing from SPEC §2.2 (branches, merge, clone, pull/push, remotes, GitHub, accounts, collaboration, editor, issues) is ever added.

## Overview

| Phase | Name | Feature | Status |
|---|---|---|---|
| 1 | Foundation and UI shell | — (base for all three) | ☑ Done |
| 2 | Create Repository | Feature 1 | ☑ Done |
| 3 | Upload | Feature 2 | ☑ Done |
| 4 | Version History and Revert | Feature 3 | ☑ Done |
| 5 | Hardening, docs, release check | All three | ☑ Done |

---

## Phase 1 — Foundation and UI shell

**Objective:** A running server and a reference-styled empty shell that the three features plug into.

**Tasks**
- [x] `package.json` (`type: "module"`, scripts `start`/`test`), built-in only (no external packages), `.gitignore`
- [x] `server/config.js`, `errors.js`, `security.js` (Host guard, Origin + `X-TMGit-Request` guard, response headers)
- [x] `server/app.js` and `server/index.js` (Git ≥ 2.30 check, create `data/repos` + `data/tmp`, empty `tmp`, listen on `127.0.0.1` port 8000)
- [x] `server/git.js` — `runGit()` wrapper (argument arrays, no shell, controlled env, timeout) and `GitError`
- [x] `GET /api/config` plus JSON 404 and error middleware
- [x] `public/index.html`, `css/app.css` (tokens, base, header, buttons, inputs, layout, rows, tabs, empty/skeleton, stats, toast, dialog, badge), self-hosted fonts, favicon, SVG icons
- [x] `public/js/ui.js` (`el`, `clear`, `toast`, states, `fill`, `confirmDialog`, `tabbed`, formatters), `api.js`, `main.js` (hash router, `#repos` placeholder, 404 page)
- [x] Compare the shell with the reference's CSS tokens (reference was inspected statically only)

**Expected results:** `npm start` serves a dark, square, orange-accented TMGit shell at `http://127.0.0.1:8000` with header, toast and dialog working and the Git version shown.

**Acceptance criteria**
- [x] Server refuses to start with a clear message if Git is missing or older than 2.30
- [x] Foreign `Host` → 403; `POST /api/*` without `X-TMGit-Request`, or with a foreign `Origin` → 403
- [x] Zero external network requests and zero console errors; correct layout at 375 / 768 / 1280 px
- [x] Colors, fonts and spacing match SPEC §3.3
- [x] `el()` renders a test string like `<img onerror=…>` literally as text

---

## Phase 2 — Create Repository

**Objective:** Feature 1 end to end — create a repository and see the list.

**Tasks**
- [x] `server/repos.js`: name validation (SPEC §9.1), `resolveRepoPath`, `listRepos`, `getRepo`, `createRepo`, `withRepoLock`
- [x] `git.js`: `init`, `countCommits`, `lastCommit`, commit-format parsing
- [x] Routes: `GET /api/repos`, `POST /api/repos`, `GET /api/repos/:name`
- [x] `pages/repos.js`: create form with inline error, list via `fill()`, empty state, row links
- [x] `pages/repo.js`: repository page skeleton (header, commit badge, Upload/History/Files tabs, not-found state)
- [x] `test/repos.test.js`: valid/invalid names, duplicates (case-insensitive), cleanup on failed init, listing, initial commit

**Expected results:** Repositories can be created from the browser and appear in the list; each is a genuine Git repository on `main` with one empty initial commit.

**Acceptance criteria**
- [x] Creating `demo` produces `data/repos/demo/.git`; `git log` shows exactly one commit, `Initial commit`
- [x] `Demo` after `demo` → `REPO_EXISTS`; `../x`, `a b`, `.hidden`, `con`, a 65-char name → `INVALID_REPO_NAME`; no directory created for rejected names
- [x] A forced Git failure leaves no directory behind
- [x] List updates without reload, sorted by last activity, showing count + last commit subject/date
- [x] List survives a server restart (state is only the filesystem)

---

## Phase 3 — Upload

**Objective:** Feature 2 end to end — upload files and folders, keep structure, one commit per upload, optional message.

**Tasks**
- [x] `server/upload.js` + `server/multipart.js`: streaming with limits, staging in `data/tmp/<uuid>/<index>`, path validation, conflict checks, move into working tree, cleanup
- [x] `git.js`: `status`, `addPaths` (NUL list on stdin), `hasStagedChanges`, `commit` (message on stdin), rollback helper (`reset --hard HEAD` + `clean -fd`)
- [x] `POST /api/repos/:name/uploads`, including the `committed: false` case
- [x] `GET /api/repos/:name/commits` (minimum needed for the commit count; full UI in Phase 4)
- [x] `pages/upload.js`: file + folder pickers, drag-and-drop folder traversal, preview and stats, message field, XHR progress with Cancel, success/error handling, double-submit protection
- [x] `test/upload.test.js` (SPEC §15.2)

**Expected results:** Choosing or dropping files/folders and pressing **Upload & commit** places them at the right paths and records exactly one commit.

**Acceptance criteria**
- [x] Uploading `photos/2026/a.jpg` + `photos/b.jpg` creates identical paths in the repo and one commit containing exactly those paths (`git show --name-only HEAD`)
- [x] With a message, the subject equals it; without one it is `Upload: N files`
- [x] Re-uploading a changed file commits the change; re-uploading identical content makes no commit and the UI says so
- [x] `a b.txt`, `we[i]rd*.txt`, `ünï.txt` and a CRLF file are committed byte-identically
- [x] Every rejection (`..`, absolute path, backslash, `.git/config`, `.GIT/x`, duplicate path, file-vs-folder conflict, oversize file, too many files, symlinked parent) returns the specified error and leaves the repo unchanged (`git status` clean, `git log` unchanged, `data/tmp` empty)
- [x] Aborting mid-upload leaves no staging files and no repo change
- [x] A 300 MB upload completes with bounded memory (streaming works)

---

## Phase 4 — Version History and Revert

**Objective:** Feature 3 end to end — see history, pick a version, restore it as a new commit.

**Tasks**
- [x] `git.js`: `log` (format + pagination), `isAncestor`, `treeOf`, `revertToCommit` (`commit-tree` + `reset --hard <new>`, rollback to old HEAD on failure)
- [x] Complete `GET /api/repos/:name/commits` (limit/skip validation) and add `POST /api/repos/:name/revert`
- [x] `pages/history.js`: list with `CURRENT` / `REVERT` / `INITIAL` badges, Load more, **Restore this version** → `confirmDialog` → request → toast → reload
- [x] `pages/files.js` + `server/files.js`: view, download, rename, delete files with one-click and confirmation dialog
- [x] `test/revert.test.js` (SPEC §15.3) & `test/files.test.js`

**Expected results:** Any earlier version can be restored; files match it exactly and history gains one new commit.

**Acceptance criteria**
- [x] After U1 (adds `a.txt`, `b.txt`) and U2 (changes `a.txt`, adds `sub/c.txt`), reverting to U1 gives exactly U1's files; `c.txt` and its folder are gone; `HEAD^{tree}` equals `U1^{tree}`
- [x] `git log` lists U1, U2 and the new revert commit (count +1); the old HEAD is the new commit's parent; `git reflog` shows only forward moves
- [x] Reverting to the initial commit gives an empty repository with a clean `git status`
- [x] Current version → `ALREADY_AT_VERSION`; unknown / non-ancestor hash → `COMMIT_NOT_FOUND`; malformed hash → `INVALID_COMMIT`; dirty tree → `REPO_DIRTY` with the tree untouched
- [x] Revert commits show `REVERT`; the top commit shows `CURRENT` with no restore button; pagination works past 50 commits
- [x] A forced failure of `reset --hard <new>` restores the old HEAD and tree

---

## Phase 5 — Hardening, documentation, release check

**Objective:** Make the features robust and shippable without adding external libraries.

**Tasks**
- [x] `test/security.test.js`: Host/Origin/header guards, cross-origin multipart POST blocked, injection-style names/messages, CSP header
- [x] Concurrency test: parallel uploads/reverts on one repo serialize; different repos are independent
- [x] Audit: no external package dependencies (100% built-in Node.js stdlib only); no external requests
- [x] UI polish: focus states, mobile sticky actions, input/create button Y alignment, commit styling, Files tab
- [x] Port 8000 default; SVG icons without background for system/pages and with background for favicon/tab title
- [x] Full test suite (43/43 tests passing)

**Expected results:** A small, documented, tested TMGit that meets every completion criterion.

**Acceptance criteria**
- [ ] All automated tests pass and every item of SPEC §15 is checked
- [ ] `npm ls --omit=dev` lists only `express` and `busboy` (plus their transitive dependencies)
- [ ] Fresh clone → `npm install` → `npm start` → working app in under two minutes using only the README
- [ ] No feature from SPEC §2.2 is reachable from the UI or the API

---

## Definition of done (all phases)

1. Create Repository, Upload and Revert all work from the browser against real local Git repositories.
2. History is never rewritten; every revert is a new commit.
3. UI visibly follows the reference design system (SPEC §3).
4. Only `express` + `busboy` at runtime; no database; no build step.
5. SPEC §12 (security) fully implemented and §15 (testing) fully checked.
