# Plan: remove Node completely (Node → C) — after the current build

Status: **planned only** (nothing below is implemented yet).
Scope: every Node.js use left in the repository — app bundles, app sources, build
tooling, tests, installer runtime. Web-UI JavaScript inside `web/`/`public/` is
**kept** (decision A) and is rendered by `libtd-web` (not Node, not Chromium).

## 1. What still uses Node (inventory, 2026-12-16)

### 1.1 App bundles (`TMOS-data/output/apps/<APP>/<app>-<ver>/`)

| App | Node files in bundle (incl. `src/`, `server/`, `vendor/`) | launcher | notes |
|---|---:|---|---|
| TMC | 6 | `run-tmc.sh` | `src/` server copy, `app-process.cjs` |
| TMF | 23 | `run-tmf.sh` | `src/{core,server,files,disk-actions}` |
| TMG | 71 | `run-tmg.sh` | `server/server.js`, TSL tooling |
| TML | 49 | `run-tml.sh` | `src/{core,server,download,instance}` |
| TMS | 29 | (systemd unit) | `TTS/` + `tools/` |
| TMT | 16 | `run-tmt.sh` | `src/{core,server,terminal}` |
| TMV | 2 | `run-tmv.sh` | `server.js` |

Every bundle also ships `managed_app_lifecycle.sh` + `app-process.cjs`
(singleton/activation/stop helpers) and `app_server_systemd.sh`.

Health checking in the launchers is Node too:
`node -e 'fetch(...)'` and `node server/server.js` (see `run-tmg.sh:43,53`).

### 1.1a Why Node came back into the bundles

`build.sh` step 1/21 runs `App/<APP>/update.sh`. For TMG that script does:

```
rm -rf "$OUT/server" …; cp -a "$ROOT/server" "$OUT/server"   # Node server
node "$ROOT/../TMB/scripts/prepare_app_bundle.cjs" "$OUT" tmg "$VER"
```

So every build (and every manual update run) re-copies the Node server and
re-packs the bundle, undoing `td-app-strip-node.sh`. The strip pass is not part
of the update path — that is why `tmg-1.0.0/server/*.js` is still present.

### 1.2 App sources (`App/<APP>/`)

| App | .js/.cjs outside web/public |
|---|---:|
| TMC 6 · TMF 38 · TMG 79 · TML 91 · TMS 71 · TMT 24 · TMV 7 | **316 total** |

### 1.3 Build tooling (`build/*.cjs`, 15 files, invoked by 19 shell scripts)

```
audit-chromium-shells.cjs      chromium bundle size audit
audit-network-access.cjs       network template placeholder audit
check-pe-signatures.cjs        Authenticode verification for UEFI files
generate-branding.cjs          GRUB/boot branding assets
generate-installer-splash.cjs  installer + BGRT theme rendering
merge-rpm-tree.cjs             RPM tree merge for the live root
prune-branding.cjs             prune unused artwork
resolve-fedora-comps.cjs       Fedora comps parsing (groups)
sha256-progress.cjs            hashing with CLI progress
stage-server-apps.cjs          server-profile app staging
usb-image.cjs                  USB image assembly/progress
usb-transfer.cjs               image write to USB
write-docbook-catalog.cjs      DocBook catalog generation
write-offline-rpm-manifest.cjs offline RPM manifest
write-usb.cjs                  USB writer CLI
```

The QEMU guest installs Node **only** for these scripts
(`4/21 phase node-install`); app binaries do not need it.

### 1.4 Tests (`tests/*.cjs`)

51 files run under `node --test` (part of preflight). Some already replaced by C
tests in `App/TD/modules/*/tests`.

### 1.5 Installer/runtime references

`runtime/config/initrd-overlay/usr/libexec/tt-install-target`,
`runtime/config/first-boot-test/usr/libexec/tmos-*` still contain `node `
calls (partly legacy installer paths).

### 1.6 Engine app window (new)

`App/TD/modules/td-web-view` opens a real xdg-toplevel for a page rendered by
`libtd-web` (fill_rect + 5x7 bitmap text). It replaces the need to launch TMA
just to see an app page while the migration lands. Verified on the host with the
TML bundle: `--run --title "TML — Launcher" <bundle>/web/index.html` stays
connected to Wayland (socket fd, no errors) and paints the engine layout.

## 2. Target state

- **No `node` binary in the image** and no `.js/.cjs` in app bundles outside
  `web/`/`public/`.
- App servers, launchers, lifecycle helpers, health probes: C
  (`td-<app>`, `td-app-lifecycle`, `td-http-probe`).
- Build tooling: C binaries under `build/` (same CLI contracts).
- Tests: C/`bash` harnesses (node:test retired).
- Guest build VM no longer installs Node (`node-install` phase deleted).

## 3. Phase plan (execute after the current build finishes)

### P1 — Runtime launchers and bundle cleanup (per app)
1. `td-<app>` learns the launcher contract: `--serve <port>` (exists), plus
   `--ensure`, `--health`, `--stop`, `--activate` (same semantics as
   `managed_app_lifecycle.sh` + `app-process.cjs`).
2. Rewrite `run-<app>.sh` → thin wrapper calling `td-<app> --ensure` then
   starting the UI through `app-run` (no `node`, no `node -e fetch`).
3. Delete `src/`, `server/`, `vendor/`, `*.cjs`, `app-process.cjs` from bundles;
   keep `web/`/`public/`, desktop files, C binary.
   **Also** change every `App/<APP>/update.sh` so it no longer copies
   `server/` and no longer calls `prepare_app_bundle.cjs` (node); it must call
   the C packer/stager instead, or the next build re-adds Node.
4. Parity gate per app: API responses diffed against the old Node server
   (recorded fixtures), UI rendered through `libtd-web` (articles/text), QEMU
   `static-*` + `engine-*` checks still green.

Order: TMC → TMF → TMT → TML → TMS → TMG → TMV (smallest first, TMC already
covered by `engine-tmc-cards`).

### P2 — `td-app-lifecycle` (shared C helper)
Replace `managed_app_lifecycle.sh` + `app-process.cjs` with one C tool:
- singleton lock per app id, activation socket (same paths),
- process identity (`/proc` start time + exe) and stop plan,
- used by every launcher and by `td-tmt` (session/pty model).

### P3 — Build tooling → C (15 binaries)
Grouped by difficulty:
- easy: `sha256-progress` (libcrypto/openssl), `write-docbook-catalog`,
  `write-offline-rpm-manifest`, `check-pe-signatures` (parse PE),
  `audit-chromium-shells` (walk + size), `audit-network-access` (regex scan).
- medium: `generate-branding`, `prune-branding`, `resolve-fedora-comps`
  (XML parse — reuse `libtd-web` DOM), `merge-rpm-tree`, `stage-server-apps`.
- hard: `usb-image`, `usb-transfer`, `write-usb` (FAT/partition writing +
  progress; port from the existing `usb-image.cjs` logic).
Each keeps the same argv/env contract; replace the `node "$ROOT/build/x.cjs"`
call sites one by one and run `preflight` between ports.

### P4 — Tests
- Port the assertions that protect build/runtime to C (`tests/*.c` under a small
  harness) or `bash` fixtures; retire `node --test`.
- Keep the TD module tests (`module-test.sh`) as the primary gate.

### P5 — Installer/runtime scripts
Port the remaining `node ` uses in `tt-install-target` and first-boot helpers to
C helpers or plain shell (they mostly shell out to `node -e` for JSON/HTTP).

### P6 — Remove Node from the build host/guest
- Drop `node-install` phase and any `node` package from profiles/packages.
- CI gate: `command -v node` must fail inside the built image; `grep -r node
  output/apps` must find nothing outside `web/`.

## 4. Verification per phase

1. `bash build/preflight-tests.sh` → rc=0 (no new skips; skips shrink as P4 lands).
2. `make` + `make test` in `App/TD` → all modules green.
3. QEMU chain: `qemu-m8-desktop.sh --full` (static-*, engine-*) + negative + acceptance.
4. `./build.sh` end-to-end → `exit=0` **without** `TMOS_SKIP_PREFLIGHT`.
5. Evidence files in `docs/td/evidence/` and status table here.

## 5. Risks / notes

- The current bundles were restored from `TMOS-data/backup/app-bundles-*`; the
  Node trees returned with them. Deleting is only safe after P1 parity gates.
- `TMB` stays on its packed Chromium bundle (out of scope; DRM/EME).
- TMA is replaced by `libtd-web` in P1/P2 of the engine plan; this document only
  covers removing Node.
- Porting 15 build scripts to C is the largest chunk (~2–3 phases); USB writing
  is the riskiest (partition table + FAT + progress UI).