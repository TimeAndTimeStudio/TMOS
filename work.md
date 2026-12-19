# TMS DRM/KMS migration — work status

Last reviewed: 2026-11-12

Topic summaries are indexed in [docs/README.md](docs/README.md). Fedora 45 image assembly and verification completed on 2026-11-12, including the incrementally rebuilt TMB shell. Read [docs/project-status-2026-11-12.md](docs/project-status-2026-11-12.md) for the current scope and [docs/development-handoff.md](docs/development-handoff.md) to continue on another machine. Earlier Mock, target-buildroot, and host-only target proposals below are historical and superseded. The offline-image plan remains a design/status document; use its current implementation notes alongside the later QEMU build records.

Portable handoff and continuation instructions (Thai): [HANDOFF.md](HANDOFF.md). Read this before moving to another machine; temporary `/tmp` tools and logs are not portable deliverables.

## TD Desktop phase M3 — slice 34 (interactive WM) — 2026-12-15

The serve loop now owns an interactive WM and applies it to the real scene.

- `libtd-widget/src/td-wm-input.c`: policy for the compositor's flat window
  list (not the td_scene tree): top-most hit testing, click-to-focus/raise,
  title-bar drag move, Alt or bottom-right edge drag resize, work-area clamping
  (keeps 32 px of title bar reachable), configurable min size, reset/update.
- `libtd-wayland`: `td_wl_server_window_move`, `td_wl_server_window_raise`
  (raise + focus), `td_wl_server_window_request_size` (real
  xdg_toplevel.configure + xdg_surface.configure), plus configure counters for
  fixtures.
- `td-compositor --serve`: WM state with a work area that follows the panel's
  exclusive zone (logged on change); the `--inject-input` rounds now perform a
  move drag and an Alt-resize drag through the same policy the real input path
  will use, logging `wm: press/move/resize/release`.
- Fixtures: new `libtd-widget/test-wm-input`; `libtd-wayland/test-wayland-windows`
  extended with move/raise/focus/request_size assertions (configure count, last
  size/serial, client that ignores the size keeps 64x64).

Evidence — fixture (repeatable): `libtd-widget` 39 PASS, `libtd-wayland`
39 PASS, `make verify` exit 0: 27 modules, **233 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-wm2.log`):
`wm: work area 1280x776 at 0,24`, `wm: move window 1 -> 90,74`,
`wm: resize window 1 -> 1140x726 (configure serial=19)`,
`chromium gate: PASS (... interactive WM move/resize/focus)`,
`latency gate: PASS`, `integration gate: PASS (fds stable)`,
`hotplug gate: PASS`.

Caveat: window width/height changes only when the client commits the configured
size; serve mode has no evdev input path yet (the gate drives the same policy via
scripted input), and no AMD/Intel hardware test.

## TD Desktop phase M3 — slice 33 (DRM hotplug detection) — 2026-12-15

Connectors are now polled and heads add/remove through the multi-output API.

- `libtd-render`: `td_drm_output_snapshot` + `td_drm_snapshot()` (connected
  connectors with a mode; unbound connectors take the first free CRTC),
  `td_drm_diff()` (removals/changes in previous order, then additions; a small
  `cap` still reports the total) and `td_drm_poll()`.  Fixed
  `td_drm_enumerate()`: the second GETRESOURCES must clear `count_fbs`/
  `fb_id_ptr`, otherwise the kernel fails as soon as the process owns a
  framebuffer (the exact case of polling the scanout fd).
- `libtd-wayland`: `td_wl_server_sync_outputs()` reconciles extra heads from a
  snapshot, entry 0 being the installed primary; it is idempotent on
  name+size+refresh+x so a 1 Hz poll does not churn globals.
- `td-compositor --serve --scanout`: polls the scanout target's DRM fd every
  second, logs `hotplug: initial ...` and `hotplug: added|removed|changed`,
  and calls the sync API.  QEMU gate now fails if the initial poll is missing.
- Fixtures: `libtd-render/test-drm` covers snapshot/diff incl. CRTC fallback and
  truncation; new `libtd-wayland/test-wayland-output-sync` covers add/replace/
  remove through the real API plus idempotence and bad args.

Evidence — fixture (repeatable): `libtd-render` 8 PASS, `libtd-wayland` 39 PASS,
`make verify` exit 0: 27 modules, **232 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-hotplug5.log`):
`hotplug: initial 1 output(s), 1 advertised`, `hotplug gate: PASS`,
`chromium gate: PASS (...)`, `latency gate: PASS`,
`integration gate: PASS (fds stable)`.

Caveat: QEMU has one output, so only the initial poll is exercised there; real
add/remove/mode-change is proven by fixture.  No uevent listener (1 Hz polling)
and no hardware test yet.

## Decision — app UI is the web UI in TMA again (2026-12-15, final)

Reversal per user direction: **stop using `libtd-widget` for app UIs and go
back to TMA**, the Chromium shell the apps used before.  The app UI is the
existing web UI (`App/<APP>/web`) opened in a TMA window via
`App/<APP>/tmb.conf` (`http://127.0.0.1:<port>/`).  There is no TUI/ANSI, no
`td-<app> --ui`, and no libtd-widget app window.  `libtd-widget` returns to
being the shell/compositor library only (M3/M4).

Removed in this slice:
- `libtd-widget/src/td-app-window.c`, `td-app-screens.c`, `td-widget-app.h`,
  `tests/test-app-screens.c`, `tests/test-app-window.c`
- `td-<app> --ui` branches and the `libtd-widget` dependency in the seven app
  modules (back to `deps = libtd-core`)
- the copied `libtd-widget/protocols/xdg-shell.xml` and `wayland-client`
  pkgconfig entry (the widget library does not open app windows)
- the black/white TUI palette direction (web UI keeps its CSS colours)

What stays:
- native C backends (`td-<app>`) serving the same `/api` routes; the UI work
  left is backend parity, not a UI port
- TMA.  It is not dead code: `App/TMB/scripts/tma_ui.sh` is sourced by the
  build tooling (initramfs/RPM/verify/QEMU/CLI) and `App/TMB/tma/` is the
  Chromium preview/overlay source used by TMS tests and TMB builds — removing
  it would break the build.
- plan docs now say: UI = web UI in TMA, backend = native C, ports unchanged.

Evidence: `make validate` OK (27 modules); `libtd-widget` tests OK (40, the two
app-window fixtures removed); `td-tml --ui` is gone, `td-tml --serve`/CLI still
work; `grep` finds no `td-app-window`, `td-widget-app`, or `--ui` in app
sources.

## Decision — per-app windows must be native C (no browser) — 2026-12-15

Rejected and removed the browser-based per-app window (TMB --app): it was only a
stopgap and the C launcher module is deleted.  Requirement: each TMOS app opens
its own native window, implemented in C, with the UI design of the old app.

Constraint: check-deps forbids GTK/WebKit/Qt/X11/XCB and libinput, so "same UI"
cannot be an embedded web engine.  Each app's screens must be rebuilt on
libtd-widget (scene/texture/bitmap text) inside an xdg-shell toplevel.

Port order:
1. `td-app-window`: C xdg-shell host: native frame (title bar + close), one
   content surface per app, runs under td-compositor.
2. Port TML first (launcher list/instance detail), then TMC (app grid),
   TMF (file list), TMT (terminal grid), then TMS/TMG/TMV.
3. Keep the C servers for data; delete each app's Node backend and web UI once
   its native screens cover the same actions.

## TD Desktop phase M9 — slice 1 (QEMU acceptance summary) — 2026-12-15

M9 started with an evidence summarizer that cannot turn QEMU into a hardware
claim.

- `tools/m9-acceptance.sh` reads a qemu-m1-guest.sh log and requires
  `[m1] <id> gate: PASS` for hotplug, egl, chromium, latency, lock, session,
  portal, greeter, tray, audio and integration.  It prints a summary, exits
  non-zero when a gate is missing, and can write JSON with per-gate booleans
  plus `hardware_pass: false`.
- `make acceptance QEMU_LOG=<log>` is the entry point.
- Result on /tmp/qemu-m7-tray-audio.log: `acceptance: gates=11/11`,
  `acceptance: qemu = 1`, JSON shows all eleven gates true and hardware false.
- Hardware items (AMD RX 6600, Intel N100, DRM content, soak, visual parity)
  remain NOT RUN and are listed that way.

Caveat: this only summarizes QEMU evidence; the actual M9 hardware acceptance
is still pending.

## TD Desktop phase M8 — slice 5 (Kanit vendored font) — 2026-12-15

Kanit is TMOS's UI font and Fedora does not package it; the image now installs
the vendored TTFs instead of pinning a non-existent font package.

- The repo already vendors Kanit (Regular/Medium/SemiBold/Bold + OFL) with
  fontconfig rules and tmos-configure-kanit-fonts; desktop.sh now copies that
  overlay from the media (repo/desktop, falling back to repo/gnome) and runs the
  helper, failing the install if the overlay is missing.
- desktop-profile keeps fontconfig + default-fonts-core-sans + JetBrains Mono
  and no Kanit font package.
- build-usb stages runtime/config/gnome as both repo/gnome and repo/desktop.
- The preflight test now asserts: no Kanit package in the profile, desktop.sh
  installs the vendored TTFs and runs the helper, and build-usb stages
  repo/desktop.

Evidence: `bash tests/test-install-desktop-profile.sh` -> ok;
`dnf repoquery` checked every profile package (only kanit-fonts was missing;
replaced by the vendored font path + fontconfig).

## TD Desktop phase M8 — slice 4 (profile packaging + build blocker) — 2026-12-15

Prepared the TD desktop profile for the real image and proved everything that
can be checked without root.

- desktop-profile.txt is now part of the offline package payload
  (build/resolve-packages.sh) and the host preflight manifest check
  (build/check-host.sh).
- New tests/test-install-desktop-profile.sh (wired into preflight) verifies:
  desktop.sh/verifier syntax, the profile carries no GNOME/nodejs, the old
  GNOME profile is rejected by the checker, the checker selftest, desktop.sh
  enables td-compositor + runs tmos-verify-desktop + removes the GNOME/nodejs
  packages, and the resolver/host checks know the profile.

Evidence: `bash tests/test-install-desktop-profile.sh` -> ok; `bash -n` on
preflight-tests.sh, resolve-packages.sh, check-host.sh -> ok.

BLOCKED: building the real Fedora image needs root and this account cannot get
it non-interactively:
  sudo -n true            -> sudo: a password is required
  mock -r fedora-45...    -> prompts for the sudo password
  dnf --installroot=...   -> Transaction failed: Rpm transaction failed
The remaining step needs the user (or a privileged runner) to execute the
build; the profile/verifier pieces are ready and gated by the tests above.

## TD Desktop phase M8 — slice 3 (GNOME/nodejs removal) — 2026-12-15

The TD desktop profile replaces the GNOME installer, and the image proves it.

- config/packages/desktop-profile.txt: TD-only roots (systemd, Wayland client/
  server, Vulkan ICDs, ALSA, Bluetooth/Wi-Fi firmware, disk tools, fonts, PAM).
  No gdm/gnome-shell/mutter/gnome-session/gsd/control-center/
  xdg-desktop-portal-gnome/nodejs/pipewire, and no libinput/libevdev (the
  compositor reads evdev directly).
- runtime/config/install/desktop.sh replaces gnome.sh: installs the profile,
  removes the GNOME stack + nodejs, disables gdm, enables td-compositor, sets
  multi-user.target, then runs tmos-verify-desktop and fails on leftovers.
- runtime/config/first-boot-test/usr/libexec/tmos-verify-desktop checks rpm
  packages, stray binaries/units, the display-manager symlink and that
  td-compositor is enabled.
- App/TD/tools/check-desktop-clean.sh checks a tree or package list, with a
  selftest (catches gdm/nodejs, ignores comments).  It runs in check-deps
  (make verify), at compose time on the built tree, and inside the booted image
  as no-desktop-leftovers.

Evidence — `make verify`: exit 0, 240 tests, `check-compose: OK (27 pins)`,
`check-desktop: selftest OK`, `check-deps: OK (33 artifacts)`.
Compose: `m8-rootfs: no GNOME/nodejs in the tree (desktop profile enforced)`.
`make m8-boot`: `[m8] PASS no-desktop-leftovers`, `[m8] RESULT PASS` (48
checks), negative control fails as designed, `m8-boot-test: PASS`.

Caveat: the main Fedora image was not rebuilt with dnf here (desktop.sh is
syntax-checked by preflight); the TD verification image enforces the removal.

## TD Desktop phase M8 — slice 2 (image compose + boot gate) — 2026-12-15

The M8 image is composed from the pinned payload and the full boot gate passes.

- `tools/m8-rootfs.sh` now validates every payload app against versions.json
  before composing the tree: the pin must exist and the binary's `--version`
  must match (`m8-rootfs: payload matches versions.json (11 apps)`).
- Fixed the boot check: it located the compositor socket with `ls`, which is
  not staged in the image, so svc-compositor-socket failed on every boot.  It
  now uses a glob + `[[ -S ]]`, and /usr/bin/ls is staged too.  (A diagnostic
  attempt to log via StandardOutput=append:/run/... made systemd fail before
  RuntimeDirectory existed; reverted.)
- `make m8-boot` result: the image boots with systemd as PID 1, **47 checks
  PASS** and `[m8] RESULT PASS`, including svc-compositor-socket, every service
  health/limits route, the restart check and payload versions; the negative
  control image reports RESULT FAIL as designed (`m8-boot-test: PASS`).

Evidence — `/tmp/m8-boot5.log`: `m8-rootfs: payload matches versions.json
(11 apps)`, `[m8] PASS svc-compositor-socket`, `[m8] RESULT PASS`,
`m8-boot-test: negative control failed as designed`, `m8-boot-test: PASS`.
Host verify unchanged: `make verify` exit 0 (240 tests),
`check-deps: OK (33 artifacts)`, `check-compose: OK (27 pins)`.

Caveat: the main image still ships GNOME/nodejs; removing them is the remaining
M8 work before M9 acceptance.



## TD Desktop phase M8 — slice 1 (compose pin verifier) — 2026-12-15

Started M8 with the compose-from-versions check that `make verify` now enforces.

- `tools/check-deps.sh` also reads `versions.json`: every pinned module must
  have a module.conf whose `version` matches, and its built artifact
  (`build/<name>` or `build/lib*.so.1`) must exist; failures print
  `check-compose: FAILED` and fail the run.
- Result: `check-compose: OK (27 pinned modules match module.conf + build)`,
  `check-deps: OK (33 artifacts, allow-ABI only)`, `make verify` exit 0 with
  240 tests.
- No full image rebuild in this step (needs the longer build/approval); the
  earlier `make m8-boot` evidence (systemd PID 1 + 9 services) remains the M8
  boot gate.



## TD Desktop phase M7 — slice 89 (QEMU tray/audio gates) — 2026-12-15

The M7 tray and audio paths now have QEMU evidence in this sequence.

- New `libtd-audio/probe/td-audio-probe.c` (`--dump`): PCM scan of /dev/snd,
  mixer load from the first control card (device/route/controls/values),
  set-volume/mute on the first control, and a generated 440 Hz tone with an
  energy check.  In the guest there is no sound device, so the scan/mixer
  report NOTFOUND while the tone path still runs — an honest model-only gate.
- QEMU gate additions: `td-trayd --dump --item … --player …` must show the
  item, `menu[0] | Close app` and the MPRIS player; `td-audio-probe --dump`
  must show the pcm-scan/mixer lines and a non-empty tone.
- Host note (not acceptance hardware): the probe on this machine reads
  ALC897 `Master Playback Volume` 56 and applies volume/mute to the model.

Evidence — fixture: `make verify` exit 0 (240 tests),
`check-deps: OK (33 artifacts)` (one more probe binary).
Evidence — QEMU (`/tmp/qemu-m7-tray-audio.log`): `tray gate: PASS`,
`audio gate: PASS`, 11 gates total.

## TD Desktop phase M7 — slice 88 (deferred portal requests) — 2026-12-15

OpenURI/Screenshot/OpenFile can now wait for a decision, and Request.Close
cancels the matching request.

- `libtd-dbus/td-portal`: `td_portal_queue` (FIFO of 16) with push (duplicate or
  empty = INVALID, full = BUSY), pop, remove-by-path, find and count, plus
  `td_portal_build_cancelled()` for the `ua{sv}` body with an empty results dict.
- `td-portal --serve --defer-requests`: app-facing calls reply with the request
  handle and stay queued (no immediate Response); backend calls answer as before
  and then pop the oldest request and emit its Response; Request.Close on a
  queued request removes it, emits Response code 2 (cancelled) and returns from
  Close; an already-finished path still yields NotFound.
- Fixtures: new td-portal/test-portal-requests (queue model + real deferred serve
  over a mock bus: queued screenshot, Close -> Response 2, backend resolves the
  next OpenURI).  `--dump` also prints the queue round-trip line.

Evidence — fixture (repeatable): td-portal 6 PASS; `make verify` exit 0:
27 modules, **240 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m7-queue.log`):
`surface: queue push=1 close-cancelled=1 count=0`,
`portal gate: PASS (version properties + request queue/close)`, 9/9 gates.

Caveat: deferred mode is opt-in (no user-facing decision UI yet) and the backend
resolves the oldest queued request FIFO.

## TD Desktop phase M7 — slice 87 (portal D-Bus surface) — 2026-12-15

Started M7 with the portal surface apps actually probe at start-up.

- `libtd-dbus/td-portal`: `td_portal_interface_version()` (all implemented
  interfaces = 1), `td_portal_parse_property_get()` (ss),
  `td_portal_build_version_variant()` (`v` = u), `td_portal_build_version_dict()`
  (`a{sv}` with "version") and `td_portal_path_is_request()`.
- `td-portal --serve`: handles org.freedesktop.DBus.Properties.Get/GetAll on
  portal interfaces (version -> v / a{sv}; unknown property ->
  InvalidArgs) and org.freedesktop.portal.Request.Close on a request path ->
  org.freedesktop.portal.Error.NotFound instead of hanging.  Logs
  `Properties.Get <iface>.version -> N` and `Request.Close path=... -> not found`.
- `td-portal --dump` prints `surface: Properties.Get ... -> version=N` plus the
  Screenshot version/request-path line, which the QEMU gate checks.
- Fixtures: new td-portal/test-portal-surface (codecs incl. decoding the dict
  back and small-buffer errors); test-portal-serve extended with real
  Properties.Get/GetAll and Request.Close over the mock bus.

Evidence — fixture (repeatable): td-portal 5 PASS; `make verify` exit 0:
27 modules, **239 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m7-portal.log`):
`surface: Properties.Get org.freedesktop.portal.Settings.version -> version=1`,
`surface: org.freedesktop.portal.Screenshot version=1, request-path=1`,
`portal gate: PASS`; all nine gates PASS.

Caveat: Request.Close reports NotFound because requests are answered
synchronously (no queue of user-facing prompts yet).

## TD Desktop phase M6 — slice 18 (PAM authentication) — 2026-12-15

Lock and greeter now authenticate through PAM when it exists, with an explicit
fallback policy instead of a hardcoded password compare.

- `libtd-widget/src/td-auth.c`: PAM through `dlopen("libpam.so.0")` (override
  with TD_AUTH_PAM_LIB), using pam_start/authenticate/acct_mgmt/end and a
  conversation that supplies the password.  Modes: auto (PAM first; fallback
  only when PAM is *unavailable*), pam-only, fallback (dev/CI).  Results: ok,
  fail, locked (ACCT_EXPIRED/MAXTRIES/PERM_DENIED), unavailable, error.
  A PAM failure is never retried against the fallback password.
- `td-shell --panel`: `lock.backend` (auto/pam/fallback) drives
  td_auth_check(lock.user); the overlay shows ACCOUNT LOCKED / AUTH UNAVAILABLE
  / WRONG PASSWORD N and logs `lock: auth backend=...` plus
  `lock: unlock ok user=... backend=...`.
- `td-greeter --ui`: TD_AUTH_BACKEND (default auto) authenticates the selected
  user; logs `greeter: auth backend=...` and `login ok user=... backend=...`.
- Fixtures: new libtd-widget/test-auth with a fake libpam (tests/aux) covering
  ok/bad/locked/maxtries/unavail, fallback-only-when-unavailable, no fallback on
  PAM failure, pam-only and fallback modes, NULL args.  Lock and greeter
  fixtures pin backend=fallback so the host PAM is not touched.

Evidence — fixture (repeatable): libtd-widget 40 PASS, td-shell 37 PASS,
td-greeter 3 PASS; `make verify` exit 0: 27 modules, **238 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-pam.log`): `lock: auth backend=fallback`,
`lock: unlock ok user=TDTEST backend=fallback attempts=0`,
`greeter: auth backend=fallback`,
`greeter: login ok user=TDTEST backend=fallback attempts=0`,
lock and greeter gates PASS, 8/8 gates green.

Caveat: the QEMU image has no libpam, so it exercises the documented fallback;
the PAM path is proven by the fake-lib fixture, and no /etc/pam.d/td-* service
files ship yet.

## TD Desktop phase M6 — slice 17 (greeter -> session handoff) — 2026-12-15

A successful login now starts the session.

- `td-greeter --ui ... [--session CMD]` (default `td-session --run`): on
  success it spawns the session detached (setsid, /bin/sh -c) with USER,
  LOGNAME, XDG_CURRENT_DESKTOP=TD, XDG_SESSION_TYPE=wayland,
  XDG_SESSION_DESKTOP=td and XDG_SESSION_CLASS=user exported, logs
  `greeter: session spawn user=... pid=... cmd=...`, then unmaps and exits 0.
  The greeter does not wait for the session.
- The first word of CMD is validated (path/PATH + X_OK); a missing command logs
  `greeter: session skipped (missing ...)` and the login still succeeds.
- Fixture: the UI test runs a fake session script that records
  `$USER $XDG_CURRENT_DESKTOP $XDG_SESSION_TYPE`; after selecting bob with Down,
  the marker must be `bob TD wayland` and the greeter must exit 0.  A second run
  with `/nonexistent/...` proves the skip path.

Evidence — fixture (repeatable): td-greeter 3 PASS x3; `make verify` exit 0:
27 modules, **237 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-handoff.log`): `greeter: login ok user=TDTEST`
-> `greeter: session spawn user=TDTEST pid=526 cmd=td-session --run ...` ->
`session: start[0] compositor` -> `session: started shell pid=528` ->
`session: running 3 component(s)`,
`greeter gate: PASS (overlay login -> td-session handoff, session components
started)`; all eight gates PASS (hotplug/egl/chromium/latency/lock/session/
greeter/integration).

Caveat: auth is still the config-password stub, the greeter does not wait for
the session result, and there is no logind/systemd --user integration.

## TD Desktop phase M6 — slice 16 (greeter UI) — 2026-12-15

The login screen is now a real layer-shell client.

- `td-greeter --ui [--socket] [--user name[:display]]... [--password P]`:
  full-screen OVERLAY layer with keyboard exclusivity, drawn from the
  td_greeter model: TD title, 44px user rows with a 110px chip (accent border on
  the selected row), 440x82 masked entry, 440x50 SIGN IN button and a red
  `WRONG PASSWORD N` line.  Up/Down or a row click selects; typing, backspace,
  Enter or a button click submits against the `greeter.password` stub.
- Success unmaps the layer, logs `greeter: login ok user=... attempts=0` and
  exits 0; failure bumps attempts and keeps the screen.
- td-greeter now depends on libtd-wayland + wayland-client and vendors the
  layer-shell/xdg-shell XML.
- Fixture (new td-greeter/test-greeter-ui): overlay maps, accent/white pixels,
  Down changes the selection (frame hash), wrong password paints the red line
  and stays mapped, right password exits 0.

Evidence — fixture (repeatable): td-greeter 3 PASS x3; `make verify` exit 0:
27 modules, **237 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-greeter.log`):
`greeter: users=1 selected=TDTEST`,
`greeter: login ok user=TDTEST attempts=0`,
`greeter gate: PASS (overlay login via seat, client exit 0)`; lock/session/
chromium/hotplug/latency/integration gates still PASS.

Caveat: config-password stub (no PAM), no real user enumeration, and no
handoff to td-session after login yet.

## TD Desktop phase M6 — slice 15 (td-session start/stop) — 2026-12-15

td-session now actually runs the plan instead of only printing it.

- `libtd-core/src/td-session-run.c`: validates required executables (path/PATH +
  X_OK), then forks detached `/bin/sh -c <exec>` children in plan order with the
  plan environment exported in the child (XDG_CURRENT_DESKTOP=TD and friends).
  Optional missing components are skipped; a missing required one starts
  nothing (already-started children are stopped).  Teardown sends SIGTERM in
  reverse order, waits, then SIGKILLs; poll() reaps self-exited children.
- `td_session_run_start_ready(path, timeout)` waits for the compositor socket
  after each component -- found the hard way: without it the shell raced ahead
  and died with "panel cannot connect to Wayland".
- `td-session --run [--seconds N] [--add name=exec] [--env k=v]
  [--wait-path P]` prints start order, env, pids, stop order and `stopped N`.
- Fixtures (new libtd-core/test-session-run): order + env seen by the children,
  duplicate start = BUSY, teardown signals both, missing required spawns
  nothing, optional skipped, poll reaps /bin/true, ready-path handshake and
  timeout abort.

Evidence — fixture (repeatable): libtd-core 6 PASS; `make verify` exit 0:
27 modules, **236 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-session3.log`): `session: start[0] compositor`
-> `start[1] shell` -> `start[2] fake`, `session: env XDG_CURRENT_DESKTOP=TD`,
`td-shell: panel up (1920x24 ...)`, `session: stopped 3 (alive=0)`,
`session gate: PASS (compositor->shell->fake, XDG_CURRENT_DESKTOP=TD, reverse
teardown)`; chromium/lock/hotplug/latency/integration gates still PASS.

Caveat: no systemd --user/logind integration yet, readiness is a socket file
not D-Bus, and auth is still the config stub (PAM pending).

## TD Desktop phase M6 — slice 14 (Super+L + idle lock) — 2026-12-15

The lock screen can now be triggered like a real desktop.

- `libtd-wayland`: `td_wl_server_seat_modifiers()` sends wl_keyboard.modifiers
  to the same client seat_key reaches (grab owner -> layer keyboard owner ->
  focused window -> broadcast) and flushes immediately.
- `td-shell --panel`: tracks modifier state, opens the lock on Mod4+L
  (`lock: locked via super+l`) and, with `lock.idle-seconds` (default 0 =
  disabled), relocks after that much input-free time
  (`lock: locked via idle`).  g_last_activity_ms is seeded at start so a fresh
  panel does not lock instantly.
- `td-compositor --inject-super-l`: sends Mod4+L through the seat before the
  first password round (with --inject-lock) for the keyboard-less QEMU gate.
- Tests: the lock fixture now also checks Super+L reopens the overlay, a second
  unlock, and an idle relock with `lock.idle-seconds = 1`.

Evidence — fixture (repeatable): td-shell 37 PASS x3; `make verify` exit 0:
27 modules, **235 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-superl2.log`):
`lock: locked via super+l`, `lock: unlock ok attempts=0`,
`lock: locked via idle`, `lock gate: PASS (Super+L lock, password unlock, idle
relock)`, plus `chromium gate: PASS (... live reload)`, `latency gate: PASS`,
`hotplug gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: idle uses seconds and is not tied to the td-settingsd power policy yet;
auth is still the config-password stub, not PAM.

## TD Desktop phase M6 — slice 13 (lock overlay UI in td-shell) — 2026-12-15

The lock screen is now a real layer surface driven through the seat.

- `td-shell --panel --lock-at-start`: full-screen OVERLAY layer (`td-lock`,
  EXCLUSIVE keyboard) using td_lock_layout(): user row + chip, 440x82 entry
  with accent border and masked dots (no caret), 440x50 accent UNLOCK button,
  `ENTER PASSWORD` hint and a red `WRONG PASSWORD N` line.
- Keys go through the real seat: printable -> td_lock_type, backspace ->
  td_lock_backspace, Enter -> td_lock_submit against the `lock.password`
  config stub (PAM not wired yet).  Success unmaps the layer and logs
  `lock: unlock ok`; failure bumps attempts and repaints.  Clicking UNLOCK also
  submits.
- Config: `lock.password` (default `td`) and `lock.user` (default `TIME`), read
  through the same store as theme/clock (live reload applies).
- Tests: new `td-shell/test-shell-lock` (overlay maps, accent button + white
  text pixels, wrong password keeps the overlay with a red line, backspace +
  `td` + Enter unmaps it).
- `td-compositor --inject-lock` types t, d, Enter through the seat every 1.5 s
  (max 3) for QEMU bring-up without a keyboard.

Evidence — fixture (repeatable): td-shell 37 PASS; `make verify` exit 0:
27 modules, **235 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m6-lock2.log`):
`layer: 5 surface(s), visible=2`, `inject-lock: sent=6`,
`lock: locked attempts=0`, `lock: unlock ok attempts=0`,
`lock gate: PASS`, plus `chromium gate: PASS (... live reload)`,
`latency gate: PASS`, `hotplug gate: PASS`,
`integration gate: PASS (fds stable)`.

Caveat: config-password stub instead of PAM, no Super+L binding yet, and no
logind/session lock-state integration.

## TD Desktop phase M5 — slice 15 (live config reload) — 2026-12-15

Config edits now reach the running panel without a restart.

- `libtd-config`: `td_config_reload(cfg, path, &changed)` loads the file into a
  temporary store and diffs it: added/changed keys go through
  `td_config_set`, removed keys through `td_config_unset`, so watchers fire once
  per real change.  A load error leaves the store untouched.
- `td-shell --panel`: registers `td_config_watch(g_cfg, NULL, ...)` and stats
  the file every ~400 ms (mtime ns + size).  On change it reloads, re-applies
  the theme colour / clock / animations, repaints immediately and logs
  `config: reload changed=N last=<key>`.
- Fixed a slice-16 gap found here: the panel's status-line repaint block was
  never actually implemented (the launch status only appeared in the Overview).
  The panel now paints `opened/failed` and repaints on config changes through
  the same trigger.
- Fixtures: new `libtd-config/test-config-watch` (watch all/specific, diffed
  reload with add/change/remove, missing file is a no-op, unwatch); the panel
  test rewrites the config while the second panel runs and requires the
  background pixel to become `0x304050FF` without a restart.

Evidence — fixture (repeatable): libtd-config 10 PASS, td-shell 36 PASS x5,
`make verify` exit 0: 27 modules, **234 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m5-reload.log`):
`config: path=/etc/tmos/td-shell.conf panel-color=#101820 ...`,
`config: reload changed=1 last=theme.panel-color`, `status: opened BETA`,
`chromium gate: PASS (... shell config store + live reload)`,
`latency gate: PASS`, `hotplug gate: PASS`,
`integration gate: PASS (fds stable)`.

Caveat: 400 ms stat polling (no inotify) and the whole file is reloaded; new
values only affect the panel/clock/caret.

## TD Desktop phase M5 — slice 14 (panel reads the config store) — 2026-12-15

`td-shell --panel` now takes its theme, clock format and animation toggle from
the config store.

- Path: `TD_SHELL_CONFIG`, else `$XDG_CONFIG_HOME/tmos/td-shell.conf`, else
  `/etc/tmos/td-shell.conf`; a missing file keeps the defaults.
- Keys: `theme.panel-color` (#RRGGBB / 0xRRGGBB / 0xAARRGGBB) overrides
  `--color`; `clock.24h` + `clock.utc-offset-min` drive the panel clock; the
  `animations` feature gates the caret blink (default off).  Log:
  `config: path=... panel-color=... clock24h=N utc-offset-min=N animations=N`.
- Fixed a real start-up race: the Overview buffers were only created during the
  initial configure wait, so a late configure left them NULL and the Overview
  could not open.  `ov_ensure_buffers()` creates them lazily from the configure
  handler and on open.
- Fixtures: run 1 gets `animations=true` (blink checks keep working); run 2 uses
  `animations=false` + `theme.panel-color=#102030` and proves the background
  pixel plus a still frame for 1.5 s.  The test now waits for the first paint
  and all four layer surfaces before clicking (two hit-test races removed).

Evidence — fixture (repeatable): td-shell 36 PASS x5; `make verify` exit 0:
27 modules, **233 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m5-config.log`):
`config: path=/etc/tmos/td-shell.conf panel-color=#101820 clock24h=1
utc-offset-min=420 animations=1`, `status: opened BETA`,
`chromium gate: PASS (... shell config store)`, `latency gate: PASS`,
`hotplug gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no config watch/notify yet (changes need a shell restart) and the theme
colour only applies to the top-bar panel.

## TD Desktop phase M4 (Shell UI) — sixteenth slice (card click, Escape, launch status) — 2026-12-15

Overview cards are clickable, Escape dismisses shell surfaces, and launches
report their real outcome.

- `td-shell --panel`: clicking a card selects it (hit test with the same td_grid
  layout as the painter), clicking the selected card launches it, clicking the
  backdrop closes the Overview; Escape closes the top-most shell surface
  (Overview -> calendar -> CC).
- Launch status line: `opened <NAME>` (accent) or `failed: <NAME>` (red) in the
  panel (left of the clock) and under the Overview search field for 4 s, with a
  `status:` log line.
- `libtd-widget`: `td_apps_spawn` now validates the first Exec word (path or
  PATH lookup, X_OK) before forking and returns TD_ERR_NOTFOUND instead of
  leaving a silent 127 child; shell syntax still goes to /bin/sh -c.
- Fixtures: panel card click (selection hash), second click (failed spawn ->
  red status pixels), Escape close; spawn validation for absolute, PATH and
  missing variants.

Evidence — fixture (repeatable): td-shell 36 PASS x3, libtd-widget 39 PASS,
`make verify` exit 0: 27 modules, **233 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU (`/tmp/qemu-m4-launch6.log`): `launch: beta`,
`status: opened BETA`, `chromium gate: PASS (... launch status, spawned app
ran)`, `latency gate: PASS`, `hotplug gate: PASS`,
`integration gate: PASS (fds stable)`.

Side finding: the gate image had neither /bin/sh nor chmod, so apps were never
actually executed before; both are staged now and the gate requires the child's
marker file, not just the log line.

## TD Desktop phase M4 (Shell UI) — fifteenth slice (idle-stop panel clock) — 2026-12-15

The hidden panel clock now stops when the Overview is idle, and input delivery
no longer depends on the client committing.

- `td-shell --panel`: the panel clock skips its per-second repaint while the
  Overview is open and idle >= 5 s; the next key/pointer press clears idle and
  the stale `last_sec` makes the clock repaint at once.  The panel event loop
  now uses `wl_display_prepare_read` + `poll` + `wl_display_read_events` +
  `wl_display_dispatch_pending`, so it never blocks inside a dispatch.
- `libtd-wayland`: the in-process input entry points
  (`td_wl_server_seat_key`, `..._pointer_motion`, `..._pointer_button`) flush
  clients before returning.  Without that, a client that has stopped committing
  never receives input in fixtures (the nested-epoll reactor only wakes on
  client activity, and scripted input has no fd).  Split
  `..._send` internals + `input_flush` wrapper.
- `td-shell/test-shell-panel`: after >5 s idle it records the commit count,
  pumps 150 iterations **compositing each time** (this compositor only releases
  client buffers on composite), and requires the count to stay flat; then a
  Shift press must increase the count within ~1 s.  The earlier attempts failed
  because the idle probe pumped without compositing, wedging both surfaces.

Evidence — fixture (repeatable): td-shell 36 PASS x5; `make verify` exit 0:
27 modules, **231 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-clock.log`):
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop apps,
launched app)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

## TD Desktop phase M4 (Shell UI) — fourteenth slice (idle-stop caret blink) — 2026-12-14

The blinking caret now stops when the Overview is idle.

- `td-shell --panel`: every key press, pointer press and Overview open calls
  note_activity(); the caret blinks only while idle < 5 s.  At 5 s idle it does
  one final paint with the caret visible and stops blinking; the next input
  resets the timer and blinking resumes.
- `td-shell/test-shell-panel`: sends Shift, pumps >5 s, then measures 1.5 s of
  frames that must stay identical (no blinking); another Shift must make the
  frame change within ~1 s (blink resumed).  Existing caret/grid/typing checks
  still run.

Evidence — fixture (repeatable): td-shell 36 PASS x3; `make verify` exit 0:
27 modules, **231 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-idle.log`):
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop apps,
launched app)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: other idle work (the panel clock commit every second) still runs while
the caret is stopped.

## TD Desktop phase M4 (Shell UI) — thirteenth slice (blinking caret + grid navigation) — 2026-12-14

The Overview caret blinks and the selection moves like a grid.

- `td-shell --panel`: toggles a caret flag every 500 ms while the Overview is
  open (dirty repaint through the existing double-buffer path), and arrow keys
  move the selection linearly for Left/Right but by one row for Up/Down
  (columns derived from the same cell/gap layout as the painter, clamped to
  0..count-1).  The accent selection ordinal stays at the right of the search
  field.
- `td-shell/test-shell-panel`: hashes the ordinal area with FNV (plain colour
  sums were equal because glyphs "2" and "4" have the same pixel count), so
  Right, Down (+2 columns) and Up are distinguishable; also waits for the caret
  to blink off and back on without input and checks the caret moved after
  typing.  Frame checks poll composites rather than sleeping.

Evidence — fixture (repeatable): td-shell 36 PASS x5; `make verify` exit 0:
27 modules, **231 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-blink.log`):
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop apps,
launched app)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: the blink causes a commit roughly every 500 ms while Overview is open
(no idle stop yet) and navigation does not skip a partially filled last row.

## TD Desktop phase M4 (Shell UI) — twelfth slice (Overview caret + arrow selection) — 2026-12-14

The Overview search now shows a caret and supports arrow-key selection.

- `td-shell --panel`: draws a search field (fill/border), the query text and a
  caret bar that follows the text width; Left/Right/Up/Down wrap the selection
  (g_sel), which resets to 0 when the filter changes; the selected card uses an
  accent border and an accent ordinal number is drawn at the right of the search
  field.
- `td-shell/test-shell-panel`: checks the caret pixel, presses Right and
  requires the composite checksum to change (selection repaint), then re-checks
  typing "git" (one card) and three backspaces (six cards).  Frame checks poll
  composites instead of fixed sleeps to avoid commit races.

Evidence — fixture (repeatable): td-shell 36 PASS x5; `make verify` exit 0:
27 modules, **231 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-caret.log`):
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop apps,
launched app)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: the caret does not blink and selection moves linearly (±1), not by
grid row/column.

## TD Desktop phase M4 (Shell UI) — eleventh slice (Overview app launch) — 2026-12-14

Enter in the Overview now launches the selected filtered app.

- `libtd-widget/src/td-apps-spawn.c` (+ td_apps_spawn): rejects NULL/empty/oversize
  Exec, forks, setsid, redirects stdin to /dev/null and runs the Exec through
  /bin/sh; a failing child never kills the shell.
- `td-shell --panel`: Enter/KP_Enter on the open Overview calls td_apps_launch()
  for the first filtered entry, spawns it, and logs `launch: <exec>`;
  `--launch-first` performs one launch at startup for the QEMU gate.
- Tests: test-apps-desktop now spawns a real command that writes a marker, and
  the new test-shell-overview-launch runs the real binary against a one-app
  catalog whose Exec is a marker script, sends Enter through the seat, and
  checks the marker content.

Evidence — fixture (repeatable): libtd-widget 38 PASS, td-shell 36 PASS;
`make verify` exit 0: 27 modules, **231 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-launch.log`):
`apps: loaded=2 visible=2`, a `launch:` line, `/tmp/td-launched` created, and
`chromium gate: PASS (... real .desktop apps, launched app)`,
`latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no caret/arrow selection and Exec field codes (%f etc.) are not stripped
yet.

## TD Desktop phase M4 (Shell UI) — tenth slice (Overview search typing) — 2026-12-14

The Overview search is now real keyboard input.

- `libtd-wayland`: a mapped TOP/OVERLAY layer that requested keyboard
  interactivity receives keys ahead of the focused window
  (`td_wl_layer_keyboard_owner`); the Overview sets
  KEYBOARD_INTERACTIVITY_EXCLUSIVE.
- `td-shell --panel`: binds wl_keyboard, maps evdev codes to characters
  (A-Z/0-9/space, non-contiguous table), handles backspace, keeps the query in
  g_query, and marks the grid dirty; the poll loop repaints the filtered grid
  into the other of two release-gated buffers.
- `td-shell/test-shell-panel`: forces the deterministic seed catalog with
  TD_APP_DIR=/nonexistent; typing g/i/t reduces the number of card-border
  pixels to one card, three backspaces restore all six.

Evidence — fixture (repeatable): td-shell 35 PASS x5; `make verify` exit 0:
27 modules, **230 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-search.log`):
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop
apps)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no caret in the search field, no Enter-to-launch, and typing is not
routed through an IME.

## TD Desktop phase M4 (Shell UI) — ninth slice (real .desktop data + Overview filter) — 2026-12-14

The Overview grid is no longer hard-coded.

- `libtd-widget/src/td-apps-desktop.c` (+ header API): td_apps_load_dir() parses
  real `*.desktop` files (only [Desktop Entry], Type=Application, skipping
  NoDisplay/Hidden; Name/Exec; id from the file name) and
  td_appgrid_load_file() reads a mode/allow config file.
- `td-shell --panel`: loads apps from TD_APP_DIR (or /usr/share/applications +
  /usr/local/share/applications), the allowlist from TD_APPGRID_CONF (default
  /etc/tmos/app-grid.conf) and a startup query from TD_APP_QUERY, filters with
  td_apps_filter() and lays out only the visible entries; it falls back to the
  six seed apps when no catalog exists, and logs
  `apps: loaded=N visible=M`.
- Tests: `libtd-widget/test-apps-desktop` (parsing, NoDisplay, Link, section
  scope, allowlist file + malformed) and `td-shell/test-shell-overview-data`
  runs the real binary three times: two apps, allowlist narrowing to one, and
  query "BET" narrowing to one.

Evidence — fixture (repeatable): libtd-widget 38 PASS, td-shell 35 PASS;
`make verify` exit 0: 27 modules, **230 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-apps.log`): two staged
.desktop files loaded (`apps: loaded=2 visible=2`),
`layer: 4 surface(s), visible=4`, `chromium gate: PASS (... real .desktop
apps)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no Overview search box/keyboard input yet (env/flag + filter API) and
entries are not launched.

## TD Desktop phase M4 (Shell UI) — eighth slice (Overview overlay + app grid) — 2026-12-14

Added a real full-screen Overview overlay with an app grid.

- `td-shell --panel`: a full-screen OVERLAY layer (all anchors, size 0, no
  exclusive zone) driven by td_shellstate; content built from td_apps +
  td_grid: title OVERVIEW, WORKSPACE 1, and one card per app (2px border, card
  fill, accent initial at scale 3, bitmap app name).
- Opened by `--open-overview` or clicking the second status dot (x 16..26);
  clicking anywhere on the open overview closes it again.  The first dot still
  toggles the Control Center.
- `td-shell/test-shell-panel`: click dot 2 -> overview maps (visible=2),
  composite finds white labels, accent initials and card borders; click the
  overview -> unmaps (visible=1); panel/CC/calendar behaviour unchanged.

Evidence — fixture (repeatable): td-shell 34 PASS x5; `make verify` exit 0:
27 modules, **228 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-ov.log`):
`layer: 4 surface(s), visible=4` (panel + calendar + control center +
overview), `chromium gate: PASS (... + overview)`, `latency gate: PASS`,
`integration gate: PASS (fds stable)`.

Caveat: the grid is not bound to real .desktop/allowlist data and there is no
Overview blur/thumbnail rendering yet.

## TD Desktop phase M4 (Shell UI) — seventh slice (Control Center interaction) — 2026-12-14

The Control Center overlay is now clickable.

- `td-shell --panel`: clicks are hit-tested on the CC surface — toggle rows
  (y = 44 + 30*i, x 8..300) call td_cc_set_toggle(!state), slider bars
  (y = base+10..+26, x 12..288) call td_cc_set_slider((x-12)*100/276).  A change
  repaints into the other of two CC buffers (release-gated) and commits.
- `td-shell/test-shell-panel`: clicking WIFI turns its square accent, clicking
  again restores grey; clicking the volume bar at ~82% makes a pixel at 84% of
  the bar accent (it was grey at the default 50%); CC still closes by clicking
  the status dot.

Evidence — fixture (repeatable): td-shell 34 PASS x5; `make verify` exit 0:
27 modules, **228 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-ccint.log`):
`layer: 3 surface(s), visible=3`, `chromium gate: PASS (... calendar + control
center)`, `latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no power page, no slider dragging, and values are not bound to the
config store yet (M5).

## TD Desktop phase M4 (Shell UI) — sixth slice (Control Center overlay) — 2026-12-14

The Control Center state is now rendered as a real layer-shell overlay.

- `td-shell --panel`: clicking the status-dot area calls td_cc_toggle_open() and
  maps/attaches an OVERLAY layer (320x300, top-right, margin below the bar,
  exclusive 0); `--open-cc` starts it open for the QEMU gate.
- Rendering uses the bitmap font: title CC, five toggle rows
  (WIFI/BLUETOOTH/DARK/DND/AIRPLANE with accent squares for on) and the
  VOLUME/BRIGHTNESS sliders as "NAME NN%" plus a proportional accent bar.  New
  glyphs B C E G H K L N O R U V % were added.
- `td-shell/test-shell-panel`: clicks the dot area, checks the overlay maps
  (layer_visible=2), composites and finds white labels + accent pixels, then
  clicks again to unmap it (visible=1); the panel exclusive zone stays 28.

Evidence — fixture (repeatable): td-shell 34 PASS x5; `make verify` exit 0:
27 modules, **228 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-cc.log`):
`layer: 3 surface(s), visible=3` (panel + calendar + control center),
`chromium gate: PASS (... calendar + control center)`, `latency gate: PASS`,
`integration gate: PASS (fds stable)`.

Caveat: the CC is display-only (no toggle/slider interaction yet) and has no
power page.

## TD Desktop phase M4 (Shell UI) — fifth slice (calendar navigation + today highlight) — 2026-12-14

The calendar popover now navigates months and highlights today.

- `td-shell --panel`: keeps a `td_calendar` across paints; `<` / `>` hit rects
  call prev/next month and repaint into the other of two popover buffers (each
  checked for `released` before reuse).  Today's day number is drawn in the
  accent colour `#ff8a1e`.
- `libtd-wayland`: layer pointer focus now tracks enter/leave per surface
  (`td_wl_pointer.entered_layer`), so the client knows whether a click is on the
  panel or the popover; focus is cleared when leaving a layer or when the layer
  is destroyed.
- `td-shell/test-shell-panel`: opens the popover, clicks next (title-region
  checksum changes), clicks prev (returns to the current month and an accent
  pixel proves the today highlight), then closes by clicking the panel.

Evidence — fixture (repeatable): td-shell 34 PASS x5; `make verify` exit 0:
27 modules, **228 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-cal-nav.log`):
`layer: 2 surface(s), visible=2`, `chromium gate: PASS (... calendar popover)`,
`latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: no keyboard navigation or popover animation yet.

## TD Desktop phase M4 (Shell UI) — fourth slice (calendar popover) — 2026-12-14

Clicking the top-bar clock now opens a real calendar popover that renders the
current month grid.

- `td-shell --panel`: binds wl_seat/wl_pointer, remembers the clock hit rect,
  and toggles a second layer surface (OVERLAY, anchored TOP|RIGHT, 320x240,
  margin below the bar, exclusive 0) on click; `--open-calendar` starts it
  open for the QEMU gate.  The popover paints title YYYY-MM, weekday letters
  and day numbers using td_calendar + the bitmap font.
- `libtd-wayland`: pointer motion/buttons over a TOP/OVERLAY layer are routed
  to that layer's client (no raise, no focus change), enabling real panel
  clicks; added `td_wl_server_layer_visible_count()` and fixed layer_mapped to
  count map transitions instead of every commit (it also stopped the
  per-second status spam).
- `td-shell/test-shell-panel`: simulated clock click maps the popover
  (visible=2), composites and finds grid text pixels, second click unmaps it
  (visible=1); exclusive zone stays 28.

Evidence — fixture (repeatable): libtd-wayland 38 PASS, td-shell 34 PASS;
`make verify` exit 0: 27 modules, **228 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-cal2.log`):
`layer: 2 surface(s), visible=2, exclusive top=24 ...`,
`chromium gate: PASS (... panel work area, calendar popover)`,
`latency gate: PASS`, `integration gate: PASS (fds stable)`.

Caveat: month navigation and today-highlight are not implemented yet; text is
still the bitmap font.

## TD Desktop phase M4 (Shell UI) — third slice (ticking clock, double-buffered panel) — 2026-12-14

The top-bar clock now ticks every second; the panel uses two alternating shm
buffers so a buffer the compositor may still be reading is never modified.

- `td-shell --panel`: buffers keep their mmap and a `wl_buffer.release`
  listener marks them free.  On each new second the panel paints the other
  buffer (release flag checked), attaches/damages/commits it and swaps; while
  the other buffer is still held by the compositor the tick is skipped.
- `libtd-wayland`: new `td_wl_server_release_count()` so tests can observe the
  release path.
- `td-shell/test-shell-panel`: after mapping, pumps the loop for ~6 s and checks
  commit count grew by at least 2, releases increased, the layer is still
  mapped, then composites and re-checks the pixel content.

Evidence — fixture (repeatable): `td-shell` 34 PASS x5; `make verify` exit 0:
27 modules, **228 tests**, `check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-tick.log`):
`td-shell: panel up (1280x24, exclusive 24)`, `work area: top=24`,
`chromium gate: PASS (... panel work area)`, `latency gate: PASS`,
`cursor: shape 1 (sprite)`, `integration gate: PASS (fds stable)`.

Caveat: clock only (no calendar popover yet) and still the bitmap font.

## TD Desktop phase M4 (Shell UI) — second slice (top-bar widget content) — 2026-12-14

The top bar now draws real content: a clock and status indicators.

- `libtd-widget/src/td-bitmap.c` (+ `td-widget.h`): built-in 5x7 bitmap font
  (digits, colon/dot/dash, A/D/F/I/M/P/T/W), `td_bitmap_text_width`,
  `td_bitmap_text_draw` (BGRA8, clipping, integer scale) and
  `td_bitmap_clock_hhmm()` (fixed UTC offset, 12/24h).
- `td-shell --panel`: allocates the panel buffer at the configure width (full
  output width), paints the theme background, two status dots (accent #ff8a1e +
  neutral) and a right-aligned 12-hour UTC+7 clock in bitmap text.  The panel now
  covers 1280x24 in the QEMU guest.
- Tests: `libtd-widget/test-bitmap` (width/glyph pixels/clip/clock formatting/
  invalid args) and `td-shell/test-shell-panel` now composites the panel and
  scans pixels for the accent dot, white clock text and the theme background.

Evidence — fixture (repeatable): `libtd-widget` 37 PASS, `td-shell` 34 PASS;
`make verify` exit 0: 27 modules, **228 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m4-widgets.log`):
`td-shell: panel up (1280x24, exclusive 24, rgba=0xff1e1e28)`,
`work area: top=24`, `chromium gate: PASS (... panel work area)`,
`latency gate: PASS`, `cursor: shape 1 (sprite)`, `integration gate: PASS
(fds stable)`.

Caveat: the clock is a snapshot taken when the panel starts (no per-second
tick yet) and text uses the bitmap font, not Kanit/TTF.

## TD Desktop phase M4 (Shell UI) — first slice (real top-bar panel + work area) — 2026-12-14

Started M4 with a real shell panel client and wired its exclusive zone into the
window work area.

- `td-shell --panel [--socket] [--height] [--color]` (new
  `td-shell/src/td-shell-panel.c`): a real Wayland client that maps a TOP
  layer-shell surface anchored TOP|LEFT|RIGHT with an exclusive zone equal to
  its height, fills it with the theme top-bar colour (0xFF1E1E28), and exits
  cleanly on SIGTERM/SIGINT.  `td-shell/module.conf` now links wayland-client
  and vendors the layer-shell/xdg-shell protocol XML.
- `libtd-wayland`: `td_wl_server_set_work_area()` / `_work_area()`; new
  toplevels are placed from the work-area inset (left/top + cascade) instead of
  the raw corner.
- `td-compositor --serve`: aggregates layer exclusive zones on every layer
  change, calls set_work_area, logs `work area: top=...`, and logs the first
  window placement (`window: "app" at x,y WxH`).
- Cursor drawing was moved from extra Vulkan SOLID layers to a CPU overlay on
  the host frame (`td_vkcomp_frame_pixels_mut`), removing many tiny layers from
  the composite (also fixes a lavapipe crash seen with the sprite layers).
- Tests: `libtd-wayland/test-wayland-work-area` (panel exclusive 24 -> first
  window at y=24, x=0; invalid insets rejected) and
  `td-shell/test-shell-panel` (execs the real `td-shell --panel`, checks the
  mapped layer, exclusive=28, clean SIGTERM exit).

Evidence — fixture (repeatable): `libtd-wayland` 38 PASS, `td-shell` 34 PASS;
`make verify` exit 0: 27 modules, **227 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU regression (`/tmp/qemu-m4-nopanel.log`): `egl gate: PASS`,
`chromium gate: PASS (Ctrl+W input processed)`, `latency gate: PASS`,
`cursor: shape 1 (sprite)`, `layer: ... exclusive top=24`,
`integration gate: PASS (fds stable, layer exclusive top=24)`.

Fixed the panel blocker: `td_vkcomp` used the destination size as the source
extent for scaled layers, so a 32x24 (or 256x24) panel buffer was uploaded as if
it were 1280x24 - the copy overran the source image, which made lavapipe render
nothing and eventually abort on repeated composites.  The source rect is now
mapped through the real scale and the full source image is uploaded every time.
`test-vkcomp` gained a 32x24 -> 1280x24, 12-render regression (pixel correct on
every repeat).  With the fix, `td-shell --panel` (256x24, exclusive 24) runs
alongside Chromium in the QEMU gate:
`/tmp/qemu-m4-fixed2.log` shows `chromium gate: PASS (... panel work area)`,
`latency gate: PASS`, `cursor: shape 1 (sprite)`, `layer exclusive top=24`,
`integration gate: PASS (fds stable)`; `make verify` 227 tests, check-deps 32.

## TD Desktop phase M3 (Scene graph & WM) — thirty-second slice (multi-output + hotplug API) — 2026-12-14

Wayland now exposes multiple outputs, and the compositor can add/remove them at
runtime (the DRM hotplug event source is still not wired).

- `libtd-wayland`: each output is a `struct td_wl_output` (id, name, logical
  x/y/w/h, refresh, wl_global).  `install_output` creates the primary TD-1;
  `td_wl_server_add_output()` creates another global anywhere in logical space;
  `td_wl_server_remove_output()` destroys it (clients receive `global_remove`);
  `output_count/_info/_at` provide layout routing.  wl_output binds use the
  output's own geometry/mode/name, and xdg-output reads logical position/size/
  name from the bound output instead of the old 1920x1080 constants.
- `td-compositor --serve` logs `outputs: N output(s)` before advertising the KMS
  mode.
- `libtd-wayland/tests/test-wayland-multi-output.c` (new, real client): TD-1
  1920x1080 at (0,0) and TD-2 1280x800 at (1920,0); the client verifies both
  wl_output modes/names and xdg-output logical geometry, then the parent removes
  TD-2 and the client must see the global go away and exit cleanly.

Evidence — fixture (repeatable): `libtd-wayland` **37 PASS x5**;
`make verify` exit 0: 27 modules, **225 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-multiout.log`):
`outputs: 1 output(s)` + `output: advertising 1280x800@75Hz` (QEMU has one
display), with `egl`, `chromium` (Ctrl+W input), `latency` and `integration`
gates all green.

Caveat: DRM hotplug detection (poll/uevent) and per-output scale are not wired;
the multi-output path is proven by the fixture and the hotplug API, not by two
physical screens.

## TD Desktop phase M3 (Scene graph & WM) — thirty-first slice (input-to-present latency) — 2026-12-14

Measured the M3 DoD input latency from the seat timestamp to the vblank of the
frame that actually carried the input.

- `libtd-wayland`: every key/pointer injection records CLOCK_MONOTONIC in
  `last_input_ns`; `td_wl_server_last_input_time_ns()` exposes it and the pure
  `td_wl_input_latency_us(present_ns, input_ns)` converts with floor and rejects
  invalid/older timestamps.
- `td-compositor --serve --scanout`: any new input counts as damage so the next
  frame is produced promptly; after the flip it logs
  `latency: input->present X.XX ms`, and shutdown prints
  `latency: samples=N avg=... max=...`.
- `libtd-wayland/tests/test-wayland-input-latency.c` (new): pure rounding
  cases, real injection timestamps inside the before/after window, pointer
  updates the stamp, and 7.5 ms -> 7500 us.
- The QEMU gate parses a latency sample and prints
  `latency gate: PASS/FAIL`.

Evidence — fixture (repeatable): `libtd-wayland` **36 PASS x10 consecutive
runs**; `make verify` exit 0: 27 modules, **224 tests**, `check-deps: OK (32
artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-latency2.log`): six samples
(66.63, 36.02, 27.41, 32.13, 36.86, 28.26 ms) ->
`latency: samples=6 avg=37.88 ms max=66.63 ms`, `latency gate: PASS`, with the
Chromium (Ctrl+W input), cursor sprite and layer/integration gates all green.

Caveat: this is software llvmpipe in QEMU and includes the client's own render
time; no numeric pass threshold is fixed yet and AMD/Intel are still deferred.

## TD Desktop phase M3 (Scene graph & WM) — thirtieth slice (cursor sprite from wp_cursor_shape) — 2026-12-14

The composited cursor now follows `wp_cursor_shape` instead of always drawing a
solid square.

- `libtd-wayland`: `td_wl_cursor_sprite_set_shape(shape)` builds a 16x16 mask
  per shape (DEFAULT arrow, TEXT I-beam, CROSSHAIR, POINTER hand, WAIT/PROGRESS
  hourglass, CELL block; unknown -> arrow), is called from the cursor-shape
  `set_shape` handler, and `td_wl_server_composite()` draws the mask as opaque
  SOLID runs (no alpha blending required).  The old solid-square path remains a
  fallback when no sprite has been selected.
- `td-compositor --serve --scanout`: a shape change counts as damage (new flip)
  and logs `cursor: shape N (sprite)`.
- `libtd-wayland/tests/test-wayland-cursor-sprite.c` (new, real client): sets
  TEXT then DEFAULT; pixel checks prove the I-beam bar/serifs versus the arrow
  triangle region, and the compositor re-composites on the shape change.
  Skips without an ICD.

Evidence — fixture (repeatable): `libtd-wayland` **35 PASS x10 consecutive
runs**; `make verify` exit 0: 27 modules, **223 tests**, `check-deps: OK (32
artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-sprite.log`):
`cursor: composited 8px at 525,390` and `cursor: shape 1 (sprite)` (Chromium
selects a shape through wp_cursor_shape), with `egl gate: PASS`,
`chromium gate: PASS (... Ctrl+W input processed)`,
`frame: presented=10 skipped=1394`, `integration gate: PASS (fds stable, layer
exclusive top=24)`.

Caveat: the hotspot is fixed at (0,0) and there is no themed cursor file set,
size scaling or spinner animation; hardware remains deferred (QEMU-first).

## TD Desktop phase M3 (Scene graph & WM) — twenty-ninth slice (frame clock on real vblank) — 2026-12-14

The compositor now paces its scanout loop with the td_frame clock driven by the
real KMS vblank instead of a bare 16 ms timer.

- `td-compositor --serve --scanout`: creates `td_frame_clock` from
  `td_scanout_target_refresh_ns()` (13333333 ns at 75 Hz), starts it, and runs
  its timer at `refresh_ns/1e6` ms.  Each tick asks
  `td_frame_clock_should_draw(now, damage)` (damage = new commit or cursor
  movement) and `present()`s with the kernel vblank timestamp returned by
  `td_scanout_target_last_flip_ns()`.  Startup logs
  `frame: clock ... ns (vblank-paced)`; shutdown logs
  `frame: presented=N skipped=M interval=... ns`.
- `libtd-widget/tests/test-frame.c`: new case uses the real 75 Hz refresh
  helper plus vblank-spaced timestamps to check draw-on-damage, deadline
  re-basing after present, and idle skipping.

Evidence — fixture (repeatable): `test-frame` PASS (libtd-widget 36 PASS),
`td-compositor` 3 PASS; `make verify` exit 0: 27 modules, **222 tests**,
`check-deps: OK (32 artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-frame.log`):
`frame: clock 13333333 ns (vblank-paced)`; the Chromium run ended with
`frame: presented=9 skipped=1393 interval=13333333 ns` (idle screen skips
frames instead of redrawing), and all previous gates stayed green (`egl`,
`chromium` incl. Ctrl+W input, layer exclusive top=24, integration fds stable).

Caveat: input latency is not measured and client frame callbacks are still not
tied to the frame clock; hardware remains deferred (QEMU-first).

## TD Desktop phase M3 (Scene graph & WM) — twenty-eighth slice (pointer grab on the real seat) — 2026-12-14

Pointer grabs now go through the seat: while a grab is active, motion and
buttons stay on the grabbing client in surface-local coordinates, with no
enter/leave, raise or focus change.

- `libtd-wayland`: `td_wl_server_pointer_grab(surface, serial)` and
  `td_wl_server_pointer_ungrab(serial)`; `td_wl_server_seat_pointer_motion()`
  sends to the grab owner's pointers (local coords, no enter/leave) and
  `..._pointer_button()` sends buttons without click-to-focus/raise.  A stale
  ungrab keeps the grab; destroying the grabbed wl_surface clears it.  Counters:
  `_motion_count`, `_button_count`, `_end_count`.
- `libtd-wayland/tests/test-wayland-pointer-grab.c` (new, two real clients +
  command pipes): A is grabbed -> motion local (8,8), press/release both reach
  A, focus-change count is unchanged; ungrab(999) is rejected; a second motion
  still reaches A; ungrab(5) makes the next motion route to B (top-most window
  under the point); B saw zero buttons; both clients report no protocol error.

Evidence — fixture (repeatable): `libtd-wayland` **34 PASS x10 consecutive
runs**; `make verify` exit 0: 27 modules, **222 tests**, `check-deps: OK (32
artifacts, allow-ABI only)`.

Evidence — QEMU regression (`/tmp/qemu-m3-pgrab.log`): `egl gate: PASS`,
`chromium gate: PASS (... Ctrl+W input processed)`, `cursor: composited 8px at
525,390`, `layer: ... exclusive top=24`, `integration gate: PASS (fds stable,
layer exclusive top=24)`.

Caveat: no shell (M4) starts a grab yet and the WM move/resize drag is not
wired to it; hardware remains deferred (QEMU-first).

## TD Desktop phase M3 (Scene graph & WM) — twenty-seventh slice (layer panels + exclusive zones) — 2026-12-14

Layer-shell surfaces now really composite as panels, and their exclusive zones
are aggregated for the shell/WM to reserve work area.

- `libtd-wayland/src/td-wl-layer-shell.c`: layer surfaces retain their last
  committed buffer (ref on commit, unref on detach/destroy) and expose
  `td_wl_server_layer_exclusive(srv, top, bottom, left, right)`.  A horizontal
  anchor wins, so a TOP|LEFT|RIGHT panel reserves only the top edge.
- `libtd-wayland/src/td-wl-composite.c`: buffer->layer conversion is shared;
  the composite order is BACKGROUND/BOTTOM, windows, TOP/OVERLAY, cursor, so a
  panel covers window content and the cursor covers the panel.
- `td-compositor --serve` logs `layer: N surface(s), exclusive top=...` when a
  layer is created, mapped or closed.
- `libtd-wayland/probe/td-wayland-probe.c`: `--panel` creates a TOP panel
  anchored TOP|LEFT|RIGHT, 24px high, exclusive zone 24.
- `libtd-wayland/tests/test-wayland-layer-composite.c` (new, real client):
  blue window + red 32px panel (zone 12); panel pixels win over the window,
  the window is visible below the panel, the rest is background, exclusive
  reports top=12 only, and both disappear after the client exits.  Skips
  without an ICD.

Evidence — fixture (repeatable): `libtd-wayland` **33 PASS x5**;
`make verify` exit 0: 27 modules, **221 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-layer2.log`):
`panel probe rc=0`, `layer: 1 surface(s), exclusive top=24 ...`,
`integration gate: PASS (fds stable, layer exclusive top=24)`; the existing
EGL, Chromium (Ctrl+W input) and cursor gates stayed green.

Caveat: the exclusive zone is not yet fed into a WM work area (that belongs to
the M4 shell), layer keyboard interactivity is not routed, and hardware remains
deferred (QEMU-first).

## TD Desktop phase M3 (Scene graph & WM) — twenty-sixth slice (composited cursor) — 2026-12-14

The cursor is now part of the composited frame and follows the pointer in the
scanout path.

- `libtd-wayland`: `td_wl_server_set_cursor(srv, x, y, size, rgba)` /
  `td_wl_server_hide_cursor()` / `td_wl_server_cursor_info()`; the composite
  adds a SOLID cursor layer on top of every window.
- `td-compositor --serve --scanout`: reads the last pointer position from
  `td_wl_server_last_input()`, shows an 8 px white cursor, forces a new
  composite/flip when the pointer moves even without a client commit, and logs
  `cursor: composited 8px at X,Y` once.
- `libtd-wayland/tests/test-wayland-cursor-composite.c` (new, real client):
  black 64x64 toplevel, cursor at (10,10) size 8 -> pixels (10,10)/(12,12)/
  (17,17) white, (18,18) and the background unchanged; hiding restores the
  scene pixel; invalid size/server rejected.  Skips without an ICD.
- Two more test flakes were fixed while stabilising the suite: the integration
  DnD target point now picks a window-exclusive pixel (cascade overlap), and the
  keyboard-grab test captures the owner surface before click-to-focus raises the
  clicked window and re-finds the focus window by app id afterwards.

Evidence — fixture (repeatable): `libtd-wayland` **32 PASS x20 runs**;
`make verify` exit 0: 27 modules, **220 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-cursor.log`):
`cursor: composited 8px at 525,390`, `output: advertising 1280x800@75Hz`, and
all gates stayed green (`egl`, `chromium` incl. Ctrl+W input, `integration`).

Caveat: the cursor is a solid square (no sprite/theme or wp_cursor_shape glyph
yet), auto-hide is not wired into the compositor, and hardware remains
QEMU-first.

## TD Desktop phase M3 (Scene graph & WM) — twenty-fifth slice (output geometry from the real KMS mode) — 2026-12-14

Fixed a real mismatch: the compositor advertised a hard-coded 1920x1080 while
`--serve --scanout` was driving a 1280x800 mode, so clients (EGL/Chromium)
sized themselves for the wrong output.

- `libtd-wayland`: `td_wl_server_set_output_geometry(srv, w, h, refresh_mhz)`
  stores the mode and `wl_output.mode` / `zxdg_output_v1.logical_size` /
  `last_xdg_output` all read it (defaults 1920x1080@60 when never set).
- `td-compositor --serve --scanout` calls it with the opened KMS mode/refresh
  before the event loop starts and logs `output: advertising 1280x800@75Hz`.
- `libtd-wayland/tests/test-wayland-output-geometry.c` (new, real client):
  wl_output v4 + xdg-output v3 see 1280x800@75000, name TD-1, logical size
  1280x800; invalid sizes rejected without changing the default.
- The keyboard-grab fixture was also de-flaked properly: besides the command
  pipe, the two fork children's map order is not deterministic, so the test now
  clicks the focus window before grabbing.  `libtd-wayland` passed **15 consecutive runs** (31 PASS each).

Evidence — fixture (repeatable): `test-wayland-output-geometry` PASS;
`make verify` exit 0: 27 modules, **219 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m3-geo.log`):
`output: advertising 1280x800@75Hz`, and the existing gates all stayed green:
`egl gate: PASS`, `chromium gate: PASS (mapped window, commits+flips, Ctrl+W
input processed)`, `integration gate: PASS`.

Caveat: single output only; multi-monitor/scale/hotplug are still not wired to
the renderer/DRM, and real AMD/Intel hardware remains deferred (QEMU-first).

## TD Desktop phase M3 (Scene graph & WM) — twenty-fourth slice (keyboard grab on the real seat) — 2026-12-14

Wired the M3 keyboard-grab model into the Wayland seat: a grab now routes real
key events to the grabbing client until it releases with the same serial.

- `libtd-wayland`: `td_wl_server_window_surface_resource()` exposes a window's
  wl_surface resource; `td_wl_server_keyboard_grab(surface, serial)` and
  `td_wl_server_keyboard_ungrab(serial)` manage the grab;
  `td_wl_server_seat_key()` sends to the grab owner's keyboards before focus
  routing.  A stale ungrab returns `TD_ERR_INVALID` and keeps the grab; a
  destroyed wl_surface clears it (`td_wl_keyboard_grab_strip_surface`).
  Counters: `_grab_key_count`, `_grab_end_count`.
- `libtd-wayland/tests/test-wayland-keygrab.c` (new, real clients): owner maps
  bottom, focus maps top; grab(owner, 7) routes two keys to the owner,
  ungrab(999) is rejected, ungrab(7) returns keys to the focused client;
  children count real `wl_keyboard.key` events and check protocol errors.
  Phase 2 grabs a lone client's surface and kills it: the grab is cleared.
- Flake fixed: children now wait on a command pipe before counting, so they
  cannot finish their roundtrips before the parent injects; after the fix the
  module passed **21 consecutive runs** (30 PASS each).

`make verify` exit 0: 27 modules, **218 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Caveat: no shell/menu calls the grab yet, and pointer grabs are still not
attached to the seat.

## TD Desktop phase M2 (Wayland server) — twenty-seventh slice (Chromium input injection) — 2026-12-14

Closed the last M2 DoD item: Chromium receives input.  The compositor can now
inject seat events into the focused window and the QEMU gate proves the browser
processed them.

- `td-compositor --serve --inject-input`: once a window is mapped, injects a
  pointer motion + left click and key A press/release every 700 ms (6 rounds)
  through `td_wl_server_seat_pointer_motion/button` and
  `td_wl_server_seat_key`; the last round sends **Ctrl+W** (keycodes 29/17).
  Logs `inject: motion=1 button=1/1 key=1/1 ctrl_w=...` and, when the window
  disappears afterwards, `inject: window gone after Ctrl+W (client processed
  the key)`.
- `td-compositor --serve` also logs window-title changes
  (`window title "...""`), so client-side UI state is visible in the serial log.
- The QEMU gate runs TMB Chromium with `--inject-input` and passes only when the
  compositor saw a mapped window, at least one injection round, and the
  Ctrl+W-induced window close.

Evidence — fixture (this host, headless compositor + TMB Chromium):

- Six rounds delivered: `motion=1 button=1/1 key=1/1`; final round
  `ctrl_w=1`; after it the client disconnected (0 clients/windows) with no
  protocol error.

Evidence — QEMU/virtio-gpu + lavapipe (`/tmp/qemu-m2-input.log`):

- TMB mapped 1 window, 21 commits, 13 page flips with `--serve --scanout`;
  `inject: all rounds done (last one Ctrl+W)`,
  `inject: window gone after Ctrl+W (client processed the key)`, and
  `chromium gate: PASS (mapped window, commits+flips, Ctrl+W input processed)`.

`make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)`.

Result: **M2 DoD is met in QEMU/llvmpipe** (weston-simple-egl-equivalent EGL
client, Chromium window + display + input, dmabuf import, no protocol error/FD
leak).  Real AMD/Intel hardware and a real display remain untested because GNOME
holds DRM master on this runner; `weston-terminal` is still absent from the
guest.  Next plan phases: M3 (scene/WM) and M8 (image) have the most open work.

## TD Desktop phase M2 (Wayland server) — twenty-sixth slice (TMB Chromium on the QEMU screen) — 2026-12-14

Staged the TMB Chromium closure into the QEMU initramfs and ran it against
`td-compositor --serve --scanout`: the browser maps a real toplevel, commits
frames and the compositor page-flips them, closing the "Chromium opens a window
and displays" part of the M2 DoD.

- `tools/qemu-m1-guest.sh`: stages a minimal TMB runtime (tmb-bin, paks,
  icudtl, snapshots, ANGLE/SwiftShader, fonts, en-US locale, crashpad handler)
  plus `copy_deps`; adds `/etc/passwd`, `/etc/group`, `/etc/machine-id`; builds
  `tools/qemu-runas.c` (setuid to uid/gid 1000 because the TMB build refuses to
  run as root even with `--no-sandbox`); runs the browser with
  `XDG_RUNTIME_DIR=/tmp/tmbrt`, `WAYLAND_DISPLAY=wayland-td-tmb`,
  `--ozone-platform=wayland --no-sandbox --disable-gpu` and a writable profile
  (umask 000).  The gate passes only when the process stays up and the
  compositor log shows a mapped window; the compositor log is printed.
- `td-compositor --serve` status line now reports
  `client(s), window(s), commit(s)` on every transition, so a client mapping a
  window is visible in the serial log.
- First attempts failed on initramfs gaps (EGL vendor/dri shims, missing
  passwd), then on `WAYLAND_DISPLAY` not being exported to the browser; the
  packaged crashpad handler and root/sandbox checks were investigated on the
  way (the final run keeps the real handler).

Evidence — fixture (this host, headless compositor, repeatable):

- TMB ran for 20 s against `td-compositor --serve`; the server reported
  **1 window, 58 commits**, no protocol error.

Evidence — QEMU/virtio-gpu + lavapipe (real guest, log
`/tmp/qemu-m2-tmb-final.log`):

- `td-compositor: 1 client(s) connected, 1 window(s), 2 commit(s)`, then on
  shutdown `0 client(s) ..., 51 commit(s)` and `scanout: 42 page flip(s)`;
  `[m1] chromium gate: PASS (mapped window + commits + flips)`.
- Non-fatal warnings: `/dev/dri` permission denied for uid 1000 (software path
  with `--disable-gpu` uses shm), no dbus socket, no `/usr/share/X11/xkb`.

Evidence — real hardware on this runner: not run; GNOME holds DRM master.
No on-screen hardware Chromium result is claimed.

`make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)` (no module changes in this slice).

Caveat: Chromium receiving input is still untested (DoD), the guest has no
weston-terminal, and this is QEMU/llvmpipe only.

## TD Desktop phase M2 (Wayland server) — twenty-fifth slice (real EGL/Wayland client on the QEMU screen) — 2026-12-14

Closed the "weston-simple-egl shows and animates" DoD with an equivalent real
EGL client, because the host has no weston package.  The client renders with
Mesa llvmpipe, commits through Wayland and gets a `presented` event from a real
KMS page flip in the QEMU guest.

- `tools/qemu-egl-client.c` (new, weston-simple-egl style): connects to
  `td-compositor --serve`, maps a 320x240 xdg_toplevel, creates an EGL Wayland
  window surface (`eglGetPlatformDisplayEXT`/`eglCreatePlatformWindowSurfaceEXT`
  with fallbacks), renders 30 animated GLES2 clears with `eglSwapBuffers`
  (one commit per frame), and requests `wp_presentation` feedback before the
  first swap.  Exits 0 only when all frames rendered, `presented` arrived and
  `wl_display_get_error()` is 0.
- `tools/qemu-m1-guest.sh`: builds the client with wayland-scanner (xdg-shell +
  presentation-time) and EGL/GLES pkg-config, stages it plus
  `libEGL_mesa`/glvnd vendor json/`swrast_dri.so`/`libgallium` and their
  dependencies, sets `LIBGL_DRIVERS_PATH=/usr/lib64/dri` and
  `MESA_LOADER_DRIVER_OVERRIDE=llvmpipe`, then runs it against
  `--serve --scanout` and prints the client rc and page-flip count.
- The client lives outside `modules/`, so it is never linked into TD and does
  not affect `check-deps`.

Evidence — fixture (this host, headless compositor, repeatable):

- `egl-client: GL_RENDERER=llvmpipe (LLVM 22.1.8, 256 bits) GL_VERSION=OpenGL
  ES 3.2 Mesa 26.2.7`, `frames=20/20 presented=1 protocol_error=0`, rc=0.

Evidence — QEMU/virtio-gpu + lavapipe (real guest, log
`/tmp/qemu-m2-egl7.log`):

- `scanout: 1280x800 on Virtual-1 (75 Hz, 13333333 ns refresh)` and
  `first page flip`; `egl-client: frames=30/30 presented=1
  protocol_error=0`, rc=0; on shutdown `3 page flip(s)`.
- Mesa logs `MESA-EGL: warning: egl: failed to create dri2 screen` and
  `ZINK: failed to load libvulkan.so.1`, then falls back to llvmpipe
  successfully.

Evidence — real hardware on this runner: no on-screen EGL run; GNOME still holds
DRM master.  The on-screen claim here is QEMU only.

`make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32 artifacts,
allow-ABI only)` (no module changes in this slice).

Caveat: Chromium `--ozone-platform=wayland` end-to-end remains the last M2 DoD
item; the TMB closure is 702 MiB and has not been staged into the guest yet.

## TD Desktop phase M2 (Wayland server) — twenty-fourth slice (integration + FD-leak gate) — 2026-12-14

Closed the M2 "no protocol error / FD leak when a client disconnects" DoD with a
multi-client gate, and found a real teardown crash while writing it.

- `libtd-wayland/tests/test-wayland-integration-leak.c` (new): one server with
  every M2 global and three real clients at once — target (shm + presentation +
  DnD drop), source (shm + wl_data_source/start_drag) and GPU (shm or a real
  `/dev/udmabuf` dma-buf through linux-dmabuf + presentation).  The parent moves
  the pointer over the target, runs a real drop, drives the loop and reports
  page flips.  Asserts: every client saw no `wl_display` error and exited 0,
  drop/finished = 1, presented >= 2, all window/data objects released, and
  `/proc/self/fd` returns to its pre-client count (12 -> 12).
- Bug found and fixed: `td_wl_dnd_offer_destroyed()` ran during
  `wl_client_destroy()` and posted `dnd_finished`/`leave` back to the dying
  client, crashing in `wl_resource_post_event` (core dump showed
  dnd_end -> data_offer_resource_destroy -> wl_client_destroy).  The hook now
  clears the session without events when the offer and source share the dying
  client, and never sends `leave` to the offer's dying device.
- `libtd-wayland/probe/td-wayland-probe.c` (new): a real client for the QEMU
  gate — xdg toplevel + shm commit + presentation feedback, waits for
  `presented`, checks the protocol error state and prints nsec/refresh/fd.
- `tools/module-build.sh`: diagnostic probes may use `test-pkgconfig`
  (libwayland-client) without linking it into the library.
- `tools/qemu-m1-guest.sh`: stages the probe, runs `td-compositor --serve
  --scanout`, executes the probe 3x, and compares the compositor's
  `/proc/<pid>/fd` count before/after.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-integration-leak` PASS; `libtd-wayland` 29 PASS x5 (including
  the previously cras-prone DnD teardown).
- `make verify` exit 0: 27 modules, **217 tests**, `check-deps: OK (32
  artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (real guest, log `/tmp/qemu-m2-it.log`):

- `scanout: first page flip on Virtual-1 1280x800`, then for i=1..3:
  `wayland-probe: ok presented nsec=... refresh=13333333 fds=4` rc=0.
- `compositor fds before clients: 17` / `after clients: 17`,
  `4 page flip(s)`, `integration gate: PASS`.  This is a real client commit ->
  composite -> KMS flip -> `wp_presentation.presented` round trip.

Evidence — real hardware on this runner: not exercised for scanout; GNOME still
holds DRM master.  No on-screen hardware result is claimed.

Caveat: weston-simple-egl and Chromium end-to-end remain the M2 DoD gaps.

## TD Desktop phase M2 (Wayland server) — twenty-third slice (presentation-time on real vblank) — 2026-12-14

Replaced the synthetic 60 Hz presentation clock with the KMS page-flip vblank
timestamp: a feedback from a buffer commit is now deferred until the frame that
contains it has actually been flipped, then answered with the kernel
`drm_event_vblank` time and the mode's refresh period.

- `libtd-render/src/td-kms.{h,c}`: new `td_kms_wait_flip_time()` returns the
  kernel vblank timestamp (CLOCK_MONOTONIC ns from tv_sec/tv_usec);
  `td_kms_wait_flip()` delegates to it.
- `libtd-render/src/td-scanout.{h,c}`: the target stores `last_flip_ns` and
  exposes `td_scanout_target_last_flip_ns`/`_refresh_ns`/`_vrefresh`; pure
  `td_scanout_refresh_ns(vrefresh)` (0 -> 60 Hz fallback).
- `libtd-wayland`: `td_wl_server_presentation_use_scanout()` switches feedback
  to deferred mode; buffer-commit feedbacks are queued on
  `presentation_pending`, and `td_wl_server_presentation_page_flipped(tv_nsec,
  refresh_ns, seq)` sends `presented` with those exact values and destroys the
  feedback resource.  No-buffer commits still get `discarded` immediately, and
  headless servers keep the synthetic clock.  New
  `td_wl_server_presentation_vblank_count()`.
- `td-compositor --serve --scanout`: binds the scanout clock before the loop and
  reports every successful flip to the presentation path; startup now prints
  the mode, Hz and refresh period.
- `libtd-wayland/tests/test-wayland-presentation-scanout.c` (new, real client):
  commit with a buffer does not present; an explicit `page_flipped(1234 s /
  567890123 ns / 16666667 ns / seq 7)` produces `presented` with exactly those
  values (flags VSYNC) and updates `last_presentation`; a detach commit still
  discards; clean teardown.
- `libtd-render/tests/test-scanout.c`: refresh helper cases (60/75/0 Hz) and
  NULL getters.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-presentation-scanout` PASS x5; `libtd-wayland OK (28)`;
  `libtd-render OK (8)`.
- `make verify` exit 0: 27 modules, **216 tests**, `check-deps: OK (31
  artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (real guest, log `/tmp/qemu-m2-pres.log`):

- `scanout: 1280x800 on Virtual-1 (75 Hz, 13333333 ns refresh)`,
  `scanout: first page flip on Virtual-1 1280x800`, `1 page flip(s)`, rc=0 —
  i.e. the compositor's presentation path is driven by the real flip timestamp
  source (the guest has no feedback client; the defer/presented behaviour is
  covered by the fixture above).

Evidence — real hardware on this runner (recorded, not a pass claim):

- `td-compositor --serve --scanout` still exits 3 with
  `scanout found no drivable output (rc=-3); is another display server DRM
  master?`; no DRM master was taken.

Caveat: presentation `seq` is the flip counter supplied by the compositor, the
mode is not restored on exit, and Chromium end-to-end remains open.

## TD Desktop phase M2 (Wayland server) — twenty-second slice (composited frame → KMS page-flip) — 2026-12-14

Put the composited scene on a real display: `td-compositor --serve --scanout`
composites the window scene with `td_vkcomp`, converts the BGRA8 frame and
page-flips it through KMS, waiting for each vblank.  Realised end to end in the
QEMU/virtio-gpu + lavapipe guest; the development host is still blocked by
GNOME holding DRM master (not stolen, per plan §7).

- `libtd-render/src/td-scanout.{h,c}`: new `td_scanout_target` presenter —
  `open` (open card → enumerate/choose output+mode → two CREATE_DUMB+MAP_DUMB
  XRGB8888 buffers → ADDFB2 each → SETCRTC), `present` (BGRA8 rows converted to
  XRGB8888, black margins, PAGE_FLIP(EVENT) + WAIT_FLIP, front-buffer swap),
  `close`, and width/height/output/flip-count getters.  Pure helpers
  `td_scanout_pitch` (overflow guard) and `td_scanout_convert_row`.
- `libtd-render/probe/td-scanout-probe.c` (new): `--card PATH --flips N`
  presents red/green/blue frames and exits 0 only when every flip completed.
- `libtd-wayland`: `td_wl_server_composited_pixels()` exposes the last
  composite as tightly-packed BGRA8 + size/stride for scanout.
- `td-compositor/src/main.c`: `--serve --scanout [--card PATH]` opens the
  target (scans `/dev/dri/card0..9` when no card is given), adds a 16 ms timer,
  recomposites only when `td_wl_server_commit_count()` changed, presents, and
  reports the first flip + total flips; a target that cannot open makes the
  program exit 3 instead of serving a half-initialised display.
- Tests: `libtd-render/tests/test-scanout.c` gained pitch/overflow,
  BGRA→XRGB conversion, NULL-handle and missing-card open cases;
  `td-compositor/tests/test-compositor-serve.c` gained a real exec case where
  `--serve --scanout --card /nonexistent/...` must exit 3.

Evidence — fixture (repeatable), all PASS:

- `test-scanout` PASS, `test-compositor-serve` 3 PASS; module runs:
  `libtd-render OK (8)`, `td-compositor OK (3)`, `libtd-wayland OK (27)` x5.
- `make verify` exit 0: 27 modules, **215 tests**, `check-deps: OK (31
  artifacts, allow-ABI only)`.

Evidence — QEMU/virtio-gpu + lavapipe (real guest, not fixture; log
`/tmp/qemu-m2-scanout2.log`):

- `td-render-probe --list`: `Virtual-1 id=41 crtc=40 1280x800@75`.
- `td-scanout-probe --card /dev/dri/card0 --flips 3`:
  `scanout: /dev/dri/card0 1280x800 output=Virtual-1` / `flips=3`, rc=0.
- `td-compositor --serve --scanout`:
  `scanout: first page flip on Virtual-1 1280x800` then
  `scanout: 1 page flip(s)`, clean shutdown, rc=0.

Evidence — real hardware on this runner (recorded, not a pass claim):

- `td-compositor --serve --scanout` → `scanout found no drivable output
  (rc=-3); is another display server DRM master?` exit 3.  GNOME keeps DRM
  master; no mode was changed and no on-screen result is claimed.

Caveat: the previous CRTC mode is not restored on exit, presentation-time still
uses synthetic timestamps (not the page-flip vblank), scanout copies pixels into
a dumb buffer rather than flipping a Vulkan image, and Chromium end-to-end is
still open.

## TD Desktop phase M2 (Wayland server) — twenty-first slice (drag-and-drop) — 2026-12-14

Completed the data-device protocol with a real drag-and-drop session, so
Chromium/toolkits can drag text/URIs between windows.

- `libtd-wayland/src/td-wl-data-device.c`: `wl_data_device.start_drag` now runs
  a session — the server picks the `wl_data_device` of the window under the
  pointer, creates a `wl_data_offer` there and drives
  `enter`/`motion`/`leave`/`drop` as the pointer moves.  The source receives
  `target` (on accept), `action` (negotiated COPY/MOVE/ASK from the two
  action masks), `dnd_drop_performed`, `dnd_finished` (offer.finish) and
  `cancelled` (no target / source or origin surface died).  Releasing the
  button drops when a target exists, otherwise cancels.
- Offer creation is shared with the clipboard path (`data_offer_create`);
  selection behaviour is unchanged.
- Offers are not destroyed by the server mid-session: doing so recycled the
  server-allocated object id while the client's proxy still held it, which the
  client rejected as "not a valid new object id".  The target owns the resource
  and destroys it (after finish/leave), as real toolkits do.
- `libtd-wayland/src/td-wl-input.c` feeds motion/buttons to the drag;
  `td-wl-core.c` cancels a drag whose origin/icon surface is destroyed.
- Public API: `td_wl_server_drag_start_count`, `_enter_count`, `_motion_count`,
  `_leave_count`, `_drop_count`, `_finished_count`, `_cancel_count`,
  `_action_count`, `td_wl_server_drag_info`.
- `libtd-wayland/tests/test-wayland-dnd.c` (new, two real clients): enter +
  mime/source_actions, action negotiation = COPY, motion, drop, real payload
  through `wl_data_source.send`, `dnd_finished` + action to the source, and a
  second drag moved off-screen that must reach the source as `cancelled`; clean
  teardown with no leftover windows/offers/sources/devices.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-dnd` PASS; ran the module 5x: 27 PASS each time.
- `make verify` exit 0: 27 modules, **215 tests**, `check-deps: OK (30
  artifacts, allow-ABI only)`.
- `make asan` cannot run on this host: no ASan runtime (gcc lacks
  `libasan.so.8`, clang lacks `libclang_rt.asan`).  This is an environment
  limitation, not a new-code result.

Caveat: the drag icon is tracked but not composited, there is no cross-output
DnD, and no real display/scanout.

## TD Desktop phase M0 (Foundations) — 2026-12-10

TD (TMOS Desktop) started under `App/TD/`. M0 lays the modular foundation and its
DoD was verified end-to-end with `make verify` (build → unit tests → tool
negative tests → allow-ABI check).

- Structure created: `App/TD/{Makefile,versions.json,tools/,tests/,docs/contracts/}`
  and `App/TD/modules/<module>/{Version,module.conf,build.sh,pack.sh,update.sh,src/,tests/}`
  for all 18 modules (9 lib + 9 prog).
- Contracts locked and documented in `App/TD/docs/contracts/`: `module-conf.md`,
  `abi.md` (soname + `td_module_guard` / `TD_MODULE_ABI_MAGIC`), `dbus.md`
  (`th.tmos.TD.<Name><Version>`), `config.md` (`runtime/config/td/<module>/td-<module>.conf`).
- `libtd-core` implemented: epoll loop (timerfd/signalfd/eventfd), leveled log,
  error table, string/number utils, module/ABI guard — with unit tests.
- `libtd-config` implemented: parse/serialize, get/set/unset, deterministic save,
  change notification (keyed + wildcard), and it guards `libtd-core` ABI at
  `td_config_new()`.
- Tooling: `validate-module-conf.sh` (rejects missing dep / cycle / duplicate
  provides), `check-deps.sh` (ldd-based allowed-ABI enforcement), plus
  `module-build.sh`/`module-test.sh`/`module-pack.sh`/`module-update.sh` and
  topologically ordered `build-all.sh`/`run-all-tests.sh`.

Evidence (this runner — build/fixture only, no hardware):

- `make verify` exit 0: 18 modules built; `run-all-tests: OK (18 modules)`;
  tool tests `PASS` for missing dep, cycle, forbidden lib (`libcairo`),
  update install, and version-pin mismatch; `check-deps: OK (18 artifacts,
  allow-ABI only)`.
- Compiler: gcc 16.2.1; all sources `-std=c17 -Wall -Wextra -Werror`.

This is a source/build-tree result. No display, GPU, DRM/KMS or target-hardware
behavior is claimed at M0 (that starts at M1).

## TD Desktop phase M1 (Bring-up) — first slice — 2026-12-10

Started M1 with the hardware-independent parts plus a real card probe.

- `libtd-render` now has `td-drm.{h,c}`: our own small DRM/KMS UAPI mirrors
  (no libdrm) with `td_drm_open_card`/`td_drm_enumerate` (raw
  `DRM_IOCTL_MODE_GETRESOURCES`/`GETCONNECTOR`/`GETENCODER`) and pure
  `td_drm_pick_mode`/`td_drm_select_output`/`td_drm_choose_output`.
- `td-icd.{h,c}`: Vulkan ICD discovery by direct `dlopen` of
  `libvulkan_radeon/intel/lvp` and resolving `vk_icdGetInstanceProcAddr`
  (no Vulkan loader linked).
- Probe tool `libtd-render/build/td-render-probe` (`--icd`, `--list`) as an M1
  deliverable; `module-build.sh` now builds `probe/*.c` into extra binaries.

Evidence — fixture (repeatable, no hardware needed):

- `td-drm` selection fixtures pass: preferred-vs-resolution, highest-refresh,
  skip disconnected / mode-less connectors, CRTC fallback, empty table.
- `td-icd` passes with a mock ICD built from `tests/aux/vk_mock.c`: bad paths
  rejected, good ICD loads and resolves the symbol, candidate skipping works.
- `make verify` exit 0 (19 artifacts); `check-deps: OK (19 artifacts,
  allow-ABI only)`.

Evidence — real hardware on this runner (recorded, not a pass claim):

- `/dev/dri/card1` enumerated: **0 connectors, 5 CRTCs**; no drivable connected
  output on this node, so no display was mode-set or drawn. `card1`/`renderD128`
  are this machine's nodes only (paths are re-enumerated per machine).
- ICD candidates `libvulkan_radeon.so`, `libvulkan_intel.so`, `libvulkan_lvp.so`
  all dlopen+resolve on this host.

Remaining M1 DoD (not attempted, needs a machine with a connected display):
mode-set/page-flip, Vulkan instance/device + dmabuf scanout, `libtd-input`
(evdev/logind/TTY switch), 60 Hz on AMD RX 6600 / Intel N100 / QEMU, and the
ASan/valgrind leak run. No 60 Hz or "display driven" result is claimed.

## TD Desktop phase M1 (Bring-up) — second slice — 2026-12-10

Added the modeset/page-flip builders, the Vulkan instance bootstrap, the evdev +
seat + VT input layer, and a compositor bring-up dry run.

Added to `libtd-render`:

- `td-kms.{h,c}`: `td_kms_fill_addfb2` (pure ADDFB2 request builder), raw
  `ADDFB2`/`RMFB`/`PAGE_FLIP` ioctls, and `td_flip_state_{init,begin,complete}`
  (pure one-in-flight flip state machine). Vulkan formats/planes feed these.
- `td-vulkan.{h,c}`: `td_vk_load`/`td_vk_create_instance`/
  `td_vk_enumerate_physdevs`/`td_vk_destroy_instance` over a dlopen'd ICD
  (`vkGetInstanceProcAddr`), plus `td_vk_get_queue_family_props`,
  `td_vk_get_phys_memory`, pure `td_vk_pick_graphics_family` /
  `td_vk_pick_memory_type`, and `td_vk_create_device`/`td_vk_destroy_device`
  (logical device + one graphics queue).  No Vulkan loader linked.
- `td-scanout.{h,c}`: pure `td_scanout_pick_modifier` (prefer LINEAR, else first
  valid) and `td_scanout_buffer_to_fb` (dmabuf descriptor -> `td_kms_fb`), plus
  `td_kms_prime_fd_to_handle` (PRIME dma_buf fd -> GEM handle).  Also fixed the
  `DRM_IOCTL_MODE_RMFB` command number (0xAF) while adding the PRIME ioctl.
- Probe gained `--vk` (create instance, count physical devices, create device).

Added to `libtd-input`:

- `td-evdev.{h,c}`: pure `td_evdev_parse` (raw `struct input_event` decode),
  `td_evdev_classify`, `td_evdev_scan` (sorted `eventN` under `/dev/input`),
  `td_evdev_open`, and the `td_keymap_us_char`/`td_keymap_us_name` US map.
- `td-seat.{h,c}`: pure seat state machine (released/active/paused with
  acquire/release/pause/resume + counters) — the policy logind will drive.
- `td-vt.{h,c}`: `td_vt_parse_number` (pure) plus VT/KD ioctls
  (`KDSETMODE`/`KDGETMODE`, `VT_ACTIVATE`/`VT_WAITACTIVE`, `VT_OPENQRY`).
- Probe `td-input-probe` (`--list`, `--read <dev> [ms]`).

`td-compositor` now performs a real bring-up dry run: seat acquire → DRM
enumerate + output selection → Vulkan instance + physdev count → evdev scan →
seat release, stopping before scanout when no output is drivable.

Evidence — fixture (repeatable, no hardware needed), all PASS:

- `test-kms`: ADDFB2 valid/invalid descriptors, multi-plane, flip state machine
  (busy, drift/dropped completions).
- `test-scanout`: modifier choice (linear wins, skip invalid, empty), dmabuf
  descriptor -> `td_kms_fb` -> ADDFB2 request, bad-input guards.
- `test-vulkan`: mock ICD (`tests/aux/vk_mock2.c`) — load, create instance,
  enumerate physdevs, cap-smaller-than-total, queue-family pick (skips
  compute-only / zero-queue), memory-type pick (prefers device-local, flag
  filtering), create device + queue, destroy/unload.
- `test-evdev`: decode 3 events, truncation on cap, trailing partial record
  ignored, classify, scan filter+sort (`event0/event10/event2`), US keymap.
- `test-seat`: all legal/illegal transitions, NULL guards, state names.
- `test-vt`: `td_vt_parse_number` cases + bad-fd guards.
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)`,
  `check-deps: OK (20 artifacts, allow-ABI only)` (two probes added).

Evidence — real hardware on this runner (recorded, not a pass claim):

- `td-compositor` bring-up exits 0: `seat: active`; `/dev/dri/card1` reports 5
  CRTCs but 0 connected outputs (no scanout attempted); Vulkan instances OK on
  radeon (1 physdev) and lvp (1 physdev), intel (0 physdev), and a logical
  device + graphics queue is created on radeon and lvp; `/dev/input` has 20
  event nodes but 0 are openable by this unprivileged user.
- New M1 `td-vulkan` code creates real `VkInstance`s and `VkDevice`s against
  lvp/radeon on this host.

Still open for M1 (needs a machine with a connected display / privileges):
Vulkan device+queue, image allocation with DRM format modifier, dmabuf export +
ADDFB2 + page-flip on screen, Thai keymap, logind D-Bus transport, 60 Hz on
AMD RX 6600 / Intel N100 / QEMU, ASan/valgrind leak run. No display-driven or
60 Hz result is claimed.

## TD Desktop phase M1 (Bring-up) — third slice (Vulkan image + dmabuf scanout) — 2026-12-10

Added the `VkImage` -> dma_buf export path and wired it through ADDFB2,
legacy `SETCRTC` modeset, and `PAGE_FLIP`.

Added to `libtd-render`:

- `td-vkimage.{h,c}`: `td_vk_create_scanout_image` creates a `VkImage` with
  `tiling = DRM_FORMAT_MODIFIER_EXT`, a `VkImageDrmFormatModifierListCreateInfoEXT`
  modifier list, and `VkExternalMemoryImageCreateInfo` (dma_buf); picks a memory
  type; allocates with `VkExportMemoryAllocateInfo` + `VkMemoryDedicatedAllocateInfo`;
  binds; exports via `vkGetMemoryFdKHR`; reads stride/offset from
  `vkGetImageSubresourceLayout` and the actual modifier from
  `vkGetImageDrmFormatModifierPropertiesEXT`.  `td_vk_scanout_to_buffer` bridges
  to `td_scanout_buffer`.  Vulkan ABI struct layouts were cross-checked against
  the system `vulkan_core.h`.
- `td-kms.{h,c}`: added `td_kms_fill_modeinfo` (pure `td_drm_mode` ->
  `drm_mode_modeinfo`) and `td_kms_set_crtc` (legacy `DRM_IOCTL_MODE_SETCRTC`).
  `td_drm_mode` now carries the full timing (hsync/vsync/total).
- Probe gained `--scanout` (create+export a scanout image per ICD).
- `td-compositor` now has a `try_scanout()` step: find a drivable output, open a
  Vulkan device with the export extensions, create+export the image, PRIME-import
  into DRM, `ADDFB2`, `SETCRTC`, then `PAGE_FLIP` + vblank wait.

Evidence — fixture (repeatable, no hardware needed), all PASS:

- `test-vkimage`: format->fourcc mapping, extension list, and full
  create-export-destroy against `tests/aux/vk_mock2.so` (which now models
  `vkCreateImage`/`vkGetImageMemoryRequirements`/`vkAllocateMemory`/
  `vkBindImageMemory`/`vkGetMemoryFdKHR`/`vkGetImageSubresourceLayout`/
  `vkGetImageDrmFormatModifierPropertiesEXT`); asserts the image feeds
  `td_scanout_buffer` -> `td_kms_fb` -> ADDFB2 request.
- `test-kms`: added modeinfo expansion cases.
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)` (37 tests),
  `check-deps: OK (20 artifacts, allow-ABI only)`.

Evidence — real hardware on this runner (recorded, not a pass claim):

- `td-render-probe --scanout`: `libvulkan_radeon.so` and `libvulkan_lvp.so` both
  create+export a real scanout image — `fourcc=0x34325241` (ARGB8888),
  `stride=7680`, real dma_buf fd returned; `libvulkan_intel.so` exposes no
  physical device on this host.
- `td-compositor`: `scanout: no drivable connected output; modeset/pageflip not
  attempted` (`/dev/dri/card1` has 5 CRTCs but 0 connected connectors).  No
  `SETCRTC`/`PAGE_FLIP` result is claimed on this host.
- `libtd-render.so.1` exports 41 `td_*` symbols and 0 non-`td_*` symbols.

Still open for M1: driving the modeset/page-flip on a machine with a connected
display (AMD RX 6600 / Intel N100 / QEMU), Thai keymap, logind D-Bus transport,
and the ASan/valgrind leak run. No display-driven or 60 Hz result is claimed.

## TD Desktop phase M1 (Bring-up) — fourth slice (Thai Kedmanee keymap) — 2026-12-10

Completed the pure keyboard-layout layer in `libtd-input`.

- `td-evdev.{h,c}`: replaced the range-based US-only mapping with one key table
  keyed by Linux input code carrying four glyph planes (US unshifted/shifted,
  Thai unshifted/shifted).  Added:
  - `td_keymap_char(code, shift, layout)` returning a **Unicode code point**,
  - `td_keymap_layout` / `td_keymap_layout_name` / `td_keymap_layout_parse`
    (`us`, `thai|th`, case-insensitive),
  - `td_utf8_encode(cp, out, cap)` (1–4 bytes, rejects surrogates and >U+10FFFF),
  - `td_keymap_us_char` kept as an ASCII wrapper over the new table.
- The Thai column is the standard **Kedmanee** layout, transcribed from X11's
  `xkb/symbols/th` "basic".  X11 Thai keysyms are `0x0D01..0x0DF9`; they map to
  Unicode `U+0E01..U+0E5x` by a fixed `+0x60` offset (verified against
  `keysymdef.h`), so the table stores the Unicode values directly.
- `td-input-probe` gained `--keymap [us|thai]`, which prints the full first
  keyboard row plane as UTF-8.

Evidence — fixture (repeatable), all PASS:

- `test-keymap-thai` (new): layout name/parse; US plane unchanged; 24 Thai
  Kedmanee assertions spanning every physical row incl. shifted planes
  (e.g. `d`→ก U+0E01, `a`→ฟ, `z`→ผ, `j`→่/๋, `q`→ๆ/๐, `1`→ๅ/+, `` ` ``→_/%,
  `\`→ฃ/ฅ, `o`→น/ฯ, `/`→ฝ/ฦ); UTF-8 byte fixtures (ก→`E0 B8 81`,
  ๅ→`E0 B9 85`, 2/4-byte boundaries, surrogate/max rejection, small buffer);
  and an invariant loop over all key codes 1–255 in both layouts that every
  mapped glyph is UTF-8 encodable.
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)` (31 tests),
  `check-deps: OK (20 artifacts, allow-ABI only)`.
- `td-input-probe --keymap thai` prints the Kedmanee rows as real UTF-8 on this
  host (no hardware needed).

Still open for M1: modeset/page-flip on a connected display, logind D-Bus
transport, 60 Hz, and the ASan/valgrind leak run.

## TD Desktop phase M1 (Bring-up) — fifth slice (D-Bus wire codec) — 2026-12-10

Started the logind transport at its foundation: a self-contained D-Bus wire
marshaller in `libtd-dbus` (no libdbus, per the plan).

- `td-msg.{h,c}`:
  - `td_dbus_writer` / `td_dbus_reader` with spec-correct alignment and
    little-endian scalars (byte, bool, u16/u32/u64), strings/object paths
    (`u32` length + bytes + NUL) and signatures (`u8` length + bytes + NUL).
  - `td_dbus_build_message`: fixed 12-byte header + header-fields array
    (`a(yv)`, length patched at offset 12) + 8-byte-aligned body.  Emits
    PATH/INTERFACE/MEMBER/DESTINATION/SIGNATURE in canonical order.
  - `td_dbus_parse_message`: validates endianness/version, walks the field
    array by variant type, extracts path/interface/member/error-name/
    destination/sender/signature, `REPLY_SERIAL` and `UNIX_FDS`, and locates
    the body (`body_offset` + `body_len`).
- `td-dbus.h` now exposes `td-msg.h`, so the codec is part of the module API.

Evidence — fixture (repeatable), all PASS:

- `test-dbus-msg` (new): builds the canonical `Hello` method call and asserts
  the fixed-header bytes and first field (`PATH`=`o` at offset 16 with the
  right length/bytes); parses it back; a `TakeControl` call with an `s` body
  (`seat0`) round-trips through body offset/length; a crafted `METHOD_RETURN`
  with `REPLY_SERIAL=42` and a `u` body parses and reads back as `1`;
  alignment of `u32` after a byte; and negative cases (NULL/oversized/bad type,
  short parse, big-endian rejection, zero-capacity reader).
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)` (32 tests),
  `check-deps: OK (20 artifacts, allow-ABI only)`.

Still open for M1: a live bus transport (socket connect + auth handshake +
call/reply matching) and the logind `TakeControl`/`Inhibit`/session plumbing,
plus driving the display on real hardware and the leak run.

## TD Desktop phase M1 (Bring-up) — sixth slice (live D-Bus transport) — 2026-12-10

Implemented the live connection layer on top of the wire codec.

- `td-transport.{h,c}` in `libtd-dbus` (no libdbus):
  - `td_dbus_parse_address`: `unix:path=...` and `unix:abstract=...`, with
    `%XX` unescaping; multiple addresses are handled by taking the first
    `unix:` segment.
  - `td_dbus_connect`: AF_UNIX `SOCK_STREAM|SOCK_CLOEXEC` connect (filesystem
    or abstract namespace), non-blocking fd.
  - `td_dbus_authenticate`: the spec handshake — leading NUL byte →
    `AUTH EXTERNAL <hex-uid>\r\n` → expect `OK <guid>` → `BEGIN\r\n` (the
    server does not send a NUL; "OK ..." is followed directly by messages).
  - `td_dbus_send` / `td_dbus_recv`: whole-message framing with `poll()`
    timeouts. `recv` reads the 16-byte fixed header, derives the body offset
    from the header-field length (8-aligned) and reads exactly one message;
    rejects big-endian, over-128 MiB and too-small buffers.
  - `td_dbus_next_serial` (never 0, wraps to 1) and default address helpers
    (`DBUS_SYSTEM_BUS_ADDRESS` / `DBUS_SESSION_BUS_ADDRESS`).
- `td-dbus-probe`: connects, authenticates and sends `org.freedesktop.DBus.Hello`,
  printing the daemon GUID and the assigned unique name.
- `td-dbus.h` exposes the transport header; `module.conf` degrade-note updated.

Evidence — fixture (repeatable), all PASS:

- `test-dbus-transport` (new): address parsing (path/abstract/percent-escape/
  rejected tcp); a socketpair mock bus that serves `OK <guid>` while the test
  asserts the client sent exactly `NUL + AUTH EXTERNAL <hex> + BEGIN`; a Hello
  call whose bytes the peer reads back verbatim; a crafted `METHOD_RETURN`
  (`REPLY_SERIAL`, `s` body `"td"`) read by `td_dbus_recv` and parsed; too-small
  buffer rejection; serial wrap (`0xFFFFFFFF` → `1`); clean EOF error; missing
  socket path failure; default addresses non-NULL.
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)` (33 tests),
  `check-deps: OK (21 artifacts, allow-ABI only)`.

Evidence — real buses on this runner:

- `td-dbus-probe`:
  - session `unix:path=/run/user/1000/bus`: connected, guid
    `9285bf42...`, `Hello` reply `type=2 reply_to=1 sig="s"` → unique name
    `:1.138`;
  - system `unix:path=/run/dbus/system_bus_socket` (the logind bus): connected,
    guid `ea0f1777...`, `Hello` reply → unique name `:1.148`.
  This proves connect + EXTERNAL auth + call/reply matching against the real
  daemons; no logind method (`TakeControl`/`Inhibit`) is claimed yet.

Still open for M1: logind method calls + signals (needs array/dict marshalling),
driving the display on real hardware, 60 Hz, and the leak run.

## TD Desktop phase M1 (Bring-up) — seventh slice (containers + logind queries) — 2026-12-10

Added container marshalling and the first real logind calls.

- `td-msg.{h,c}`:
  - `td_dbus_w_array_open/close` (UINT32 length patched on close, element
    alignment), `td_dbus_w_struct_begin`, `td_dbus_w_dict_entry_begin`,
    `td_dbus_w_variant_header`; symmetric readers `td_dbus_r_array_open`
    (returns the data end), `td_dbus_r_struct_begin`,
    `td_dbus_r_dict_entry_begin`, `td_dbus_r_variant_header`.
  - `td_dbus_type_alignment` (natural alignment of every basic/container type).
  - `td_dbus_build_reply` (METHOD_RETURN/ERROR with REPLY_SERIAL) via a shared
    `build_envelope`, which now also emits ERROR_NAME/SENDER/REPLY_SERIAL.
- `td-transport.{h,c}`: `td_dbus_hello` (send `Hello`, return the unique name)
  and `td_dbus_call` (send a method call, skip interleaved signals/other
  replies, return the matching `REPLY_SERIAL` reply).
- `td-logind.{h,c}`: `td_logind_capability`/`_can_suspend`/`_can_poweroff`
  (parse the `s` answer into `yes`/`no`/`na`/`challenge`),
  `td_logind_parse_sessions` (pure `a(susso)` parser) and
  `td_logind_list_sessions`.
- `td-dbus-probe --logind`: system bus → Hello → CanSuspend/CanPowerOff/
  ListSessions.  `td-dbus.h` exposes the logind header; `module.conf`
  degrade-note updated.

Evidence — fixture (repeatable), all PASS:

- `test-dbus-containers` (new): `au` round-trip (length patched to 12),
  `as` strings, `a{sv}` with string and uint32 variants, a struct, a
  `METHOD_RETURN` envelope with REPLY_SERIAL/destination, and the alignment
  table.
- `test-logind` (new): pure `a(susso)` parse of two sessions (id/uid/user/seat/
  path), too-small-buffer and truncated-body rejection; a socketpair mock bus
  that pre-serves `OK <guid>`, then for each call pre-queues a reply with the
  expected serial and reads the call back — four capability answers
  (`yes`/`no`/`na`/`challenge`) and one `ListSessions`.
- `make verify` exit 0: 18 modules, `run-all-tests: OK (18 modules)` (35
  tests), `check-deps: OK (21 artifacts, allow-ABI only)`.

Evidence — real logind on this runner:

```
$ td-dbus-probe --logind
logind via system bus: unix:path=/run/dbus/system_bus_socket
  connected: guid=ea0f1777... unique=:1.150
  CanSuspend: yes
  CanPowerOff: yes
  ListSessions: 2 session(s)
    id=2 uid=1000 user=timeandtime seat=seat0
    id=3 uid=1000 user=timeandtime seat=
```

This is real read-only logind over the system bus (capability strings + session
list).  `TakeControl`/`Inhibit` and signal subscriptions are still not wired.

Still open for M1: `TakeControl`/`Inhibit` + PrepareForSleep/Session signals,
driving the display on real hardware, 60 Hz, and the leak run.

## TD Desktop phase M1 (Bring-up) — eighth slice (TakeControl/Inhibit + ASan) — 2026-12-10

Wired the seat state machine to logind and ran the first leak check.

- `libtd-dbus`:
  - `td-transport`: `td_dbus_recv_fds` / `td_dbus_call_fds` receive file
    descriptors via `SCM_RIGHTS` (`recvmsg` + `MSG_CMSG_CLOEXEC`); plain
    `td_dbus_recv`/`td_dbus_call` are now wrappers that discard fds.
  - `td-logind`: `td_logind_take_control(seat, force)` (signature `sb`) and
    `td_logind_inhibit(what, who, why, mode)` (`ssss`) return the `h` fd;
    `reply_take_fd` decodes the UINT32 index and picks the passed fd.
- `libtd-input`:
  - depends on `libtd-dbus`; `td_seat` gained `int control_fd` (init `-1`).
  - `td-seat-logind.{h,c}`: `td_seat_logind_acquire` (TakeControl then
    `td_seat_acquire`), `_release` (close fd then `td_seat_release`) and
    `_inhibit`.  The header is kept out of `td-input.h` so non-logind consumers
    (e.g. `td-compositor`) do not gain a transitive D-Bus dependency.
- `tools/asan-test.sh` + `make asan`: build and run every module test under
  AddressSanitizer with leak detection.  On hosts without a system sanitizer
  runtime, `TD_ASAN_RESOURCE_DIR` points at an existing LLVM resource dir.

Evidence — fixture (repeatable), all PASS:

- `test-logind-control` (new): mock bus pre-serves `OK <guid>`; a TakeControl
  reply is sent with a real `/dev/null` fd via `SCM_RIGHTS` and the returned fd
  is fstat-compared to the original; the client call body is decoded back as
  `seat0`/`force=1`; Inhibit (`ssss`) works the same way; a reply without an fd
  and an empty-signature reply are rejected as `TD_ERR_IO`.
- `test-seat-logind` (new): `td_seat_logind_acquire` -> ACTIVE + `control_fd`
  valid; second acquire is `TD_ERR_BUSY` with no call; `_release` closes the fd
  (`F_GETFD` fails) and marks RELEASED; seat `_inhibit` returns a fd.
- `make verify` exit 0: 18 modules, 37 tests, `check-deps: OK (21 artifacts)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`) exit 0: **37/37 tests PASS**,
  0 leaks/errors.  The run caught a genuine stack-buffer-overflow in
  `libtd-input/tests/test-evdev.c` (`strcat` into a 21-byte `char dir[]`);
  fixed by formatting the cleanup path into a separate buffer and removing the
  temp dir.

Note: the ASan runtime is the existing Chromium LLVM one (no sanitizer package
installed; `valgrind` is absent), so this is a leak/memory-safety check of the
tests + interposed allocator, not a claim about hardware.

Still open for M1: PrepareForSleep/Session signal subscriptions, driving the
display on real hardware (modeset/page-flip/60 Hz), and live seat arbitration.

## TD Desktop phase M1 (Bring-up) — ninth slice (logind signals) — 2026-12-10

Subscribed to logind signals and dispatch them into the seat machine.

- `td-transport`: `td_dbus_add_match` (send `org.freedesktop.DBus.AddMatch`)
  and `td_dbus_next_signal` (read until a SIGNAL arrives, skipping stray
  method replies).
- `td-logind`: `td_logind_subscribe` sends three AddMatch rules
  (`Manager.PrepareForSleep`, `Session.Lock`, `Session.Unlock`);
  `td_logind_next_signal` classifies a signal into
  `TD_LOGIND_SIG_PREPARE_FOR_SLEEP` (+ `boolean`), `_SESSION_LOCK`,
  `_SESSION_UNLOCK` or `_NONE`.
- `libtd-input`: `td_seat_logind_pump` reads one signal and applies it —
  PrepareForSleep(true)/Lock → `td_seat_pause`, PrepareForSleep(false)/Unlock
  → `td_seat_resume`; unknown signals are ignored; a request that would be a
  no-op (already paused/resumed) does not double-count.
- `td-dbus-probe --logind` now also performs the real AddMatch subscription.
- Also fixed a latent header issue: `td-transport.h` now includes `td-msg.h`
  so it can name `td_dbus_message` for `td_dbus_next_signal`.

Evidence — fixture (repeatable), all PASS:

- `test-logind-signal` (new): auth against a socketpair mock bus; the three
  AddMatch calls are queued and their rule bodies read back; PrepareForSleep
  with `b=true`/`b=false` decode to the right kind and boolean; `Session.Lock`
  / `Session.Unlock` classify correctly; an unrelated interface yields
  `TD_LOGIND_SIG_NONE`; NULL guards.
- `test-seat-logind-signal` (new): an ACTIVE seat pauses on PrepareForSleep(true)
  and resumes on false; Lock/Unlock do the same; a repeated sleep signal while
  paused is handled without incrementing `pauses`; an unknown signal leaves the
  state unchanged with `handled=0`.
- `make verify` exit 0: 18 modules, **39 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **39/39 tests PASS**.

Evidence — real system bus on this runner:

```
$ td-dbus-probe --logind
logind via system bus: unix:path=/run/dbus/system_bus_socket
  connected: guid=ea0f1777... unique=:1.152
  CanSuspend: yes
  CanPowerOff: yes
  ListSessions: 2 session(s)
    id=2 uid=1000 user=timeandtime seat=seat0
    id=3 uid=1000 user=timeandtime seat=
  subscribe (PrepareForSleep/Session.Lock/Unlock): ok
```

The AddMatch calls are accepted by the real logind daemon.  No actual sleep
event was triggered (that would suspend the machine), so dispatch is proven by
fixture only.

Still open for M1: driving the display on real hardware (modeset/page-flip/60
Hz) and live seat arbitration against GDM.

## TD Desktop phase M1 (Bring-up) — tenth slice (real-output enumeration/PRIME fixes) — 2026-12-11

Re-examined the M1 hardware DoD on this runner and found the earlier note
"0 connectors" was wrong: `/sys/class/drm/card1-DP-1/status` and
`card1-HDMI-A-1/status` are `connected` and the machine has
`/dev/input/event0..19`.  Chasing why `td-render-probe` still reported **0
connector(s)** uncovered three genuine bugs that made the entire "get on screen"
path impossible on any machine with a connected display:

- **`libtd-render/src/td-drm.c` — `td_drm_enumerate` second `GETCONNECTOR`
  fails with `EFAULT`.**  The first `GETCONNECTOR` returns counts
  (`count_encoders`/`count_props`, e.g. 1) while the list pointers are still
  NULL; reusing that struct for the mode fetch makes the kernel copy the
  non-empty encoder/property lists to NULL → `EFAULT` → every connector is
  skipped and `count_connectors` comes back 0.  Fixed by issuing a **fresh**
  request that asks only for the modes.
- **`libtd-render/src/td-drm.h` — connection-state constants were inverted.**
  We had `DISCONNECTED=1, CONNECTED=2`; the DRM UAPI is `DRM_MODE_CONNECTED=1,
  DRM_MODE_DISCONNECTED=2`.  A really-connected connector was treated as absent.
  Fixed to match the UAPI and added `CHECK_EQ_INT` assertions in `test-drm.c`.
- **`libtd-render/src/td-kms.c` — `struct drm_prime_handle` field order wrong.**
  We mirrored `{fd, handle, flags}`; the kernel UAPI is `{handle, flags, fd}`
  (`/usr/include/drm/drm.h`).  `PRIME_FD_TO_HANDLE` therefore read `fd` from the
  wrong offset and failed always, so a Vulkan-exported dma_buf could never be
  imported for scanout.  Fixed the order and added
  `_Static_assert(sizeof == 12)` + `_Static_assert(offsetof(fd) == 8)`.
- Also filled in the (previously empty) connector **name** from
  `connector_type`+`type_id` so outputs show as `DP-1`/`HDMI-A-1` like sysfs.

Evidence — real hardware on this runner (amdgpu `1002:73FF`, AMD RX 6600; two
monitors connected), recorded, **no modeset performed**:

```
$ td-render-probe --list
/dev/dri/card1: 4 connector(s), 5 crtc(s)
  output DP-1 id=462 crtc=436 1920x1080@60

$ td-render-probe --scanout
  libvulkan_radeon.so  scanout image OK: fourcc=0x34325241 stride=7680 fd=3
  libvulkan_lvp.so     scanout image OK: fourcc=0x34325241 stride=7680 fd=12

$ td-compositor                     # bring-up, non-master (does not steal the display)
seat: active (seat0)
drm: /dev/dri/card1 output DP-1 1920x1080@60 -> modeset+pageflip path available
scanout: fb=508 for DP-1 1920x1080@60; setting mode
scanout: SETCRTC failed (no display driven)
input: 20 device(s), 0 openable
```

The path now reaches a real `ADDFB2` (fb=508) with a PRIME-imported Vulkan
dma_buf; `SETCRTC` fails **only because `gnome-shell` (PID 2323) holds DRM master
on `/dev/dri/card1`** — we deliberately do not force master (plan §7).  Input
devices exist but this unprivileged user cannot open `/dev/input/event*`
(`root:input`), so no key/mouse event is claimed.

Fixture gates after the fixes: `libtd-render` tests 5× PASS (8 each); `make
verify` exit 0, 18 modules, **64 tests**, `check-deps: OK (21 artifacts,
allow-ABI only)`; `make asan` **64/64 PASS**, no leaks.

Still open for M1 (hardware/privilege): an actual modeset + page-flip + 60 Hz
measurement needs DRM master (currently GNOME); input needs access to
`/dev/input`; QEMU/llvmpipe and Intel N100 remain separate machines.

## TD Desktop phase M1 (Bring-up) — eleventh slice (QEMU/llvmpipe gate: real modeset + page-flip) — 2026-12-11

Closed the M1 "actually get on screen" gap on a **root-free QEMU/llvmpipe** path
(the chosen M1 closure route).  Rather than build a full TMOS image, a new tool
boots the **host kernel** in QEMU with a hand-built initramfs so no root and no
`sudo` are needed.

- `App/TD/tools/qemu-m1-guest.sh` (new): stages `/bin/bash` + the dynamic loader
  and every library the TD binaries/lavapipe need (`cp -aL` so symlinks are
  dereferenced — copying them as links made the loader exit 127), the two guest
  modules `virtio_dma_buf.ko` + `virtio-gpu.ko` (decompressed), the lavapipe ICD
  and its dependency closure, and the TD binaries (`td-render-probe`,
  `td-compositor`); writes a guest `/init` (insmod → wait for `/dev/dri` → run
  the probes and the compositor → `sysrq` poweroff with a QEMU-timeout fallback),
  packs `initramfs.cpio.gz` (~69 MB), and runs
  `qemu-system-x86_64 -machine q35,accel=kvm:tcg -cpu host -smp 2 -m 4096
  -kernel /boot/vmlinuz-<ver> -initrd <ramfs> -append "console=ttyS0 rdinit=/init"
  -device virtio-gpu-pci -display none -serial stdio -monitor none -no-reboot
  -net none`.  Flags `--no-run` (build only) / `--keep`; env `KVER`, `TD_QEMU_OUT`
  (default `/tmp/opencode/qemu-m1`), `QEMU_TIMEOUT` (default 180).
- `libtd-render/src/td-kms.{c,h}`: added a **native KMS dumb-buffer** path —
  `td_kms_dumb_create`/`_map`/`_destroy` (`DRM_IOCTL_MODE_CREATE_DUMB` /
  `MAP_DUMB` / `DESTROY_DUMB`, with the `drm_mode_create_dumb`/`_map_dumb`/
  `_destroy_dumb` UAPI mirrors).  `test-kms.c` gains pure argument-validation
  cases (rejected before any ioctl).
- `td-compositor/src/main.c`: the bring-up now fills a gradient into two dumb
  buffers → `ADDFB2` each → `SETCRTC` on the first → page-flip to the second and
  waits for the vblank.  The Vulkan-dmabuf route is tried first and `PRIME
  import` failure now prints the `errno`; the dumb path runs when the Vulkan
  scanout is unavailable or the import fails.  Extracted `flip_and_wait()` and
  `fill_gradient()` helpers.

Root cause the dumb fallback covers: lavapipe allocates the Vulkan scanout image
and exports a dma_buf successfully (`fourcc=0x34325241 stride=7680 fd=11`) but
`PRIME_FD_TO_HANDLE` on virtio-gpu fails with **`ENODEV`** — llvmpipe is a
software device with no DRM binding, so its buffer cannot be imported.  This is
exactly the risk the M1 doc anticipated ("llvmpipe modifier unsupported →
fallback dumb buffer").

Evidence — QEMU guest (`virtio-gpu` + Mesa llvmpipe; **virtual**, not a real
card), all `rc=0`:

```
[m1] insmod virtio_dma_buf ok
[m1] insmod virtio-gpu ok
[m1] /dev/dri: card0 renderD128
/dev/dri/card0: 1 connector(s), 1 crtc(s)
  output Virtual-1 id=41 crtc=40 1280x800@75
ICD candidates: OK libvulkan_lvp.so
  libvulkan_lvp.so  scanout image OK: fourcc=0x34325241 stride=7680 fd=11
td-compositor 0.1.0 bring-up
seat: active (seat0)
drm: /dev/dri/card0 output Virtual-1 1280x800@75 -> modeset+pageflip path available
vulkan: libvulkan_lvp.so instance OK, 1 physical device(s)
  device OK (graphics family 0)
input: 4 device(s), 4 openable
scanout: PRIME import into DRM failed (No such device)
scanout: native KMS dumb-buffer path
scanout: dumb fb=47 for Virtual-1 1280x800@75; setting mode
scanout: page-flip completed (user_data=1)
```

Fixture gates after the change: `make verify` exit 0, 18 modules, **66 tests**,
`check-deps: OK (21 artifacts, allow-ABI only)`; `make asan` **66/66 PASS**, no
leaks.

Caveat: this proves modeset + page-flip **+ a real vblank event** on a virtual
GPU.  It is **not** evidence of correct pixels or 60 Hz on a physical display,
and it does not run ASan inside the guest.  Still open for M1: AMD RX 6600 and
Intel N100 on a real connected output (needs DRM master), real input events, and
TTY switching.

## TD Desktop phase M3 (Scene graph & WM) — third slice (texture upload + scene→pixels) — 2026-12-11

Closed M3's "not drawn for real" gap: `libtd-widget` now uploads wl_shm textures
and composites a scene into real pixels via `libtd-render`'s transfer compositor.

- `libtd-widget/src/td-texture.c` (new) + API: `td_texture_create_shm` (CPU copy
  of wl_shm pixels; format 0=ARGB8888, 1=XRGB8888; `stride <= 0` packs rows
  tightly as `width*4`), `td_texture_destroy`, `td_texture_{size,shm_format,
  stride,pixels}`.
- `libtd-widget/src/td-scene-render.c` (new) + `td-widget-render.h`:
  `td_scene_build_layers` maps visible nodes in render order onto
  `td_vkcomp_layer`s (textured node → SHM layer with the destination clamped to
  the texture size; coloured node with no texture → SOLID layer; neither →
  skipped), and `td_scene_render` composites the scene into a BGRA8 frame via
  `td_vkcomp_render` (`TD_ERR_NOTFOUND` when the scene is empty/undrawable).
- Header split: `td-widget.h` no longer includes `td-vkcomp.h`.  Including it
  there (as the first cut did) broke the build of every consumer of
  `td-widget.h` that does not link `libtd-render` (`td-trayd`, `td-greeter`,
  `td-lock`, `td-settings`, `td-shell`).  The render API now lives in
  `td-widget-render.h`; only compositing modules include it.
- `libtd-widget/tests/test-scene-render.c` (new): a pure half (layer mapping:
  ordering, clamp, solid vs shm vs skipped) and a real-render half (two
  overlapping textures red/blue → the top colour wins; a green SOLID node; black
  background) run on the real GPU `AMD Radeon RX 6600 (RADV NAVI23)`
  (`software=0`); the render half SKIPs when no ICD exists.

Evidence — fixture + real GPU (repeatable), all PASS:

- `test-scene-render` asserts the pure mapping and the composited pixels on the
  real RADV device.
- Ran `libtd-widget` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **64 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **64/64 tests PASS**, no leaks.

Caveat: this texture path is CPU/SHM upload; dma-buf import already exists in
`libtd-wayland` (`td-wl-composite.c`).  The scene is not yet driven from
`td-compositor`/`--serve`, and there is still no vblank/frame pacing (needs a
real display).  Note: the tenth M1 slice above is what finally let a real output
be selected, which is a prerequisite for M3's eventual on-screen work.

## TD Desktop phase M3 (Scene graph & WM) — fourth slice (window-management policy) — 2026-12-11

Added a window-management policy layer over the scene nodes: the geometry policy a
desktop needs (maximize/restore, half-screen snap, move/resize clamped to a work
area, minimize) plus a most-recently-used focus stack for click-to-focus/alt-tab.

- `libtd-widget/src/td-wm.c` (new) + API in `td-widget.h`: `td_wm_create`/
  `destroy`, `td_wm_set_work_area`/`_work_area`, `td_wm_set_gap`/`_gap`,
  `td_wm_manage`/`_unmanage`/`_is_managed`/`_window_count`, `td_wm_move`/
  `_resize`, `td_wm_maximize`/`_snap_to`/`_restore`/`_snap_state`/
  `_is_maximized`, `td_wm_minimize`/`_is_minimized`, `td_wm_focus`/`_focused`/
  `_focus_next`.
- The work area is inset by `gap` on all sides; maximize fills the inner area and
  snap L/R/T take halves of it.  A manual move/resize clears any snap/maximize
  state and the node is always clamped inside the area.  Snapping/maximizing
  remembers the node's prior geometry so `restore` can return to it.
- Focus raises the node above its layer peers and pushes it to the front of the
  MRU stack; `focus_next` rotates that stack (alt-tab); minimize hides the node
  and drops it from the stack, and `restore`/`focus` bring it back.  All changes
  go through the scene API, so damage tracking is automatic.
- Kept `td-widget.h` free of any new dependency: the WM is pure policy over
  nodes.
- `libtd-widget/tests/test-wm.c` (new): manage/unmanage, move/resize clamping,
  maximize/restore, snap L/R/T incl. gap inset, unsnap-on-move, minimize/restore,
  focus+raise (asserted via render order), alt-tab cycling, and argument
  validation.

Evidence — fixture (repeatable), all PASS:

- `test-wm` covers the policy above; `test-scene`, `test-workspace`,
  `test-scene-render`, `test-widget` still pass.
- Ran `libtd-widget` tests 5x: 5 PASS each time.
- `make verify` exit 0: 18 modules, **65 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **65/65 tests PASS**, no leaks.

Caveat: policy-only — no decoration (borders/shadows), no pointer/keyboard grab,
no layer-shell, no alt-tab UI, no multi-monitor/cursor, and not yet driven from
`td-compositor` or a real vblank.

## TD Desktop phase M3 (Scene graph & WM) — fifth slice (frame clock / vsync pacing) — 2026-12-11

Added the frame-pacing model a compositor needs: a clock that decides *when* to
draw, kept pure over an injected monotonic time base so it is deterministic and
testable without a display or a real vblank.

- `libtd-widget/src/td-frame.c` (new) + API in `td-widget.h`:
  `td_frame_clock_interval_from_hz`, `td_frame_clock_create`/`destroy`,
  `td_frame_clock_set_interval`/`_interval`, `td_frame_clock_start`/`_deadline`,
  `td_frame_clock_should_draw`, `td_frame_clock_present`,
  `td_frame_clock_presented`, `td_frame_clock_skipped`.
- `should_draw` returns 0 until the next deadline, 1 once the deadline has
  passed *and* something is damaged.  With no damage it counts the idle frames it
  skips and advances the deadline past `now`, so a caller never busy-waits on a
  static screen.  `present` schedules the next deadline from `now`, so a long
  stall does not trigger a catch-up burst.
- Kept it a pure model: the caller passes `now_ns`; no dependency on DRM/vblank.
- `libtd-widget/tests/test-frame.c` (new): interval-from-hz, argument
  validation, deadline/roundtrip, draw-when-due-with-damage, skip-when-idle
  counting, no-catch-up-after-stall, present/interval.

Evidence — fixture (repeatable), all PASS:

- `test-frame` covers the pacing model; all other `libtd-widget` tests still
  pass (`test-scene`, `test-workspace`, `test-scene-render`, `test-wm`,
  `test-widget`).
- Ran `libtd-widget` tests 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **66 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **66/66 tests PASS**, no leaks.

Caveat: pacing model only — not yet wired to real DRM vblank/page-flip or the
`td-compositor` event loop, and there is no latency measurement yet.

## TD Desktop phase M3 (Scene graph & WM) — sixth slice (window decoration geometry) — 2026-12-11

Added the geometry for TD's own client-side decoration (a title bar + border)
so managed windows can be framed and their title/buttons/edges hit-tested.

- `libtd-widget/src/td-decor.c` (new) + API in `td-widget.h`:
  `td_decor_default_style` (border 1, title 28, button 20), `td_decor_style_valid`,
  `td_decor_content_rect` (frame -> content), `td_decor_frame_rect`
  (content -> frame, the inverse), `td_decor_button_rect` (close/max/min flush to
  the right, close rightmost), and `td_decor_hit` (returns
  `NONE`/`CONTENT`/`TITLE`/`BORDER`/`CLOSE`/`MAXIMIZE`/`MINIMIZE`).
- content = frame inset by `border` on the left/right/bottom plus `title_height`
  on top.  Buttons sit inside the title bar, so they are tested before the title;
  a frame too narrow for the three buttons hides them (`TD_ERR_NOTFOUND`) and the
  row counts as title; an invalid style (negative fields, or a button taller than
  the title bar) is `TD_ERR_INVALID`.
- Pure geometry: no state, no allocation.
- `libtd-widget/tests/test-decor.c` (new): frame/content mapping + inverse,
  placement + vertical centring of the three buttons, hit testing every part and
  outside the frame, undecorated (content == frame), border-only, a too-narrow
  frame (buttons hidden), a tiny frame (w/h clamped to 0), and arg/style
  validation.

Evidence — fixture (repeatable), all PASS:

- `test-decor` covers the geometry above; all other `libtd-widget` tests still
  pass.
- Ran `libtd-widget` tests 5x: 7 PASS each time.
- `make verify` exit 0: 18 modules, **67 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **67/67 tests PASS**, no leaks.

Caveat: geometry/policy only — decoration is not drawn yet (no gradient/border
raster, no button icons), buttons are not wired to close/max/min actions, and
there is no pointer grab for drag/resize.

## TD Desktop phase M3 (Scene graph & WM) — seventh slice (monitor layout / multi-monitor) — 2026-12-11

Added the monitor-layout model for the multi-monitor case: a set of connected
monitors with positions/scales that the compositor feeds hotplug events into and
uses to route nodes and pointers to the right output.

- `libtd-widget/src/td-monitor.c` (new) + API in `td-widget.h`:
  `td_monitor_info` (`id`, `td_rect geometry`, `uint32_t scale`),
  `td_monitor_set_create`/`destroy`, `td_monitor_count`, `td_monitor_add`
  (adds, or **updates in place** when the id already exists — hotplug
  re-enumeration), `td_monitor_remove` (preserves the remaining order),
  `td_monitor_get` (by index), `td_monitor_find` (by id), `td_monitor_at`
  (the monitor containing a global point), and `td_monitor_to_local`
  (global -> monitor-local).
- Bounded capacity (8 monitors): adding a new id past the limit is
  `TD_ERR_NOMEM`; a bad size/scale is `TD_ERR_INVALID`; updating an existing id
  still works when full.
- `libtd-widget/tests/test-monitor.c` (new): add/update/remove (hotplug), lookup
  by index/id, point routing (left/right/off-screen incl. negatives),
  global -> local, capacity + NOMEM, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-monitor` covers the model above; all other `libtd-widget` tests still
  pass.
- Ran `libtd-widget` tests 5x: 8 PASS each time.
- `make verify` exit 0: 18 modules, **68 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **68/68 tests PASS**, no leaks.

Caveat: layout model only — not yet used for rendering/scale or DRM, no
window-migration on unplug, and not wired into `td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — eighth slice (pointer cursor) — 2026-12-11

Added the pointer cursor: pure state (position, hotspot, visibility, a texture
reference) plus an on-top draw path that extends the existing scene compositor.

- `libtd-widget/src/td-cursor.c` (new) + API in `td-widget.h`: `td_cursor_create`/
  `destroy`, `td_cursor_set_texture`/`_texture` (texture not owned),
  `td_cursor_set_position`/`_position`, `td_cursor_set_visible`/`_is_visible`,
  and `td_cursor_rect` (destination = position - hotspot, sized to the texture;
  `TD_ERR_NOTFOUND` when hidden or texture-less).
- `td-widget-render.h`/`td-scene-render.c`: `td_cursor_to_layer` (a visible
  cursor -> SHM layer) and `td_scene_render_with_cursor` (draws the scene then
  the cursor on top; a hidden/empty cursor is skipped).  `td_scene_render` is now
  a wrapper that passes a NULL cursor, so its behaviour is unchanged.
- `libtd-widget/tests/test-cursor.c` (new): state + hotspot rect, layer mapping,
  hiding/clearing the texture, and argument validation.
- Extended `libtd-widget/tests/test-scene-render.c`: on the real GPU (RADV) a
  white cursor drawn over the scene wins inside its rect, and hiding the cursor
  restores the background.

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 9 PASS each time.
- `make verify` exit 0: 18 modules, **69 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **69/69 tests PASS**, no leaks.

Caveat: no themed/client cursor-shape yet, no hide-on-typing, and the cursor is
not wired to real pointer events in `td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — ninth slice (alt-tab switcher) — 2026-12-11

Added the alt-tab switcher model over the WM's MRU stack: snapshot on begin, step
forward/back, and focus the selection on commit.

- `libtd-widget/src/td-switcher.c` (new) + API in `td-widget.h`:
  `td_switcher_create`/`destroy`, `td_switcher_begin`/`next`/`prev`,
  `td_switcher_count`/`_at`, `td_switcher_selection`/`_selected`,
  `td_switcher_is_active`, `td_switcher_commit`, `td_switcher_cancel`.
- Added read-only MRU accessors `td_wm_stack_count`/`td_wm_stack_at` (index 0 =
  most recent) so the switcher can snapshot the order non-destructively (unlike
  `td_wm_focus_next`, which rotates it).
- `begin` snapshots the MRU order and selects the previously-focused window (the
  second entry) so a single step toggles back, or the only window when there is
  one; `next`/`prev` wrap; `commit` calls `td_wm_focus` on the selection and ends
  the session; `cancel` ends without changing focus.
- `libtd-widget/tests/test-switcher.c` (new): the stack accessors, begin/commit,
  next wrapping, prev, the multi-window snapshot, the single-window case, cancel
  leaving focus unchanged, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-switcher` covers the model above; all other `libtd-widget` tests still
  pass.
- Ran `libtd-widget` tests 5x: 10 PASS each time.
- `make verify` exit 0: 18 modules, **70 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **70/70 tests PASS**, no leaks.

Caveat: model only — the switcher popup is not drawn and it is not bound to
keys/Alt+Tab in `td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — tenth slice (workspace transition) — 2026-12-11

Added a transition/animation model for workspace switches — a pure animation
clock over an injected time base that reports a 0..1000 progress from which the
compositor derives slide offsets or cross-fade alphas.

- `libtd-widget/src/td-transition.c` (new) + API in `td-widget.h`:
  `td_transition_kind` (`NONE`/`FADE`/`SLIDE_LEFT`/`SLIDE_RIGHT`),
  `td_transition_create`/`destroy`, `td_transition_start` (duration 0 = instant),
  `td_transition_stop`, `td_transition_kind_of`, `td_transition_active`,
  `td_transition_progress` (permille; a finished animation reports 1000 once then
  clears itself), `td_transition_slide_offsets` (pure outgoing/incoming x), and
  `td_transition_fade_alphas` (pure outgoing/incoming alpha).
- `SLIDE_LEFT` = incoming enters from the right, outgoing exits left; `SLIDE_RIGHT`
  is mirrored; `FADE`/`NONE` slide by 0; `permille` clamps to 1000.
- `libtd-widget/tests/test-transition.c` (new): progress at start/half/999/1000 +
  self-clear, stop mid-flight, zero duration = instant, slide offsets (left/right/
  fade/clamp/NULL), fade alphas (0/mid/1000/clamp), and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-transition` covers the model above; all other `libtd-widget` tests still
  pass.
- Ran `libtd-widget` tests 5x: 11 PASS each time.
- `make verify` exit 0: 18 modules, **71 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **71/71 tests PASS**, no leaks.

Caveat: clock/animation model only — not yet driven from real scene drawing or a
workspace switch in `td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — eleventh slice (interactive pointer grab) — 2026-12-11

Added the pointer grab for interactive move/resize: while a grab is active the
pointer drives the grabbed window (title-bar drag = move, border drag = resize),
with motion taken as a delta from the press point.

- `libtd-widget/src/td-grab.c` (new) + API in `td-widget.h`: `td_grab_kind`
  (`NONE`/`MOVE`/`RESIZE`), `td_grab_create`/`destroy`, `td_grab_begin` (requires
  a managed window), `td_grab_motion`, `td_grab_end`, `td_grab_active`,
  `td_grab_kind_of`, `td_grab_node`.
- Placement still goes through `td_wm_move`/`td_wm_resize`, so work-area clamping
  and snap/maximize clearing apply automatically; resize clamps to a 1px minimum.
- Motion is computed from the original press point (not accumulated), so repeated
  motion events land on the correct geometry.
- `libtd-widget/tests/test-grab.c` (new): begin/end, delta move, motion-relative-
  to-press (non-accumulating), clamping at the work-area edges (move and resize),
  an unmanaged window -> `TD_ERR_NOTFOUND`, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-grab` covers the model above; all other `libtd-widget` tests still pass.
- Ran `libtd-widget` tests 5x: 12 PASS each time.
- `make verify` exit 0: 18 modules, **72 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **72/72 tests PASS**, no leaks.

Caveat: pointer grab only — no keyboard grab, the decoration hit test (title/edge)
is not yet wired to `td_grab_begin`, and it is not driven by real pointer events.

## TD Desktop phase M3 (Scene graph & WM) — twelfth slice (keyboard grab) — 2026-12-11

Added a keyboard grab: while active, key events route to the grab owner instead of
the focused window (menus/modals), keyed by the Wayland serial that created it.

- `libtd-widget/src/td-keygrab.c` (new) + API in `td-widget.h`:
  `td_keygrab_create`/`destroy`, `td_keygrab_begin` (owner + serial),
  `td_keygrab_end` (releases when the serial matches; a stale serial is
  `TD_ERR_INVALID` and leaves the grab in place), `td_keygrab_active`,
  `td_keygrab_owner`, `td_keygrab_serial`, and `td_keygrab_route` (the owner while
  active, else the focused window).
- `libtd-widget/tests/test-keygrab.c` (new): begin/route, end with the matching
  serial, a stale serial ignored, re-grab overwriting owner/serial, no-grab
  pass-through, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-keygrab` covers the model above; all other `libtd-widget` tests still
  pass.
- Ran `libtd-widget` tests 5x: 13 PASS each time.
- `make verify` exit 0: 18 modules, **73 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **73/73 tests PASS**, no leaks.

Caveat: state only — not yet bound to `wl_seat`/real keys in `td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — thirteenth slice (wlr-layer-shell) — 2026-12-11

Added `zwlr_layer_shell_v1` (v4) to `libtd-wayland` so the shell can place
panels, wallpapers and overlays, and wired it into `td-compositor --serve`.

- `libtd-wayland/src/td-wl-layer-shell.c` (new) + protocol XML
  `protocols/wlr-layer-shell-unstable-v1.xml` + API in `td-wayland.h`:
  `td_wl_server_install_layer_shell`, `td_wl_server_layer_surface_count` and
  `_created/_configure/_ack/_mapped/_closed` counts, `td_wl_server_last_layer`,
  `td_wl_server_layer_at`, and the `td_wl_layer_info` struct.
- The layer-surface role lives in `td_wl_surface.layer` (mutually exclusive with
  the xdg role; the xdg path now rejects an already-layered surface).
  `td_wl_layer_on_commit` sends the first configure (size resolved from anchor +
  margins; width/height 0 stretches the anchored axis) and maps geometry when a
  buffer is committed; `td_wl_layer_strip` sends `closed` and releases state.
- Validation: bad anchor bitfield / keyboard-interactivity / layer / ack serial
  post protocol errors.
- `layer_at` hit-tests the top-most surface across overlay -> background.
- Wired into `td-compositor`'s `install_globals`, so `--serve` now advertises
  **20 globals**.
- `libtd-wayland/tests/test-wayland-layer-shell.c` (new): a real client binds
  `zwlr_layer_shell_v1`, creates a top panel (anchor T|L|R, exclusive zone 32,
  namespace "td-panel"), does the initial commit, gets a 1920x32 configure, acks
  it and maps an shm buffer; the parent checks every counter, `last_layer`
  (layer/anchor/zone/geometry/namespace), the `layer_at` hit test, teardown
  (surface count back to 0), and argument validation.
- Extended `test-compositor-serve` to expect `zwlr_layer_shell_v1` (20 globals).

Evidence — fixture (repeatable), all PASS:

- `libtd-wayland` tests: 22 PASS; `td-compositor` tests: 2 PASS.
- `make verify` exit 0: 18 modules, **74 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **74/74 tests PASS**, no leaks.

Caveat: exclusive zones do not yet shrink the usable area of regular windows,
layer surfaces are not composited into the GPU scene (only queryable via
`layer_at`), and `get_popup` placement is recorded only.

## TD Desktop phase M0.5 (App migration) — TMGit embedded UI slice — 2026-12-14

TMGit is the first M0.5 app with a native HTML UI served by the C binary, not
just a JSON API. The port keeps the original `web/` look (Kanit, `#101010`,
`#ff4d00` accent, square corners) as an embedded single-page app, so the module
still installs as one binary with no asset directory to lose.

- `src/td-tmgit-ui.c` (new): `td_tmgit_ui_index` / `_css` / `_js` as
  compile-time strings — topbar, repo sidebar, commit graph, file list,
  diff/detail pane, and a small fetch-based client for the existing JSON API.
- `src/td-tmgit-http.c`: exact-path dispatch for `GET /`, `/index.html`,
  `/assets/app.css`, `/assets/app.js` (no filesystem lookup, so no traversal
  surface); unknown paths and traversal attempts → 404; non-GET on UI paths →
  405. The old plain-text `/` response is gone. Responses carry
  `Content-Type` per asset, `Content-Security-Policy: default-src 'self';
  script-src 'self'; style-src 'self'; img-src 'self' data:; connect-src
  'self'`, `X-Frame-Options: DENY`, `X-Content-Type-Options: nosniff`,
  `Cache-Control: no-store`. The existing Host/Origin guards still apply.
- `src/td-tmgit.h`: prototypes for the three UI accessors.
- `tests/test-tmgit-http.c`: raw-socket checks for status/headers/body on `/`,
  both assets, a traversal path (404), a POST (405) and a bad Host (403).

Evidence (fixture): `bash tools/module-test.sh modules/td-tmgit` →
`test: td-tmgit OK (5)`; `make verify` exit 0, 27 modules, 209 tests,
`check-deps: OK (30 artifacts, allow-ABI only)` (log
`/tmp/td-verify-m05-tmgit-ui.log`).

Docs: `docs/td/M05-tmgit-ui-spec.md`, `docs/td/M05-app-migration.md`,
`docs/td/README.md`, `App/TD/README.md`, `modules/td-tmgit/module.conf`.

## TD Desktop phase M8 (Remove GNOME + image) — bootable root image + systemd PID 1 — 2026-12-14

First M8 slice: instead of `rdinit=` on an initramfs (the M0/M1 gates) or a
`chroot` inside the m05 guest, the repository now builds a **root filesystem
image that boots by itself**, with systemd as PID 1, and runs the installed
payload checks inside that booted system.

- `App/TD/tools/m8-rootfs.sh` (new): assembles a root tree without root —
  payload `/opt/tmos/{bin,lib}` (9 apps + `td-shell` + `libtd-*.so*`),
  `/sbin/init` → real systemd 259.10, `systemd-journald`/`-executor`,
  `systemctl`/`journalctl`, bash + the tools the check script calls,
  `/etc/{fstab,hostname,hosts,passwd,group,nsswitch.conf,os-release,machine-id,
  shells}`, a minimal unit graph (`local-fs/sysinit/basic/multi-user/paths/
  sockets/timers/slices/swap`), `tmos-m8.target`, `tmos-test.service`, and a
  failure unit. Masked alias targets (`network.target`, `rpcbind.target`, …)
  are created as `/dev/null` links because the host does not ship them.
- `App/TD/tools/m8-image.sh` (new): `mke2fs -t ext4 -d <tree>` without root or
  loop devices, 256 MiB floor, size from the tree + 20 % headroom, then
  `fsck.ext4 -fn` before the image is used.
- `App/TD/tools/qemu-m8-boot.sh` (new): boots `-kernel /boot/vmlinuz-$(uname -r)`
  with `root=/dev/vda rootfstype=ext4 rootwait rw` (no initramfs, so the device
  is used directly instead of `UUID=`), `systemd.unit=tmos-m8.target`,
  serial-only, `panic=-1`. Pass requires `^\[m8\] RESULT PASS` in the serial log.
- `App/TD/tools/m8-boot-test.sh` (new) + `make m8-boot`: runs the real image,
  then a **negative control** — the same builder with a deliberately failing
  check script — and refuses to pass the gate if the negative control reports
  PASS or fails to emit `RESULT FAIL`.

What the booted system proves about itself (20 checks, all PASS):

- PID 1 is `systemd` (`ps`/`/proc/1/comm`), `/` is the ext4 image from
  `/dev/vda`, `os-release` is this image's, `systemctl is-system-running` is not
  `offline`, and `local-fs/sysinit/basic/multi-user` targets are active.
- The M0.5 payload runs from `/opt/tmos`: 10 `--version` lines written to
  `/opt/tmos/install-manifest.txt`, `libtd-core.so.1` present, TMF list=2,
  TMT VT `row0=hello`, TMG `<tme> build` with `success=1` and the project cwd,
  TMC `/api/health` → `{"ok":true}`, TMGit embedded UI `/` (title +
  `Content-Type: text/html`) and `/assets/app.css` (`--accent: #ff4d00;`) over
  loopback opened from the guest, and `td-shell --version`.

Evidence (this runner — QEMU/KVM, x86_64, no physical hardware):

- Real run: `[m8] RESULT PASS`, 20 PASS lines, guest powers itself off; the
  ext4 image carries `/opt/tmos/boot-marker` = `0` and the 10-line manifest.
- Negative control: `[m8] RESULT FAIL`, harness exits non-zero → gate refuses.
- Logs: `/tmp/td-m8-boot-gate.log` (`make m8-boot`),
  `/tmp/opencode/qemu-m8/serial.log`,
  `/tmp/opencode/qemu-m8-negative/serial.log`.

Not claimed: this is not the final `versions.json` image. GNOME/GDM/dconf/
nodejs/GTK/X11/pipewire/steam removal, `desktop.sh` + `desktop-profile.txt`,
RPM scan, first-boot greeter, session/lock, and TMB/Widevine are still M8 work.

Docs: `docs/td/M8-remove-gnome-image.md` (status + evidence section),
`docs/td/README.md` (M8 row), `App/TD/README.md` (M8 bullet).

## TD Desktop phase M8 — `services=` becomes real units (TMC, TMGit, TMT, TMSystem, TMF) — 2026-12-14

Second M8 slice: a module's `services=` line used to be documentation. It now
names a unit file that is shipped, installed into the image, enabled by PID 1,
and probed **inside the booted system**.

- `App/TD/tools/module-unit.sh` (new): the single place that maps
  `services=` → `<module>/systemd/<unit>` → `$DESTDIR/usr/lib/systemd/system`.
  A declared-but-missing unit is a hard error, so a `module.conf` can no longer
  promise a service that does not exist. `default`/`*.desktop` entries are
  accepted and skipped (launcher, not PID 1).
- Units shipped: `tmos-tmc-server`, `tmos-tmgit-server`, `tmos-tmt-server`,
  `tmos-tmsystem-server`, `tmos-tmf-server`.
- `tools/module-pack.sh` ships `systemd/*.service`; `tools/module-update.sh`
  calls the installer, so image assembly and per-module update cannot drift.
- Boot evidence (`make m8-boot`): 30 PASS lines including
  `enabled-tmos-{tmc,tmgit,tmt,tmsystem,tmf}-server.service`,
  `svc-tmc-health`, `svc-tmgit-ui`, `svc-tmgit-css`, `svc-tmt-health`,
  `svc-tmsystem-health`, `svc-tmf-health`, `svc-tmf-list`,
  `svc-tmgit-restart`, `[m8] RESULT PASS`, plus the negative control.

Three failures found and fixed by running the real image, not by reading it:

1. `systemctl is-enabled` said `disabled` when the `.wants` link lived under
   `/usr/lib/systemd/system/...`. Enablement links must be written to
   `/etc/systemd/system/<target>.wants/`.
2. Every payload binary links `libtd-core.so.1` with **no RPATH**, so each unit
   needs `Environment=LD_LIBRARY_PATH=/opt/tmos/lib`; without it the process
   exits immediately and the unit flaps `activating` → `failed`.
3. `ReadWritePaths=/run/tmos/var` on a path that does not exist yet aborts
   mount-namespace setup. `RuntimeDirectory=` creates it first; `/run` is
   already writable under `ProtectSystem=strict`.

Also fixed: the `svc-tmgit-restart` check probed HTTP once right after
`is-active` flipped. `is-active` turns active when the process is exec'd, which
is before it binds its port, so the check raced the listener. Replaced with a
`wait_http` retry helper; the check is now reliable rather than occasionally
green.

### TMF loopback JSON API

`td-tmf` was a CLI-model-only binary whose `main` ended in a `stub` printf.
It now has a real server (`modules/td-tmf/src/td-tmf-http.c`):

- `GET /api/health`, `/api/list?path=`, `/api/kind?path=`, `/api/search?path=&q=`,
  `/api/archive-kind?path=`, `/api/disks`;
  `POST /api/mkdir`, `/api/touch`, `/api/rename`, `/api/remove`.
  Port 8254.
- Containment is the API's job: every client path goes through
  `td_tmf_resolve_within()` against one root, so `..`, an absolute path, and the
  root itself are refused before a syscall sees them. Deleting the root is a
  `403 "ROOT"` because a files service without a workspace cannot recover.
- Unit root is `/run/tmos/var/tmf/root`, i.e. a per-boot tmpfs directory: the
  API cannot reach the image's own `/etc` or `/opt` even in principle.
- `test-tmf-http.c` drives a real socket: 32 assertions over listing, kinds,
  search, archives, disk classes, mkdir/touch/rename/remove, the traversal
  refusals, and method guards.

Evidence:

- `bash tools/module-test.sh modules/td-tmf` → `td-tmf OK (7)`.
- `make verify` → `verify: M0 gate passed` (log `/tmp/td-verify-tmf.log`).
- ASan/leak `make asan` → `asan-test: OK (210 tests)` (log
  `/tmp/td-asan-tmf.log`).
- `make m8-boot` → `[m8] RESULT PASS`, 30 checks, negative control refused
  (log `/tmp/td-m8-boot-gate-tmf2.log`; earlier pre-fix failure
  `/tmp/td-m8-boot-gate-tmf.log`).

Test-harness bug fixed on the way: `test-tmf-http.c` incremented `g_failures`
but still ended in `return 0`, so `module-test.sh` printed `FAIL` lines and then
`PASS`. It now returns `g_failures == 0 ? 0 : 1` — the harness only trusts the
exit code, so a test that cannot fail is worse than no test.

Still not done: `td-tmv`, `td-tms`, `td-tml`, `td-tmg` declare server units with
no daemon mode and no unit file; seven desktop stubs (`td-compositor`,
`td-greeter`, `td-lock`, `td-portal`, `td-session`, `td-settingsd`,
`td-shell`, `td-trayd`) likewise. `validate-module-conf.sh` does not yet reject
a declared service with no unit file.

## TD Desktop phase M8 — TMS server (settings + job-plan API, port 8256) — 2026-12-14

Fourth M8 service slice. `td-tms` is the stream-studio controller, but this
image has neither FFmpeg nor scrcpy, so the daemon must be useful without ever
starting a process.

- `modules/td-tms/src/td-tms-http.c` (new): `GET /api/health`, `/api/limits`,
  `/api/rtmp?url=`, `/api/vaapi?device=`, `/api/stream-config?...`,
  `/api/phone`; `POST /api/phone`, `/api/overlay`, `/api/recording`,
  `/api/plan` (`kind` = capture|publish|record|remux|transcode|scrcpy).
- The design decision that shaped it: `/api/plan` returns `{valid, kind, run,
  argv}` and never claims a job started. Choice: expose the argv *builder*
  rather than fake an execution route, because the whole value of TMS is the
  command line (VAAPI device, CBR bitrate, `stats_enc_post`, the 70-argument
  capture graph) and a `200 OK` from a non-existent encoder would be a lie.
  `run` is `ffmpeg`, or `scrcpy` for `kind=scrcpy` — the first probe returned
  `ffmpeg` for a scrcpy plan and that was a real bug, since the UI would spawn
  the wrong binary.
- Every plan goes through the same C functions the CLI calls
  (`td_tms_capture_args` etc.), so CLI output and API output cannot drift.
- `/api/health` reports `encode:false`, `scrcpy:false`, `ffmpeg:false`; the UI
  is expected to read those before offering a Start button.
- JSON body parsing is the bounded tree parser used by TMV/TMF (4096 nodes,
  depth 8, 4096-byte strings, 256 KiB body), so a hostile body is a 413/400
  instead of unbounded allocation in the single-threaded loop.
- Dispatcher bug found by the test, not by reading: POST to a GET-only route
  answered 404 because verb dispatch ran after a partial path match. Fixed by
  classifying the path first (`is_get_route`/`is_post_route`) and only then
  deciding 404 vs 405 — the wrong status sends a client hunting a missing
  endpoint that exists.
- `modules/td-tms/systemd/tmos-tms-server.service`: port 8256, strict sandbox
  (`ProtectSystem=strict`, `ProtectHome=yes`, `PrivateTmp=yes`) with no
  `ReadWritePaths`, because the server owns no files.
- `modules/td-tms/tests/test-tms-http.c` (new): 59 assertions over a real
  socket — health flags, locked limits (4500 kbps, fps 30|60, scrcpy max
  bitrate), RTMP trim/blank/bad-scheme, `renderD<n>` device rule, stream
  config rejects fps 59 and 6000 kbps, phone clamp from 99 Mbps to 50 Mbps and
  whitespace-serial refusal, overlay URL scheme + crop-sum rule, recording probe
  (needs 1080p60, >0.2 s, optional audio presence), all six plan kinds, audio
  on/off argv divergence, invalid device/bitrate as `valid:false` (not an
  error), unknown/missing kind as 400, and the 404/405/EMPTY/BAD_JSON guards.

Evidence:

- `bash tools/module-test.sh modules/td-tms` → `td-tms OK (3)`.
- `DESTDIR=/tmp/opencode/tms-unit-check bash tools/module-unit.sh
  modules/td-tms` → `installed 1 unit(s)`.
- `make m8-boot` → `[m8] RESULT PASS`, 37 checks, negative control failed as
  designed. New in-guest checks: `enabled-tmos-tms-server.service`,
  `svc-tms-health` (asserts `"encode":false` from inside the booted system),
  `svc-tms-limits` (`"streamBitrateKbps":4500`), `svc-tms-phone`
  (`"width":360`). Serial log `/tmp/opencode/qemu-m8/serial.log`.

Still CLI-only with a declared-but-unshipped service: `td-tml`, `td-tmg`.
Next free port is 8257.

## TD Desktop phase M8 — `services=` becomes a checked contract — 2026-12-14

Closing the gap the previous six slices exposed: units existed for every app
module, but nothing stopped a new module from declaring a service that it never
shipped. `module-unit.sh` catches that only when someone builds an image;
`validate-module-conf.sh` runs far more often, so the rule now lives there too.

- `tools/validate-module-conf.sh`: for each `services=` entry, a `*.service`
  must have a matching `<module>/systemd/<unit>` file. The parsing is identical
  to the installer's (`td_conf_list` + the same `default|*.desktop` skip and the
  same `unsupported service kind` error), so the two cannot disagree about what
  a valid entry is.
- Desktop-session modules still declare units that do not exist. Choice: keep
  them as an explicit `PENDING_UNITS` list that prints
  `validate: pending: ...` on every run, over silently skipping any module
  without a `systemd/` directory, because a silent skip would also hide the next
  app module that forgets a unit — exactly the bug this check exists for.
- Verified both directions, not just the happy path. Real tree:
  `validate: OK (27 modules)` plus 8 `pending` lines. Synthetic module that
  declares `tmos-fake-server.service` with no file:
  `validate: error: td-fake: declares tmos-fake-server.service but
  systemd/tmos-fake-server.service is missing` and `rc=1`.

Evidence:

- `bash tools/validate-module-conf.sh` → `validate: OK (27 modules)`, rc=0.
- `TD_MODULES_ROOT=/tmp/opencode/vc bash tools/validate-module-conf.sh` (fake
  module) → 2 errors, `validate: FAILED (2 problem(s))`, rc=1.
- `make verify` → rc=0, ends `verify: M0 gate passed`, `validate: OK (27
  modules)` (log `/tmp/td-verify-validator.log`).
- `make asan` → rc=0, `asan-test: OK (214 tests)` (log
  `/tmp/td-asan-validator.log`).

## TD Desktop phase M8 — TMG server (game-IDE path/argv API, port 8258) — 2026-12-14

Sixth M8 service slice, and the last app module that declared a service
without shipping one. `td-tmg` owns two very different things: path/argv rules,
and a real build runner that spawns the project's TME CLI. Only the first is
exposed.

- `modules/td-tmg/src/td-tmg-http.c` (new): `GET /api/health`, `/api/limits`,
  `/api/resolve-safe?root=&rel=`, `/api/rename-name?value=`,
  `/api/project-name?path=`, `/api/project-root?tmeDir=&tme=&tsl=`,
  `/api/tme-path?path=&index=`, `/api/build-output?path=&index=`,
  `/api/tool?value=`; `POST /api/build-args`, `/api/run-args`, `/api/tsl-args`.
- The design decision: `td_tmg_build_run` stays CLI-only. Choice: leave the
  build runner unreachable from the API rather than wrap it in a
  `POST /api/build`, because the image ships no TME and no TSL compiler — the
  wrapper could only ever return "not found", and a Build button wired to it
  would be a button that cannot work. `/api/health` reports `tme:false`,
  `build:false`, `run:false`, `tsl:false` so the IDE can disable those actions.
- What the API does give the UI is the part that does not need the toolchain:
  the exact argv (`<cli> build`, `<cli> run`, `build a.tsl -o a.js`) and the
  candidate lists (`TME/tme/bin/tme`, `dist/index.html`, …) straight from the C
  constants, so the UI and the CLI cannot disagree about which path a build
  would touch.
- Path containment is the security boundary and is tested from both directions:
  `../..` and an absolute `rel` both return `valid:false`, while `rel=./a/../b`
  normalises to `<root>/b`. A relative `root` is rejected outright.
- Query ints are parsed strictly (`query_int`): `project-root?tmeDir=x` is a
  400 `BAD_VALUE`, not a silent `0` that would report "not a project root".
- Dispatcher keeps the path-then-verb order fixed in the TMS slice, so
  `GET /api/build-args` is 405 rather than 404.
- `modules/td-tmg/systemd/tmos-tmg-server.service`: port 8258, strict sandbox,
  no writable path (the server owns no files).
- `modules/td-tmg/tests/test-tmg-http.c` (new): 53 assertions over a real
  socket — the four health flags, limits, containment (escape/absolute/normalise/
  relative root), rename rules, project name, project root truth table, all four
  TME candidates and three build outputs including out-of-range index, tool
  whitelist, build/run argv, `NO_CLI`, TSL `-o` only on build, `NOT_TSL`/
  `NO_FILE`/`NO_COMMAND`, and the 404/405/EMPTY/BAD_JSON guards.

Evidence:

- `bash tools/module-test.sh modules/td-tmg` → `td-tmg OK (4)`.
- `make m8-boot` → `[m8] RESULT PASS`, 45 checks (was 41), negative control
  failed as designed. New in-guest checks: `enabled-tmos-tmg-server.service`,
  `svc-tmg-health` (`"tme":false`), `svc-tmg-resolve` (a resolved project path
  inside the booted system), `svc-tmg-tool` (`"valid":true` for `pixel`).
  Log `/tmp/td-m8-boot-gate-tmg.log`.

All nine app modules now ship and run their declared services. Next free port
is 8259.

## TD Desktop phase M8 — TML server (launcher API, port 8257) — 2026-12-14

Fifth M8 service slice. `td-tml` declared `tmos-tml-server.service` but shipped
no unit, so the installer would have errored on it.

- `modules/td-tml/src/td-tml-http.c` (new): `GET /api/health`, `/api/limits`,
  `/api/instance-id`, `/api/instance-name`, `/api/memory`, `/api/memory-pair`,
  `/api/java`, `/api/modrinth-ref`, `/api/search-limit`, `/api/hash`,
  `/api/device-expired`; `POST /api/instance-meta`, `/api/extra-args`,
  `/api/java-pick`, `/api/device-start`, `/api/device-poll`.
- Same reasoning as TMV/TMS: this image has no JDK, no downloader and no token
  exchange, so there is no install or auth route at all. `/api/health` reports
  `download:false`, `auth:false`, `java:false` (and `instances:true`), which is
  what lets the UI hide Play/Install instead of failing at click time.
- The device-code state machine is exposed because it is pure logic that the
  real launcher needs: `device-start` clamps missing values to 900 s / 5 s, and
  `device-poll` maps `slow_down` to `interval + 5`. The status names are the
  model's own (`pending|slow_down|expired|declined|failed|success`) — the test
  first expected `denied`/`error` and was wrong; the server was right.
- A real bug the test found: `POST /api/instance-meta` coerced `eula:2` to `1`
  and then reported `valid:true`. The UI would have saved a setting the model
  rejects. The handler now reports `eula` exactly as sent (non-integers
  included), so validity and reported values cannot contradict each other.
- `modules/td-tml/systemd/tmos-tml-server.service`: port 8257, strict sandbox,
  no writable path.
- `modules/td-tml/tests/test-tml-http.c` (new): 56 assertions over a real
  socket — health flags, limits from constants, id rules (upper case and
  `../etc` refused), name trimming, memory `4g` → `4294967296`/`4G`, `0G` and
  `4X` refused, min/max pair, Java name + major, Modrinth slug, search limits,
  exact-length sha1/sha512, device expiry in ms, instance metadata truth table,
  extra-arg blank/control refusal, highest-major pick, device start/poll states,
  and the 404/405/EMPTY/BAD_JSON guards.

Evidence:

- `bash tools/module-test.sh modules/td-tml` → `td-tml OK (3)`.
- `DESTDIR=/tmp/opencode/tml-unit-check bash tools/module-unit.sh
  modules/td-tml` → `installed 1 unit(s)`.
- `make m8-boot` → `[m8] RESULT PASS`, 41 checks (was 37), negative control
  failed as designed. New in-guest checks: `enabled-tmos-tml-server.service`,
  `svc-tml-health` (`"download":false`), `svc-tml-limits`
  (`"defaultPort":25565`), `svc-tml-memory` (`"canonical":"4G"`). Log
  `/tmp/td-m8-boot-gate-tml.log`.
- Note for future rebuilds: `module-test.sh` does not rebuild the module, so a
  stale `build/td-tml` silently tested the old code. Run
  `module-build.sh` after editing a source file, not just `module-test.sh`.

## TD Desktop phase M8 — TMV server (loopback JSON API, port 8255) — 2026-12-14

Third M8 service slice. `td-tmv` was a CLI-model-only binary; it now has a
daemon mode and a unit, and the unit is exercised inside the booted image.

- `modules/td-tmv/src/td-tmv-http.c` (new): `GET /api/health`, `/api/limits`,
  `/api/freeze?seconds=&source=`, `/api/clip-end?start=&in=&out=`,
  `POST /api/validate`. The validate route takes a posted project
  (`width`/`height`/`tracks[][]`) and answers with `valid`, `duration`,
  per-project `errors[]` (`TIMING`, `ATTRS`, `TEXT`, `OVERLAP`, `SIZE`,
  `NO_SIZE`) and a `truncated` flag.
- It reports `"encode":false` and has no render route at all. Choice: expose the
  real timeline rules over HTTP rather than fake a renderer, because this image
  ships no FFmpeg and a `200 OK` on `/api/export` would be a lie the UI would
  act on.
- The JSON body is parsed by a bounded tree parser (`TMV_JSON_MAX_NODES`,
  `_DEPTH`, `_STR` plus `TMV_MAX_TRACKS`/`TMV_MAX_CLIPS`), so a hostile body is
  rejected with 413/400 instead of growing the single-threaded loop without
  limit.
- `modules/td-tmv/systemd/tmos-tmv-server.service`: port 8255. It needs **no**
  writable path, so unlike TMF it keeps `ProtectSystem=strict` + `ProtectHome=yes`
  with no `ReadWritePaths`.
- `modules/td-tmv/tests/test-tmv-http.c` (new): 38 assertions over a real
  socket — health flag, limits table, all four freeze clamps, clip-end,
  valid/overlap/bad-geometry/bad-attr/`out<=in`, malformed bodies, and the
  method/404 guards.

Evidence:

- `bash tools/module-test.sh modules/td-tmv` → `td-tmv OK (3)`.
- `make m8-boot` → `[m8] RESULT PASS`, 33 checks, negative control refused;
  includes `enabled-tmos-tmv-server.service`, `svc-tmv-health` (asserts
  `"encode":false` from inside the booted system) and `svc-tmv-limits`
  (log `/tmp/td-m8-boot-gate-tmv.log`).

Next free port is 8256. Still CLI-only with a declared-but-unshipped service:
`td-tms`, `td-tml`, `td-tmg`.

## TD Desktop phase M0.5 (App migration) — TMC UI/feature spec — 2026-12-13

Started M0.5 (parallel phase) with its first task: summarize each app's UI/features
from its HTML/CSS into a screen spec, beginning with the smallest app (TMC).

- `docs/td/M05-tmc-ui-spec.md` (new): shared design tokens (Kanit 400/500/600/700,
  `#101010` bg, `#171717` panels, `#ff7900` accent, square corners/no shadows,
  76px topbar), plus per-screen layout/behaviour for the four TMC pages:
  App Center (search/grid/managed status + close/custom scrollbar/nav),
  DNF Mirror (preset dropdown, dirty/Apply via pkexec helper, current marker),
  App Servers (server/window status, PID, Kill, 2s refresh), and Wallpapers
  (Desktop/Lock/GDM tabs, per-display assignment + fit, import, apply/confirm).
- §6 lists the full backend/API surface to reimplement in C; §7 maps elements to
  `libtd-widget`/`libtd-text` and records open gaps (SVG rasterizer, image/video
  decode, sub-window model, port 8650, video wallpaper).
- `docs/td/M05-app-migration.md`: first task checked for TMC; other apps pending.
- `docs/td/README.md`: M0.5 status → "กำลังทำ (สเปก TMC เสร็จ …)".

No native TMC code yet (spec only). Next: specs for TMV/TMT then backend → C.

## TD Desktop phase M0.5 (App migration) — TMV + TMT UI specs — 2026-12-13

Continued the screen-spec task with the next two apps:

- `docs/td/M05-tmv-ui-spec.md` (new): TMV video editor — design tokens
  (`#0d0d0f`/`#ff7a18`), 58px topbar + 235px media dock + preview + 270px
  inspector + 330px timeline, animation workspace (position/size/rotation/blur/
  opacity/color keyframes), project/mimetype model (v8, 1920×1080 or 1080×1920
  @60 FPS), full `/api/projects/...` surface (import/voiceover/freeze/preview/
  export), and the large native gaps (FFmpeg decode/encode, audio DSP).
- `docs/td/M05-tmt-ui-spec.md` (new): TMT terminal — TMOS Mono 9×22 grid,
  16-colour palette, PTY + ANSI/VT (scrollback, alternate screen, OSC title/
  hyperlink), mouse tracking/SGR, selection/copy, bracketed paste, resize, and
  `/api/terminal/...` surface; native mapping via PTY + ported VT parser.
- `docs/td/M05-app-migration.md`: TMC/TMV/TMT specs checked; TMF/TMG/TML/TMS/
  TMSystem/TMGit pending.

No native code yet for M0.5 (specs only).

## TD Desktop phase M0.5 (App migration) — TMS UI spec — 2026-12-13

- `docs/td/M05-tms-ui-spec.md` (new): TMS stream studio — tokens (`#0e0e11`/
  `#ff8a1e`), 64px toolbar + left stage (preview, stream overview) + 338px
  controls (Scene/DRM-KMS, Android scrcpy, Destination RTMP, Recordings,
  Web overlays, Microphone) + separate TTS Settings page. Documents behaviour
  (capture/record/stream 30–60 FPS, audio meters/gate/NS, TTS gateway) and the
  full `/api/...` surface; native gaps: web overlay (Chromium), scrcpy H.264,
  FFmpeg, TLS/WebSocket.
- `docs/td/M05-app-migration.md`: TMC/TMV/TMT/TMS specs checked; TMF/TMG/TML/
  TMSystem/TMGit pending.

## TD Desktop phase M0.5 (App migration) — TMF + TMG + TML UI specs — 2026-12-13

Continued the screen-spec task with the next three apps:

- `docs/td/M05-tmf-ui-spec.md` (new): TMF file manager — tokens
  (`#0e0e11`/`#ff8a1e`, radius 0), sidebar (places + preview) + pathbar/table/
  grid + bottom toolbar, context menu, modals, Disk Manager, Viewer, Guide;
  documents browse/search/select/copy/move/rename/delete/archive/extract/
  chooser behaviour and the full `/api/fs/...` + `/api/disks|chooser` surface;
  gaps: image/SVG decode, archive lib, disk policy helper, chooser IPC.
- `docs/td/M05-tmg-ui-spec.md` (new): TMG game IDE — tokens
  (`#1e1e1e`/`#ff8c00`, VS Code-like), menubar + editor tabs + right
  explorer/preview + bottom Output/Console/Profiler + status bar + Spotify,
  start screen; documents TSL/TME diagnostics/autocomplete, build/run/stop,
  pixel/tile tools and `/api/...` surface; gaps: TME WebGPU/WebGL runtime,
  Spotify OAuth/audio, syntax editor.
- `docs/td/M05-tml-ui-spec.md` (new): TML Minecraft launcher — tokens
  (`#0e0e11`/`#ff8a1e`), sidebar + Instances/Servers/Instance detail
  (Overview/Start/Mods/Resources/Shaders/Updates/Settings)/Create/Settings,
  modals (import/export/auth/skin/version/disconnect/launch), Modrinth
  search/install/update, Java runtimes, Microsoft device-code auth, skin;
  gaps: HTTPS/TLS client, zip, image decode, Java management, process console.
- `docs/td/M05-app-migration.md`: TMC/TMV/TMT/TMS/TMF/TMG/TML specs checked;
  TMSystem/TMGit pending.

No native code yet for M0.5 (specs only).

## TD Desktop phase M0.5 (App migration) — first native slice: td-tmc models — 2026-12-13

Started the app-migration code path with the smallest app (TMC). New TD module
`App/TD/modules/td-tmc` (kind=prog, deps `libtd-core`, replaces service
`tmos-tmc-server.service`):

- `src/td-tmc.c` — pure C ports of two TMC backend pieces:
  - `td_tmc_desktop_parse` / `td_tmc_desktop_id`: `.desktop` App Center catalog
    (only `[Desktop Entry]`, `Type=Application`, `Hidden`/`NoDisplay`,
    `OnlyShowIn`/`NotShowIn` against `XDG_CURRENT_DESKTOP`, locale `Name[...]`
    from `LC_MESSAGES`/`LANG`, `\s\n\r\t\\` unescape, Exec/Path/Icon/Categories/
    Terminal, recursive relative id).
  - DNF mirror model: embedded 3 presets (`official`/`huawei`/`freedif`),
    `td_tmc_mirror_classify` (sorted URL-set match, official = 3 failover
    sources) and `td_tmc_mirror_render` (canonical `fedora-direct.repo`:
    `[fedora]`/`[updates]`, baseurl suffix, gpgcheck/gpgkey).
- `src/main.c` — CLI modes `--version`, `--desktop-catalog DIR`,
  `--mirror`, `--mirror-plan PRESET`, `--classify urls` (the UI-model hosting
  pattern used by `td-shell`).
- Tests (exec the real binary through `TD_TEST_MODULE_DIR`):
  - `tests/test-tmc-mirror.c`: preset list/default, official 6 baseurls +
    gpgkey, huawei 2 baseurls, unknown preset → exit 3, classify
    official/huawei/none.
  - `tests/test-tmc-desktop.c`: temp catalog with visible/Thai/Hidden/
    NoDisplay/Type=Link/OnlyShowIn/NotShowIn/nested entries → `apps=4`,
    Thai name, categories + `terminal=1`, nested id, filters; missing dir → 3.
- `versions.json` pins `td-tmc 0.1.0`; `App/TD/README.md` now 19 modules and
  documents this slice; `docs/td/README.md` M0.5 status updated.

Evidence — fixture (repeatable):

```
build: td-tmc -> modules/td-tmc/build/td-tmc
test-tmc-desktop: ok
test: td-tmc/test-tmc-desktop PASS
test-tmc-mirror: ok
test: td-tmc/test-tmc-mirror PASS
test: td-tmc OK (2)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc.log`): 19 modules,
**172 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak gate (`make asan`, log
`/tmp/td-asan-m05-tmc.log`): **172/172 PASS**, `asan-test: OK (172 tests)`.

Still missing: TMC UI, HTTP on 8650, `.desktop` scanning/launch orchestration,
wallpaper model (needs JSON), blacklist, app-process helper. No real-hardware
claim.

## TD Desktop phase M0.5 (App migration) — td-tmc launch planning slice — 2026-12-13

Second native TMC slice: the App Center spawn path, now pure C in
`modules/td-tmc/src/td-tmc.c`:

- `td_tmc_exec_parse` — Desktop Entry `Exec` as argv (never a shell): quotes,
  `\` escapes inside quotes, `%%` → `%`, standalone `%i` → `--icon <icon>`,
  drop words starting with `%f %F %u %U %d %D %n %N %c %k %v %m`, embedded
  `%c`/`%k` expansion; rejects bad quoting / empty executable.
- `td_tmc_managed_id` — detects `.../app(s)/<id>/run-<id>.sh` for
  `tmc tmf tmg tml tms tmt tmssh tmv` (basename + case-insensitive app dir).
- `td_tmc_launch_plan` — non-terminal: command = argv[0], args = rest, managed
  id; terminal: `$TERMINAL` (default `x-terminal-emulator`) `-e argv...`;
  `Path` resolved against the entry directory with `.`/`..` normalization.
- `td_tmc_blacklist_parse` / `td_tmc_blacklist_contains` — JSON array of
  strings, non-string elements ignored (matches `Array.isArray` + string
  filter).
- `td_tmc_pick_wayland` — lexicographically-first `wayland-<digits>` in
  `XDG_RUNTIME_DIR` (TMC's session fallback).
- CLI modes added: `--launch-plan FILE`, `--blacklist FILE`, `--wayland DIR`.
- `tests/test-tmc-launch.c`: quoting/`%%`/`%i`/dropped codes/`%c`/`%k`,
  terminal wrap, relative `Path` resolution, managed vs unmanaged launchers,
  blacklist with mixed types + non-array rejection, Wayland pick/none.

Evidence — fixture:

```
build: td-tmc -> modules/td-tmc/build/td-tmc
test-tmc-desktop: ok
test: td-tmc/test-tmc-desktop PASS
test-tmc-launch: ok
test: td-tmc/test-tmc-launch PASS
test-tmc-mirror: ok
test: td-tmc/test-tmc-mirror PASS
test: td-tmc OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc2.log`): 19 modules,
**173 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`.

Still missing: `desktopEnvironment()` env assembly (runtime dir/bus address),
services/stop-plan `/proc` reader, wallpaper config + JSON, icon discovery,
UI and HTTP 8650. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmc wallpaper model slice — 2026-12-13

Third native TMC slice: the wallpaper library/config model, pure C in
`modules/td-tmc/src/td-tmc.c` (no file or codec I/O yet):

- `td_tmc_safe_name` — TMC `safeName`: basename, keep ASCII alnum and
  `._ -`/space, other bytes → `_`, UTF-8 bytes ≥ 0x80 passed through (NFKC
  approximated), drop leading dots, truncate to 128 bytes without splitting a
  UTF-8 sequence, empty → `wallpaper`.
- `td_tmc_wallpaper_ext_kind` — image set (png/jpg/jpeg/webp/avif/bmp/tif/
  tiff/jxl/heic/heif/svg), video set (mp4/m4v/webm/mkv/mov/avi/ogv) and GIF →
  `animated`, case-insensitive, dot optional.
- `td_tmc_wallpaper_id_valid` — 64 lowercase hex (sha256 id).
- `td_tmc_display_id_valid` — `[A-Za-z0-9:._-]{1,220}`.
- `td_tmc_wallpaper_normalize` — TMC `normalizeConfig`: unique display ids,
  catalog lookup by id, fit in cover/contain/stretch else `cover`, copies
  name/file/kind; duplicate/invalid display → `TD_ERR_INVALID`, unknown id →
  `TD_ERR_NOTFOUND`, >64 assignments → `TD_ERR_NOMEM`.
- `td_tmc_path_within` — lexical allowed-asset root check (equal or
  `root + "/"` prefix), normalizing a trailing `/` on the root.
- CLI modes: `--wallpaper-name`, `--wallpaper-kind`, `--wallpaper-id`,
  `--display-id`, `--wallpaper-plan CATALOG ASSIGN...`, `--path-within`.
- `tests/test-tmc-wallpaper.c`: safe-name edge cases (basename, `..`, empty,
  Thai UTF-8, 128-byte truncation), extension kinds, id/display-id shapes,
  normalize (2 assignments, default fit, duplicate/unknown/invalid rejection),
  root-prefix checks.

Evidence — fixture:

```
build: td-tmc -> modules/td-tmc/build/td-tmc
test-tmc-desktop: ok
test: td-tmc/test-tmc-desktop PASS
test-tmc-launch: ok
test: td-tmc/test-tmc-launch PASS
test-tmc-mirror: ok
test: td-tmc/test-tmc-mirror PASS
test-tmc-wallpaper: ok
test: td-tmc/test-tmc-wallpaper PASS
test: td-tmc OK (4)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc3.log`): 19 modules,
**174 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`.

Still missing: sha256 hashing, ffprobe media metadata, catalog JSON read/write,
atomic config save with revision, SVG safety scan, import/probe orchestration,
UI and HTTP 8650. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmc desktop-environment slice — 2026-12-13

Fourth native TMC slice: the launch environment TMC builds for spawned apps
(`desktopEnvironment()`), pure C except the existing directory scan:

- `td_tmc_build_desktop_env` — overrides, in order:
  - `XDG_RUNTIME_DIR` = given value or `/run/user/<uid>`
  - `XDG_SESSION_TYPE` = given value or `wayland`
  - `WAYLAND_DISPLAY` = given value or the first `wayland-<digits>` in the
    runtime dir (reuses `td_tmc_pick_wayland`)
  - `DBUS_SESSION_BUS_ADDRESS` = given value or `unix:path=<runtime>/bus` once
    a Wayland display is known
  NULL/empty inputs mean "unset" (matching `process.env` absence).
- CLI mode `--desktop-env RUNTIME UID [SESSION] [WAYLAND] [DBUS]` where `-`
  means unset.
- `tests/test-tmc-env.c`: defaults (4 vars, socket + derived bus), explicit
  pass-through, no-socket case (2 vars, no bus), `/run/user/<uid>` fallback,
  bad uid → exit 3.

Evidence — fixture:

```
build: td-tmc -> modules/td-tmc/build/td-tmc
test-tmc-desktop: ok
test: td-tmc/test-tmc-desktop PASS
test-tmc-env: ok
test: td-tmc/test-tmc-env PASS
test-tmc-launch: ok
test: td-tmc/test-tmc-launch PASS
test-tmc-mirror: ok
test: td-tmc/test-tmc-mirror PASS
test-tmc-wallpaper: ok
test: td-tmc/test-tmc-wallpaper PASS
test: td-tmc OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc4.log`): 19 modules,
**175 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`.

Still missing: actual spawn (`fork`/`execv` + stderr capture/startup timeout),
services/stop-plan `/proc` reader, wallpaper import/probe/sha256/JSON, icons,
UI and HTTP 8650. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmc process identity slice — 2026-12-13

Fifth native TMC slice: the managed-app identity and close-window policy from
`app-process.cjs`, pure C in `modules/td-tmc/src/td-tmc.c`:

- `td_tmc_app_count`/`_at`/`_find` — the 8-app table (tmc tmf tmg tml tms tmt
  tmssh tmv) with name, node entry (`src/index.js`; TMG `server/server.js`,
  TMV `server.js`), launcher (`run-<id>.sh`) and stop timeouts (TML 40000 ms,
  others 10000 ms).
- `td_tmc_is_node_runtime` — accepts `node`, `nodejs`, `node-22`,
  `node-22.3.1` (case-insensitive basename), including Fedora's versioned exe.
- `td_tmc_app_path_matches` — a path component equal to the app id preceded by
  `app`/`apps` (case-insensitive).
- `td_tmc_identify` — TMC order: node server whose non-`-` argument resolves
  to `/<entry>` inside the app dir; UI root whose executable basename is the app
  id and has no `--type=` argument; launcher whose argument basename is
  `run-<id>.sh`; otherwise NULL.
- `td_tmc_close_window_plan` — drops `server` roots, preserves launcher/UI
  order (TMC `planCloseWindow`).
- CLI modes: `--apps`, `--app-def ID`, `--proc-identify APP EXE CWD [ARG...]`,
  `--close-plan KIND:PID...`.
- `tests/test-tmc-process.c`: app table/timeouts, server (relative + absolute
  entry, versioned node, non-node), UI root, renderer `--type=` exclusion,
  wrong app dir, launcher, close-window filtering.

Evidence — fixture:

```
build: td-tmc -> modules/td-tmc/build/td-tmc
test-tmc-desktop: ok
test: td-tmc/test-tmc-desktop PASS
test-tmc-env: ok
test: td-tmc/test-tmc-env PASS
test-tmc-launch: ok
test: td-tmc/test-tmc-launch PASS
test-tmc-mirror: ok
test: td-tmc/test-tmc-mirror PASS
test-tmc-process: ok
test: td-tmc/test-tmc-process PASS
test-tmc-wallpaper: ok
test: td-tmc/test-tmc-wallpaper PASS
test: td-tmc OK (6)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc5.log`): 19 modules,
**176 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`.

Still missing: `systemctl --user stop`/signal execution, wallpaper
import/probe, icons, UI and HTTP 8650. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmc system backends slice — 2026-12-13

Sixth native TMC slice: the system-level backends, pure C in
`modules/td-tmc/src/td-tmc.c`:

- SHA-256 (`td_tmc_sha256_init`/`_update`/`_final`, `td_tmc_sha256_file`) for
  wallpaper ids; FIPS vectors tested.
- `/proc` reader (`td_tmc_read_proc`): stat ppid + start time after the last
  `)`, `Uid:` from status, cmdline argv (bounded to 64×512), resolved exe/cwd;
  wrong uid/gone pid → `TD_ERR_NOTFOUND`. `td_tmc_proc_snapshot` walks numeric
  `/proc` entries.
- `td_tmc_services_snapshot`: groups a snapshot into per-app server/UI/launcher
  pid lists using `td_tmc_identify` (8-app table, empty when nothing runs).
- `td_tmc_stop_plan`: TMC stopPids order launcher → UI → server with pid
  de-duplication.
- `td_tmc_lock_held`: `stat` dev:ino key matched against `FLOCK` rows in
  `/proc/locks` (launch/instance locks).
- `td_tmc_wallpaper_catalog_parse`: JSON array of objects, string
  id/name/file/kind, entries without an id ignored.
- `td_tmc_svg_safe`: TMC SVG scan — `<svg` in the first 4 KiB and rejection of
  script/foreignObject/inline `on*=`/`javascript:`/`@import`/remote `url()` or
  `href=` (only `#` and `data:image/` allowed).
- `td_tmc_spawn`: fork/execvp with env overrides and cwd, stderr capture,
  timeout → SIGKILL, exit status.
- CLI modes: `--sha256`, `--sha256-file`, `--proc-self`, `--services`,
  `--stop-plan`, `--lock-held`, `--catalog-json`, `--svg-safe`, `--spawn`.
- Tests: `test-tmc-hash.c` (empty/abc/56-byte/long/file/missing),
  `test-tmc-proc.c` (self proc, service table, stop order+dedup, FLOCK held and
  released), `test-tmc-misc.c` (catalog objects/skip-no-id/invalid, seven SVG
  cases, spawn exit/stderr/timeout).

Evidence — fixture:

```
test: td-tmc/test-tmc-desktop PASS
test: td-tmc/test-tmc-env PASS
test: td-tmc/test-tmc-hash PASS
test: td-tmc/test-tmc-launch PASS
test: td-tmc/test-tmc-mirror PASS
test: td-tmc/test-tmc-misc PASS
test: td-tmc/test-tmc-proc PASS
test: td-tmc/test-tmc-process PASS
test: td-tmc/test-tmc-wallpaper PASS
test: td-tmc OK (9)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc6.log`): 19 modules,
**179 tests PASS**, `check-deps: OK (22 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmc6.log`): **179/179 PASS**, `asan-test: OK (179 tests)`.

## TD Desktop phase M0.5 (App migration) — td-tmc wallpaper save + td-tmgit module — 2026-12-13

Seventh native TMC slice (wallpaper persistence) and the second app module
(TMGit):

- TMC: `td_tmc_wallpaper_config_json` serializes `{version, assignments[],
  revision}` with JSON escaping; `td_tmc_wallpaper_save` creates parent dirs
  (0700), writes `<path>.<pid>.tmp` (0600) and renames, using the previous
  file revision + 1 (fallback when absent). CLI `--wallpaper-save PATH
  FALLBACK CATALOG [ASSIGN...]`; `test-tmc-save.c` checks revision 500 → 501,
  file/dir modes, and JSON fields.
- New module `App/TD/modules/td-tmgit` (kind=prog, deps `libtd-core`,
  replaces `tmos-tmgit-server.service`):
  - `td_tmgit_validate_name` / `td_tmgit_resolve_repo` — SPEC §9.1 name rules
    (trim, pattern, no trailing `.`, no `.git`, Windows devices, printable
    ASCII) and a root-confined path.
  - `td_tmgit_validate_path` — upload/tracked path rules (absolute/backslash/
    control/`.`/`..`/`.git` segments, 255-byte segment, 1024-byte path).
  - `td_tmgit_config_defaults` — port 8000, 127.0.0.1, 100/500 MB uploads,
    10 GB release assets, 5000 files, 1000-byte messages, 15-min git timeout,
    `TMGit`/`tmgit@localhost`.
  - `td_tmgit_check_upload` + `td_tmgit_upload_message` (N files fallback,
    CRLF → LF, trim, length limit).
  - git argv builders: init (`--initial-branch=main`), status porcelain -z,
    add from NUL stdin, commit/tag with identity + `core.hooksPath=/dev/null`,
    log page, rev-parse `^{commit}`, tag create/delete, archive.
  - CLI modes `--validate-name`, `--resolve-repo`, `--validate-path`,
    `--config`, `--check-upload`, `--upload-message`, `--git-args`.
  - Tests `test-tmgit-name.c`, `test-tmgit-path.c`, `test-tmgit-args.c`
    (valid/invalid tables, limits, message normalization, argv shapes).
- `versions.json` pins `td-tmgit 0.1.0`.

Evidence — fixture:

```
test: td-tmc OK (10)
test-tmgit-args: ok
test: td-tmgit/test-tmgit-args PASS
test-tmgit-name: ok
test: td-tmgit/test-tmgit-name PASS
test-tmgit-path: ok
test: td-tmgit/test-tmgit-path PASS
test: td-tmgit OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit.log`): 20 modules,
**183 tests PASS**, `check-deps: OK (23 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmgit.log`): **183/183 PASS**, `asan-test: OK (183 tests)`.

Still missing: TMGit HTML/HTTP API, TMC import/ffprobe/icons, and both apps'
native UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmgit repository operations — 2026-12-13

TMGit now drives the real `git` CLI (host git 2.56.1) through a bounded
fork/exec runner:

- `td_tmgit_run_git` — stdin input, stdout/stderr capture, 30 s timeout with
  SIGKILL, exit code and output length.
- `td_tmgit_is_repo` (`.git` directory), `td_tmgit_init_repo` (`init
  --initial-branch=main`, `core.autocrlf=false`, remove `.git/hooks`),
  `td_tmgit_add_all` (`add -A`), `td_tmgit_commit` (identity + `-F -`),
  `td_tmgit_create_repo` (resolve + init + empty initial commit via
  `--allow-empty`), `td_tmgit_head_files` (`ls-tree -r -l -z HEAD` parsed into
  path/size/40-hex sha, NUL-safe).
- CLI modes `--repo-is`, `--repo-init`, `--repo-add`, `--repo-commit`,
  `--repo-files`, `--repo-create`.
- `tests/test-tmgit-repo.c`: empty repo → no files; create + add + commit two
  files → sizes 5/3 and shas; second commit updates size to 6; non-repo commit
  and invalid name rejected.

Evidence — module tests:

```
test: td-tmgit/test-tmgit-args PASS
test: td-tmgit/test-tmgit-name PASS
test: td-tmgit/test-tmgit-path PASS
test-tmgit-repo: ok
test: td-tmgit/test-tmgit-repo PASS
test: td-tmgit OK (4)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit2.log`): 20 modules,
**184 tests PASS**, `check-deps: OK (23 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmgit2.log`): **184/184 PASS**, `asan-test: OK (184 tests)`.

## TD Desktop phase M0.5 (App migration) — TMGit multipart + releases — 2026-12-13

TMGit's API gained multipart uploads and a release service (`td-tmgit-http.c`):

- Multipart parser (`parse_multipart`): `multipart/form-data` boundary,
  Content-Disposition `name`/`filename`, `path`/`message` fields, 64 files,
  512 MB cap; validates paths with `td_tmgit_validate_path`.
- `POST /api/repos/<name>/uploads`: path/file pairs → write → `add -A` →
  commit with normalized message; 201 `{ok,fileCount,message}`.
- Releases backed by real git tags + JSON metadata under
  `.git/tmgit-releases/{meta,assets}/<hex(tag)>`:
  - `GET/POST /api/repos/<name>/releases` (list merges `git tag -l`; create
    validates tag, resolves commit, creates annotated tag, writes metadata;
    duplicates → 409 `TAG_EXISTS`).
  - `GET/DELETE /api/repos/<name>/releases/<tag>`.
  - `POST /api/repos/<name>/releases/<tag>/assets` (multipart, asset filename),
    `GET`/`DELETE .../assets/<filename>` (raw bytes / metadata update).
- `tests/test-tmgit-http.c`: multipart message + two path/file parts → files and
  commit subject; release create/duplicate/invalid/list/get; asset
  upload/list/raw GET/delete; release delete → 404.

Evidence — module tests:

```
test: td-tmgit/test-tmgit-args PASS
test: td-tmgit/test-tmgit-http PASS
test: td-tmgit/test-tmgit-name PASS
test: td-tmgit/test-tmgit-path PASS
test: td-tmgit/test-tmgit-repo PASS
test: td-tmgit OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit-rel.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmgit-rel.log`): **200/200 PASS**, `asan-test: OK (200 tests)`.

## TD Desktop phase M0.5 (App migration) — TMGit release archive downloads — 2026-12-13

TMGit can now serve tagged source archives:

- `GET /api/repos/<name>/releases/<tag>/archive?format=tar.gz|zip` (default
  zip) runs `git archive --format=<fmt> --prefix=<repo>-<tag>/ refs/tags/<tag>`
  with a 32 MB in-memory cap and returns an attachment with
  `Content-Type: application/gzip|application/zip`, ASCII-sanitized
  `Content-Disposition` filename, `Cache-Control: no-store` and
  `X-Content-Type-Options: nosniff`.
- Unknown/invalid tags → 404 `RELEASE_NOT_FOUND`, unknown repo → 404
  `REPO_NOT_FOUND`, invalid tag syntax → 400 `INVALID_TAG_NAME`, git failure →
  500 `ARCHIVE_FAILED`.
- `tests/test-tmgit-http.c`: a raw-response helper reads binary bodies; tests
  assert status 200 plus `application/gzip`/`application/zip` headers,
  `demo-v1.0.0.tar.gz`/`.zip` filenames, and gzip (`1f 8b`) / zip (`PK`)
  magic bytes; default format is zip; missing tag/repo and bad tag paths
  return the expected codes.

Manual check of the same route (real server + tar):

```
HTTP/1.1 200 OK
Content-Type: application/gzip
Content-Disposition: attachment; filename="demo-v1.0.0.tar.gz"
Content-Length: 246
...
$ tar -tzf out.tar.gz
demo-v1.0.0/
demo-v1.0.0/a.txt
```

Two robustness bugs surfaced while adding the binary helper (ASan's slower
client changed packet coalescing):

- `read_request` parsed header lines past the blank line, so when headers and
  body arrived in one recv the body bytes were mutated/truncated before the
  copy — multipart POSTs intermittently failed with 400. The parser now stops
  at the empty header line.
- Error paths inside the upload/release branches fell through to the generic
  response sender and emitted a second `HTTP/1.1 200` after the error JSON.
  Every `send_error` site in those branches now `free`s the body and returns.

Evidence — module tests:

```
test-tmgit-args: ok
test: td-tmgit/test-tmgit-args PASS
test-tmgit-http: ok
test: td-tmgit/test-tmgit-http PASS
test-tmgit-name: ok
test: td-tmgit/test-tmgit-name PASS
test-tmgit-path: ok
test: td-tmgit/test-tmgit-path PASS
test-tmgit-repo: ok
test: td-tmgit/test-tmgit-repo PASS
test: td-tmgit OK (5)
```

Interleaved ASan runs of the module (three consecutive):

```
run1: asan-test: OK (5 tests)
run2: asan-test: OK (5 tests)
run3: asan-test: OK (5 tests)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit-arc2.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmgit-arc3.log`): **200/200 PASS**, `asan-test: OK (200 tests)`
(one earlier run aborted mid-gate without a failure record; the clean rerun
passed).

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit-arc.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`.

Still missing: TMGit HTML assets/UI, TMC ffprobe import/icons, and all app
UIs. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmgit JSON HTTP API — 2026-12-13

TMGit now serves a native loopback JSON API (no Node/HTTP framework):

- `td_tmgit_http_open`/`_run` (ephemeral port reporting) and `--serve DIR PORT`;
  binds 127.0.0.1 only, Host allow-list, POST requires `X-TMGit-Request: 1`,
  present Origin must match the request host.
- Models: `td_tmgit_repo_summary` (rev-list count + newest commit),
  `td_tmgit_list_repos` (sorted), `td_tmgit_history` (log page parse),
  `td_tmgit_write_file` (path validation + symlink-parent refusal + mkdir).
- Routes: `GET /api/health`, `GET/POST /api/repos`, `GET /api/repos/<name>`,
  `GET /api/repos/<name>/history?limit&skip`, `GET /api/repos/<name>/files`,
  `POST /api/repos/<name>/upload` (files array → write → add -A → commit, with
  config limits and default `Upload: N file(s)` message). Duplicate create →
  409 `REPO_EXISTS`.
- `tests/test-tmgit-http.c`: real socket client, health/list/create (201 then
  409), summary/history/files, two uploads (nested path), history subject,
  forbidden (no header / bad Host), bad JSON/name/path, 404s.

Evidence — module tests:

```
test: td-tmgit/test-tmgit-args PASS
test-tmgit-http: ok
test: td-tmgit/test-tmgit-http PASS
test: td-tmgit/test-tmgit-name PASS
test: td-tmgit/test-tmgit-path PASS
test: td-tmgit/test-tmgit-repo PASS
test: td-tmgit OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmgit3.log`): 20 modules,
**185 tests PASS**, `check-deps: OK (23 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmgit3.log`): **185/185 PASS**, `asan-test: OK (185 tests)`.

Still missing: HTML UI/assets, releases/multipart, TMC ffprobe import/icons,
and both apps' native UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt VT core — 2026-12-13

Third app module (TMT) with a headless VT screen model in
`App/TD/modules/td-tmt` (kind=prog, deps `libtd-core`):

- `td_tmt_vt_create/destroy/reset/resize` — cols×rows cell grid, separate
  main/alternate buffers, saved cursor, default fg/bg 256/257.
- UTF-8 decoder and width approximation: combining ranges → 0 (not attached
  yet), CJK/fullwidth/emoji → 2 (second cell has width 0), Thai/ASCII → 1.
- Parser states: ground C0 (CR/LF/BS/HT/BEL), ESC (`7 8 D M E c`, charset
  consume), CSI with private `?`, params and cursor moves (`A B C D E F G d
  H f`), erase (`J K`), SGR (0/1/4/7/22/24/27, 30–37/39, 40–47/49, 90–97,
  100–107; extended 38/48 args skipped), save/restore (`s u`), DEC modes
  (7 wrap, 25 cursor, 47/1047/1049 alt screen, 1000/1002/1003 mouse, 1006 SGR
  mouse, 2004 paste, 1048 cursor save), OSC 0/2 title and OSC 8 http(s) link,
  deferred autowrap.
- CLI `--vt COLS ROWS TEXT` and `--vt-attr COLS ROWS R C TEXT` dump the grid,
  cursor/modes/title/link and a cell's attributes.
- `tests/test-tmt-vt.c`: LF/CR/BS, deferred wrap, ED/EL, CUP + relative moves,
  SGR + reset, OSC title/link (http only), alternate screen enter/leave, DEC
  modes, wide cell + continuation, Thai UTF-8, invalid size.

Evidence — fixture:

```
build: td-tmt -> modules/td-tmt/build/td-tmt
test-tmt-vt: ok
test: td-tmt/test-tmt-vt PASS
test: td-tmt OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt.log`): 21 modules,
**186 tests PASS**, `check-deps: OK (24 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt.log`): **186/186 PASS**, `asan-test: OK (186 tests)`.

Still missing: scrollback, selection/copy, glyph/box drawing, mouse reporting
replies, UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt PTY + td-tmsystem module — 2026-12-13

Two more app slices:

- TMT PTY (`modules/td-tmt/src/td-tmt.c`): `td_tmt_pty_spawn` (posix_openpt →
  grantpt → unlockpt → setsid/TIOCSCTTY fork/exec, winsize), read (EIO → EOF),
  write, resize, wait with timeout→SIGKILL, close (reaps). CLI `--pty-run
  TIMEOUT CWD CMD...` and `--pty-send TIMEOUT CWD SEND CMD...` print
  `exit=` + raw `output-begin/output-end`. `test-tmt-pty.c`: echo output, CRLF
  lines, exit 7, cwd via `/bin/pwd`, write to `read` shell, missing binary
  exit 127.
- New module `App/TD/modules/td-tmsystem` (kind=prog, deps `libtd-core`,
  replaces `tmos-tmsystem-server.service`): `td_tmsys_port_spec` (port/range +
  tcp|udp → canonical spec), `td_tmsys_port_value_valid` (lowercase remove-rule
  form), `td_tmsys_service_port` (ssh/dns/… table), `td_tmsys_entry_validate`
  (name 1–40 no control, command 1–2000 single line), session-name rules and
  tmux argv builders (`-L tmsystem` attach/kill/new-session). CLI `--port-spec`,
  `--port-value`, `--service-port`, `--entry`, `--session`, `--tmux`;
  `test-tmsys.c` covers valid/invalid tables and argv indices.

Evidence — module tests:

```
test-tmt-pty: ok
test: td-tmt/test-tmt-pty PASS
test-tmt-vt: ok
test: td-tmt/test-tmt-vt PASS
test: td-tmt OK (2)
test-tmsys: ok
test: td-tmsystem/test-tmsys PASS
test: td-tmsystem OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt2.log`): 22 modules,
**188 tests PASS**, `check-deps: OK (25 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt2.log`): **188/188 PASS**, `asan-test: OK (188 tests)`.

Still missing: TMT scrollback/selection/UI, TMSystem files/disks/startup
execution/UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmf models — 2026-12-13

Fifth app module (TMF file manager), pure models in
`App/TD/modules/td-tmf` (kind=prog, deps `libtd-core`):

- `td_tmf_resolve_within` — lexical normalize + component-boundary containment
  (`/` root handled), `td_tmf_abs_path` (trim, cwd-relative resolve).
- `td_tmf_copy_name` — `name (copy)` / `name (copy N)` with Node-style
  extension split (dotfiles keep no extension, `a.tar.gz` → `a.tar (copy).gz`).
- Archive model: `td_tmf_archive_kind` (zip/tar suffix sets),
  `td_tmf_archive_folder` (basename minus longest suffix, trailing slashes
  stripped), `td_tmf_tar_compression` (`-z/-j/-J/--zstd`), and
  `td_tmf_archive_members_valid` (non-empty, no control bytes, no absolute/
  drive/`..` member, duplicate detection after trailing-slash strip,
  backslash→slash).
- Disk model: `td_tmf_fs_auto_mount` / `_mount_uid_gid` / `_root_ownership`
  sets (case-insensitive), `td_tmf_device_path_valid`
  (`/dev/...` charset + no `..`), `td_tmf_uuid_valid`
  (`[A-Fa-f0-9-]{8,64}`), `td_tmf_fstype_valid` (`[A-Za-z0-9_-]{1,32}`).
- CLI modes `--resolve-within`, `--abs-path`, `--copy-name`,
  `--archive-kind`, `--archive-folder`, `--tar-compression`,
  `--archive-members`, `--fs`, `--device-path`, `--uuid`, `--fstype`.
- Tests: `test-tmf-paths.c` (containment/escapes, abs paths, copy names),
  `test-tmf-archive.c` (kinds/folders/compression + 11 listing cases),
  `test-tmf-disks.c` (fs classes, device/uuid/fstype tables).

Evidence — module tests:

```
test-tmf-archive: ok
test: td-tmf/test-tmf-archive PASS
test-tmf-disks: ok
test: td-tmf/test-tmf-disks PASS
test-tmf-paths: ok
test: td-tmf/test-tmf-paths PASS
test: td-tmf OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmf.log`): 23 modules,
**191 tests PASS**, `check-deps: OK (26 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmf.log`): **191/191 PASS**, `asan-test: OK (191 tests)`.

Still missing: browse/transfer/archive execution, disks I/O, HTTP API, UI. No
real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmv models — 2026-12-13

Sixth app module (TMV video editor), pure models in
`App/TD/modules/td-tmv` (kind=prog, deps `libtd-core`):

- Geometry/timing: `td_tmv_size_valid` (1920×1080 or 1080×1920),
  `td_tmv_clip_end` (start + out − in), `td_tmv_duration` (max end),
  `td_tmv_clip_timing_valid` (in ≥ 0, out > in, start ≥ 0, out ≤ source+0.05),
  `td_tmv_no_overlap` (sorted spans, 1e-5 epsilon).
- Attribute ranges from `model.validate` (`td_tmv_clip_attrs_valid`:
  opacity 0–1, volume 0–1.5, rotation ±36000, blur 0–100, brightness −1–1,
  contrast 0–4, saturation 0–3, scale 0.01–8; text size 8–512).
- Freeze frames: `td_tmv_freeze_seconds` (default 3, 0.1–600) and
  `td_tmv_freeze_source_time` (default/floor 60, max 600).
- `td_tmv_export_args` — VAAPI argv: `-vaapi_device`, `-filter_complex
  GRAPH;[outv]format=nv12,hwupload[outv_hw]`, `-map [outv_hw] -map [aout]`,
  `h264_vaapi` CQP 22, `-r FPS`, AAC 128k, `+faststart`, `-t REMAIN`,
  `-progress pipe:1 -y OUTPUT`.
- CLI `--size`, `--clip-end`, `--duration`, `--no-overlap`, `--clip-timing`,
  `--clip-attrs`, `--text-size`, `--freeze`, `--freeze-hold`,
  `--export-args`.
- Tests: `test-tmv-timeline.c` (geometry, end/duration, timing/overlap tables,
  attrs/text/freezes), `test-tmv-export.c` (28-arg VAAPI command, bad
  remain/fps).

Evidence — module tests:

```
test-tmv-export: ok
test: td-tmv/test-tmv-export PASS
test-tmv-timeline: ok
test: td-tmv/test-tmv-timeline PASS
test: td-tmv OK (2)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmv.log`): 24 modules,
**193 tests PASS**, `check-deps: OK (27 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmv.log`): **193/193 PASS**, `asan-test: OK (193 tests)`.

Still missing: media import/probe, render graph, actual FFmpeg export jobs,
preview pipeline, project persistence, HTTP API/UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tms models — 2026-12-13

Seventh app module (TMS stream studio), pure models in
`App/TD/modules/td-tms` (kind=prog, deps `libtd-core`):

- RTMP: `td_tms_rtmp_normalize` (trim, empty = unset, rtmp/rtmps only, host
  required, no credentials); `td_tms_vaapi_device_valid`
  (`/dev/dri/renderD<digits>`); `td_tms_stream_config_valid` (`h264_vaapi`,
  positive size, FPS 30/60, locked 4500 kbps).
- FFmpeg argv: `td_tms_capture_args` (RGBA stdin + s16le fd 3, CBR 4500k,
  2×FPS GOP, nv12 hwupload, limiter, FLV), `_publisher_args` (Matroska copy +
  AAC), `_recorder_args` (Matroska copy/AAC to file), `_remux_args`
  (copy → MP4 faststart), `_transcode_args` (VAAPI CQP 22, 1920×1080@60
  letterbox).
- Android scene: `td_tms_phone_defaults`/`_normalize` (bitrate clamp 50 Mbps,
  serial no whitespace/control ≤256, x/y/w/h ranges) and
  `td_tms_scrcpy_args` (5.0.1 framed protocol, `-s SERIAL shell CLASSPATH=…`,
  `scid`, h264, bitrate, max_fps, i-frame-interval=1).
- Overlay: defaults + `td_tms_overlay_valid` (name/URL http(s) without
  credentials, geometry ranges, crops 0–1 with visible remainder, non-negative
  visible position).
- Recording probe: `td_tms_recording_valid` (video, h264, 1920×1080, 60 fps,
  >0.2 s, audio when required).
- CLI: `--rtmp`, `--vaapi`, `--stream-config`, `--capture-args`,
  `--publisher-args`, `--recorder-args`, `--remux-args`, `--transcode-args`,
  `--phone`, `--scrcpy-args`, `--overlay`, `--recording`.
- Tests: `test-tms-stream.c` (RTMP/VAAPI/config tables + all FFmpeg argv),
  `test-tms-scenes.c` (phone clamp/limits, scrcpy args, overlay URL/crops,
  recording probe table).

Evidence — module tests:

```
test-tms-scenes: ok
test: td-tms/test-tms-scenes PASS
test-tms-stream: ok
test: td-tms/test-tms-stream PASS
test: td-tms OK (2)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tms.log`): 25 modules,
**195 tests PASS**, `check-deps: OK (28 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tms.log`): **195/195 PASS**, `asan-test: OK (195 tests)`.

Still missing: media workers, FFmpeg/scrcpy execution, PipeWire audio, KMS
capture, TTS, HTTP API/UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tml models — 2026-12-13

Eighth app module (TML Minecraft launcher), pure models in
`App/TD/modules/td-tml` (kind=prog, deps `libtd-core`):

- Instances: `td_tml_instance_id_valid`
  (`^[a-z0-9][a-z0-9_-]{0,63}$`), `td_tml_instance_name` (trim, 1–80, no
  control chars), memory `td_tml_memory_parse`/`_normalize`/`_pair_valid`
  (`[1-9][0-9]{0,8}[KMGT]`, min ≤ max), `td_tml_instance_meta_valid`
  (client|server, fabric, minecraft-bundled, port 1–65535, boolean eula),
  `td_tml_extra_args_valid` (≤64, non-blank, ≤512 bytes, no controls).
- Java: `td_tml_java_name_valid` (`^[a-z0-9][a-z0-9._-]{0,63}$`),
  `td_tml_java_major` (leading integer), `td_tml_java_pick` (highest major).
- Modrinth: `td_tml_modrinth_ref_valid`
  (`^[A-Za-z0-9][A-Za-z0-9._-]{0,99}$`), search limit 1–100, SHA-1 (40) and
  SHA-512 (128) hex validation.
- Microsoft device flow: `td_tml_device_start` (expires default 900, interval
  default 5), `td_tml_device_poll` (pending/slow_down +5 s/expired/declined/
  failed), `td_tml_device_expired`.
- CLI: `--instance-id`, `--instance-name`, `--memory`, `--memory-pair`,
  `--instance-meta`, `--extra-args`, `--java-name`, `--java-major`,
  `--java-pick`, `--modrinth-ref`, `--search-limit`, `--sha1`, `--sha512`,
  `--device-start`, `--device-poll`, `--device-expired`.
- Tests: `test-tml-instance.c` (id/name/memory/meta/args tables),
  `test-tml-modrinth-auth.c` (Java, Modrinth, hashes, device flow).

Evidence — module tests:

```
test-tml-instance: ok
test: td-tml/test-tml-instance PASS
test-tml-modrinth-auth: ok
test: td-tml/test-tml-modrinth-auth PASS
test: td-tml OK (2)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tml.log`): 26 modules,
**197 tests PASS**, `check-deps: OK (29 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tml.log`): **197/197 PASS**, `asan-test: OK (197 tests)`.

Still missing: downloads/verification, Modrinth install execution, Microsoft
token exchange, Java runtime download, world/server management, HTTP API/UI.
No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmg models — 2026-12-13

Ninth app module (TMG game IDE), pure models in
`App/TD/modules/td-tmg` (kind=prog, deps `libtd-core`). All nine apps now have
native model slices:

- Path safety: `td_tmg_resolve_safe` (lexical `resolveSafe`: normalize
  `<root>/<rel>`, reject escapes), `td_tmg_rename_name_valid` (non-empty, not
  `.`/`..`, no `/` or `\`), `td_tmg_project_name` (basename, trailing slashes).
- Project root: `td_tmg_is_project_root` (`TME` dir containing `tme` or
  `TSL`).
- Command planning: `td_tmg_tme_path` (4 findTmeCli candidates),
  `td_tmg_build_output` (`build|dist|out/index.html`), `td_tmg_build_args`
  (`<cli> build`), `td_tmg_run_args` (`<cli> run`), `td_tmg_tsl_args`
  (`build <file.tsl> [-o out]`, `check`, `run`, case-insensitive `.tsl`).
- Tools: `td_tmg_tool_valid` (pixel | map | tileset).
- CLI: `--resolve-safe`, `--rename-name`, `--project-name`,
  `--project-root`, `--tme-path`, `--build-output`, `--build-args`,
  `--run-args`, `--tsl-args`, `--tool`.
- Tests: `test-tmg-project.c` (path/rename/root/tool tables),
  `test-tmg-commands.c` (TME paths, build outputs, build/run/TSL argv).

Evidence — module tests:

```
test-tmg-commands: ok
test: td-tmg/test-tmg-commands PASS
test-tmg-project: ok
test: td-tmg/test-tmg-project PASS
test: td-tmg OK (2)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmg.log`): 27 modules,
**199 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmg.log`): **199/199 PASS**, `asan-test: OK (199 tests)`.

Still missing: TSL compiler port, TME build/run execution, file-system I/O,
asset/tool UIs, Spotify integration, HTTP API/UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmc native HTTP API — 2026-12-13

First end-to-end app layer: TMC now serves a native loopback JSON API over its
models (`modules/td-tmc/src/td-tmc-http.c`, `--serve APPS_DIR STATE_DIR PORT`):

- Guards: 127.0.0.1 bind, loopback Host allow-list, present Origin must be
  local (TMC `validOrigin` behaviour), no custom header required.
- `GET /api/health`.
- `GET /api/apps` — recursive `.desktop` scan, locale/Hidden/NoDisplay filters,
  blacklist applied, sorted by id, `managedAppId` from `td_tmc_managed_id`.
- `POST /api/launch {"id"}` — 404 unknown, 403 blacklisted, else 202 with the
  full `td_tmc_launch_plan` (command/args/cwd/managedAppId); it is a plan, not
  a spawn yet.
- `GET/POST /api/blacklist` — array-of-strings state (`blacklist.json`,
  atomic temp+rename, 0600).
- `GET /api/mirrors`, `POST /api/mirrors/plan {"preset"}` — preset list and
  rendered `fedora-direct.repo` content.
- `GET /api/wallpapers` — parsed catalog (`wallpapers.json`) + saved config;
  `POST /api/wallpapers/desktop {"assignments":[...]}` — normalize against the
  catalog and save with revision (404 unknown id, 400 invalid).
- `tests/test-tmc-http.c`: real socket client covering health, catalog
  (3 visible / hidden excluded / managed id), launch plan + errors, blacklist
  round-trip and 403, mirrors + plan, wallpaper save revisions 1→2 and model
  errors, Host guard, unknown route.

Evidence — module tests:

```
test-tmc-http: ok
test: td-tmc/test-tmc-http PASS
test: td-tmc OK (11)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc-stop.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmc-stop.log`): **200/200 PASS**, `asan-test: OK (200 tests)`.

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc-exec.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmc-exec.log`): **200/200 PASS**, `asan-test: OK (200 tests)`.

Full gate (`make verify`, log `/tmp/td-verify-m05-tmc-http.log`): 27 modules,
**200 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmc-http.log`): **200/200 PASS**, `asan-test: OK (200 tests)`.

## TD Desktop phase M0.5 (App migration) — td-tmc launch execution + services — 2026-12-13

TMC's API now executes launches and exposes service state:

- `td_tmc_spawn_detached`: fork → `setsid` → stdio `/dev/null` → env overrides
  → cwd → `execvp`; returns the child pid. The server sets `SIGCHLD=SIG_IGN`
  so detached children are reaped automatically, and listening/client sockets
  are `FD_CLOEXEC` so a launch cannot inherit the HTTP connection.
- `POST /api/launch` builds the desktop environment
  (`td_tmc_build_desktop_env`) and actually spawns the plan; response is 202
  `{ok,pid,name,command,args,cwd,managedAppId}` (500 `SPAWN_FAILED` on fork
  failure).
- `GET /api/services`: `/proc` snapshot → per-app server/UI/launcher grouping
  with `running` and stop-order `pids`.
- `POST /api/services/stop {"id"}`: stop-plan pids for one app (404 unknown);
  signalling is not performed yet.
- `tests/test-tmc-http.c`: a `marker.desktop` runs `/bin/sh -c "echo ok >
  $ROOT/marker"`; the test waits for the file and checks its content, proving
  the child really executed. Services routes assert `count=8`, `id=tmc`, stop
  `appId`, and unknown-app 404.

Evidence — module tests:

```
test-tmc-http: ok
test: td-tmc/test-tmc-http PASS
test: td-tmc OK (11)
```

## TD Desktop phase M0.5 (App migration) — td-tmc stop execution — 2026-12-13

`POST /api/services/stop` now really stops processes:

- Targets are revalidated immediately before every signal: `/proc` re-read,
  uid match, `td_tmc_identify` kind match, and a **scope guard** requiring the
  executable, cwd or a resolved argument to live under the server's
  `APPS_DIR` (an alternate/test instance cannot signal the live desktop).
- SIGTERM is sent to each validated target, the route re-checks every 20 ms up
  to `timeoutMs` (body field, else the app's TMC timeout), then SIGKILLs any
  survivor and reports `{appId,pids,signalled,killed}`.
- `tests/test-tmc-http.c` adds two fixture launchers: `tms/run-tms.sh` (trap
  TERM and exit) and `tmv/run-tmv.sh` (ignores TERM). The test launches each
  through `/api/launch`, confirms the pid is alive, calls the stop route
  (1500 ms for TERM, 200 ms for KILL), and polls until `/proc/<pid>` is gone;
  the SIGKILL case also asserts `"killed":1`.

Evidence — module tests:

```
test-tmc-http: ok
test: td-tmc/test-tmc-http PASS
test: td-tmc OK (11)
```

Still missing: systemd unit stop, wallpaper icons/import, UI, and the HTTP-port
decision. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmf filesystem execution — 2026-12-13

TMF now performs real filesystem work (new `src/td-tmf-fs.c`), porting
`App/TMF/src/files/{list,manage}.js`:

- **Ownership guard**: rename/copy/remove lstat the entry and require the
  current euid; a symlink is judged by its target (`stat`), matching the
  server's `assertOwned`.
- `td_tmf_name_valid`: single component only (non-empty, not "."/"..", no
  slashes or backslashes, no control bytes, ≤255 bytes).
- `td_tmf_list_dir`: skips unstat-able entries, follows symlinks for kind/size
  (broken links stay listable and flagged), sorts directories first then
  case-insensitive name.
- `td_tmf_mkdir` / `td_tmf_touch`: parent must exist and be owned; both fail on
  an existing target (`mkdir` EEXIST, `O_CREAT|O_EXCL`).
- `td_tmf_rename`: refuses identical paths, existing destinations and missing
  parents.
- `td_tmf_copy`: recursive files/folders, symlinks copied as links (never
  followed), regular files streamed at 64 KiB, collision names via
  `td_tmf_copy_name` → `name (copy).ext`, `name (copy 2).ext`, depth capped
  at 64.
- `td_tmf_remove`: files/unlinks, recursive folder removal by `lstat` +
  `unlink`/`rmdir`, never traverses symlinks, refuses `/`.
- CLI modes `--name-valid`, `--list`, `--mkdir`, `--touch`, `--rename`,
  `--copy`, `--remove PATH [recursive]`.
- `tests/test-tmf-fs.c`: private `mkdtemp` tree covering name validation,
  sorted listing (dir/file/link/broken + sizes), duplicate create failures,
  rename failures, copy collisions 1→2, recursive copy with a nested folder
  and symlink, non-recursive vs recursive delete, missing-path and `/`
  refusals.

Evidence — module tests:

```
test-tmf-archive: ok
test: td-tmf/test-tmf-archive PASS
test-tmf-disks: ok
test: td-tmf/test-tmf-disks PASS
test-tmf-fs: ok
test: td-tmf/test-tmf-fs PASS
test-tmf-paths: ok
test: td-tmf/test-tmf-paths PASS
test: td-tmf OK (4)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmf-fs.log`): 27 modules,
**201 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmf-fs.log`): **201/201 PASS**, `asan-test: OK (201 tests)`.

Still missing: archive/zip execution, cross-device transfer progress, disks
mount/unmount, search, HTTP API and UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmf search + file kinds — 2026-12-13

TMF's browser search and entry classification are now native:

- `td_tmf_file_kind` (`list.js fileKind`): "dir" for folders; otherwise the
  lowercase final extension selects "image" (png/jpg/jpeg/gif/webp/bmp/svg/
  avif/ico/nef), "video" (mp4/webm/mkv/mov/avi/m4v/ogv/ts/mts/m2ts), "audio"
  (mp3/ogg/wav/flac/m4a/aac/opus/wma/aiff/mid/midi), or "text" (the server's
  source/doc list); everything else (including dotfiles) is "other".
- `td_tmf_search`: case-insensitive substring over each entry's name and its
  root-relative path, recursive to depth 64, symlinks matched but never
  traversed, unreadable subfolders skipped, optional hit limit with a
  `truncated` flag. A folder's own matches are emitted before descending
  (same queue order as the reference search).
- CLI `--file-kind NAME [dir]` and `--search ROOT QUERY [limit]`.
- `tests/test-tmf-search.c`: mixed tree with nested folders and a directory
  symlink (proving no double traversal), order (`alpha.txt` → `sub/gamma.txt`
  → `sub/deep/x.txt`), relative-path matching (`sub/` → 3 hits), limit 1 →
  `truncated=1`, empty/no-match queries, missing root, and every file-kind
  class plus case-insensitive extensions and a `.bashrc` dotfile.

Evidence — module tests:

```
test-tmf-archive: ok
test: td-tmf/test-tmf-archive PASS
test-tmf-disks: ok
test: td-tmf/test-tmf-disks PASS
test-tmf-fs: ok
test: td-tmf/test-tmf-fs PASS
test-tmf-paths: ok
test: td-tmf/test-tmf-paths PASS
test-tmf-search: ok
test: td-tmf/test-tmf-search PASS
test: td-tmf OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmf-search.log`): 27
modules, **202 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmf-search.log`): **202/202 PASS**, `asan-test: OK (202
tests)`.

Still missing: archive/zip execution with progress, cross-device transfer,
disks mount/unmount, file viewer/playback jobs, HTTP API and UI. No
real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmf archive create/extract — 2026-12-13

TMF now creates and extracts archives through the system tools (new
`src/td-tmf-archive.c`), mirroring `manage.js` createArchive/extractArchive:

- Create (`td_tmf_archive_create`, formats `zip` / `tar.gz`):
  - every source must sit directly in the destination folder, be a regular
    file/folder (symlinks and special files rejected), be owned by the current
    uid, and have a unique basename;
  - the name is validated (single component, no control bytes, ≤200) and an
    existing `<name><ext>` fails;
  - the tool runs in the destination (`zip -r` or `tar -z -cf`) writing into a
    private `.tmf-archive-XXXXXX` staging folder, then `link(2)` publishes the
    output atomically (an existing file still wins) and staging is removed.
- Extract (`td_tmf_archive_extract`):
  - archive must be a regular, owned file; destination an owned folder; the
    output folder (`td_tmf_archive_folder`) must not exist;
  - **members are validated before extraction** with the existing
    `td_tmf_archive_members_valid` (no absolute/`..`/control/duplicate paths);
  - tar archives are additionally screened via `tar -tvf` (only `-`/`d` type
    flags, so links are refused); zip archives via `unzip -Z -v` Unix mode
    bits (only regular files/dirs);
  - extraction happens in `.tmf-extract-XXXXXX`, the staged tree is walked to
    reject symlinks/special files, only then is the output folder created and
    the top-level entries renamed into it; failures remove staging and the
    partial output.
- CLI `--archive-create DEST NAME FORMAT SOURCE...` and
  `--archive-extract ARCHIVE DEST`.
- `tests/test-tmf-archive-exec.c`: zip create→extract (contents match),
  existing-folder refusal, tar.gz create→extract of a subfolder,
  existing-archive/duplicate/outside-source/bad-name/unknown-format refusals,
  a crafted `../evil.txt` tar (rejected, nothing escapes), and a symlink zip
  (rejected; creator also refuses symlink sources).

Evidence — module tests:

```
test-tmf-archive-exec: ok
test: td-tmf/test-tmf-archive-exec PASS
test-tmf-archive: ok
test: td-tmf/test-tmf-archive PASS
test-tmf-disks: ok
test: td-tmf/test-tmf-disks PASS
test-tmf-fs: ok
test: td-tmf/test-tmf-fs PASS
test-tmf-paths: ok
test: td-tmf/test-tmf-paths PASS
test-tmf-search: ok
test: td-tmf/test-tmf-search PASS
test: td-tmf OK (6)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmf-arc.log`): 27 modules,
**203 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmf-arc.log`): **203/203 PASS**, `asan-test: OK (203 tests)`.

Still missing: progress reporting, cross-device transfer, disks mount/unmount,
file viewer/playback jobs, HTTP API and UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt scrollback + selection — 2026-12-13

TMT's screen model now keeps history and extracts selections:

- `td_tmt_vt` gains a growable history of rows that scroll off the **main**
  screen (initial 64, capped at `TD_TMT_HISTORY_MAX` = 2000; oldest freed when
  full). Alternate-screen scrolling is not recorded. `ESC c`/reset clears it.
- `td_tmt_vt_history_count` / `td_tmt_vt_history_row_text` expose retained
  lines (index 0 = oldest) using the same trailing-blank trimming as
  `td_tmt_vt_row_text`.
- `td_tmt_vt_selection_text(row1,col1,row2,col2)` normalizes reversed anchors,
  joins rows with `\n`, trims trailing blanks per row, skips wide-cell
  continuations and returns the byte length.
- CLI `--vt-history COLS ROWS TEXT` and
  `--vt-select COLS ROWS R1 C1 R2 C2 TEXT`.
- `tests/test-tmt-scrollback.c`: 3×10 screen fed five lines → history
  `one`/`two`; alt-screen feed keeps `history=0`; same-row `bcd`; reversed
  multi-row `bc\nde`; per-row blank trimming (`ab\ncd`); wide glyph (`a界b`,
  5 bytes); out-of-range and negative coordinates fail.

Evidence — module tests:

```
test-tmt-pty: ok
test: td-tmt/test-tmt-pty PASS
test-tmt-scrollback: ok
test: td-tmt/test-tmt-scrollback PASS
test-tmt-vt: ok
test: td-tmt/test-tmt-vt PASS
test: td-tmt OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt-scroll.log`): 27
modules, **204 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt-scroll.log`): **204/204 PASS**, `asan-test: OK (204
tests)`.

Still missing: scrolling through history in the widget, mouse selection,
combining attachments (Thai), clipboard integration, HTTP/session API and UI.
No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — TMG build execution + installed-root QEMU suite — 2026-12-14

Two gaps closed: TMG can now actually build a project, and the QEMU gate runs
its checks a second time from a payload installed on an ext4 disk instead of
only from the initramfs.

- **Build execution** (`src/td-tmg-exec.c`): `td_tmg_find_tme_cli` walks the
  four `findTmeCli` candidates and takes the first existing non-directory.
  `td_tmg_build_run` runs `<cli> build` with cwd = project path, a fixed argv
  (no shell), a fixed minimal environment, `PR_SET_NO_NEW_PRIVS` and a 300 s
  alarm — matching `build.js` semantics (`success` iff exit 0, exit code kept
  for failures, 64 KiB cap per stream with totals). stdout and stderr are
  drained together through `poll(2)`, so a chatty build cannot deadlock, and an
  exec failure is reported from a `O_CLOEXEC` errno pipe instead of being
  mistaken for exit 127.
- **CLI**: `--tme-find PROJECT` (exit 4 when no candidate) and `--build-run
  PROJECT` (`cli=`, `success=`, `exit=`, byte counters, truncation flags,
  `stdout-begin/end`, `stderr-begin/end`; exit 3 invalid, 4 no CLI, 5 failed
  build).
- **Tests** (`tests/test-tmg-build.c`): discovery order, successful build
  (`cwd=`/`built build`), second candidate `tme/bin/tme`, missing CLI, failing
  CLI exit 7, non-executable CLI (start failure ≠ failed build), bad/relative
  project paths, and a 3000-line dual-stream build that proves both pipes are
  drained concurrently (240000 bytes each, both truncated at 64 KiB).
- **QEMU install phase** (`tools/qemu-m05-guest.sh`): the guest now formats a
  second virtio disk (`/dev/vda`) as ext4, installs `bin/` + `lib/` under
  `/opt/tmos`, writes a 10-entry `install-manifest.txt`, mounts
  proc/sys/dev/devpts and runs `/opt/tmos/install-check.sh` via `chroot`: all
  10 versions, lib layout, TMF list, TMT VT, a fake-TME `td-tmg --build-run`,
  and a real `td-tmc --serve` health request over loopback. It then unmounts.
  This exercises the binaries from an installed root filesystem; it is not a
  bootable image (same kernel as the initramfs).

Evidence — module tests (`/tmp/td-tmg-build-test.log`):

```
test-tmg-build: ok
test-tmg-commands: ok
test-tmg-project: ok
test: td-tmg OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmg-build.log`): 27 modules,
**209 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`, `verify:
M0 gate passed`. ASan/leak (`make asan`, log `/tmp/td-asan-m05-tmg-build.log`):
**209/209 PASS**. QEMU guest gate (`/tmp/td-qemu-m05-run24.log`): **118
checks**, `[m05] RESULT PASS`, including the `[m05][installed]` chroot suite.

## TD Desktop phase M0.5 (App migration) — TMSystem startup output + boot pass — 2026-12-14

The remaining startup surfaces from `startup.js` are now ported: pane capture
for the UI and the boot-time pass that starts enabled entries.

- **Capture** (`src/td-tmsystem-exec.c`): new `td_tmsys_tmux_capture` runs a
  fixed argv with the same hardened child rules and fixed environment as the
  other tmux calls, but pipes stdout into a bounded buffer
  (`TD_TMUX_CAPTURE_MAX` = 256 KiB). `td_tmsys_tmux_capture_args` builds
  `-L tmsystem capture-pane -p -t tm-st-ID -S -200`.
- **Output** (`src/td-tmsystem-startup.c`): `td_tmsys_startup_output` refuses
  entries that are absent or not live (probe via `has-session`) and returns
  the captured text; the caller owns the buffer.
- **Boot pass**: `td_tmsys_startup_boot_run` mirrors `runStartupEntries` —
  disabled entries are counted and skipped, already-running sessions are
  skipped, an entry with a bad cwd counts as failed without aborting the
  rest, and counters are returned (`started/skipped/disabled/failed`). The
  pass is wired into `td_tmsys_http_serve` before the accept loop, so starting
  the API server starts enabled entries; a missing tmux is a no-op for the
  server (boot returns IO, caller ignores it).
- **HTTP**: `GET /api/startup/<id>/output` → `{"running":true,"text":…}`
  (jb_str escapes control bytes/ANSI newlines), `409 NOT_RUNNING` for a live
  probe miss, `404 ENTRY_NOT_FOUND` for an unknown id.
- **CLI**: `--startup-output DIR ID [TOOL_ROOT]` (prints `running=1`,
  `output-begin/end`) and `--startup-boot DIR FILES_ROOT [TOOL_ROOT]` (prints
  the four counters).
- **Tests**: stateful fake tmux gained `capture-pane`. CLI covers live output
  (`pane:tm-st-…`), unknown-id failure, and a dedicated boot store with one
  enabled entry, one disabled entry and one invalid-cwd entry: first pass
  `started=1 skipped=0 disabled=1 failed=1`, second pass
  `started=0 skipped=1 disabled=1 failed=1`. HTTP covers output after run,
  409 after stop, 404 for an unknown id, and a second server started over a
  pre-written store to prove the serve-time boot pass actually starts the
  enabled entry (its `/output` returns the fake pane) while the disabled one
  stays stopped.
- **QEMU guest**: +4 checks — CLI output, boot skipped while running, boot
  disabled, and HTTP `/output` (total 93).

Evidence — module tests (`/tmp/tmsys-output-boot3.log`):

```
test-tmsys-files: ok
test-tmsys-http: ok
test-tmsys: ok
test: td-tmsystem OK (3)
```

Manual CLI sample (fake tmux):

```
running=1
output-begin
pane:tm-st-1cbe4dcd
second-line

output-end
started=0 skipped=1 disabled=0 failed=0
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-output.log`): 27
modules, **208 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-output.log`): **208/208 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run21.log`): **93 checks**, `[m05] RESULT PASS`.

Limitations: capture is truncated at 256 KiB, the boot pass runs
synchronously before the server accepts connections, and enabling/disabling
at boot still has no UI.

## TD Desktop phase M0.5 (App migration) — TMSystem startup enable/disable + live session state — 2026-12-14

Startup entries now behave like the reference manager: the store carries an
`enabled` flag, and every list/run/stop decision asks the real tmux server
whether `tm-st-<id>` is alive.

- **Model** (`src/td-tmsystem-startup.c`): `td_tmsys_startup_set_enabled`
  flips the persisted flag and rejects unknown ids. `td_tmsys_startup_run`
  now probes the session before spawning and returns `TD_ERR_BUSY` when it is
  already alive. The cwd is still resolved/validated first, so an invalid
  entry never even spawns the probe (a deliberate, safer ordering than
  `startup.js`, which probes first).
- **Live detection** (`src/td-tmsystem.c`, `src/td-tmsystem-exec.c`):
  `td_tmsys_tmux_has` builds `-L tmsystem has-session -t tm-st-ID`;
  `td_tmsys_tmux_session_running` runs it through the existing hardened
  runner and treats *any* failure (exit 1, no server, missing tmux) as
  `running=0`, matching the JS wrapper's catch-all `hasSession`.
- **HTTP** (`src/td-tmsystem-http.c`): `GET /api/startup` entries now carry
  `"running":true|false` next to `enabled`; added
  `PATCH /api/startup/<id>` (`{"enabled":bool}`),
  `DELETE /api/startup/<id>`, and `POST /api/startup/<id>/stop`.
  `POST …/run` maps `TD_ERR_BUSY` to **409 `ALREADY_RUNNING`**, and stop
  returns **409 `NOT_RUNNING`** when no session exists. The exact
  `/api/startup/<id>` path parser now distinguishes the entry URL from the
  `/run` and `/stop` suffixes instead of matching only `/run`.
- **CLI**: `--startup-enable DIR ID 0|1` (invalid flag or unknown id exits 3).
- **Tests** (`tests/test-tmsys-files.c`, `test-tmsys-http.c`): the fake tmux
  is now stateful — `new-session` creates a per-session stamp, `has-session`
  reports it, `kill-session` removes it — so tests exercise live detection
  without a tmux server. New coverage: second run refused, enable/disable
  persisted in `startup.json`, invalid flag and missing id, HTTP
  `running:true` after run, rerun 409, PATCH persist, malformed/unknown
  PATCH, stop, stop twice 409, `running:false`, re-run, delete, and run of a
  deleted entry 404.
- **QEMU guest** (`tools/qemu-m05-guest.sh`): same stateful fake tmux, plus
  CLI rerun-refused / disable / list-disabled checks and HTTP
  running/disable/stop/stop-twice/stopped/delete checks (+9).

Evidence — module tests (`/tmp/tmsys-startup-state3.log`):

```
test-tmsys-files: ok
test-tmsys-http: ok
test-tmsys: ok
test: td-tmsystem OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-startup.log`): 27
modules, **208 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-startup.log`): **208/208 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run20.log`): **89 checks**, `[m05] RESULT PASS`.

Still missing: `GET /api/startup/<id>/output` (capture-pane), boot-time
`runStartupEntries`, file browser/editor UI, an installed sudoers/polkit
drop-in, and any real-hardware claim.

## TD Desktop phase M0.5 (App migration) — TMSystem files mutations + multipart upload — 2026-12-14

The files API is now writable, matching `files.js` mutations plus a bounded
upload path for the UI:

- **Entry operations** (`src/td-tmsystem-files.c`):
  `td_tmsys_entry_name_valid` mirrors `validateEntryName` (1..255 bytes, no
  control characters, `/`, `\\`, `.`, `..`, `.tmsystem-tmp`).
  `td_tmsys_create_file`/`_save_file`/`_mkdir` resolve through the jail,
  refuse an existing target for create/mkdir, create missing parents below
  the root, and write through a sibling temp file + fsync + rename.
  `td_tmsys_rename_entry` moves within the same directory, refuses the root,
  invalid names and existing targets, and returns the new relative path.
  `td_tmsys_delete_entry` refuses the root and removes directories recursively
  with `lstat` so symlinks are unlinked, never followed; `remove_tree` has a
  128-level cap.
- **`do_not_follow_target` now real**: `td_tmsys_path_resolve` inspects the
  parent for rename/delete (parent realpath must stay inside the root), so a
  symlink pointing outside can still be renamed/deleted as a link without
  exposing its target.
- **Upload** (`td_tmsys_write_upload`): validates the filename, requires the
  target directory to exist inside the root, stages beside the target and
  renames into place; `overwrite=0` refuses an existing name.
- **HTTP routes** (`src/td-tmsystem-http.c`): `POST /api/files/create`,
  `/api/files/save`, `/api/files/mkdir`, `/api/files/rename`,
  `DELETE /api/files?path=`, and `POST /api/files/upload?path=DIR[&overwrite=1]`.
  Upload parses `multipart/form-data` in memory (8 MiB body cap, 32 parts),
  takes only the basename of each `filename=`, rejects duplicate names and
  preflights conflicts so a request does not half-commit. Error mapping adds
  409 `EXISTS`; JSON bodies are capped at 64 KiB.
- **Two bugs caught while testing**:
  1. The request header parser kept walking past the blank line into the
     body, so a multipart part's `Content-Type: application/octet-stream`
     overwrote the request `Content-Type`. It now stops at the empty line
     (`end == line`), which also closes a body-as-headers injection path.
  2. The multipart loop treated the boundary that *follows* a part as a
     closing delimiter, silently dropping every file after the first. It now
     consumes the separator, then checks for `--` (closing) or CRLF (next
     part).
  Also fixed `js_string` to skip whitespace after `:`, so JSON like
  `{"path": "x"}` (with a space) parses — the startup parser benefits too.
- CLI: `--files-create`, `--files-save`, `--files-mkdir`, `--files-rename`,
  `--files-delete`, `--files-upload`.
- Tests: `test-tmsys-files.c` adds create/duplicate, save, nested mkdir,
  rename/root refusal/separator refusal/existing target, delete file/missing/
  symlink-target-intact/recursive dir/root refusal, and upload
  write/conflict/overwrite/invalid name/missing dir. `test-tmsys-http.c` adds
  all six routes over a real socket, 409/400/404 mapping, symlink delete (with
  `/etc/passwd` still present), two-part multipart upload, conflict, overwrite,
  traversal dir, missing dir, missing boundary, and basename reduction.
- QEMU guest adds create/save/mkdir/rename/delete, multipart upload,
  upload escape and uploaded-body checks (8 new checks).

Evidence — module tests:

```
test-tmsys-files: ok
test-tmsys-http: ok
test-tmsys: ok
test: td-tmsystem OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-fsops.log`): 27
modules, **208 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-fsops.log`): **208/208 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run19.log`): **80 checks**, `[m05] RESULT PASS`.

Still missing: file browser/editor UI, upload progress/cancel sessions,
startup enable/disable + live tmux session detection, an installed
sudoers/polkit drop-in, and real-hardware claims.

## TD Desktop phase M0.5 (App migration) — TMSystem files/startup execution + HTTP API — 2026-12-14

TMSystem now exposes the two remaining non-privileged server areas, ported
from `Server App/TMSystem/server/{files.js,startup.js}`:

- **Files root jail** (`src/td-tmsystem-files.c`): `td_tmsys_path_clean`
  rejects NUL/control characters, backslashes, >1024-byte paths, `.`/`..`
  segments, >255-byte segments, and the reserved `.tmsystem-tmp`; absolute
  paths are accepted only below the real root. `td_tmsys_path_resolve` walks to
  the deepest existing ancestor and realpaths it before every operation, so a
  symlink cannot lead outside the root; `forbid_symlink_parent` protects
  startup cwd resolution.
- **Listing/read**: `td_tmsys_list_dir` sorts directories first then
  case-insensitive names, caps at 5000 entries with a `truncated` flag, hides
  `.tmsystem-tmp`, reports symlink targets as `file`/`dir` while keeping
  `is_symlink`, and leaves broken links as `symlink`. `td_tmsys_read_file`
  reads only regular files up to a caller byte cap.
- **Startup store**: `td_tmsys_startup_{add,remove,find,serialize,parse,load,
  save}` implement the v1 `{"version":1,"entries":[...]}` store at
  `<data_dir>/startup.json`, atomic write (temp + fsync + rename) with mode
  0600; add trims name/command and reuses `td_tmsys_entry_validate`, ids are
  8 hex characters.
- **Startup run**: `td_tmsys_startup_run` resolves `cwd` inside the files root
  (symlinked parents refused, must be a directory), then runs a fixed argv
  `tmux -L tmsystem -f /run/user/tmsystem/tmux.conf new-session -d -s tm-st-ID
  -x 120 -y 30 -c CWD CMD` through `td_tmsys_tmux_run` (no shell, hardened
  child, fixed env, `tool_root` only for fake-tool self-tests).
- **Loopback API** (`src/td-tmsystem-http.c`, `--serve PORT DATA_DIR
  FILES_ROOT [TOOL_ROOT]`): `GET /api/health`, `GET /api/files?path=`,
  `GET /api/files/content?path=`, `GET /api/startup`,
  `POST /api/startup`, `POST /api/startup/<id>/run`; every request must have a
  loopback `Host` and a loopback-or-absent `Origin`, the server binds
  `127.0.0.1` only, per-client recv/send timeout is 5 s, and errors map to
  400/403/404/405/413.
- **Bug caught while testing**: `td_tmsys_session_name_valid` is a boolean
  predicate, not a `TD_OK` return; `td_tmsys_startup_session` compared it with
  `!= TD_OK`, so every `tm-st-*` session came out empty. It now uses
  `!td_tmsys_session_name_valid`.
- Tests: `tests/test-tmsys-files.c` (path cleaning, listing order/types/sizes,
  symlink escapes, file read, startup add/list/remove, atomic 0600 store,
  fake-tmux argv, cwd escape refused) and `tests/test-tmsys-http.c` (all six
  routes, Host/Origin guards, traversal and symlink 400s, 413 read cap, 404/405
  mapping) run the built binary/HTTP server via the new `tmsys_start_server`/
  `tmsys_http` helpers.
- QEMU guest adds files list/escape/read/symlink, startup add/list/run/argv,
  and TMSystem HTTP files/traversal/symlink checks (the serve block brings
  `lo` up and waits for the `port=` line; the earlier no-NIC guest had not yet
  enabled loopback).

Evidence — module tests:

```
test-tmsys-files: ok
test-tmsys-http: ok
test-tmsys: ok
test: td-tmsystem OK (3)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-files.log`): 27
modules, **208 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-files.log`): **208/208 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run18.log`): **72 checks**, `[m05] RESULT PASS`.

Still missing: upload/save/delete/rename/mkdir routes, file viewer/editor UI,
startup enable/disable + live tmux session detection, an installed
sudoers/polkit drop-in, and real-hardware claims.

## TD Desktop phase M0.5 (App migration) — td-tmsystem privileged helper entry point — 2026-12-14

`td-tmsystem --helper` is now the rooted entry point the server calls via
`sudo -n` (or any setuid wrapper), with the request on stdin:

- Line protocol: one `key=value` per line (values may contain spaces), max 32
  lines / 8 KiB, no blank lines, unknown or duplicate keys rejected. Accepted
  keys: `action`, `device`, `root`, `new`, `fs`, `label`, `uuid`, `target`,
  `uid`, `gid`, `part`, `enabled`, and (self-test only) `tool_root`, `fstab`,
  `data_dir`.
- Invocation gate `td_tmsys_helper_allowed(ruid, euid, sudo_mode, tool_root)`:
  a privileged caller (sudo/setuid: `ruid != euid` or `SUDO_UID` set) must be
  euid 0 and may **not** pass `tool_root`; direct root is trusted; an
  unprivileged caller may only use the fake-tool self-test mode.
- Privileged mode pins `/etc/fstab` and `/var/lib/tmos/tmsystem/mounts`, rejects
  path overrides, requires `uid=`/`gid=`, and under sudo/setuid requires them
  to equal `SUDO_UID`/`SUDO_GID` (so a user cannot mount files owned by another
  account).
- The helper rebuilds the plan itself and re-checks every `argv[0]` against the
  fixed tool allowlist (`td_tmsys_plan_tools_valid`), then validates `device`
  (and `root`) against its **own** `lsblk -P` inventory
  (`td_tmsys_lsblk_capture` + `td_tmsys_disk_allowed`); `new=` must be a
  partition node of that same disk.
- Execution uses a fixed minimal environment (`PATH=/usr/sbin:/usr/bin:/sbin:/bin`,
  `LC_ALL=C`, `LANG=C`, `HOME=/`), sets `PR_SET_NO_NEW_PRIVS` in every child,
  clears supplementary groups when euid is 0, and drops to the caller's real
  uid/gid in self-test mode (`td_tmsys_disk_execute_safe`).
- `--helper-gate RUID EUID SUDO_MODE TOOL_ROOT` exposes the policy to tests.
- Bug caught while testing: `td_tmsys_disk_allowed` returns 1/0, but the first
  helper guard compared it with `TD_OK` (0), which inverted the check and let a
  system disk through. It now compares against 1.
- `tests/test-tmsys.c` runs the helper through a stdin-capable harness
  (`tmsys_run_input`) with a fake `lsblk` + recording tools: mount ok, system
  disk rejected, unknown device rejected, cross-disk `new=` rejected, unknown
  and duplicate keys rejected, missing `tool_root` rejected, auto-mount
  enable/disable through the helper, and all five gate-policy cases.
- QEMU guest runs the helper as its boot user with the fake tool directory and
  checks mount execution, the recorded argv, the system-disk rejection, the
  unknown-key rejection and both gate cases.

Evidence — module tests:

```
test-tmsys: ok
test: td-tmsystem OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-helper2.log`): 27
modules, **206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-helper2.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run14.log`): **61 checks**, `[m05] RESULT PASS`, adding
`tmsystem-helper-mount`, `-mount-log`, `-denied`, `-badkey`, `-gate` and
`-gate-sudo`.

Still missing: an installed sudoers/polkit drop-in, files/startup execution,
HTTP API and UI. The QEMU run is root-direct self-test with fake tools, not a
real privileged mount; no real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmsystem disk helper execution — 2026-12-14

The disk action plan can now be executed, and fstab auto-mount is a real file
transaction (`src/td-tmsystem-exec.c`):

- `td_tmsys_disk_execute` walks the plan with `fork`/`execv` (no shell, no
  `system`), passing the fixed argv array, stopping at the first non-zero exit
  and reporting `<tool> exited <n>`; `tool_root` lets callers/tests resolve the
  tool basename under a recording fake directory instead of `/usr/bin` and
  `/usr/sbin`.
- `td_tmsys_fstab_update` implements auto-mount enable/disable: rejects
  symlink/non-regular or >64 KiB fstab, validates UUID (`hex/-`, 8..64),
  refuses an existing untagged `UUID=<uuid>` line, removes old
  `# TMSYSTEM-AUTOMOUNT=<uuid>` lines, requires the mount folder to be an
  existing directory inside `data_dir` after `realpath`, escapes space/tab/
  backslash as `\040`/`\011`/`\134`, appends
  `UUID=<uuid> <mount> auto defaults,nofail,x-systemd.device-timeout=10s
  [,uid=,gid=,umask=0022] 0 0 <marker>`, and writes through a same-directory
  `mkstemp` + `fchmod`/`fchown` + `fsync` + `rename` while preserving
  mode/owner.
- CLI `--disk-exec ACTION DEVICE [fs= label= target= root= part= new= uuid=
  uid= gid= enabled= tool_root= fstab= data_dir=]` prints the plan then
  `exec=ok`; auto-mount prints `fstab=enabled|disabled` before running
  `systemctl daemon-reload`.
- `tests/test-tmsys.c` builds a fake tool directory whose scripts append their
  argv to a log, then verifies mount/format/reset execution, a failing tool
  (exit 7) aborting the plan, fstab enable (marker, `\040` escaping, exfat
  uid/gid/umask options, original line kept), disable (marker removed),
  duplicate-UUID refusal, symlink refusal and mount-target-outside-data-dir
  refusal. The ASan run also caught a stack overrun in the test's own argv
  arrays, which was fixed (the arrays now carry an explicit trailing NULL).
- QEMU guest creates the same recording fake tools and checks mount, format,
  format log, fstab enable and the written marker.

Evidence — module tests:

```
test-tmsys: ok
test: td-tmsystem OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-exec3.log`): 27
modules, **206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-exec3.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run12.log`): **55 checks**, `[m05] RESULT PASS`, adding
`tmsystem-exec-mount`, `tmsystem-exec-format`, `tmsystem-exec-mount-log`,
`tmsystem-exec-fstab` and `tmsystem-exec-fstab-write`.

Still missing: wiring the helper into an actual privileged entry point
(polkit/sudo policy, dropping privileges), startup execution, files HTTP API,
UI. No real-hardware claim: the guest uses recording fake tools, not mounts.

## TD Desktop phase M0.5 (App migration) — td-tmsystem disk action plans — 2026-12-14

The privileged disk helper now has a pure command-plan model instead of only
path validation (`src/td-tmsystem.c`, `td_tmsys_disk_plan`):

- `mount`: `/usr/bin/mount [-o uid=UID,gid=GID,umask=0022] DEVICE TARGET`;
  the option only appears for vfat/fat/exfat/ntfs/ntfs3, target must be an
  absolute path, fs is required.
- `unmount`: `/usr/bin/umount MOUNTPOINT` (falls back to the device when no
  target is supplied).
- `format`: `mkfs.ext4 -F [-L label]`, `mkfs.vfat -F 32 [-n label]` or
  `mkfs.exfat [-L label]`, then `udevadm settle --timeout=10`; labels are
  trimmed to `[A-Za-z0-9._ -]` and the per-fs limit (16/11/15).
- `rename`: `e2label` / `fatlabel` / `exfatlabel` by fs type, same label
  sanitising, then udev settle; unsupported fs is rejected.
- `delete-partition`: `parted -s ROOT rm N` (N 1..128) + udev settle.
- `create-partition`: `parted -s -a optimal DEVICE mkpart primary
  fat32|ext4 0% 100%` + udev settle, followed by the format plan for
  `new=/dev/...` when the caller knows the new node.
- `reset-disk`: `wipefs -a DEVICE` + `parted -s DEVICE mklabel gpt` + udev
  settle.
- `auto-mount-partition`: `systemctl daemon-reload`; the fstab rewrite
  (marker `# TMSYSTEM-AUTOMOUNT=<uuid>`, uid/gid/umask options, atomic rename)
  stays in the privileged caller.
- Plan container caps at 4 commands × 16 args, so every helper action is a
  fixed argv array with no shell interpolation.
- CLI `--disk-plan ACTION DEVICE [fs=.. label=.. target=.. root=.. part=..
  new=.. uid=.. gid=..]` prints `cmds=N` and `cmdN.argM=...`.
- `tests/test-tmsys.c` checks exfat mount options, ext4 mount without `-o`,
  umount target, ext4/fat32 format (label truncation to 11), exfat rename,
  parted delete/reset/create plans, daemon-reload, and rejects mount without
  target/fs, ntfs format/rename, part=0, `..` device paths and unknown
  actions.

Evidence — module tests:

```
test-tmsys: ok
test: td-tmsystem OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-plan.log`): 27
modules, **206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-plan.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run10.log`): **50 checks**, `[m05] RESULT PASS`, adding
`tmsystem-plan-mount`, `tmsystem-plan-format`, `tmsystem-plan-reset` and
`tmsystem-plan-create` in the guest.

Still missing: actually executing the plan in a privileged helper (uid/gid,
fstab write, udev wait), startup execution, files HTTP API, UI. No
real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmsystem disk models — 2026-12-14

TMSystem gained the read-only disk inventory that the Disks page and the
privileged helper both need:

- `td_tmsys_disks_parse` reads real `lsblk -P` output (one `KEY="value"` line
  per device, children linked by `PKNAME`, `\n` unescaped in `MOUNTPOINTS`) into
  `td_tmsys_disks`. Only `TYPE="disk"` devices are listed; loop/ram/zram/sr and
  the system disk are dropped.
- System detection matches `/`, `/boot`, `/boot/efi`, `/var`, `/usr`, `/etc`
  and `[SWAP]` on any device in the subtree, then propagates from that device
  to its parent through `PKNAME` until stable; excluded disks are counted in
  `hidden_system` so the UI can explain the empty state. Partitions keep
  name/size/fstype/mount/uuid/swap.
- `td_tmsys_device_path_valid` enforces the helper's `^/dev/[A-Za-z0-9_./+-]+$`
  shape (no `..`, no shell metacharacters), `td_tmsys_disk_action_valid`
  accepts exactly the eight TMF-parity actions, `td_tmsys_disk_allowed` only
  allows paths present in the filtered inventory (so a hidden system disk is
  refused even if the caller guesses its path), and
  `td_tmsys_fstab_automount` recognises the `# TMSYSTEM-AUTOMOUNT=<uuid>`
  marker.
- CLI: `--disks FILE [FSTAB]` prints `disks=`, `hidden=`, per-disk
  size/transport/model/removable and per-partition mount/fstype/swap/automount;
  `--disk-action ACTION`; `--disk-allowed FILE DEVICE`.
- `tests/test-tmsys.c` builds an lsblk fixture with an NVMe system disk, a USB
  disk (two partitions, one auto-mounted in the fstab fixture), a SATA data
  disk, a `/var`-mounted disk, and a loop device: expects `disks=2 hidden=2`,
  correct sizes/transport/automount flags, and `allowed=0` for the NVMe
  partition, `/var` partition, loop device and injection attempts.

Evidence — module tests:

```
test-tmsys: ok
test: td-tmsystem OK (1)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmsys-disks.log`): 27
modules, **206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmsys-disks.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run9.log`): **46 checks**, `[m05] RESULT PASS`, including
`tmsystem-disk-hidden`, `tmsystem-disk-part`, `tmsystem-disk-action`,
`tmsystem-disk-allowed` and `tmsystem-disk-denied` in the guest.

Still missing: the privileged helper execution itself (mount/format/partition),
startup execution, files HTTP API, UI. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt multiplexed HTTP loop — 2026-12-14

`td_tmt_http_run` is now a poll-based multiplexer instead of a stream-blocking
accept loop:

- One `poll()` covers the listen socket and up to 32 open SSE streams; streams
  tick every 50 ms, so a client can `POST .../input|resize`, open another
  terminal, or call `GET /api/health` while its stream stays open.
- `handle_request` only writes the SSE preamble and returns
  `HTTP_STREAM_STARTED`; the run loop registers a `stream_conn {fd,id,cursor,
  last_ping_ms}` and `stream_tick` drains the journal, emits the exit event,
  and pings. A session deleted under a stream drops the connection next tick.
- Client half-close is detected with `poll` HUP/ERR plus a non-blocking peek;
  accepted sockets get 5 s send/receive timeouts, so one slow client cannot
  stall the others.
- `tests/test-tmt-http.c` opens a stream on a live `cat`, then on other
  connections writes `abc\n` (base64), resizes 100×40, and reads health
  (`sessions:4`) while the stream stays open; the echoed `abc` arrives as
  `data: YWJj`, and deleting the session closes the stream. The old loop would
  hang on the first input request.
- `td_tmt_http_run` cleans all stream fds on SIGTERM/SIGINT.

Evidence — module tests:

```
test-tmt-http: ok
test-tmt-pty: ok
test-tmt-scrollback: ok
test-tmt-session: ok
test-tmt-vt: ok
test: td-tmt OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt-mux.log`): 27 modules,
**206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt-mux.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run8.log`): **40 checks**, `[m05] RESULT PASS`.

Still missing: in-process UI transport, terminal widget, mouse selection, Thai
combining attachment, clipboard. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt SSE `/stream` — 2026-12-14

`GET /api/terminal/<id>/stream` now answers Server-Sent Events instead of 501:

- Every session keeps a 64 KiB output journal (`src/td-tmt-session.c`) addressed
  by an absolute byte sequence starting at 0. `td_tmt_sessions_pump` drains all
  non-blocking PTY masters into it; `output_at(from)` copies buffered bytes and
  returns the next sequence, and `poll_exit` reports the child status.
- One SSE data event per chunk: `id: <end-offset>` + `data: <base64>`, so a
  reconnect can resume with `Last-Event-ID` (standard EventSource behaviour) or
  `?since=<offset>` for the first connect; bytes before the journal window are
  skipped and the client continues at the oldest retained byte.
- `event: exit` with `{"code":<n>,"signal":null}` (or `signal:true` for a
  signal death) closes the response after the final drain, so `curl`/`EventSource`
  see EOF; `retry: 500` and a `: ping` every idle second keep proxies awake and
  detect a vanished client via a failed write.
- `td_tmt_sessions_read` now reads from the same journal (per-session cursor),
  and `td_tmt_sessions_output_seq` exposes the current sequence.
- `tests/test-tmt-http.c` covers buffered replay (`id: 14`, base64 output,
  exit event), full stream (`ABCDEFGH`), `Last-Event-ID: 4` → only `EFGH`,
  `?since=6` → only `GH`, live output arriving after connect (`sleep 0.5`),
  and `DELETE .../stream` → 405.
- Known limitation at the time: the HTTP loop was single-threaded and
  `send_stream` held the connection until the shell exited or the client
  disconnected, so an open stream blocked other API requests. Fixed by the
  multiplexed poll loop in the next slice.

Evidence — module tests:

```
test-tmt-http: ok
test-tmt-pty: ok
test-tmt-scrollback: ok
test-tmt-session: ok
test-tmt-vt: ok
test: td-tmt OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt-sse.log`): 27 modules,
**206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt-sse.log`): **206/206 PASS**. QEMU guest gate
(`/tmp/td-qemu-m05-run7.log`): **40 checks**, `[m05] RESULT PASS` — includes
`tmt-http-spawn` (`POST /api/terminal`) and `tmt-http-sse` (`GET
/api/terminal/t1/stream` → base64 output + `event: exit`) over guest loopback.

Still missing: multiplexed HTTP so input can be posted while a stream is open,
SSE reconnect while output is flowing in the guest, terminal widget, mouse
selection, Thai combining attachment, clipboard. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt JSON HTTP API — 2026-12-13

New `src/td-tmt-http.c` serves TMT's spec §5 routes on 127.0.0.1:

- `GET /api/health` → `{ok,name,version,pty,sessions}`; `GET /api/config` →
  limits (`maxSessions`/`launchMax`/`launchTtlMs`/cols/rows/`scrollback`);
- `POST /api/launch/terminal {cwd,command}` (202 queued, 400 on invalid) and
  `GET /api/launch/claim` (oldest live request or 204);
- `POST /api/terminal {cols,rows,cwd,command?}` (201 with id/pid; default
  command `exec /bin/sh`, optional `command` runs `sh -c`), `GET
  /api/terminal`, `GET|DELETE /api/terminal/<id>`;
- `POST /api/terminal/<id>/input {data:<base64>}` (decoded bytes → PTY,
  returns bytes written) and `POST /api/terminal/<id>/resize {cols,rows}`
  (API limits, 400 otherwise); `/stream` answers 501 until SSE lands.
- Host/origin-agnostic loopback like TMC/TMGit; one request per connection,
  16 KB headers, 1 MB body, 5 s receive timeout, SIGTERM/SIGINT stop.
- Fixed a real fd-leak bug found by the new test: PTY masters, the listen
  socket, and accepted client sockets are now `FD_CLOEXEC`, so a spawned shell
  no longer inherits the server's sockets (which had kept HTTP responses from
  ever reaching EOF).
- CLI `--serve PORT` (0 = ephemeral, prints `listening=<port>`).
- `tests/test-tmt-http.c` drives a real loopback socket through health/config,
  empty launch claim, queue push/claim, terminal spawn/list/get/input/resize,
  validation errors, 404/405/501, and delete.

Evidence — module tests:

```
test-tmt-http: ok
test-tmt-pty: ok
test-tmt-scrollback: ok
test-tmt-session: ok
test-tmt-vt: ok
test: td-tmt OK (5)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt-http.log`): 27 modules,
**206 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt-http.log`): **206/206 PASS**, `asan-test: OK (206
tests)`. QEMU guest gate now also probes the TMT API on guest loopback:
**38 checks**, `[m05] RESULT PASS` (log `/tmp/td-qemu-m05-run6.log`).

Still missing: SSE `/stream` (seq/Last-Event-ID), session title/model
tracking, the terminal widget, mouse selection, combining attachments (Thai),
and clipboard integration. No real-hardware claim.

## TD Desktop phase M0.5 (App migration) — td-tmt session registry + launch queue — 2026-12-13

New `src/td-tmt-session.c` backs TMT's `/api/terminal*` and
`/api/launch/terminal`+`/api/launch/claim` model:

- registry of up to 16 PTY sessions created with `td_tmt_sessions_spawn`
  (id `t1`…, cwd must be `NULL`/empty or an absolute existing directory,
  cols 10–1000 and rows 5–1000, master fd switched to non-blocking);
- `read` returns bytes, `0` on EOF, `TD_TMT_AGAIN` (-2) when nothing is
  buffered; `write`/`resize`/`wait`/`close`/`find` plus `fd`/`cols`/`rows`/`pid`
  accessors; `destroy` closes every live PTY;
- launch queue: up to 50 entries, each valid for 30 s on the caller's clock,
  FIFO `claim` drops expired entries, `pending` counts only live ones, and
  pushes reject empty commands, control bytes, and relative cwds;
- CLI `--session-demo` (spawn `sh -c 'printf hello'` at 80×24, read `hello`,
  exit 0, resize 100×40 ok, 5×40 rejected, second session `exit 7`, close
  bookkeeping, missing id → -4) and `--launch-demo` (FIFO claim, future entry
  not yet pending, 30 s expiry, validation, full queue → `TD_ERR_BUSY` -6,
  50 entries drain in order, `first=f0`).
- `tests/test-tmt-session.c`.

Evidence — module tests:

```
test-tmt-pty: ok
test-tmt-scrollback: ok
test-tmt-session: ok
test-tmt-vt: ok
test: td-tmt OK (4)
```

Full gate (`make verify`, log `/tmp/td-verify-m05-tmt-sessions.log`): 27
modules, **205 tests PASS**, `check-deps: OK (30 artifacts, allow-ABI only)`,
`verify: M0 gate passed`. ASan/leak (`make asan`, log
`/tmp/td-asan-m05-tmt-sessions.log`): **205/205 PASS**, `asan-test: OK (205
tests)`. QEMU guest gate re-run with the two new checks (`--session-demo`,
`--launch-demo`): **37 checks**, `[m05] RESULT PASS` (log
`/tmp/td-qemu-m05-run5.log`).

Still missing: the HTTP/SSE transport, the terminal widget, mouse selection,
combining attachments (Thai), and clipboard integration. No real-hardware
claim.

## TD Desktop phase M0.5 (App migration) — QEMU guest gate — 2026-12-13

New `App/TD/tools/qemu-m05-guest.sh` builds a self-contained initramfs (host
kernel + TD libraries + all nine app binaries + bash/git/zip/tar) and boots it
in QEMU (`q35`, `accel=kvm:tcg`, `-net none`, `rdinit=/init`) as an
unprivileged user. Inside the guest it exercises:

- loader/version smoke of `td-tmc`, `td-tmgit`, `td-tmt`, `td-tmsystem`,
  `td-tmf`, `td-tmv`, `td-tms`, `td-tml`, `td-tmg`, `td-shell` with `libtd-*`
  resolved from `/td/lib`;
- TMF list/search/copy, zip + tar.gz create→extract with content checks, and a
  crafted `../evil.txt` tar rejected (rc 3, nothing outside the destination);
- TMT grid, scrollback history, and a real PTY run (guest devpts mounted,
  `/dev/ptmx` link) including command output and exit code;
- TMGit create/add/commit/HEAD ls-tree through the guest's `git`;
- TMC `--sha256`, TMSystem `--service-port`, TMV `--duration`, TML
  `--instance-name`, TMS `--rtmp`, TMG `--project-name`;
- TMC JSON HTTP API on guest loopback (`ip link set lo up`, then bash
  `/dev/tcp` → `GET /api/health` returns `{"ok":true}`).

Evidence — `bash tools/qemu-m05-guest.sh` (log `/tmp/td-qemu-m05-run4.log`):

```
[m05] PASS version-td-tmc ... version-td-shell (10)
[m05] PASS tmf-list tmf-search tmf-copy tmf-zip tmf-zip-extract
      tmf-zip-content tmf-tgz tmf-tgz-extract tmf-tgz-content
      tmf-evil-refused
[m05] PASS tmt-grid tmt-history tmt-pty tmt-pty-exit
[m05] PASS tmgit-create tmgit-add tmgit-commit tmgit-files
[m05] PASS tmc-sha256 tmsystem-ssh tmv-duration tml-name tms-rtmp
      tmg-name
[m05] PASS tmc-http-health
[m05] RESULT PASS
QEMU_EXIT=0
```

35 checks pass; `qemu-m05-guest` exits 0 and checks the `RESULT PASS` marker in
the serial log. First run failed only because the guest had no devpts (PTY
spawn `ENOENT`); the script now mounts `devpts` and links `/dev/ptmx`. This is
build/fixture-level evidence, not a real-hardware claim.

Planned QEMU steps recorded in `docs/td/M05-app-migration.md`: full module test
suite inside the guest, ASan-in-guest, all TMC HTTP routes, TMT session
manager, and a real Wayland client on QEMU/virtio-gpu once M2 lands.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-sixth slice (StatusNotifier tray model in td-shell) — 2026-12-13

The tray model (`td_tray`/`td_tray_menu`, `td-tray.c`) is used by `td-trayd`,
but `set_status`/`count_status`/`index` had no hosting program; this slice adds
`--tray` to `td-shell`.

- `td-shell/src/main.c`:
  - `--tray` mode (`tray_demo()` + `tray_print_item()`/`tray_print_menu()`).
  - register app1 (active), app2 (passive), app3 (needs-attention) → count=3;
    index app1=0 app2=1 app3=2 missing=-1; counts active=1 passive=1 needs=1.
  - app1 menu: "Open" (id -1), "Mute" (id 42, checkmark state 0), separator.
  - re-register app1 → rc=0 count=3, title becomes "App One v2", menu kept.
  - context menu app1 = 4 entries (Open | Mute | separator | Close app).
  - set_status app2→needs (0); "nope"→(-4); app1→99 (-1);
    counts2 active=1 passive=0 needs=2.
  - activate(0)=app1; activate(9)=NULL.
  - remove app2=0, again=-4, count=2; app2's menu is now NULL; add "nope"=-4;
    context index 99=-4.
  - status name active/needs-attention, name(99)=NULL, parse "NEEDS-ATTENTION"→0/2,
    parse "bogus"→-1.
- `td-shell/tests/test-shell-tray.c` (new, execs the real binary).
- `td-shell` tests: **33 PASS**.

Note: register/context/set_status/remove/add return values are captured into
locals before printing (evaluation-order rule).

Evidence — fixture (repeatable):

```
td-shell: tray count=3
td-shell: tray item0 id=app1 icon=app1-icon title=App One status=active
td-shell: tray item1 id=app2 icon=app2-icon title=App Two status=passive
td-shell: tray item2 id=app3 icon=chat title=Chat status=needs-attention
td-shell: tray index app1=0 app2=1 app3=2 missing=-1
td-shell: tray counts active=1 passive=1 needs=1
td-shell: tray dup rc=0 count=3
td-shell: tray item0 id=app1 icon=app1-icon title=App One v2 status=active
td-shell: tray menu-app1 count=3
td-shell: tray menu-app1 [0] label=Open id=-1 toggle=0/-1
td-shell: tray menu-app1 [1] label=Mute id=42 toggle=1/0
td-shell: tray menu-app1 [2] separator
td-shell: tray context rc=0
td-shell: tray context-app1 count=4
td-shell: tray context-app1 [0] label=Open id=-1 toggle=0/-1
td-shell: tray context-app1 [1] label=Mute id=42 toggle=1/0
td-shell: tray context-app1 [2] separator
td-shell: tray context-app1 [3] label=Close app id=-1 toggle=0/-1
td-shell: tray set-status app2=0 missing=-4 bad=-1
td-shell: tray counts2 active=1 passive=0 needs=2
td-shell: tray activate0=app1 oob-null=1
td-shell: tray remove app2=0 again=-4 count=2
td-shell: tray item-menu-removed-null=1 add-missing=-4 context-oob=-4
td-shell: tray status-name active=active needs=needs-attention name-bad-null=1 parse-needs=0/2 parse-bad=-1
```

- Ran `td-shell` tests 5x: 33 PASS each time.
- Not wired to the D-Bus watcher/real icons (model only; the watcher lives in
  td-trayd).
- `make verify` exit 0: 18 modules, **170 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **170/170 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-fifth slice (overlay layout geometry in td-shell) — 2026-12-13

The overlay-layout helpers (`td_layout_*`, `td-layout.c`) compute the popup/OSD/
power-modal rects as pure geometry but had no hosting program; this slice adds
`--layout`.

- `td-shell/src/main.c`:
  - `--layout` mode (`layout_demo()` + `layout_print()`).
  - `top_right(1920,32,8,360,480)` → 1552,40,360,480 (x=1920-8-360).
  - an over-wide box (w=2000) clamps x to 0 → 0,40,2000,480.
  - `top_right` w=0 / screen_w=0 → `-1`.
  - `bottom_center(1920,1080,48,320,96)` → 800,936,320,96.
  - an over-tall box (h=2000) clamps y to 0 → 800,0,320,2000.
  - `bottom_center` margin=-1 → `-1`.
  - `power_modal(1920,1080,3)` → 770,444,380,192 (h=3*56+24).
  - `power_modal(...,0)` → 770,528,380,24.
  - `power_modal` rows=-1 / screen_w=0 → `-1`.
- `td-shell/tests/test-shell-layout.c` (new, execs the real binary).
- `td-shell` tests: **32 PASS**.

Evidence — fixture (repeatable):

```
td-shell: layout top-right rc=0 rect=1552,40,360,480
td-shell: layout top-right-clamp rc=0 rect=0,40,2000,480
td-shell: layout top-right-bad-w rc=-1
td-shell: layout top-right-bad-screen rc=-1
td-shell: layout bottom-center rc=0 rect=800,936,320,96
td-shell: layout bottom-center-clamp rc=0 rect=800,0,320,2000
td-shell: layout bottom-center-bad-margin rc=-1
td-shell: layout power-modal-3 rc=0 rect=770,444,380,192
td-shell: layout power-modal-0 rc=0 rect=770,528,380,24
td-shell: layout power-modal-bad-rows rc=-1
td-shell: layout power-modal-bad-screen rc=-1
```

- Ran `td-shell` tests 5x: 32 PASS each time.
- Not drawing the popup/OSD/modal yet (geometry only).
- `make verify` exit 0: 18 modules, **169 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **169/169 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-fourth slice (en/th UI strings in td-shell) — 2026-12-13

The en/th UI-string model (`td_lang`/`td_string`, `td-i18n.c`) is a pure
two-language table with no hosting program; this slice adds `--i18n`.

- `td-shell/src/main.c`:
  - `--i18n` mode (`i18n_demo()`).
  - default=en; `td_lang_code(EN)=en`, `(TH)=th`, `(99)=NULL`.
  - locale parse (primary subtag, case-insensitive): `en`→0, `th-TH`→1, `TH`→1,
    `en_US`→0, `th`→1; `fr`/`""`/`e`/`eng` → `-1`.
  - spot: EN overview="Overview", control-center="Control Center",
    power-off="Power Off"; TH overview="ภาพรวม", power-off="ปิดเครื่อง".
  - dumps the full EN and TH tables (17 entries each; Thai is UTF-8).
  - `nonnull en=17 th=17 count=17`.
  - out-of-range: `td_tr(EN, COUNT)=NULL`, `td_tr(99, OVERVIEW)=NULL`.
- `td-shell/tests/test-shell-i18n.c` (new, execs the real binary).
- `td-shell` tests: **31 PASS**.

Evidence — fixture (repeatable):

```
td-shell: i18n default=en code-en=en code-th=th code-bad-null=1
td-shell: i18n parse 'en' rc=0 val=0
td-shell: i18n parse 'th-TH' rc=0 val=1
td-shell: i18n parse 'TH' rc=0 val=1
td-shell: i18n parse 'en_US' rc=0 val=0
td-shell: i18n parse 'th' rc=0 val=1
td-shell: i18n parse 'fr' rc=-1 val=-1
td-shell: i18n parse '' rc=-1 val=-1
td-shell: i18n parse 'e' rc=-1 val=-1
td-shell: i18n parse 'eng' rc=-1 val=-1
td-shell: i18n en overview='Overview' control-center='Control Center' power-off='Power Off'
td-shell: i18n th overview='ภาพรวม' power-off='ปิดเครื่อง'
td-shell: i18n en-table: Overview Control Center Apps Search Wi-Fi Bluetooth Dark Mode Do Not Disturb Airplane Volume Brightness Power Log Out Restart Power Off Cancel Screenshot
td-shell: i18n th-table: ภาพรวม ศูนย์ควบคุม แอป ค้นหา ไวไฟ บลูทูธ โหมดมืด ห้ามรบกวน เครื่องบิน เสียง ความสว่าง พลังงาน ออกจากระบบ รีสตาร์ท ปิดเครื่อง ยกเลิก จับภาพหน้าจอ
td-shell: i18n nonnull en=17 th=17 count=17
td-shell: i18n out-of-range id-null=1 lang-null=1
```

- Ran `td-shell` tests 5x: 31 PASS each time.
- Not wired to the system locale/gettext (fixed table per plan §5).
- `make verify` exit 0: 18 modules, **168 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **168/168 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-third slice (MPRIS player model in td-shell) — 2026-12-13

The MPRIS player/registry model (`td_mpris_player`/`td_mpris_registry`,
`td-mpris.c`) had unit tests and was used by `--mpris-panel`, but no mode
exercised its capability gates/clamps directly; this slice adds `--mpris`.

- `td-shell/src/main.c`:
  - `--mpris` mode (`mpris_demo()`; the pre-existing `--mpris-panel` is
    untouched and keeps `want_mpris`).
  - defaults: name='' status=stopped loop=none shuffle=0 volume=100 length=-1
    position=0.
  - unnamed player: `play` → `-4` (NOTFOUND).
  - empty player: `label` writes 0 bytes → "".
  - metadata: name=org.mpris.MediaPlayer2.vlc title=Song album=Album; add
    Artist1, Artist2, Artist1 (dup ignored) → artists=2,
    label="Artist1, Artist2 - Song", `artist(2)=NULL`.
  - parse: `PLAYING`→2, `Track`→1 (case-insensitive), `bogus`→`-1`;
    `status_name(99)`/`loop_name(99)`=NULL.
  - playback: length=1e6 pos=0; `play`→playing; `tick(400000)`→pos 400000;
    `pause`+`tick` keeps pos; `play`+`tick(700000)` → pos=1000000 status=stopped
    (end of track).
  - volume: 150→100, -5→0, 80→80.
  - caps: master-off `play`→`-4`; play-cap-off `play`→`-4`; `cap(COUNT)`→`-1`.
  - seek: pos=500000; `seek(+200000)`→700000; `seek(-900000)`→clamp 0;
    seek-cap-off → `-4`.
  - stop → status=stopped pos=0; `play_pause` toggles stopped→playing→paused.
  - registry: add vlc, mpv, vlc (dup) → count=2 add-same=1; set_active(mpv) →
    active mpv; remove(mpv) → count=1 active falls back to vlc;
    set_active/remove "nope" → `-4`; find("nope")=NULL.
- `td-shell/tests/test-shell-mpris-model.c` (new, execs the real binary).
- `td-shell` tests: **30 PASS**.

Note: play/tick/seek/stop/play_pause/set_active/remove return values are
captured into locals before printing (evaluation-order rule).

Evidence — fixture (repeatable):

```
td-shell: mpris defaults name='' status=stopped loop=none shuffle=0 volume=100 length=-1 position=0
td-shell: mpris play-unnamed rc=-4
td-shell: mpris empty-label written=0 label=''
td-shell: mpris meta name='org.mpris.MediaPlayer2.vlc' title='Song' album='Album' artists=2 a0='Artist1' a1='Artist2' label='Artist1, Artist2 - Song' a2-null=1
td-shell: mpris parse playing rc=0 val=2 loop rc=0 val=1 bad-rc=-1
td-shell: mpris names status-bad-null=1 loop-bad-null=1
td-shell: mpris play rc=0 status=playing
td-shell: mpris tick-play pos=400000 status=playing
td-shell: mpris tick-paused pos=400000 status=paused
td-shell: mpris tick-eot pos=1000000 status=stopped
td-shell: mpris volume hi=100 lo=0 set=80
td-shell: mpris caps master-off=-4 play-off=-4 bad-cap=-1
td-shell: mpris seek rc1=0 pos1=700000 rc2=0 pos2=0
td-shell: mpris seek-cap-off rc=-4
td-shell: mpris stop rc=0 status=stopped pos=0
td-shell: mpris play-pause1 rc=0 status=playing
td-shell: mpris play-pause2 rc=0 status=paused
td-shell: mpris registry count=2 add-same=1
td-shell: mpris registry set-active rc=0 active-mpv=1
td-shell: mpris registry remove rc=0 count=1 active-vlc=1
td-shell: mpris registry set-missing=-4 remove-missing=-4 find-null=1
```

- Ran `td-shell` tests 5x: 30 PASS each time.
- Not wired to the real org.mpris.MediaPlayer2 D-Bus interface (model only).
- `make verify` exit 0: 18 modules, **167 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **167/167 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-second slice (OSD model in td-shell) — 2026-12-12

The OSD model (`td_osd`, `td-osd.c`) was partly driven by `--media-key` but had
no dedicated mode; this slice adds `--osd`.

- `td-shell/src/main.c`:
  - `--osd` mode.
  - `osd_demo()`: defaults hidden, kind=volume, level=50, vol=50 bright=70,
    delay=2e9, kind_name(volume)="volume".
  - `show(brightness, 80, 1000)` → rc=0 visible=1 kind=brightness level=80.
  - `tick(2000000999)` still visible=1; `tick(2000001000)` → visible=0 (2s mark).
  - `step(volume, +10)` → 60 visible=1; `step(volume, -100)` → 0 (clamp);
    `step(volume, +500)` → 100 (clamp).
  - `hide` → rc=0 visible=0; per-kind levels survive vol=100 bright=80.
  - `set_delay(0)` + `show(volume,80,5000)` + `tick(5000)` → visible=0.
  - `kind_name(brightness)`="brightness"; `kind_name(COUNT)`=NULL;
    `level_of(COUNT)`=`-1`.
- `td-shell/tests/test-shell-osd.c` (new, execs the real binary).
- `td-shell` tests: **29 PASS**.

Note: the show/step/tick/hide return values are captured into locals before
printing (evaluation-order rule).

Evidence — fixture (repeatable):

```
td-shell: osd before visible=0 kind=volume level=50 vol=50 bright=70 delay=2000000000 name-volume=volume
td-shell: osd show-brightness rc=0 visible=1 kind=brightness level=80
td-shell: osd tick-before visible=1
td-shell: osd tick-after visible=0
td-shell: osd step+10 level=60 visible=1
td-shell: osd step-clamp-low level=0
td-shell: osd step-clamp-high level=100
td-shell: osd hide rc=0 visible=0
td-shell: osd levels vol=100 bright=80
td-shell: osd delay0-tick visible=0
td-shell: osd kind-name brightness=brightness bad-null=1
td-shell: osd level-of-bad=-1
```

- Ran `td-shell` tests 5x: 29 PASS each time.
- Not drawing the OSD / not coupled to the real mixer in this mode yet.
- `make verify` exit 0: 18 modules, **166 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **166/166 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighty-first slice (pointer grab in td-shell) — 2026-12-12

The interactive pointer-grab model (`td_grab`, `td-grab.c`) was unit-tested but
hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--grab` mode.
  - a WM + node w (100,100,800,600) that is managed; before begin: active=0
    kind=0 node NULL.
  - `begin(w, MOVE, 200,200)` → rc=0 active=1 kind=1 (MOVE) node=w.
  - `motion(300,250)` (Δ100,50) → geom 200,150,800,600.
  - `motion(400,350)` (Δ200,150 from the press point) → geom 300,250,800,600.
  - `end` → active=0 node NULL; `motion` after end → `-1`.
  - `begin(w, RESIZE, 200,200)` → kind=2; `motion(400,300)` (Δ200,100) → geom
    300,250,1000,700 (clamped to the 1920×1080 work area).
  - begin on an unmanaged node → `-4`; invalid kind (99) → `-1`.
- `td-shell/tests/test-shell-grab.c` (new, execs the real binary).
- `td-shell` tests: **28 PASS**.

Note: the begin/motion/end return values are captured into locals before printing
(evaluation-order rule).

Evidence — fixture (repeatable):

```
td-shell: grab before active=0 kind=0 node-null=1
td-shell: grab begin-move rc=0 active=1 kind=1 node-w=1
td-shell: grab motion1 rc=0
td-shell: grab motion1 geom=200,150,800,600
td-shell: grab motion2 rc=0
td-shell: grab motion2 geom=300,250,800,600
td-shell: grab end rc=0 active=0 node-null=1
td-shell: grab motion-after-end rc=-1
td-shell: grab begin-resize rc=0 active=1 kind=2
td-shell: grab resize-motion rc=0
td-shell: grab resize geom=300,250,1000,700
td-shell: grab unmanaged-begin rc=-4
td-shell: grab bad-kind rc=-1
```

- Ran `td-shell` tests 5x: 28 PASS each time.
- Not wired to a real pointer/Wayland grab / not dragging for real yet.
- `make verify` exit 0: 18 modules, **165 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **165/165 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — eightieth slice (alt-tab switcher in td-shell) — 2026-12-12

The alt-tab switcher model (`td_switcher`, `td-switcher.c`) was unit-tested but
hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--switcher` mode.
  - a WM + nodes a,b,c; focus a,b,c → MRU [c,b,a].
  - before begin: active=0 count=0 selection=-1 selected NULL.
  - `begin` → rc=0 active=1 count=3 selection=1, selected=b (starts on the
    previously-focused window).
  - `next` → 2; `next` wraps → 0; `prev` → 2.
  - `at(0)=c at(1)=b at(2)=a`.
  - `commit` → returns a (selection 2), active=0 count=0, WM focus now a.
  - a new begin → selection=1; `prev` → 0; `cancel` → active=0, focus unchanged.
  - empty WM: `begin` → `-4`, active=0.
- `td-shell/tests/test-shell-switcher.c` (new, execs the real binary).
- `td-shell` tests: **27 PASS**.

Evidence — fixture (repeatable):

```
td-shell: switcher before active=0 count=0 selection=-1 selected-null=1
td-shell: switcher begin rc=0 active=1 count=3 selection=1 selected-b=1
td-shell: switcher next selection=2
td-shell: switcher next-wrap selection=0
td-shell: switcher prev selection=2
td-shell: switcher at0=c 1 at1=b 1 at2=a 1
td-shell: switcher commit returns-a 1 active=0 count=0 wm-focused-a=1
td-shell: switcher begin2 active=1 selection=1
td-shell: switcher prev2 selection=0
td-shell: switcher cancel active=0 wm-focused-a=1
td-shell: switcher empty-begin rc=-4 active=0
```

- Ran `td-shell` tests 5x: 27 PASS each time.
- Not wired to real keys/buttons / not drawing the switcher overlay yet.
- `make verify` exit 0: 18 modules, **164 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **164/164 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-ninth slice (window-management policy in td-shell) — 2026-12-12

The window-management model (`td_wm`, `td-wm.c`) was unit-tested but hosted in no
program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--wm` mode.
  - `wm_demo()`: a scene + nodes a,b,c (geometry 100,100,800,600 / 300,300,600,400
    / 200,200,700,500).
  - default work area 0,0,1920,1080 gap=0; manage a,b,c + manage a again
    (idempotent) → count=3.
  - focus a,b,c → focused=c; `focus_next` cycles MRU [c,b,a]→b then→a.
  - gap=10 + reserve-top=32 → inner 10,42,1900,1028.
  - `maximize(c)` → snap=MAX(4) is-max=1, geom 10,42,1900,1028.
  - `snap_to(LEFT)` → 10,42,950,1028; `snap_to(RIGHT)` → 960,42,950,1028;
    `restore(c)` → 200,200,700,500 snap=0 is-max=0.
  - `minimize(b)` → is-min=1 stack=2, b visible=0; `restore(b)` → is-min=0
    stack=3 focused-b=1.
  - `move(a,5000,5000)` → clamps to 1110,470,800,600; `resize(a,5000,5000)` →
    10,42,1900,1028.
  - `unmanage(a)` → 0; a second → `-4`, count=2.
  - `tile(2)` → placed=2; b 10,42,950,1028; c 960,42,950,1028.
- `td-shell/tests/test-shell-wm.c` (new, execs the real binary).
- `td-shell` tests: **26 PASS**.

Note: the manage/focus_next/maximize/minimize/move/resize return values are
captured into locals before printing (evaluation-order rule).

Evidence — fixture (repeatable):

```
td-shell: wm work-area=0,0,1920,1080 gap=0
td-shell: wm manage a=0 b=0 c=0 again=0 count=3
td-shell: wm focused-c=1
td-shell: wm focus-next1=b 1 stack=3
td-shell: wm focus-next2=a 1
td-shell: wm gap=10 reserve-top=32
td-shell: wm maximize rc=0 snap=4 is-max=1
td-shell: wm max(c) geom=10,42,1900,1028 visible=1
td-shell: wm snap-left(c) geom=10,42,950,1028 visible=1
td-shell: wm snap-right(c) geom=960,42,950,1028 visible=1
td-shell: wm restore(c) geom=200,200,700,500 visible=1
td-shell: wm restore snap=0 is-max=0
td-shell: wm minimize rc=0 is-min=1 stack=2
td-shell: wm min(b) geom=300,300,600,400 visible=0
td-shell: wm unminimize is-min=0 stack=3 focused-b=1
td-shell: wm move-clamp rc=0
td-shell: wm move(a) geom=1110,470,800,600 visible=1
td-shell: wm resize-clamp rc=0
td-shell: wm resize(a) geom=10,42,1900,1028 visible=1
td-shell: wm unmanage a=0 again=-4 count=2
td-shell: wm tile rc=0 placed=2
td-shell: wm tile(b) geom=10,42,950,1028 visible=1
td-shell: wm tile(c) geom=960,42,950,1028 visible=1
```

- Ran `td-shell` tests 5x: 26 PASS each time.
- Not wired to real input/drag / not drawing windows yet.
- `make verify` exit 0: 18 modules, **163 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **163/163 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-eighth slice (cursor + theme + auto-hide in td-shell) — 2026-12-12

The cursor / cursor-theme model (`td_cursor` + `td_cursor_theme`, `td-cursor.c`)
was unit-tested but hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--cursor` mode.
  - creates two real 2×2 ARGB8888 glyphs (`td_texture_create_shm`); the theme
    registers pointer (hotspot 1,1) + text (hotspot 0,0) → count=2.
  - fresh cursor: visible=1, shape=default, texture NULL, `rect` → `-4`.
  - `lookup pointer` → rc=0, non-NULL texture, hx=1 hy=1; `lookup grab` → `-4`.
  - `set_shape(pointer)` + `apply_theme` → rc=0, texture becomes the pointer
    glyph; position 100,200 → rect 99,199,2,2.
  - `set_shape(grab)` + `apply_theme` → `-4` (no glyph).
  - `shape_name(pointer)`="pointer"; `shape_valid(COUNT)`=`-1`.
  - auto-hide: delay=1000; `activity(0)` visible=1; `tick(500)` visible=1;
    `tick(1000)` → hidden=1 visible=0; `activity(2000)` visible=1;
    `set_hide_delay(0)` visible=1 delay=0.
- `td-shell/tests/test-shell-cursor.c` (new, execs the real binary).
- `td-shell` tests: **25 PASS**.

Note: the `apply_theme`/`tick` return values are captured into locals before
printing (`printf` argument evaluation order is unspecified).

Evidence — fixture (repeatable):

```
td-shell: cursor fresh visible=1 shape=default texture-null=1
td-shell: cursor rect-no-texture=-4
td-shell: cursor theme set-pointer=0 set-text=0 count=2
td-shell: cursor lookup pointer rc=0 tex-nonnull=1 hx=1 hy=1
td-shell: cursor lookup grab rc=-4
td-shell: cursor apply pointer rc=0 tex-is-pointer=1
td-shell: cursor rect rc=0 pos=100,200 rect=99,199,2,2
td-shell: cursor apply grab rc=-4
td-shell: cursor shape-name pointer=pointer valid(count)=-1
td-shell: cursor hide-delay=1000
td-shell: cursor activity visible=1
td-shell: cursor tick500 visible=1
td-shell: cursor tick1000 hidden=1 visible=0
td-shell: cursor activity2 visible=1
td-shell: cursor hide-off visible=1 delay=0
```

- Ran `td-shell` tests 5x: 25 PASS each time.
- No real cursor-theme decode / not drawing the cursor yet.
- `make verify` exit 0: 18 modules, **162 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **162/162 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-seventh slice (keyboard-grab in td-shell) — 2026-12-12

The keyboard-grab model (`td_keygrab`, `td-keygrab.c`) was unit-tested but
hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--keygrab` mode.
  - `keygrab_demo()`: a scene + nodes win/menu; before begin: active=0, owner
    NULL, serial=0, route(win) → win.
  - `td_keygrab_begin(menu, 5)` → rc=0 active=1 serial=5 owner=menu;
    route(win) → menu.
  - `td_keygrab_end(4)` (stale serial) → `-1`, the grab stays active.
  - `td_keygrab_end(5)` → 0 active=0 owner NULL; a second end → `-4` (NOTFOUND).
  - route(win) → win (falls back to focus).
- `td-shell/tests/test-shell-keygrab.c` (new, execs the real binary).
- `td-shell` tests: **24 PASS**.

Note: the begin/end return values are captured into locals before printing
(`printf` argument evaluation order is unspecified); routing prints
`route==owner`/`route==focus` booleans rather than raw pointers, so output is
deterministic.

Evidence — fixture (repeatable):

```
td-shell: keygrab begin active=0 owner-null=1 serial=0
td-shell: keygrab route-before-focused=1
td-shell: keygrab begin rc=0 active=1 serial=5 owner-is-menu=1
td-shell: keygrab route-during-owner=1
td-shell: keygrab end-stale rc=-1 active=1
td-shell: keygrab end rc=0 active=0 owner-null=1
td-shell: keygrab end-again rc=-4
td-shell: keygrab route-after-focused=1
```

- Ran `td-shell` tests 5x: 24 PASS each time.
- Not wired to a real Wayland keyboard grab / not routing real events yet.
- `make verify` exit 0: 18 modules, **161 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **161/161 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-sixth slice (workspace-set in td-shell) — 2026-12-12

The workspace-set model (`td_workspace_set`, `td-workspace.c`) was unit-tested
but hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--workspace` mode.
  - `workspace_demo()`: a scene + a 2-workspace set (ws0 active); assigns a,b→ws0,
    c→ws1 → ws0=2 ws1=1; `of` a=0 b=0 c=1; a visible=1, c visible=0.
  - `td_workspace_switch(1)` → active=1; a visible=0, c visible=1.
  - re-assign a→ws1 → ws0=1 ws1=2, `of` a=1.
  - `td_workspace_unassign(a)` → 0; a second unassign → `-4` (NOTFOUND).
  - switching back to the active workspace → 0 (no-op); switch 9 → `-1`.
- `td-shell/tests/test-shell-workspace.c` (new, execs the real binary).
- `td-shell` tests: **23 PASS**.

Evidence — fixture (repeatable):

```
td-shell: workspace count=2 active=0
td-shell: workspace ws0=2 ws1=1
td-shell: workspace of a=0 b=0 c=1
td-shell: workspace a(before) visible=1
td-shell: workspace c(before) visible=0
td-shell: workspace switch1 active=1
td-shell: workspace a(after) visible=0
td-shell: workspace c(after) visible=1
td-shell: workspace ws0=1 ws1=2
td-shell: workspace of a=1
td-shell: workspace unassign a=0
td-shell: workspace unassign a-again=-4
td-shell: workspace switch1-again=0
td-shell: workspace switch9=-1
```

- Ran `td-shell` tests 5x: 23 PASS each time.
- Not wired to real damage tracking / not rendering yet.
- `make verify` exit 0: 18 modules, **160 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **160/160 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-fifth slice (keymap in td-shell) — 2026-12-12

The keymap model (`td_keymap_*`, `td-keymap.c`) was unit-tested but hosted in no
program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--keymap` mode.
  - `td_keymap_default()` → count=6; lookups super+a=control-center,
    super+c=launch-tmc, super+l=lock, print=screenshot, super+pgup=workspace-prev,
    super+pgdn=workspace-next; super+b → none.
  - `td_keymap_parse` from a config:
    - `super+a = control-center`
    - `ctrl+alt+t = launch-tmc` (evdev t=20)
    - `print = screenshot`
    → count=3, remap super+c → none.
  - malformed "bogus line" (no '=') → `-1` (the existing map is left untouched).
- `td-shell/tests/test-shell-keymap.c` (new, execs the real binary).
- `td-shell` tests: **22 PASS**.

Evidence — fixture (repeatable):

```
td-shell: keymap default count=6
td-shell: keymap default super+a -> control-center
td-shell: keymap default super+c -> launch-tmc
td-shell: keymap default super+l -> lock
td-shell: keymap default print -> screenshot
td-shell: keymap default super+pgup -> workspace-prev
td-shell: keymap default super+pgdn -> workspace-next
td-shell: keymap default super+b -> none
td-shell: keymap custom count=3
td-shell: keymap custom super+a -> control-center
td-shell: keymap custom ctrl+alt+t -> launch-tmc
td-shell: keymap custom print -> screenshot
td-shell: keymap custom super+c -> none
td-shell: keymap bad rc=-1
```

- Ran `td-shell` tests 5x: 22 PASS each time.
- Not wired to a real keyboard / not dispatching actions into the shell yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-fourth slice (screenshot UI state in td-shell) — 2026-12-12

The screenshot UI state model (`td_screenshot_*`) was unit-tested but hosted in
no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--screenshot` mode.
  - `screenshot_demo()`: full (mode=0, whole-screen rect) + drag ignored +
    confirm → active=0; region (mode=1): drag 100,200,500,600 → rect
    100,200,400,400, reversed drag gives the same, drag −50..3000 clamps to the
    whole screen; an empty (w/h=0) selection cannot be confirmed → `-1` active
    stays 1; cancel → active=0.
  - `td_screenshot_default_name(0)` → "Screenshot from 1970-01-01
    07-00-00.png" (Bangkok UTC+7).
- `td-shell/tests/test-shell-screenshot.c` (new, execs the real binary).
- `td-shell` tests: **21 PASS**.

Note: the confirm/cancel return values are captured into variables before
printing (as with the frame clock), because `printf` argument evaluation order
is unspecified.

Evidence — fixture (repeatable):

```
td-shell: screenshot begin full active=1 mode=0 rect=0,0,1920,1080
td-shell: screenshot drag-in-full rect=0,0,1920,1080
td-shell: screenshot confirm rc=0 active=0
td-shell: screenshot begin region active=1 mode=1 rect=0,0,1920,1080
td-shell: screenshot drag 100,200,500,600 rect=100,200,400,400
td-shell: screenshot drag-rev rect=100,200,400,400
td-shell: screenshot drag-clamp rect=0,0,1920,1080
td-shell: screenshot empty confirm rc=-1 active=1
td-shell: screenshot cancel rc=0 active=0
td-shell: screenshot name=Screenshot from 1970-01-01 07-00-00.png
```

- Ran `td-shell` tests 5x: 21 PASS each time.
- No real capture / not wired to real pointer drag yet.
- `make verify` exit 0: 18 modules, **158 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **158/158 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-third slice (text entry + Super-tap in td-shell) — 2026-12-12

The single-line text entry (`td_entry_*`, UTF-8-safe) and the Super-tap detector
(`td_super_tap_*`) were unit-tested but hosted in no program; this slice connects
them to `td-shell`.

- `td-shell/src/main.c`:
  - `--entry` mode.
  - `entry_demo()`: rect/focus; insert "abc" (bytes=3 cps=3 caret=3);
    set_caret(1) + insert a 2-byte é → bytes=5 cps=4 caret=3; backspace removes
    the whole é → "abc" caret=1; delete 'b' → "ac"; move+1 caret=2; password →
    display "**"; plain → "ac"; clear; hit 20,20=1 / 0,0=0.
  - Super-tap: plain press/release → tap=1 active=0; press + other + release →
    tap=0 (cancelled).
- `td-shell/tests/test-shell-entry.c` (new, execs the real binary).
- `td-shell` tests: **20 PASS**.

Evidence — fixture (repeatable):

```
td-shell: entry insert text=abc bytes=3 cps=3 caret=3
td-shell: entry insert-mb bytes=5 cps=4 caret=3
td-shell: entry backspace text=abc bytes=3 cps=3 caret=1
td-shell: entry delete text=ac bytes=2 cps=2 caret=1
td-shell: entry move+1 caret=2
td-shell: entry password display=** is_password=1
td-shell: entry plain display=ac is_password=0
td-shell: entry clear text= bytes=0 cps=0 caret=0
td-shell: entry hit 20,20 -> 1
td-shell: entry hit 0,0 -> 0
td-shell: supertap clean tap=1 active=0
td-shell: supertap cancelled tap=0
```

- Ran `td-shell` tests 5x: 20 PASS each time.
- Not wired to real keyboard/IME / no caret is drawn yet.
- `make verify` exit 0: 18 modules, **157 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **157/157 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-second slice (monitor-layout model in td-shell) — 2026-12-12

The monitor-layout model (`td_monitor_*`) was unit-tested but hosted in no
program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--monitors` mode.
  - `monitors_demo()`: adds two displays (id1 1920×1080 @0,0 scale1; id2
    2560×1440 @1920,0 scale1) → count=2; `get0`/`get1`/`find2`; `find99` → `-4`.
  - `td_monitor_at`: (100,100) → id1, (2000,100) → id2, (5000,5000) → `-4`.
  - `td_monitor_to_local`: id1 (100,200) → 100,200; id2 (2000,300) → 80,300.
  - re-add id1 (1280×720 scale2) → count stays 2 (update in place), `get0` shows
    the new values.
  - remove id1 → count=1; second remove → `-4`; add scale=0 → `-1`.
- `td-shell/tests/test-shell-monitors.c` (new, execs the real binary).
- `td-shell` tests: **19 PASS**.

Evidence — fixture (repeatable):

```
td-shell: monitors count=2
td-shell: monitors get0 id=1 x=0 y=0 w=1920 h=1080 scale=1
td-shell: monitors get1 id=2 x=1920 y=0 w=2560 h=1440 scale=1
td-shell: monitors find2 id=2 x=1920 y=0 w=2560 h=1440 scale=1
td-shell: monitors find99 -> -4
td-shell: monitors at 100,100 -> id=1
td-shell: monitors at 2000,100 -> id=2
td-shell: monitors at 5000,5000 -> -4
td-shell: monitors to_local id=1 100,200 -> 100,200
td-shell: monitors to_local id=2 2000,300 -> 80,300
td-shell: monitors re-add count=2
td-shell: monitors get0 id=1 x=0 y=0 w=1280 h=720 scale=2
td-shell: monitors remove1 count=1
td-shell: monitors remove1-again -> -4
td-shell: monitors add bad-scale -> -1
```

- Ran `td-shell` tests 5x: 19 PASS each time.
- Not wired to real DRM hotplug / not ordering real outputs yet.
- `make verify` exit 0: 18 modules, **156 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **156/156 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventy-first slice (control widgets in td-shell) — 2026-12-12

The button/toggle/slider/list widget models (`td-widgets.c`) were unit-tested but
hosted in no program; this slice connects them to `td-shell`.

- `td-shell/src/main.c`:
  - `--controls` mode.
  - button: normal(0) → hover(1) → press(2) → release-inside activated=1 state=1;
    release-outside activated=0 state=0; set_enabled(0) → disabled(3) enabled=0.
  - toggle: half-open hit-testing (hit-edge=0), click flips on 1→0, click outside
    is a no-op.
  - slider: `set_value(200)` clamps → 100; `value_at 0/100/200` → 0/50/100;
    `set_from_x(150)` → 75; `thumb_rect` x=141 w=12 (travel = w−12).
  - list: rows=10 row_h=30 visible=3; row0 {0,0,300,30}; row3 {0,90,300,10}
    (clipped); row4 → `-4`.
- `td-shell/tests/test-shell-controls.c` (new, execs the real binary).
- `td-shell` tests: **18 PASS**.

Evidence — fixture (repeatable):

```
td-shell: controls button normal state=0 enabled=1
td-shell: controls button hover state=1
td-shell: controls button press state=2
td-shell: controls button release inside activated=1 state=1
td-shell: controls button release outside activated=0 state=0
td-shell: controls button disabled state=3 enabled=0
td-shell: controls toggle on=0 hit-inside=1 hit-edge=0
td-shell: controls toggle click1 on=1
td-shell: controls toggle click2 on=0
td-shell: controls toggle click-outside on=0
td-shell: controls slider clamp200 -> 100
td-shell: controls slider value=40
td-shell: controls slider value_at 0/100/200 -> 0/50/100
td-shell: controls slider set_from_x 150 -> 75
td-shell: controls slider thumb x=141 w=12
td-shell: controls slider hit 10,10 -> 1
td-shell: controls list rows=10 row_h=30 visible=3
td-shell: controls list row0 x=0 y=0 w=300 h=30
td-shell: controls list row3 x=0 y=90 w=300 h=10
td-shell: controls list row4 -> -4
```

- Ran `td-shell` tests 5x: 18 PASS each time.
- No real widget is drawn / not wired to pointer/input events yet.
- `make verify` exit 0: 18 modules, **155 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **155/155 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventieth slice (frame-pacing clock in td-shell) — 2026-12-12

The frame clock (`td_frame_clock_*`) was unit-tested but hosted in no program;
this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--frame-clock` mode.
  - `frame_clock_demo()`: `td_frame_clock_interval_from_hz(60)` = 16666666;
    `start(0)` → deadline 16666666; `should_draw(0,damage=1)` → 0 (too early);
    `should_draw(16666666,damage=1)` → 1; `present(16666666)` → deadline
    33333332 presented=1; `should_draw(33333332,damage=0)` → 0 with skipped=1,
    deadline → 49999998; after a stall `should_draw(133333328,damage=1)` → 1 and
    `present(133333328)` re-bases the deadline → 149999994 (no catch-up burst).
- `td-shell/tests/test-shell-frame.c` (new, execs the real binary).
- `td-shell` tests: **17 PASS**.

Note: the `should_draw` return value is captured into a variable before printing,
because `printf` argument evaluation order is unspecified (it previously printed
pre-call values).

Evidence — fixture (repeatable):

```
td-shell: frame interval hz60=16666666
td-shell: frame start deadline=16666666
td-shell: frame draw t=0 damage=1 -> 0
td-shell: frame draw t=16666666 damage=1 -> 1
td-shell: frame present t=16666666 deadline=33333332 presented=1
td-shell: frame draw t=33333332 damage=0 -> 0 skipped=1 deadline=49999998
td-shell: frame draw t=133333328 damage=1 -> 1
td-shell: frame present t=133333328 deadline=149999994 presented=2
td-shell: frame totals presented=2 skipped=1
```

- Ran `td-shell` tests 5x: 17 PASS each time.
- Not wired to a real vblank / not connected to real scene damage yet.
- `make verify` exit 0: 18 modules, **154 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **154/154 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-ninth slice (decoration + app-grid layout in td-shell) — 2026-12-12

The `td_decor_*` (client-side decoration geometry) and `td_grid_*` (app-grid
layout + hit-test) models were unit-tested but hosted in no program; this slice
connects them to `td-shell`.

- `td-shell/src/main.c`:
  - `--decor` mode (`decor_demo()`): `td_decor_default_style()` (border=1
    title=28 button=20) + validity; `td_decor_content_rect`/`frame_rect`
    round-trip on frame {100,50,800,600} → content {101,78,798,571};
    `td_decor_button_rect` close/maximize/minimize (879/859/839, y=54);
    `td_decor_hit` title/content/close/border/none; frame too narrow → `-4`;
    button taller than title → `-1`.
  - `--grid` mode (`grid_demo()`): area 1000×700, cell 100×120, gap 20, count 12
    → columns=8 rows=2; cell 0/1/5/8 rects; `td_grid_hit` in-cell/in-gap/outside;
    area narrower than a cell → columns=1.
- `td-shell/tests/test-shell-decor.c`, `test-shell-grid.c` (new, exec the real
  binary).
- `td-shell` tests: **16 PASS**.

Evidence — fixture (repeatable):

```
td-shell: decor default border=1 title=28 button=20 valid=1
td-shell: decor content x=101 y=78 w=798 h=571
td-shell: decor frame x=100 y=50 w=800 h=600
td-shell: decor button close x=879 y=54 w=20 h=20
td-shell: decor button maximize x=859 y=54 w=20 h=20
td-shell: decor button minimize x=839 y=54 w=20 h=20
td-shell: decor hit 110,60 -> title
td-shell: decor hit 110,100 -> content
td-shell: decor hit 889,64 -> close
td-shell: decor hit 100,640 -> border
td-shell: decor hit 0,0 -> none
td-shell: decor narrow buttons rc=-4
td-shell: decor invalid button-in-title rc=-1
td-shell: grid count=12 columns=8 rows=2
td-shell: grid cell 0 x=30 y=220 w=100 h=120
td-shell: grid cell 1 x=150 y=220 w=100 h=120
td-shell: grid cell 5 x=630 y=220 w=100 h=120
td-shell: grid cell 8 x=30 y=360 w=100 h=120
td-shell: grid hit 35,225 -> 0
td-shell: grid hit 150,220 -> 1
td-shell: grid hit 130,260 -> -1
td-shell: grid hit 10,10 -> -1
td-shell: grid narrow columns=1
```

- Ran `td-shell` tests 5x: 16 PASS each time.
- No real decoration/grid is drawn / not wired to the WM.
- `make verify` exit 0: 18 modules, **153 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **153/153 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-eighth slice (workspace transition in td-shell) — 2026-12-12

The transition model (`td_transition_*`) was unit-tested but hosted in no
program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--transition` mode.
  - `transition_demo()`: slide-left 200 ms (now=0) sampled at t=0/50/100/200 ms,
    then fade 200 ms (now=1 s) at t=1100/1200 ms, then start slide-right + stop.
  - `trans_sample()`: `td_transition_progress` (permille + animating),
    `td_transition_slide_offsets(width=1920)`, `td_transition_fade_alphas`.
- `td-shell/tests/test-shell-transition.c` (new, execs the real binary): checks
  permille 0/250/500/1000, slide x_out/x_in (−480/1440 etc.), fade
  a_out/a_in (255/0 → 127/127 → 0/255), after-finish kind=0, stop clears.
- `td-shell` tests: **14 PASS**.

Evidence — fixture (repeatable):

```
td-shell: transition start kind=2 dur=200000000 active=1
td-shell: transition t=0 kind=2 anim=1 permille=0 x_out=0 x_in=1920 a_out=255 a_in=0
td-shell: transition t=50000000 kind=2 anim=1 permille=250 x_out=-480 x_in=1440 a_out=191 a_in=63
td-shell: transition t=100000000 kind=2 anim=1 permille=500 x_out=-960 x_in=960 a_out=127 a_in=127
td-shell: transition t=200000000 kind=2 anim=0 permille=1000 x_out=-1920 x_in=0 a_out=0 a_in=255
td-shell: transition after-finish kind=0 active=0
td-shell: transition t=1100000000 kind=1 anim=1 permille=500 x_out=0 x_in=0 a_out=127 a_in=127
td-shell: transition t=1200000000 kind=1 anim=0 permille=1000 x_out=0 x_in=0 a_out=0 a_in=255
td-shell: transition before-stop kind=3 active=1
td-shell: transition after-stop kind=0 active=0
```

- Ran `td-shell` tests 5x: 14 PASS each time.
- No real drawing yet / not wired to the compositor's frame clock.
- `make verify` exit 0: 18 modules, **151 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **151/151 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-seventh slice (wallpaper registry in td-shell) — 2026-12-12

The wallpaper model (`td_wallpapers` + pick/assign/decode-limit) was unit-tested
but hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--wallpapers` mode.
  - `wallpapers_demo()`: parses an embedded 3-entry JSON config (stills
    desktop/dark still, lock-anim lock/dark animated 1280×720, desk-light
    desktop/light still).
  - prints every entry; `td_wallpapers_pick(desktop,dark)` → 0;
    `td_wallpapers_assign(0, 2)`; `td_wallpapers_for_monitor` for monitor 0 → 2,
    monitor 1 → 0.
  - `td_wallpapers_add` animated 1920×1080 → `TD_ERR_INVALID` (over the limit).
  - `td_wallpaper_within_decode_limit`: animated 1280×720=1, 1280×721=0,
    still 3840×2160=1.
- `td-shell/tests/test-shell-wallpapers.c` (new, execs the real binary): checks
  count=3, entry/mode/scheme/kind/size, pick/assign/for-monitor, add=rc -1, and
  the limits.
- `td-shell` tests: **13 PASS**.

Evidence — fixture (repeatable):

```
td-shell: wp count=3
td-shell: wp 0 name=stills path=/w/stills.png mode=desktop scheme=dark kind=still 1920x1080
td-shell: wp pick desktop/dark -> 0
td-shell: wp assign monitor 0 -> index 2 rc=0
td-shell: wp for-monitor 0 desktop/dark -> 2
td-shell: wp for-monitor 1 desktop/dark -> 0
td-shell: wp add animated 1920x1080 rc=-1
td-shell: wp limit animated 1280x720 -> 1
td-shell: wp limit animated 1280x721 -> 0
td-shell: wp limit still 3840x2160 -> 1
```

- Ran `td-shell` tests 5x: 13 PASS each time.
- No real decode/display yet (model/dump only).
- `make verify` exit 0: 18 modules, **150 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **150/150 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-sixth slice (theme resolver in td-shell) — 2026-12-12

The theme model (`td_theme_default` + `td_theme_control`) was unit-tested but
hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--theme` mode.
  - `theme_demo()`: `td_theme_default()` → prints `flat/radius/border/shadows/
    animations` + the key tokens (panel/menu/accent/text/muted/error/on-accent).
  - `theme_print_control()`: resolves colours via `td_theme_control` for button
    normal/hover/selected, toggle selected, power-row normal.
- `td-shell/tests/test-shell-theme.c` (new, execs the real binary): checks
  flat=1 radius=0, the spec token colours (0xRRGGBBAA), and that the selected /
  power-row controls use the accent + on-accent (000000ff).
- `td-shell` tests: **12 PASS**.

Evidence — fixture (repeatable):

```
td-shell: theme flat=1 radius=0 border=1 shadows=0 animations=0
td-shell: theme token panel=101010ff
td-shell: theme token accent=ff8a1eff
td-shell: theme token on-accent=000000ff
td-shell: theme control button normal fill=171717ff border=2c2c32ff text=f1f1f4ff
td-shell: theme control button selected fill=ff8a1eff border=ff8a1eff text=000000ff
td-shell: theme control power-row normal fill=ff8a1eff border=ff8a1eff text=000000ff
```

- Ran `td-shell` tests 5x: 12 PASS each time.
- These colours are not actually painted yet (resolver/dump only).
- `make verify` exit 0: 18 modules, **149 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **149/149 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-fifth slice (shell chrome/Overview model in td-shell) — 2026-12-12

The `td_shellstate` model (Super → Overview, top-bar visibility, backdrop blur,
thumbnails) was unit-tested but hosted in no program; this slice connects it to
`td-shell`.

- `td-shell/src/main.c`:
  - `--shell-state` mode.
  - `shell_state_demo()`: initial (closed) → `td_shellstate_toggle_overview`
    (Super opens) → toggle (closes) → `td_shellstate_set_overview(1)`.
  - `shellstate_print()`: `overview/topbar/blur/thumbs` per step.
- `td-shell/tests/test-shell-state.c` (new, execs the real binary):
  - initial: overview=0 topbar=0 blur=0 thumbs=0.
  - open: overview=1 topbar=1 blur=60 thumbs=0.
  - closed: back to all zero.
  - set: overview=1 topbar=1 blur=60.
- `td-shell` tests: **11 PASS**.

Evidence — fixture (repeatable):

```
td-shell: shell initial overview=0 topbar=0 blur=0 thumbs=0
td-shell: shell open    overview=1 topbar=1 blur=60 thumbs=0
td-shell: shell closed  overview=0 topbar=0 blur=0 thumbs=0
td-shell: shell set     overview=1 topbar=1 blur=60 thumbs=0
```

- Ran `td-shell` tests 5x: 11 PASS each time.
- No real Overview is drawn / it is not wired to the scene graph yet.
- `make verify` exit 0: 18 modules, **148 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **148/148 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-fourth slice (MPRIS player panel in td-shell) — 2026-12-12

The MPRIS panel model (`td_mpris_player` + `td_mpris_registry`) was unit-tested
but hosted in no program; this slice connects it to `td-shell` (still a pure
model — no D-Bus).

- `td-shell/src/main.c`:
  - `--mpris-panel` mode.
  - `mpris_panel_demo()`: a 2-player registry (`spotify`, `firefox`).
    - spotify: title/album/2 artists, playing, loop=track, shuffle=1,
      volume=70, pos=30 s, length=180 s.
    - firefox: title "Video", paused (default volume=100, length=-1).
  - `td_mpris_registry_set_active` switches spotify→firefox→spotify.
  - pause (position holds) → play + tick 5 s (→35 s) → seek +10 s (→45 s).
  - `mpris_print_player()` prints `status/loop/shuffle/volume/pos/length/label`.
- `td-shell/tests/test-shell-mpris.c` (new, execs the real binary): checks
  players=2, label "Artist A, Artist B - Song", firefox defaults, active switch,
  and pos 30000000 → 35000000 → 45000000.
- `td-shell` tests: **10 PASS**.

Evidence — fixture (repeatable):

```
td-shell: mpris players=2
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=30000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 1 firefox status=paused loop=none shuffle=0 volume=100 pos=0/-1 label=Video
td-shell: mpris active=spotify
td-shell: mpris active=firefox
td-shell: mpris active=spotify
td-shell: mpris player 0 spotify status=paused loop=track shuffle=1 volume=70 pos=30000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=35000000/180000000 label=Artist A, Artist B - Song
td-shell: mpris player 0 spotify status=playing loop=track shuffle=1 volume=70 pos=45000000/180000000 label=Artist A, Artist B - Song
```

- Ran `td-shell` tests 5x: 10 PASS each time.
- Not yet bound to D-Bus `org.mpris.MediaPlayer2` / no panel UI is drawn.
- `make verify` exit 0: 18 modules, **147 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **147/147 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-third slice (app-grid search in td-shell) — 2026-12-12

The app search model (`td_apps` + `td_appgrid` + `td_apps_filter`) was
unit-tested but hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--apps-search QUERY [--allowlist FILE]` mode.
  - seeds the 8 TM* apps (id/name/exec) via `td_apps_add`.
  - with `--allowlist`: reads the file → `td_appgrid_parse`
    (`mode = allowlist`, `allow = id`).
  - `td_apps_filter(apps, grid, query, ...)`: case-insensitive substring over
    id+name, kept in registration order.
  - prints `apps query="..." allow=all|allowlist count=N` + `app <idx> id=.. name=..`.
- `td-shell/tests/test-shell-apps.c` (new, execs the real binary + a temp
  allowlist):
  - `tm` → count=8, app 0 tmc … app 7 tmb.
  - `TMC` → count=1 (case-insensitive).
  - `zzz` → count=0.
  - allowlist {tmc,tmv} + empty query → allow=allowlist count=2 (tmc, tmv).
  - bad allowlist (`mode = nope`) → non-zero exit + "bad allowlist".
- `td-shell` tests: **9 PASS**.

Evidence — fixture (repeatable):

```
td-shell: apps query="tm" allow=all count=8
td-shell: app 0 id=tmc name=TMC
td-shell: app 1 id=tmf name=TMF
...
td-shell: app 7 id=tmb name=TMB
td-shell: apps query="" allow=allowlist count=2
td-shell: app 0 id=tmc name=TMC
td-shell: app 6 id=tmv name=TMV
```

- Ran `td-shell` tests 5x: 9 PASS each time.
- No real grid is drawn / it does not read `.desktop` files (fixed seed list).
- `make verify` exit 0: 18 modules, **146 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **146/146 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-second slice (calendar model in td-shell) — 2026-12-12

The `td_calendar` model (top-bar month grid) was unit-tested but hosted in no
program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--calendar [--year Y --month M]` mode (default 1970-01).
  - `calendar_demo()`: `td_calendar_set_month` → prints a header
    `calendar <Month> <Year> rows=N` + the `Su Mo Tu We Th Fr Sa` row + the
    grid (`td_calendar_rows` rows) via `td_calendar_cell` (blank = padding).
- `td-shell/tests/test-shell-calendar.c` (new, execs the real binary):
  - 2026-12 → December 2026 rows=5, contains "27 28 29 30 31".
  - 2024-02 → February 2024, contains 29 (leap).
  - 2023-02 → no 29 (non-leap).
  - 2026-13 → non-zero exit + "bad calendar month".
- `td-shell` tests: **8 PASS**.

Evidence — fixture (repeatable):

```
td-shell: calendar December 2026 rows=5
Su Mo Tu We Th Fr Sa
       1  2  3  4  5
 6  7  8  9 10 11 12
13 14 15 16 17 18 19
20 21 22 23 24 25 26
27 28 29 30 31
```

- Ran `td-shell` tests 5x: 8 PASS each time.
- No real popover is drawn / it is not yet bound to the live Bangkok clock.
- `make verify` exit 0: 18 modules, **145 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **145/145 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixty-first slice (Control Center model in td-shell) — 2026-12-12

The `td_cc` model (Super+A: open/close, quick toggles, sliders, power modal) was
unit-tested but hosted in no program; this slice connects it to `td-shell`.

- `td-shell/src/main.c`:
  - `--control-center` mode.
  - `control_center_demo()`: creates the CC → prints the initial state →
    `td_cc_toggle_open` (Super+A) → enables wifi/bluetooth/dark-mode, sets
    volume=80, brightness=40 → `td_cc_open_power` → `td_cc_close`.
  - `cc_print()`: one line per step — open/page + every toggle + both sliders.
- `td-shell/tests/test-shell-cc.c` (new, execs the real binary):
  - initial: open=0 page=main, toggles 0, volume=50 brightness=70.
  - open: open=1.
  - adjusted: wifi/bluetooth/dark-mode=1, volume=80 brightness=40.
  - power: page=power.
  - closed: open=0 page=main (toggles persist).
- `td-shell` tests: **7 PASS**.

Evidence — fixture (repeatable):

```
td-shell: cc initial    open=0 page=main wifi=0 bluetooth=0 dark-mode=0 do-not-disturb=0 airplane=0 volume=50 brightness=70
td-shell: cc open       open=1 page=main wifi=0 bluetooth=0 dark-mode=0 do-not-disturb=0 airplane=0 volume=50 brightness=70
td-shell: cc adjusted   open=1 page=main wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
td-shell: cc power      open=1 page=power wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
td-shell: cc closed     open=0 page=main wifi=1 bluetooth=1 dark-mode=1 do-not-disturb=0 airplane=0 volume=80 brightness=40
```

- Ran `td-shell` tests 5x: 7 PASS each time.
- No real CC is drawn / it is not wired to the config store yet (model defaults).
- `make verify` exit 0: 18 modules, **144 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **144/144 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixtieth slice (clipboard history panel in td-shell) — 2026-12-12

The `td_clipui` model (slice 31) existed and was unit-tested but no program used
it; this slice connects it to `td-shell` as a panel/dump mode that is testable
end-to-end.

- `td-shell/src/main.c`:
  - `--clipboard-dump`: reads lines from stdin as copied texts (blank lines
    skipped) → `td_clipui_publish("text/plain", line)` (newest first, dedupe).
  - prints `clipboard count=N`, each entry (`clip i pinned=P label=...`) via
    `td_clipui_label`, then selects index 0 + `td_clipui_activate` →
    `clip selected=0 paste=...`.
- `td-shell/tests/test-shell-clipboard.c` (new, execs the real binary with a
  stdin pipe):
  - `alpha\nbeta\nalpha\n` → count=2, clip 0 = alpha, clip 1 = beta,
    selected=0 paste=alpha (dedupe moves alpha to the top).
  - empty input → count=0, selected=-1.
- `td-shell` tests: **6 PASS**.

Evidence — fixture (repeatable):

```
td-shell: clipboard count=2
td-shell: clip 0 pinned=0 label=alpha
td-shell: clip 1 pinned=0 label=beta
td-shell: clip selected=0 paste=alpha
td-shell: clipboard count=0
td-shell: clip selected=-1 paste=
```

- Ran `td-shell` tests 5x: 6 PASS each time.
- No real clipboard UI is drawn / it does not read the compositor's store yet
  (stdin is the data source).
- `make verify` exit 0: 18 modules, **143 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **143/143 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-ninth slice (td-shell media-key → audio → OSD) — 2026-12-12

Slice 58 delivered the library connector; this slice lifts the whole pipeline into
the `td-shell` program, which already owns the OSD model (adds `libtd-audio` as a
dependency).

- `td-shell/module.conf`: deps + `libtd-audio`.
- `td-shell/src/main.c`:
  - mode `--media-key KEY [--ctl PATH] [--step N]`.
  - `media_demo()`: creates a mixer; with `--ctl` loads the real card
    (`td_audio_mixer_load_card`), otherwise seeds control `Master` 0..100 = 50;
    calls `td_audio_handle_media_key` (decode → apply → card write when present).
  - updates the OSD: target volume → `td_osd_show(volume, level)`; target
    brightness → `td_osd_step(brightness, delta*step)`.
  - prints one line: key/action/target/audio-level/muted/osd(kind/level)/visible.
- `td-shell/tests/test-shell-media.c` (new, execs the real binary via
  `TD_TEST_MODULE_DIR`):
  - 115 (vol-up, step 5) → level 55, osd volume/55.
  - 114 (vol-down, step 5) → level 45.
  - 113 (mute) → muted 1.
  - 225 (brightness-up, step 5) → target brightness, osd brightness/75.
  - 0 (not a media key) → non-zero exit + "failed".
- `td-shell` tests: **5 PASS**.

Evidence — fixture (repeatable):

```
td-shell: media key 115 action=volume-up target=volume audio-level=55 muted=0 osd=volume/55 visible=1
td-shell: media key 114 action=volume-down target=volume audio-level=45 muted=0 osd=volume/45 visible=1
td-shell: media key 113 action=volume-mute target=volume audio-level=50 muted=1 osd=volume/50 visible=1
td-shell: media key 225 action=brightness-up target=brightness audio-level=-1 muted=0 osd=brightness/75 visible=1
td-shell: media key 0 failed (-1)
```

- Ran `td-shell` tests 5x: 5 PASS each time.
- No hardware is written (no `--ctl` passed).
- `make verify` exit 0: 18 modules, **142 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **142/142 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-eighth slice (media-key bridge) — 2026-12-12

Three models (evdev key → `td_media`, mixer change, real-card write) existed but
were never chained; this slice adds the connector in libtd-audio.

- `libtd-audio/src/td-audio.h` / `.c`:
  - `td_audio_handle_media_key(m, control, ctl_path, keycode, step, target,
    level, muted)`:
    - decodes the keycode via `td_media_from_key`; `TD_MEDIA_NONE` →
      `TD_ERR_INVALID`.
    - applies via `td_audio_mixer_apply_media` (level 0..100, target).
    - when `ctl_path` is non-empty and the target is volume, writes to the real
      card through `td_audio_mixer_write_control` (mute writes the element min,
      per slice 55).
    - fills `target`/`level`/`muted` (any out pointer may be NULL).
- `libtd-audio/tests/test-audio-media.c` (extended):
  - bad keycode (0) / NULL mixer / NULL control → `TD_ERR_INVALID`; missing
    control → `TD_ERR_NOTFOUND`.
  - volume-up key +5 → level 55, target volume, mute 0.
  - mute key → toggles mute 1 then 0.
  - bogus `ctl_path` + volume key → `TD_ERR_NOTFOUND` (the write fails).
  - bogus `ctl_path` + brightness key → `TD_OK` (brightness never writes).

Evidence — fixture (repeatable):

- `libtd-audio` tests: **4 PASS** (`test-audio-media: ok`).
- Ran `libtd-audio` tests 5x: 4 PASS each time.
- The normal gate writes no hardware (the bogus path returns NOTFOUND before any
  real write).
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-seventh slice (real sample playback + tone) — 2026-12-12

Slice 14 could only play silence; this slice adds real sample playback plus a
pure (fixture-testable) tone generator so the playback path carries actual audio
content.

- `libtd-audio/src/td-audio.h` / `.c`:
  - `td_audio_tone_fill(buf, frames, channels, rate, freq_hz, amplitude)` fills
    interleaved S16_LE sine samples, pure (no I/O).
  - Uses the Bhaskara I approximation instead of `sin()` because the build links
    no libm (and GCC constant-folds `sin(const)`, which can mask a missing link).
- `libtd-audio/src/td-alsa.c`:
  - factored `td_audio_play_silence`'s plumbing into `play_buffer()` (open
    non-blocking + hw_params + prepare + write + drain).
  - `td_audio_play_samples(path, rate, channels, data, frames, frames_written)`
    writes caller-provided samples to a playback PCM node.
  - `td_audio_play_silence` now calls `play_buffer` with a zeroed buffer.
- `libtd-audio/tests/test-alsa-probe.c` (extended):
  - fixture: `td_audio_tone_fill` argument validation (NULL/0 frames/0 channels/0
    rate/freq<=0/amp out of range) plus starts-at-0, peak ~ amplitude (30000),
    and identical across channels.
  - fixture: `td_audio_play_samples` argument validation + bogus node → NOTFOUND.
  - hardware opt-in (`TD_TEST_AUDIO_HW=1`): silence then a 440 Hz ~0.1 s tone via
    `td_audio_play_samples`.

Evidence — real hardware (`TD_TEST_AUDIO_HW=1`):

```
test-alsa-probe: HW silence /dev/snd/pcmC0D10p rc=0 frames=4800
test-alsa-probe: HW tone /dev/snd/pcmC0D10p rc=0 frames=4800
```

- The normal `make verify` gate plays nothing (TD_TEST_AUDIO_HW unset).
- fixture: `test-alsa-probe: tone peak=30000 (amplitude 30000)`.
- Ran `libtd-audio` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-sixth slice (MPRIS LoopStatus/Shuffle) — 2026-12-12

`LoopStatus` and `Shuffle` are read-write properties too, so this slice adds both
builders plus `td-trayd` dispatch through `org.freedesktop.DBus.Properties.Set`
(`ssv`).

- `libtd-dbus/src/td-mpris-dbus.h` / `.c`:
  - `td_mpris_dbus_build_set_loop_status(status, out, cap, out_len)`: interface
    `org.mpris.MediaPlayer2.Player`, prop `LoopStatus`, Variant `s`; only
    `"None"`/`"Track"`/`"Playlist"` are accepted (else `TD_ERR_INVALID`).
  - `td_mpris_dbus_build_set_shuffle(on, out, cap, out_len)`: prop `Shuffle`,
    Variant `b`; `on` must be 0/1 (else `TD_ERR_INVALID`).
- `td-trayd/src/main.c`:
  - `mpris_control(..., const char *loop_status, int shuffle)` + actions `loop`
    / `shuffle` (member `Set`, interface `org.freedesktop.DBus.Properties`,
    signature `ssv`).
  - CLI `--mpris-loop STATUS` (default `None`) + `--mpris-shuffle 0|1` (default
    `1`); an invalid value prints an error and sends no call.
  - Buffer bug fixed: `mpris_control`'s body was `body[64]`, too small for `ssv`
    + `LoopStatus` + `Track` (needs 66 bytes) → `body[128]`.
- `libtd-dbus/tests/test-mpris-dbus.c` (extended): checks the LoopStatus
  (`Track`) and Shuffle (`1`) bodies plus invalid values (`Bogus`, `NULL`, `2`)
  returning `TD_ERR_INVALID`.
- `td-trayd/tests/test-trayd-mpris-control.c` (`run_case` refactored to take one
  option + a `value_kind`): added `loop --mpris-loop Track` (Properties.Set
  `ssv` prop `LoopStatus` = `Track`) and `shuffle --mpris-shuffle 0` (prop
  `Shuffle` = false).

Evidence — fixture (repeatable):

- `libtd-dbus` tests: **16 PASS**; `td-trayd` tests: **6 PASS**.
- Ran both modules 5x: 16 PASS + 6 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-fifth slice (write the model back to the card) — 2026-12-12

After slices 49–51 the model could load real values but had no way to write them
back. This slice closes the loop: load → adjust the model → write to the card
(normal gates still only read).

- `libtd-audio/src/td-audio.h`: declares
  `td_audio_mixer_write_control(m, ctl_path, control)`.
- `libtd-audio/src/td-alsa.c`:
  - finds the control in the model by name; absent → `TD_ERR_NOTFOUND`.
  - mute == 1 → reads the real element for its `min` and writes `min` (no switch
    toggle yet).
  - otherwise writes the model value through `td_audio_ctl_write` (clamped at
    the ctl layer).
- `libtd-audio/tests/test-alsa-ctl.c` (extended):
  - fixture: NULL/""/missing control → `TD_ERR_INVALID`/`NOTFOUND`; a bogus card
    path → `NOTFOUND` (nothing written).
  - hardware opt-in (`TD_TEST_AUDIO_HW=1`): writes the loaded value back
    (idempotent) and re-reads to confirm it is unchanged.

Evidence — real hardware (`TD_TEST_AUDIO_HW=1`, writes the same value):

```
test-alsa-ctl: HW write-control /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: HW write (same value) /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: HW write-control /dev/snd/controlC2/PCM Playback Volume value=34 rc=0
```

- The normal `make verify` gate never writes hardware.
- Ran `libtd-audio` tests 5x (normal mode): 4 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-fourth slice (MPRIS volume) — 2026-12-12

MPRIS `Volume` is a read-write property, not a method, so changing it must go
through `org.freedesktop.DBus.Properties.Set`. The `td_mpris_dbus_build_set_volume`
builder existed since slice 18 but had no dispatch.

- `td-trayd/src/main.c`:
  - `mpris_control(..., int volume_pct)` + action `volume`: member `Set`,
    interface `org.freedesktop.DBus.Properties`, signature `ssv`, body from
    `td_mpris_dbus_build_set_volume` (interface, "Volume", variant d).
  - `serve_watcher(..., int mpris_volume_pct)` forwards it.
  - CLI `--mpris-volume PCT` (default 50); a value outside 0..100 makes the
    builder return `TD_ERR_INVALID`, prints an error and sends no call.
- `td-trayd/tests/test-trayd-mpris-control.c` (refactored into `run_case`):
  - `playpause` case: Player.PlayPause, empty signature (unchanged).
  - `volume 55` case: Properties.Set `ssv` — checks the interface string is
    `org.mpris.MediaPlayer2.Player`, the prop name is `Volume`, the variant `d`
    is 0.55, and the log line `action=Set result=ok`.

Evidence — fixture (repeatable):

- `td-trayd` tests: **6 PASS**.
- Ran `td-trayd` 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-third slice (tray menu toggle state) — 2026-12-12

Slice 52 parsed checkbox/radio state but had nowhere to store it. This slice makes
the tray menu model carry it through to the context menu the UI draws.

- `libtd-widget/src/td-widget.h`:
  - `td_tray_menu_append_full(m, label, kind, menu_id, toggle_type, toggle_state)`
    (`toggle_type` 0 none / 1 checkmark / 2 radio; `toggle_state` -1 unknown / 0 / 1).
  - `td_tray_menu_add_full(t, id, label, kind, menu_id, toggle_type, toggle_state)`.
  - accessors `td_tray_menu_toggle_type_at` / `td_tray_menu_toggle_state_at`
    (return -1 for a bad index).
- `libtd-widget/src/td-tray.c`:
  - `struct td_tray_entry` gains `toggle_type`/`toggle_state`.
  - the old `append`/`append_id`/`add`/`add_id` delegate to `*_full` (defaults 0/-1).
  - a separator always stores 0/-1; an out-of-range toggle value is `TD_ERR_INVALID`.
  - `td_tray_context_menu` copies each entry's toggle (via `append_full`).
- `td-trayd/src/main.c`: the menu fetch uses `td_tray_menu_add_full` with
  `entries[i].toggle_type/state`; the dump line gains `toggle=T/S`.
- tests:
  - `libtd-widget/tests/test-tray.c`: append_full (checkmark on / radio off /
    separator reset), accessors + out-of-range, add_full + context-menu copy.
  - `td-trayd/tests/test-trayd-serve.c`: the layout has a `Mute` item (checkmark,
    on) → row=3 `toggle=1/1`; the other entries `toggle=0/-1`.

Evidence — fixture (repeatable):

- `libtd-widget` tests: **36 PASS**; `td-trayd` tests: **6 PASS**.
- Ran both modules 5x: 36 PASS + 6 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-second slice (dbusmenu checkbox/radio) — 2026-12-12

Real tray menus contain checkbox/radio items (`toggle-type`/`toggle-state`). The
codec previously read only label/type/enabled/visible, so the state was lost.
This slice parses it.

- `libtd-dbus/src/td-dbusmenu.h`:
  - `td_dbusmenu_entry` gains `int toggle_type` (0 none, 1 checkmark, 2 radio)
    and `int toggle_state` (-1 unknown, 0/1).
  - `td_dbusmenu_entry_init` sets `toggle_state = -1`.
- `libtd-dbus/src/td-dbusmenu.c` (`parse_props`):
  - `toggle-type` (s): `checkmark` → 1, `radio` → 2, anything else → 0.
  - `toggle-state` (i): 0/1 (any non-zero reads as 1).
- `libtd-dbus/tests/test-dbusmenu.c` (extended):
  - init defaults: `toggle_type == 0`, `toggle_state == -1`.
  - root (no toggle) + checkbox on (1/1) + radio off (2/0) + plain (0/-1).

Evidence — fixture (repeatable):

- `libtd-dbus` tests: **16 PASS** (test-dbusmenu + test-tray-dbus).
- Ran `libtd-dbus` tests 5x: 16 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifty-first slice (auto-select the default audio card) — 2026-12-12

`td_audio_mixer_load_default(m, dir)` scans the control cards and loads a usable
one into the model (read-only) — useful at boot when the analog card is not known
yet.

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_mixer_load_default(m, dir)`:
    - `td_audio_ctl_scan` (up to 16 cards); no cards → `TD_ERR_NOTFOUND`.
    - picks the first card with a readable INTEGER level control from
      `Master Playback Volume`/`Master`/`PCM Playback Volume`/`PCM`.
    - no card with a level control → uses the first card.
    - loads it via `td_audio_mixer_load_card`.
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` / `TD_ERR_NOMEM`.
- `libtd-audio/src/td-audio.h`: declares `td_audio_mixer_load_default`.
- `libtd-audio/tests/test-alsa-ctl.c` (extended): fixture (NULL/""/missing dir →
  NOTFOUND) + hardware: `load_default("/dev/snd")` → device_count == 1, route set.

Evidence — real hardware (Fedora 44; picks the ALC897, skips the control-less HDMI):

```
test-alsa-ctl: load /dev/snd/controlC0 -> device=HDA ATI HDMI route=HDA ATI HDMI controls=0
test-alsa-ctl: load /dev/snd/controlC1 -> device=HD-Audio Generic route=HD-Audio Generic controls=1
test-alsa-ctl: load /dev/snd/controlC2 -> device=USB Audio Device route=USB Audio Device controls=1
test-alsa-ctl: default card -> device=HD-Audio Generic route=HD-Audio Generic controls=1
```

- Ran `libtd-audio` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — fiftieth slice (real ALSA control write, opt-in) — 2026-12-12

Added the real control-write path (`ELEM_WRITE`) a volume UI needs. Normal gates
stay read-only; the actual hardware write is opt-in under `TD_TEST_AUDIO_HW=1`
(matching the existing silent-playback convention).

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_ctl_write(ctl_path, name, value)`:
    - `ELEM_INFO` (numid == 0 resolves by name) → require INTEGER type,
      `ACCESS_WRITE`, and min < max (else `TD_ERR_INVALID`).
    - clamps `value` into [min, max] and sets **every** channel to it (a volume
      slider is scalar).
    - `SNDRV_CTL_IOCTL_ELEM_WRITE`.
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` / `TD_ERR_IO`.
- `libtd-audio/src/td-audio.h`: declares `td_audio_ctl_write`.
- `libtd-audio/tests/test-alsa-ctl.c` (extended): fixture (NULL/""/missing node →
  NOTFOUND) + hardware opt-in: read the current `Master Playback Volume`
  (channels == 1), write the current value back (idempotent), re-read and confirm
  it is unchanged.

Evidence — real hardware (`TD_TEST_AUDIO_HW=1`, writes the same value so the real
level is not changed):

```
test-alsa-ctl: HW write (same value) /dev/snd/controlC1/Master Playback Volume value=56 rc=0
test-alsa-ctl: ok
test: libtd-audio OK (4)
```

- The normal `make verify` gate never writes hardware (only the read-only lines
  appear).
- Ran `libtd-audio` tests 5x (normal mode): 4 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

Caveat: writes all channels to the same value, so a per-channel control loses its
balance; a caller that needs balance must read/modify/write itself. No auto-map
into the route yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-ninth slice (load a real card into the mixer model) — 2026-12-12

Following slice 47, `td_audio_mixer_load_card(m, ctl_path)` folds a whole card
into the model in one call (read-only on hardware).

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_mixer_load_card(m, ctl_path)`:
    - `td_audio_probe_ctl` → the card name (fallback id/"default") becomes a
      playback device with the default 2ch/48000.
    - walks the preference list `Master Playback Volume`, `Master`,
      `PCM Playback Volume`, `PCM`, `Speaker`, `Headphone`; the first readable
      INTEGER element is loaded via `td_audio_mixer_apply_ctl`.
    - `td_audio_mixer_set_route(m, dev)` makes that device the active route.
    - `TD_OK` / `TD_ERR_INVALID` / `TD_ERR_NOTFOUND` (cannot probe) / `TD_ERR_NOMEM`.
- `libtd-audio/src/td-audio.h`: declares `td_audio_mixer_load_card`.
- `libtd-audio/tests/test-alsa-ctl.c` (extended): fixture (NULL/""/missing node →
  NOTFOUND, `/dev/null` → IO) + hardware: every card loads to device_count == 1
  with route == device name.

Evidence — real hardware (Fedora 44, 3 cards on `/dev/snd`):

```
test-alsa-ctl: control /dev/snd/controlC0 card=0 id=HDMI driver=HDA-Intel name=HDA ATI HDMI mixer=ATI R6xx HDMI
test-alsa-ctl: load /dev/snd/controlC0 -> device=HDA ATI HDMI route=HDA ATI HDMI controls=0
test-alsa-ctl: control /dev/snd/controlC1 card=1 id=Generic driver=HDA-Intel name=HD-Audio Generic mixer=Realtek ALC897
test-alsa-ctl: element /dev/snd/controlC1/Master Playback Volume type=0 min=0 max=87 value=56 channels=1
test-alsa-ctl: load /dev/snd/controlC1 -> device=HD-Audio Generic route=HD-Audio Generic controls=1
test-alsa-ctl: control /dev/snd/controlC2 card=2 id=Device driver=USB-Audio name=USB Audio Device mixer=USB Mixer
test-alsa-ctl: load /dev/snd/controlC2 -> device=USB Audio Device route=USB Audio Device controls=1
```

- Ran `libtd-audio` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-eighth slice (SIGPIPE-safe tee writes) — 2026-12-12

The tee writes selection bytes to a client's destination fd. If that client
closed its read end (e.g. it crashed mid-paste), a plain `write()` raises SIGPIPE
and kills the whole compositor. Fixed with a helper that blocks SIGPIPE only for
the write and drains the signal it generates, so the caller sees `EPIPE` instead
(process-wide disposition untouched).

- `libtd-wayland/src/td-wl-write.h` (new): `td_wl_write_nosigpipe(fd, buf, len)`
  (static inline; `sigprocmask(SIG_BLOCK)` + zero-timeout `sigtimedwait`; does
  not disturb an already-pending SIGPIPE; restores the old mask and `errno`).
- `libtd-wayland/src/td-wl-capture.c`: `capture_forward` uses the helper.
- `libtd-wayland/src/td-clipboard.c`: `td_clipboard_capture_to` (sync fallback)
  uses the helper.
- `libtd-wayland/tests/test-wayland-write-nosigpipe.c` (new): normal pipe gets
  all bytes / closed read end → `-1` + `EPIPE` (no death) / zero-length write on
  a dead pipe → `0` / the mask is restored (a fresh pipe still writes).
- `libtd-wayland` → **26 tests** (was 25).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 26 PASS each time.
- `make verify` exit 0: 18 modules, **141 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **141/141 PASS**, no leaks.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-seventh slice (real ALSA control/mixer read) — 2026-12-12

Read the real sound cards through the control node (`/dev/snd/controlC<N>`),
read-only (never writes a mixer value), and loaded the result into the existing
mixer model.

- `libtd-audio/src/td-alsa.c`:
  - `td_audio_probe_ctl(path, out)` — `SNDRV_CTL_IOCTL_CARD_INFO` →
    card/id/driver/name/mixername (fixed-width fields NUL-terminated via
    `copy_field`).
  - `td_audio_ctl_scan(dir, out, cap, count)` — enumerate `controlC<N>`, probe,
    sort by card.
  - `td_audio_ctl_read(ctl_path, name, out)` — `ELEM_INFO` (numid == 0 resolves
    by name) + `ELEM_READ` → type (INTEGER/BOOLEAN/OTHER) + min/max + first
    channel value + channels.
  - `td_audio_mixer_apply_ctl(m, v)` — INTEGER becomes a control with its real
    min/max/current; BOOLEAN becomes a 0/1 control whose mute flag is the switch
    state (OTHER → TD_ERR_INVALID).
- `libtd-audio/src/td-audio.h`: `td_audio_ctl_info`, `td_audio_ctl_type`,
  `td_audio_ctl_value`, declarations + constants.
- `libtd-audio/tests/test-alsa-ctl.c` (new): fixture (arg validation, `/dev/null`
  → IO, missing node → NOTFOUND, missing element → NOTFOUND) + hardware scan.
- `libtd-audio/module.conf`: degrade note adds the control read.

Evidence — real hardware (Fedora 44 dev host, 3 control cards on `/dev/snd`):

```
test-alsa-ctl: /dev/snd control entries=3
test-alsa-ctl: control /dev/snd/controlC0 card=0 id=HDMI driver=HDA-Intel name=HDA ATI HDMI mixer=ATI R6xx HDMI
test-alsa-ctl: control /dev/snd/controlC1 card=1 id=Generic driver=HDA-Intel name=HD-Audio Generic mixer=Realtek ALC897
test-alsa-ctl: element /dev/snd/controlC1/Master Playback Volume type=0 min=0 max=87 value=56 channels=1
test-alsa-ctl: control /dev/snd/controlC2 card=2 id=Device driver=USB-Audio name=USB Audio Device mixer=USB Mixer
```

- Ran `libtd-audio` tests 5x: 4 PASS each time (was 3).
- `make verify` exit 0: 18 modules, **140 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **140/140 PASS**, no leaks.

Caveat: read-only — no hardware mixer write yet, and standard control names
(Master/PCM) are not yet auto-mapped into the route; `value` is the first
channel.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-sixth slice (non-blocking tee on td_loop) — 2026-12-12

Moved the tee off the synchronous path: on `receive` the server creates a pipe,
hands the write end to the source, registers the read end on `td_loop`; the
callback drains what is available into the destination fd and an in-memory
buffer (1 MiB cap) until EOF, then stores it. The event loop no longer pauses
waiting for a slow or stuck source.

- `libtd-wayland/src/td-wl-capture.c` (new):
  - `struct td_wl_capture` (srv/read_fd/dest_fd/primary/mime/data/len/cap/
    overflow/link).
  - `capture_ready` (fd-watch: forward + append; EAGAIN waits, EOF finalizes),
    `capture_forward`, `capture_append` (grows to `TD_CLIPBOARD_MAX_DATA`,
    overflow drops the store copy).
  - `td_wl_capture_begin(srv, read_fd, dest_fd, primary, mime)` — sets read_fd
    non-blocking + `td_loop_add(EPOLLIN)`; on success transfers both fds, on
    failure leaves them for the sync fallback.
  - `td_wl_captures_flush(srv)` — finalizes every capture on detach/destroy.
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_capture` + `wl_list captures`
  + declarations.
- `libtd-wayland/src/td-wayland.c`: init `captures`; `detach` flushes before
  removing the wl fd.
- `libtd-wayland/src/td-wl-data-device.c` / `td-wl-primary-selection.c`: use
  `td_wl_capture_begin` when `srv->loop` is present; otherwise fall back to the
  synchronous tee (slice 45).
- Existing tests (`test-wayland-data-device.c`,
  `test-wayland-primary-selection.c`) pass through the async path (server
  attached to a loop) and still observe the stored bytes.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 25 PASS each time.
- `make verify` exit 0: 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS**, no leaks.

Caveat: `dest_fd` is still a blocking write (normal data is smaller than the pipe
buffer); if the destination never reads and the payload is large the loop could
still stall. SIGPIPE on a dead destination pipe is not handled yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-fifth slice (clipboard store wired into the receive path) — 2026-12-12

Kept the selection data alive after the source client is gone: on
`wl_data_offer.receive` the server now creates a pipe, hands the write end to the
source (`data_source.send`), reads the read end into the store, and forwards the
same bytes to the destination as it goes (tee).

- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_server` gains a
  `td_clipboard *clipboard`.
- `libtd-wayland/src/td-wayland.c`:
  - `td_wl_server_create` creates the store (NULL on failure);
    `td_wl_server_destroy` frees it.
  - accessors `td_wl_server_clipboard`, `td_wl_server_clipboard_get`,
    `td_wl_server_clipboard_mime_count`.
- `libtd-wayland/src/td-wl-data-device.c` (`data_offer_receive`): tee through a
  pipe (regular selection, primary=0).
- `libtd-wayland/src/td-wl-primary-selection.c` (`primary_offer_receive`): tee
  through a pipe (primary=1).
- `libtd-wayland/tests/test-wayland-data-device.c` (extended): after the
  transfer, get regular "text/plain" == CLIP_TEXT, regular mime_count >= 1 and
  primary == 0.
- `libtd-wayland/tests/test-wayland-primary-selection.c` (extended): get primary
  "text/plain" == PRIMARY_TEXT, primary mime_count >= 1 and regular == 0.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 25 PASS each time.
- `make verify` exit 0: 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS**, no leaks.

Caveat: the tee is synchronous (reads to EOF), so it flushes the forwarded send
event then blocks waiting for the source to write. A well-behaved client closes
the fd after writing, so there is no stall; a future slice should move the read
onto a `td_loop` fd-watch so the event loop is never paused.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-fourth slice (graceful "Close app") — 2026-12-12

Made TMOS's "Close app" entry actually work, gracefully: find the item's own
quit entry and send its click `Event` so the app quits itself (never SIGKILL).

- `libtd-widget/src/td-tray.{h,c}` (extended):
  - `td_tray_menu_find_label(m, label)` — index of the first normal entry whose
    label matches case-insensitively, or -1.
- `libtd-widget/tests/test-tray.c` (extended): find_label is case-insensitive
  ("quit" -> 2, "OPEN" -> 0), not-found -> -1, NULL args -> -1.
- `td-trayd/src/main.c`:
  - refactored `tray_send_event` (returns rc) + `tray_send_menu_event` (logs).
  - `tray_close_item(conn, tray, id, dest, menu_path)` — looks for a label in
    {"quit","exit","close","close app"} in the item's own menu and sends that
    entry's `Event`; logs `result=no-quit-entry` when there is none.
  - `tray_resolve_item` calls `tray_close_item` when `tray_close` is set.
  - new option `--tray-close`.
  - logs `item close id=... label=... menu_id=.. result=ok|error`.
- `td-trayd/tests/test-trayd-serve.c` (extended): runs `--tray-close` and checks
  the extra `Event` (id=3) plus the close result=ok log line.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` (36) + `td-trayd` (6) tests 5x: PASS each time.
- `make verify` exit 0: 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS**, no leaks.

Caveat: there is no real "Close app" click UI (the test drives `--tray-close`);
an item with no quit entry is left open (logged `no-quit-entry`) per the
never-SIGKILL policy.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-third slice (AboutToShow before the layout fetch) — 2026-12-12

Completed the dbusmenu trio: before fetching the layout, tell the item the menu
is opening with `com.canonical.dbusmenu.AboutToShow` (the panel notifies the item
to populate its menu).

- `td-trayd/src/main.c` (extended):
  - `tray_about_to_show(conn, id, dest, menu_path)` — `td_dbusmenu_build_about_to_show(0)`
    -> `td_dbus_call("AboutToShow","i")`; logs
    `item menu about-to-show id=... menu_id=0 result=ok|error`.
  - `tray_fetch_menu(..., menu_open, menu_click)` calls `tray_about_to_show`
    before GetLayout when `menu_open`.
  - `tray_resolve_item` / `serve_watcher` thread `menu_open` through.
  - new option `--menu-open`.
- `td-trayd/tests/test-trayd-serve.c` (extended): runs `--menu-open` and checks
  the `AboutToShow(i)` call to `:1.77 /MenuBar` arriving before `GetLayout`, plus
  the result=ok log line.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS**, no leaks.

Caveat: AboutToShow is fired when an item is resolved, not tied to a real
menu-open UI action.

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-second slice (clipboard capture-and-forward) — 2026-12-12

The server-side tee for `wl_data_offer.receive`: read the source pipe into the
store while writing the same bytes straight through to the destination, so the
client still gets the data and the server keeps its copy in one pass.

- `libtd-wayland/src/td-clipboard.{h,c}` (extended):
  - `td_clipboard_capture_to(cb, primary, mime, fd, out_fd)` — like
    `td_clipboard_capture` but forwards every chunk to `out_fd` (when >= 0);
    `td_clipboard_capture` becomes `_to(..., -1)`; a write failure is
    `TD_ERR_IO`; it closes neither fd; the 1 MiB cap still applies.
- `libtd-wayland/tests/test-wayland-clipboard-tee.c` (new): capture+forward (the
  destination gets "hello tee", the store too, plus one history entry),
  out_fd=-1 (capture only), an empty stream (forwards 0 bytes, stores an empty
  value), validation NULL/empty mime/fd=-1.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 25 PASS each time.
- `make verify` exit 0: 18 modules, **139 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **139/139 PASS**, no leaks.

Caveat: not yet wired into the compositor's `data_offer_receive` (that needs an
event loop + a non-blocking pipe so the source is not blocked; this primitive is
ready for that point).

## TD Desktop phase M7 (Portal/Tray/Audio) — forty-first slice (tray menu entry ids + click dispatch) — 2026-12-12

Stored each entry's com.canonical.dbusmenu id in the model so a click can be
routed back to the item, and added an option to send a real `Event`.

- `libtd-widget/src/td-tray.{h,c}` (extended):
  - `struct td_tray_entry` gains `menu_id` (default -1).
  - `td_tray_menu_append_id(m, label, kind, menu_id)`; `td_tray_menu_append`
    becomes `_id(..., -1)`.
  - `td_tray_menu_id_at(m, i)` (bad -> -1).
  - `td_tray_menu_add_id(t, id, label, kind, menu_id)`; `td_tray_menu_add`
    becomes `_id(..., -1)`.
  - `td_tray_context_menu` copies `menu_id` too (the close entry is -1).
- `libtd-widget/tests/test-tray.c` (extended): id defaults to -1, `_id` keeps
  the id (42), the context menu copies id 42, close = -1, bad index = -1.
- `td-trayd/src/main.c`:
  - `tray_fetch_menu` uses `td_tray_menu_add_id(..., entries[i].id)`.
  - `tray_send_menu_event(...)` builds `Event(id,"clicked",ts)` and calls it.
  - new option `--menu-click ROW` (0-based, excluding the root) sends the Event
    for that row.
  - logs `item menu event id=... menu_id=.. event=clicked result=ok|error`.
- `td-trayd/tests/test-trayd-serve.c` (extended): runs `--menu-click 2` and
  checks the `Event(isvu)` call (id=3, clicked, a{sv}) to `:1.77 /MenuBar` plus
  the result=ok log line.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` (36) + `td-trayd` (6) tests 5x: PASS each time.
- `make verify` exit 0: 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS**, no leaks.

Caveat: there is no real click UI (the test picks a row) and `AboutToShow` is
not called; "Close app" is not mapped to an `Event` (the close entry has no menu
id).

## TD Desktop phase M7 (Portal/Tray/Audio) — fortieth slice (td-trayd fetches the item menu via GetLayout) — 2026-12-12

Connected slice 39's dbusmenu codec to the live watcher: when a resolved item's
`Menu` property points at an object, td-trayd calls
`com.canonical.dbusmenu.GetLayout` on the item's bus name and adds the entries
to the item's menu in the tray model.

- `td-trayd/src/main.c` (extended):
  - `tray_fetch_menu(conn, tray, id, dest, menu_path)` —
    `td_dbusmenu_build_get_layout(0,-1,NULL,0)` ->
    `td_dbus_call("GetLayout","iias")` -> `td_dbusmenu_parse_layout` -> skip the
    root (entries[0]) and `td_tray_menu_add` each entry (type "separator" ->
    `TD_TRAY_ENTRY_SEPARATOR`).
  - `tray_resolve_item` calls `tray_fetch_menu` when `it.menu[0] != '\0'`.
  - logs `item menu id=... entries=N` and
    `item menu id=... row=K menu_id=.. label=.. kind=.. depth=..`.
- `td-trayd/tests/test-trayd-serve.c` (extended): the GetAll reply now carries
  `Menu=/MenuBar`, the test answers `GetLayout` (`u(ia{sv}av)`) with a root plus
  three children (Open / separator / Quit) and checks all four log lines
  (entries=4, rows 0/1/2 + kind + depth).

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS**, no leaks.

Caveat: the menu is added to the model but no `Event` is sent on a click and
`AboutToShow` is not called (the model stores only label/kind, not the menu id,
so a click cannot be routed yet).

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-ninth slice (com.canonical.dbusmenu codec) — 2026-12-12

A tray item exposes its own menu as an object implementing
`com.canonical.dbusmenu`; the panel fetches the tree once (GetLayout) and
reports clicks (Event / AboutToShow).

- `libtd-dbus/src/td-dbusmenu.{h,c}` (new):
  - `td_dbusmenu_build_get_layout(parent_id, depth, props[], nprops, ...)` —
    signature `iias` (empty props = ask for everything).
  - `td_dbusmenu_build_event(id, event_id, timestamp, ...)` — `isvu` (data is
    an empty `a{sv}`).
  - `td_dbusmenu_build_about_to_show(id, ...)` — `i`.
  - `td_dbusmenu_parse_layout(body, len, entries, cap, count)` — decodes
    `u(ia{sv}av)` into a flat pre-order list of
    `td_dbusmenu_entry { id, label, type, enabled(-1 unknown), visible(-1),
    depth, has_children }`; more than `cap` nodes = `TD_ERR_BUSY`.
  - `td_dbusmenu_entry_init`.
- `libtd-dbus/tests/test-dbusmenu.c` (new): round-trips all three builders,
  decodes a root+2-children tree (id/label/enabled/depth/has_children), a small
  cap -> BUSY, NULL/short body -> INVALID/IO, entry init.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 16 PASS each time.
- `make verify` exit 0: 18 modules, **138 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **138/138 PASS**, no leaks.

Caveat: it is a pure codec — td-trayd does not yet fetch the real menu to
replace `td_tray_item_menu` (the menu still comes from the model) and no Event
is actually sent.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-eighth slice (MPRIS track length + position tick) — 2026-12-12

Added the track length and a position tick so the panel progress bar can work:
the model keeps the length (unknown = -1) and advances the position while
playing, stopping at the end.

- `libtd-widget/src/td-mpris.{h,c}` (`td-widget.h`, extended):
  - `td_mpris_player_set_length(p, us)` / `_length(p)` — us = -1 means unknown,
    < -1 is INVALID.
  - `td_mpris_player_tick(p, delta_us)` — while playing it adds to the position;
    on reaching a known length it clamps and sets the status to stopped;
    paused/stopped players do not move; delta < 0 is INVALID.
- `td-trayd/src/main.c`: `mpris_apply_state` feeds `st->length_us` into
  `td_mpris_player_set_length`, and the `mpris name/update` line now ends with
  `len=%lld`.
- `libtd-widget/tests/test-mpris.c` (extended): default -1, set/clear length,
  tick while playing/paused, clamp-at-end + stop, errors/NULL.
- `td-trayd/tests/test-trayd-mpris-serve.c` (extended): checks `len=180000000`
  (from `mpris:length` in the GetAll reply).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` (36) + `td-trayd` (6) tests 5x: PASS each time.
- `make verify` exit 0: 18 modules, **137 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **137/137 PASS**, no leaks.

Caveat: there is no real timer calling tick (the panel must drive it) and no
periodic position re-sync with the player.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-seventh slice (clipboard capture-from-fd) — 2026-12-12

Added the server-side tee point so the store can keep a copy of a clipboard
selection: the compositor creates a pipe, hands the write end to
`wl_data_source.send`, and reads the read end into the store with
`td_clipboard_capture`, so the data survives the source client.

- `libtd-wayland/src/td-clipboard.{h,c}` (extended):
  - `td_clipboard_capture(cb, primary, mime, fd)` reads `fd` until EOF or the
    `TD_CLIPBOARD_MAX_DATA` (1 MiB) cap, then calls `td_clipboard_set`; bytes
    over the cap = `TD_ERR_INVALID`, a read error = `TD_ERR_IO`, NULL/empty
    mime/negative fd = `TD_ERR_INVALID`; it does not close `fd`.
- `libtd-wayland/tests/test-wayland-clipboard-capture.c` (new): a pipe with the
  write end closed, capture then get; an empty selection (len 0); primary kept
  separate from regular; NULL/empty mime/fd=-1; the history gets one entry.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 24 PASS each time.
- `make verify` exit 0: 18 modules, **137 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **137/137 PASS**, no leaks.

Caveat: it is a pipe-fixture primitive — it is not yet wired into the
compositor event loop (no real `wl_data_source.send`, no automatic tee on
set_selection).

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-sixth slice (polkit authentication agent over the bus) — 2026-12-12

Connected slice 33's codec↔prompt bridge to a real served agent: `td-shell
--serve` registers with the Authority, then receives `BeginAuthentication`,
queues the prompt, answers it, and sends `AuthenticationAgentResponse2` back.

- `libtd-dbus/src/td-polkit.h` (extended): `TD_POLKIT_AGENT_PATH`
  `"/org/tmos/PolicyKit1/AuthenticationAgent"`.
- `td-shell/src/main.c` (new `--serve --bus-fd N [--max-calls N]`):
  - authenticate + Hello, then `RegisterAuthenticationAgent((sa{sv})ss)`
    (session `tty1`, locale `C`, fixed path) on the Authority.
  - loop: `BeginAuthentication(ssa{sv}s)` → parse → `td_polkit_agent_request` →
    `td_polkit_agent_answer(TD_POLKIT_AUTHENTICATE)` →
    `td_polkit_build_agent_response(getuid(), cookie)` →
    `AuthenticationAgentResponse2(ua{sv}s)` on the Authority → empty reply to
    the Authority; `CancelAuthentication(s)` → parse cookie + empty reply.
  - logs the banner (`serve name=`, `serve register ... result=`), begin/prompt/
    answer/response and cancel; unknown method → error.
  - new `--serve`, `--bus-fd`, `--max-calls` options.
- `td-shell/tests/test-shell-agent-serve.c` (new): mock bus — Hello `:1.42`,
  answers RegisterAuthenticationAgent (checks the session/locale/path body),
  sends `BeginAuthentication` (cookie-9), checks `AuthenticationAgentResponse2`
  (uid=getuid, cookie-9), replies to the begin call, verifies stdout + exit 0.

Evidence — fixture (repeatable), all PASS:

- Ran `td-shell` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **136 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **136/136 PASS**, no leaks.

Caveat: there is no real authority daemon and no password UI (it answers
AUTHENTICATE immediately); the prompt is not read from the keyboard.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-fifth slice (tray item method dispatch) — 2026-12-12

The panel now drives a registered item over the bus: `td-trayd --serve
--tray-action ACTION` sends the StatusNotifierItem method to each item that
registers.

- `td-trayd/src/main.c` (extended):
  - `tray_dispatch_action(conn, spec, sender, action)` resolves `<bus>/<path>`
    (reusing `tray_item_target`) and calls `TD_TRAY_DBUS_ITEM_IFACE` through
    `td_dbus_call`:
    - `activate` → `Activate(ii)`
    - `secondary` → `SecondaryActivate(ii)`
    - `context` → `ContextMenu(ii)`
    - `scroll` → `Scroll(is)` delta=1 vertical
    - logs `tray action <Member> target=... path=... result=ok|error`.
  - new `--tray-action ACTION` option; dispatched after a successful
    `tray_resolve_item`.
- `td-trayd/tests/test-trayd-item-action.c` (new): mock bus — registers an item,
  answers Properties.GetAll, checks the program sends `Activate(ii)` to
  `:1.55` `/StatusNotifierItem`, replies, and verifies the item + tray-action
  stdout lines.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **135 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **135/135 PASS**, no leaks.

Caveat: actions fire at x=y=0 (no real coordinates) and scroll is fixed; there is
no real item client and the menu is not drawn.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-fourth slice (portal SettingChanged broadcast) — 2026-12-12

Added the app-facing `org.freedesktop.portal.Settings.SettingChanged` signal:
`td-portal --serve --emit-setting-changed KEY` reads the value from the store and
emits `SettingChanged(s namespace, s key, v value)` after RequestName.

- `libtd-dbus/src/td-portal.{h,c}` (extended): `td_portal_build_setting_changed`
  builds the `ssv` body (string variant); NULL args are INVALID.
- `td-portal/src/main.c`:
  - `send_setting_changed` builds the body and the signal message
    (`TD_PORTAL_PATH`, `TD_PORTAL_FRONTEND_SETTINGS`, `SettingChanged`, `ssv`).
  - `serve(..., changed_key)` looks up
    `org.freedesktop.appearance/<key>` when `--emit-setting-changed` is set,
    sends it and logs `signal SettingChanged ns=... key=... value=...`; an
    unknown key warns but does not kill the process.
  - new `--emit-setting-changed KEY` option.
- `libtd-dbus/tests/test-portal-settings.c` (extended): builds/parses `ssv` and
  checks the NULL-argument errors.
- `td-portal/tests/test-portal-setting-changed.c` (new): mock bus reads the
  signal (interface/member/path/signature + ns/key/variant/value) and finishes
  with a Settings.Read.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **134 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **134/134 PASS**, no leaks.

Caveat: it is an ordered broadcast after RequestName (there is no write path that
actually changes a value).

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-third slice (polkit Authority→agent→prompt bridge) — 2026-12-12

Connected the polkit pieces without a bus: `td-shell --polkit-dump` marshals a
`BeginAuthentication` body (s action, s message, s icon, a{ss} details, s
cookie), decodes it with the codec, feeds the panel prompt model, answers it and
round-trips `AuthenticationAgentResponse2` — plus the `CheckAuthorization` the
panel runs first.

- `td-shell/src/main.c` (new `--polkit-dump` mode):
  - marshal `BeginAuthentication` (icon `dialog-password`, details
    `reason=change settings`, cookie `cookie-1`) → `td_polkit_parse_begin`
  - `td_polkit_agent_create` + `_request` + `_answer(TD_POLKIT_AUTHENTICATE)`
  - `td_polkit_build_agent_response(1000, cookie)` →
    `td_polkit_parse_agent_response`
  - `td_polkit_build_check_authorization("c1", action, details, flags=1,
    "ck-1")`
  - prints five summary lines.
- `td-shell/tests/test-shell-polkit.c` (new): execs `td-shell --polkit-dump`
  via `TD_TEST_MODULE_DIR` and checks exit 0 plus the request/prompt/answer/
  agent-response/check lines.

Evidence — fixture (repeatable), all PASS:

- Ran `td-shell` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **133 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **133/133 PASS**, no leaks.

Caveat: it is not wired to a real D-Bus authority/agent yet (codec <-> prompt
model only) and the prompt UI is not drawn.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-second slice (app-facing portal Settings in `td-portal --serve`) — 2026-12-12

`td-portal --serve` now also answers the app-facing
`org.freedesktop.portal.Settings` interface in addition to the impl backend,
using the same store and reply shapes.

- `libtd-dbus/src/td-portal.h` (extended): `TD_PORTAL_FRONTEND_SETTINGS`
  `"org.freedesktop.portal.Settings"`.
- `td-portal/src/main.c` (`--serve`): the Read/ReadAll branches accept both
  `TD_PORTAL_IMPL_SETTINGS` and `TD_PORTAL_FRONTEND_SETTINGS`; app-side calls
  log `call Settings.Read ...` / `call Settings.ReadAll ...` (the impl side
  keeps `call Read ...`), and other methods on the interface get UnknownMethod.
- `td-portal/tests/test-portal-serve.c` (extended): `--max-calls 10`; frontend
  `Settings.Read` (serial 85) returns `v` = prefer-dark and `Settings.ReadAll`
  (serial 86) returns `a{sv}` with two values; the new stdout lines are checked.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **132 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **132/132 PASS**, no leaks.

Caveat: there is no SettingChanged signal and no write path (portal settings are
read-only for sandboxed apps).

## TD Desktop phase M7 (Portal/Tray/Audio) — thirty-first slice (clipboard history panel model) — 2026-12-12

Added a pure model for the clipboard popup in `libtd-widget` (distinct from the
server-owned store in `libtd-wayland/src/td-clipboard.c`).

- `libtd-widget/src/td-clipboard-ui.c` (new; declared in `td-widget.h`, prefix
  `td_clipui_` to avoid clashing with the wayland `td_clipboard_*`):
  - `td_clipui_create/destroy`; caps `TD_CLIPUI_MAX`=16, `TD_CLIPUI_TEXT_MAX`=256.
  - `td_clipui_publish(mime, text)`: newest first, text must be non-empty and
    short enough, an identical text is moved to the top (keeping its pin), at the
    cap the oldest unpinned entry is dropped, and an all-pinned list returns
    `TD_ERR_BUSY`.
  - `count`/`text`/`mime`/`pinned`; `pin` (out of range = NOTFOUND).
  - `clear` keeps pinned entries; `select`/`move` (+/-1 wrap-around)/`selected`.
  - `activate` copies the selected text (nothing selected = NOTFOUND).
  - `label` flattens `\t\n\r` to spaces and truncates with `...` (snprintf-like
    full length return).
- `libtd-widget/tests/test-clipboard-ui.c` (new): validation, newest-first,
  dedupe+pin, cap drop, all-pinned BUSY, pin range, clear, selection/move wrap,
  activate, label flatten/truncate, NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 36 PASS each time.
- `make verify` exit 0: 18 modules, **132 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **132/132 PASS**, no leaks.

Caveat: it is a model only; no popup is drawn and the server store is not yet
wired into the receive path.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirtieth slice (MPRIS control dispatch in `td-trayd --serve`) — 2026-12-12

Added player control over D-Bus: `--mpris-control ACTION` sends a method call to
`org.mpris.MediaPlayer2.Player` of the player named by `--mpris-name`.

- `td-trayd/src/main.c`:
  - `mpris_control` maps an action to a member (`play`/`pause`/`playpause`/
    `next`/`previous`/`stop` = empty body; `seek` = `Player.Seek(x)` via
    `td_mpris_dbus_build_seek` + `--mpris-seek-us`), calls `td_dbus_call` on
    `TD_MPRIS_DBUS_PATH` + `TD_MPRIS_DBUS_PLAYER_IFACE`, and logs
    `td-trayd: mpris control NAME action=MEMBER result=ok|error`.
  - invoked after a successful `mpris_start` when `--mpris-control` is present;
    an unknown action is invalid but non-fatal.
  - new `--mpris-control ACTION` and `--mpris-seek-us N` options.
- `td-trayd/tests/test-trayd-mpris-control.c` (new): mock bus answers
  auth/Hello/RequestName/AddMatch x2 + GetAll, checks the `PlayPause` call
  (interface/destination/path/empty signature), replies empty and verifies the
  `mpris control ... action=PlayPause result=ok` line plus a clean exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 5 PASS each time.
- `make verify` exit 0: 18 modules, **131 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **131/131 PASS**, no leaks.

Caveat: only the reply's arrival is checked (no error-body parse), there are no
seek position ticks, and it is not wired to a real UI.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-ninth slice (MPRIS client in `td-trayd --serve`) — 2026-12-12

The panel is now wired to a live MPRIS player over D-Bus: with
`--mpris-name NAME` the tray daemon subscribes to PropertiesChanged, reads the
initial state with Properties.GetAll and follows changes into the player model.

- `libtd-dbus/src/td-mpris-dbus.{h,c}` (extended):
  `td_mpris_dbus_parse_properties_changed` decodes
  `PropertiesChanged(s interface, a{sv} changed, as invalidated)`; the a{sv}
  decoder was factored into an internal `parse_properties_array` shared with
  `td_mpris_dbus_parse_properties` (fixes sub-buffer alignment).
- `td-trayd/src/main.c`:
  - `mpris_apply_state` copies decoded state into a `td_mpris_player`
    (title/album/artists once/status/loop/shuffle/volume/position/caps).
  - `mpris_start` adds the PropertiesChanged match, calls GetAll, parses and
    creates the registry/player, logging `td-trayd: mpris name NAME ...`.
  - the serve loop merges PropertiesChanged signals for
    `/org/mpris/MediaPlayer2` and logs `td-trayd: mpris update NAME ...`.
  - new `--mpris-name NAME` option; the registry is destroyed on exit.
- `td-trayd/tests/test-trayd-mpris-serve.c` (new): mock bus answers
  auth/Hello/RequestName/AddMatch x2, replies to GetAll (Playing/Track/Shuffle/
  Volume/caps + Metadata), pushes PropertiesChanged (Paused + new title) and
  checks the name/update log lines plus a clean exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 4 PASS each time; `libtd-dbus` 15 PASS.
- `make verify` exit 0: 18 modules, **130 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`; `make asan`: **130/130 PASS**, no leaks.

Caveat: no seek/position ticks, artists are added once (the model has no clear
call), and player control methods are not invoked yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-eighth slice (watcher resolves item properties into the tray model) — 2026-12-12

The watcher now feeds the real tray model: on RegisterStatusNotifierItem it
calls `org.freedesktop.DBus.Properties.GetAll` on the item's bus name, decodes
the `a{sv}` with the tray codec and registers it in `td_tray` — and removes it
when the owner leaves.

- `td-trayd/src/main.c`:
  - `tray_item_target` turns the item spec (bus name / object path /
    `<bus>/<path>`) into a destination + object path (`/StatusNotifierItem`).
  - `tray_resolve_item` builds the GetAll body with
    `td_tray_dbus_build_item_get_all`, calls `td_dbus_call`, decodes with
    `td_tray_dbus_parse_item_properties`, registers with `td_tray_register`
    (requires id/icon/status) and logs `td-trayd: item id=... icon=...
    title=... status=...`.
  - the watcher keeps the id beside each item slot; on NameOwnerChanged (empty
    new owner) it calls `td_tray_remove` and logs `td-trayd: tray remove id=...
    count=N` before emitting StatusNotifierItemUnregistered.
  - the tray model is created/destroyed in `serve_watcher`; a failed GetAll
    warns but does not kill the process.
- `td-trayd/tests/test-trayd-serve.c` (extended): answers the item's
  Properties.GetAll (`a{sv}`: Id/IconName/Title/Status=NeedsAttention), checks
  the call (interface/member/destination/path), and verifies the item, tray
  removal and existing stdout lines plus a clean exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **129/129 tests PASS**, no leaks.

Caveat: GetAll has a 3s timeout and the spec handling is simplified; no icons or
real clicks yet, and items changing owner are not tracked.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-seventh slice (backend Screenshot dispatch) — 2026-12-12

Completed the Screenshot backend pair to match OpenURI/OpenFile: the frontend's
`org.freedesktop.impl.portal.Screenshot.Screenshot(o handle, s parent_window,
a{sv} options)` now gets a `(u a{sv})` reply with `results["uri"]`.

- `libtd-dbus/src/td-portal.{h,c}` (extended): `td_portal_parse_screenshot_backend`
  reads the handle first (`o` as a string), then parent + options; outputs may
  be NULL, a NULL body is INVALID and a truncated body is IO.
- `td-portal/src/main.c` (`--serve`): branch for
  `TD_PORTAL_IMPL_SCREENSHOT` + `Screenshot` — parses the backend body, replies
  `(ua{sv})` built by `td_portal_build_screenshot_response` with
  `file:///run/user/1000/td-screenshot.png`, and logs `call Screenshot
  handle=... parent=... opts=N uri=...`; other methods on the interface get
  UnknownMethod.
- `libtd-dbus/tests/test-portal-screenshot.c` (extended): backend parse
  (handle/parent/options), NULL outputs, NULL body, truncated.
- `td-portal/tests/test-portal-serve.c` (extended): `--max-calls 8`; backend
  Screenshot (handle tok3) replies `(ua{sv})` with code/uri, plus the new stdout
  line.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time; `libtd-dbus` 15 PASS.
- `make verify` exit 0: 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **129/129 tests PASS**, no leaks.

Caveat: the uri is a constant (no capture/file write) and the frontend does not
actually call the backend yet (both sides are served independently).

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-sixth slice (app-facing Screenshot request flow) — 2026-12-12

Gave Screenshot the same app-facing flow as OpenURI/OpenFile: the app calls
`org.freedesktop.portal.Screenshot.Screenshot(s parent_window, a{sv} options)`,
gets a request handle back, and a `org.freedesktop.portal.Request.Response`
(`ua{sv}`) fires with `results["uri"]`.

- `libtd-dbus/src/td-portal.h` (extended): `TD_PORTAL_FRONTEND_SCREENSHOT`.
- `td-portal/src/main.c` (`--serve`):
  - parses with `td_portal_parse_screenshot` (parent + options), derives the
    handle token and request path from the sender, replies `o` with the handle.
  - emits the Response `ua{sv}` built by `td_portal_build_screenshot_response`
    with `file:///run/user/1000/td-screenshot.png` (synthetic uri).
  - logs `call Screenshot sender=... request=... parent=... opts=N` and
    `signal Response request=... code=success uri=...`.
  - unknown methods on the Screenshot interface get UnknownMethod.
- `td-portal/tests/test-portal-serve.c` (extended): `--max-calls 7`; the app
  sends Screenshot (handle_token shot1) and the test checks the `o` reply path,
  the Response `ua{sv}` code/uri and the two new stdout lines.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **129/129 tests PASS**, no leaks.

Caveat: the uri is a constant (no real capture, no file written, no backend
`org.freedesktop.impl.portal.Screenshot` call).

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-fifth slice (watcher item unregistration) — 2026-12-12

The watcher now tracks items disappearing: a `NameOwnerChanged(sss)` with an
empty new owner drops the matching item and emits
`StatusNotifierItemUnregistered(s)`.

- `libtd-dbus/src/td-tray-dbus.{h,c}` (extended):
  - `td_tray_dbus_build_item_unregistered_signal` (s).
  - `td_tray_dbus_parse_name_owner_changed(sss)`; outputs may be NULL, a NULL
    body is INVALID and a truncated body is IO.
- `td-trayd/src/main.c`:
  - after RequestName it calls `td_dbus_add_match` for
    `type='signal',interface='org.freedesktop.DBus',member='NameOwnerChanged'`
    (failure warns but keeps serving).
  - the loop parses the signal; when the new owner is empty and an item matches
    the name (`<service>/...` or the bare service) it removes the item, prints
    `td-trayd: signal NameOwnerChanged name=...` and emits
    `StatusNotifierItemUnregistered(s)`. Signals do not consume `--max-calls`.
- `libtd-dbus/tests/test-tray-dbus.c` (extended): unregistered-signal
  round-trip and NameOwnerChanged parsing (normal, NULL outputs, NULL body,
  truncated).
- `td-trayd/tests/test-trayd-serve.c` (extended): answers AddMatch, sends
  NameOwnerChanged(:1.77,:1.77,""), checks the unregistered signal and its
  service, checks `RegisteredStatusNotifierItems` is empty afterwards, and
  verifies eight stdout lines plus a clean exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 3 PASS each time; `libtd-dbus` 15 PASS.
- `make verify` exit 0: 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **129/129 tests PASS**, no leaks.

Caveat: no real daemon/icons/close action; items changing owner (a new owner)
are not tracked, and RegisterStatusNotifierItem with a full object path is not
handled yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-fourth slice (td-trayd --serve live StatusNotifierWatcher) — 2026-12-12

Made `td-trayd` act as the watcher on an inherited bus socket, not just a codec:
items/hosts register, properties are answered, and the registered signal fires.

- `libtd-dbus/src/td-tray-dbus.{h,c}` (extended): `td_tray_dbus_parse_properties_get`
  (ss), `_build_item_registered_signal` (s), `_build_registered_items_variant`
  (`v` holding `as`), `_build_host_registered_variant` (`v` holding `b`) and
  `TD_TRAY_DBUS_MAX_ITEMS`.
- `td-trayd/src/main.c` (`--serve --bus-fd N [--max-calls N]`):
  - EXTERNAL auth, Hello, RequestName `org.kde.StatusNotifierWatcher`.
  - RegisterStatusNotifierItem stores the service (max 32), returns an empty
    reply and emits `StatusNotifierItemRegistered(s)` on
    `/StatusNotifierWatcher`.
  - RegisterStatusNotifierHost marks the host registered.
  - Properties.Get answers `RegisteredStatusNotifierItems` (`v`→`as`) and
    `IsStatusNotifierHostRegistered` (`v`→`b`); other properties/interfaces get
    an error.
- `td-trayd/tests/test-trayd-serve.c` (new): mock bus over `socketpair`
  (EXTERNAL handshake, Hello `:1.42`, RequestName 1), then item (:1.77) and host
  (:1.78) registration plus two Properties.Get calls; checks empty replies, the
  signal and its service, both variants, six stdout lines and a clean exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 3 PASS each time; `libtd-dbus` 15 PASS.
- `make verify` exit 0: 18 modules, **129 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **129/129 tests PASS**, no leaks.

Caveat: no real daemon/icons/close action, and the watcher does not yet track
items disappearing (unregister / NameOwnerChanged).

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-third slice (wire-decoded tray item in td-trayd --dump) — 2026-12-12

Connected the tray codec to the real binary: `--dump --wire-item
id/icon[/title[/status]]` builds a StatusNotifierItem a{sv}, decodes it with the
codec and registers the decoded item — the same path a live item takes.

- `td-trayd/src/main.c` (extended):
  - `--wire-item` encodes Id/IconName/Title/Category/Status/ItemIsMenu,
    runs `td_tray_dbus_parse_item_properties`, then registers the result in the
    tray model and prints `td-trayd: wire id=... icon=... status=...
    item_is_menu=0`.
  - a bad spec or failed decode exits 1.
- `td-trayd/tests/test-trayd-dump.c` (extended): `--wire-item
  wireapp/wire-icon/Wire Title/passive` yields items 1, the wire line and the
  codec-derived item[0].

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **128 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.

Caveat: still no live watcher on a bus (no RegisterStatusNotifierItem round-trip
with a daemon) and no icons/real close action.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-second slice (tray StatusNotifier D-Bus codec) — 2026-12-12

Added the D-Bus codec for tray items and the watcher (pure, no bus).

- `libtd-dbus/src/td-tray-dbus.{h,c}` (new):
  - `td_tray_dbus_item_init` starts status/item_is_menu at -1.
  - `td_tray_dbus_parse_item_properties` decodes the a{sv} from
    Properties.GetAll/Get/PropertiesChanged: Id, Title, IconName, Category,
    Menu (o), Status (Passive/Active/NeedsAttention, also
    "needs-attention") and ItemIsMenu. Unknown keys are skipped by type;
    partial dictionaries merge.
  - builders: `_build_item_get_all`, `_build_activate`,
    `_build_secondary_activate`, `_build_context_menu` (ii), `_build_scroll`
    (i s, horizontal/vertical only), `_build_register_item`,
    `_build_register_host`.
  - `td_tray_dbus_parse_registered_items` decodes the `as` property and still
    reports the stored count when the output cap is small.
- `libtd-dbus/tests/test-tray-dbus.c` (new): defaults, full dictionary, all
  status mappings, partial merge, unknown-key skipping (u/as), unsupported
  variant, NULL/truncated, every builder round-trip, invalid orientation, and
  the registered-items list (count/cap/NULL/empty/truncated).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 15 PASS each time.
- `make verify` exit 0: 18 modules, **128 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **128/128 tests PASS**, no leaks.

Caveat: not wired into `td-trayd` or a real bus yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — twenty-first slice (app-facing OpenURI/OpenFile + Response signal) — 2026-12-12

Wired the frontend half of the portal: an app calls OpenURI/OpenFile, gets a
request handle path, and receives the Response signal on that path.

- `libtd-dbus/src/td-msg.{h,c}` (extended): `td_dbus_build_message_from` builds
  an envelope with the SENDER field (a real bus sets it when forwarding; the
  mock bus uses it).
- `libtd-dbus/src/td-portal.h` (constants): `TD_PORTAL_FRONTEND_OPENURI`,
  `TD_PORTAL_FRONTEND_FILECHOOSER`, `TD_PORTAL_REQUEST_IFACE`.
- `td-portal/src/main.c` (`--serve`):
  - `org.freedesktop.portal.OpenURI.OpenURI(ssa{sv})`: parse, derive
    `/org/freedesktop/portal/desktop/request/<sender>/<token>`, reply `o` with
    the request path, then emit `Response(ua{sv})` success (empty results).
  - `org.freedesktop.portal.FileChooser.OpenFile(ssa{sv})`: same flow with an
    empty `uris` list.
  - bad token/empty sender gets InvalidArgs; other interfaces/methods stay
    UnknownMethod.
- `libtd-dbus/tests/test-dbus-msg.c` (extended): `build_message_from` sender
  round-trip, NULL sender rejected.
- `td-portal/tests/test-portal-serve.c` (extended to 6 calls): the mock bus
  sets sender `:1.42`, checks the `o` reply (`.../request/1_42/app1`, `app2`),
  the `Response` signal path/interface/member, success bodies, and all six
  stdout lines.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time; `libtd-dbus` 3x: 14 PASS.
- `make verify` exit 0: 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.

Caveat: still a mock bus only (no real app/daemon), and FileChooser returns no
URI yet (no picker UI).

## TD Desktop phase M7 (Portal/Tray/Audio) — twentieth slice (portal backend handle-first codecs + --serve dispatch) — 2026-12-12

The real backend interfaces put the request handle object path first, unlike the
frontend-shaped bodies the first codec decoded. Added that shape and made
`--serve` answer OpenURI/OpenFile over the bus.

- `libtd-dbus/src/td-portal.{h,c}` (extended):
  - `td_portal_parse_open_uri_backend(body,len,handle,...)` decodes
    `OpenURI(o handle, s parent_window, s uri, a{sv} options)`.
  - `td_portal_parse_file_chooser_backend(body,len,handle,...)` decodes
    `OpenFile(o handle, s parent_window, s title, a{sv} options)`.
  - the original parsers now share reader-based helpers (unchanged behaviour).
- `td-portal/src/main.c` (`--serve`): dispatches
  `org.freedesktop.impl.portal.OpenURI.OpenURI` (reply `u` success, prints
  handle/parent/uri/opts) and `FileChooser.OpenFile` (reply `(ua{sv})` success
  with an empty `uris` list, prints handle/parent/title/opts). Unknown
  interfaces/methods still get UnknownMethod.
- `libtd-dbus/tests/test-portal.c` (extended): backend OpenURI/OpenFile
  round-trips, NULL outputs, NULL body, truncated-after-handle.
- `td-portal/tests/test-portal-serve.c` (extended to 4 calls): sends Read,
  ReadAll, OpenURI and OpenFile (serial 79/80, `ossa{sv}`) to the real binary
  and checks the replies plus all four stdout lines.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time; `libtd-dbus` 3x: 14 PASS.
- `make verify` exit 0: 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.

Caveat: FileChooser returns no real URI (no picker UI) and no Response signal is
emitted on the request path yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — nineteenth slice (td-portal --serve Settings backend on a real bus socket) — 2026-12-12

Made `td-portal` act as the portal Settings backend over an actual bus
connection instead of only round-tripping codecs in-process. Still not bound to
a real daemon: the bus fd is inherited so the whole wire path is exercised.

- `td-portal/src/main.c` (extended):
  - `td-portal --serve --bus-fd N [--max-calls N]` authenticates EXTERNAL, sends
    Hello, requests `org.freedesktop.portal.Desktop` and answers
    `org.freedesktop.impl.portal.Settings`.
  - `Read(ns, key)` returns `v`; `ReadAll(ns)` returns `a{sv}`. Built-in store:
    `org.freedesktop.appearance/{color-scheme=prefer-dark, accent-color=#ff7900}`;
    unknown namespace/key gets an error reply.
  - Prints the serve banner plus one `call` line per handled method; `--max-calls`
    stops after N calls.
- `td-portal/tests/test-portal-serve.c` (new): mock bus over `socketpair`,
  writes `OK <guid>`, answers Hello (`:1.42`) and RequestName (1), then sends
  `Settings.Read` (serial 77) and `Settings.ReadAll` (78) to the real binary
  (`execv`, fd 3), checking reply type/serial, the variant value, count=2, the
  stdout banner/call lines and a clean child exit.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **127 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **127/127 tests PASS**, no leaks.

Caveat: not a real system-bus service (no daemon/activation) and no dialog UI;
the Settings store is fixed values.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighteenth slice (MPRIS D-Bus Player property codec) — 2026-12-11

Added the `org.mpris.MediaPlayer2.Player` codec the panel needs to talk to a real
player (pure, no libdbus).

- `libtd-dbus/src/td-mpris-dbus.{h,c}` (new):
  - `td_mpris_dbus_state_init` starts every field at unknown (-1)/empty.
  - `td_mpris_dbus_parse_properties(body, len, *state)` decodes the `a{sv}` from a
    GetAll return or a PropertiesChanged `changed` dictionary: PlaybackStatus /
    LoopStatus (Playing/Paused/Stopped, None/Track/Playlist), Shuffle, Volume
    (d -> 0..100 pct, clamped), Position, CanPlay/CanPause/CanGoNext/
    CanGoPrevious/CanSeek and Metadata (xesam:title, xesam:album, xesam:artist
    as, mpris:length x).  Unknown keys are skipped by type and partial
    dictionaries merge.
  - builders: `_build_get_all`, `_build_get`, `_build_set_volume`
    (`Set(ssv)` Variant<double> 0..100), `_build_empty` (Play/Pause/PlayPause/
    Next/Previous/Stop) and `_build_seek`.
- `libtd-dbus/src/td-msg.{h,c}` (extended): `td_dbus_w_double` /
  `td_dbus_r_double` (IEEE-754 binary64, 8-byte aligned) because MPRIS Volume is
  a `d`.
- `libtd-dbus/tests/test-mpris-dbus.c` (new): defaults, every method body, a full
  dictionary (status/loop/shuffle/volume/position/caps/metadata/artists),
  partial merge, status+loop mapping, volume clamp, artist cap, unknown-key
  skipping, NULL/truncated/unsupported-variant and build errors.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **126 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **126/126 tests PASS**, no leaks.

Caveat: no real D-Bus binding yet (no bus, no GetAll call) and no panel UI.

## TD Desktop phase M7 (Portal/Tray/Audio) — seventeenth slice (polkit authority check path + agent response) — 2026-12-11

Completed the authority side of polkit that an agent/app needs, on top of the
existing BeginAuthentication codec (pure codec, no I/O).

- `libtd-dbus/src/td-polkit.{h,c}` (extended):
  - `td_polkit_build_check_authorization(session, action, details, count, flags,
    cancellation, ...)` encodes `CheckAuthorization((sa{sv})sa{ss}us)` for a
    unix-session subject.
  - `td_polkit_parse_check_authorization_response(...)` decodes `(bba{ss})`
    (is_authorized/is_challenge/details; every output may be NULL).
  - `td_polkit_build_cancel_check(cancellation, ...)` encodes `(s)` (decode with
    the existing `td_polkit_parse_cancel`).
  - `td_polkit_build_agent_response(uid, cookie, ...)` encodes
    `AuthenticationAgentResponse2(ua{sv}s)` with an empty details dictionary.
  - `td_polkit_parse_agent_response(...)` decodes uid/cookie and skips `s`/`b`
    details (other types are refused).
- `libtd-dbus/tests/test-polkit-authority.c` (new): independent request decode
  (subject/details/flags/cancellation), response with two details + optional
  outputs + detail cap, cancel round-trip, agent-response round-trip + boolean
  details + unsupported type, error/NULL/small-buffer cases.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 13 PASS each time.
- `make verify` exit 0: 18 modules, **125 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **125/125 tests PASS**, no leaks.

Caveat: still no real D-Bus authority/agent binding and no prompt UI.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixteenth slice (td-trayd --dump shows the MPRIS panel row) — 2026-12-11

Wired the MPRIS registry into the real tray binary: `--dump` now builds the tray
plus the player registry and prints the media row a panel would draw.

- `td-trayd/src/main.c` (`--dump`):
  - `--player <bus>` adds an MPRIS player (title=bus, artist="TD Artist").
  - `--active <bus>` selects the active player (unknown name = exit 1); without
    it the first player is shown.
  - Prints `td-trayd: players N`, `player[i] name=... status=... title=...
    label=...` and `td-trayd: active <name>|none`.
  - Calls `td_mpris_player_play_pause` then `_stop` on the active player and
    prints rc/status (stopped -> playing -> stopped), proving the panel control
    path.
- `td-trayd/tests/test-trayd-dump.c` (extended): players 0/active none, two
  players + second active + play-pause/stop status, default active = first
  player, and an unknown `--active` exits 1.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **124 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **124/124 tests PASS**, no leaks.

Caveat: still no D-Bus `org.mpris.MediaPlayer2` binding and no real panel UI.

## TD Desktop phase M7 (Portal/Tray/Audio) — fifteenth slice (clipboard/primary-selection store + text history) — 2026-12-11

Added a server-owned clipboard store so the compositor can keep its own copy of
the selection (the protocol path forwards receive to the source client, so the
data vanishes when that client exits).  Pure model, not wired to Wayland objects
yet.

- `libtd-wayland/src/td-clipboard.{h,c}` (new; declared in `td-wayland.h`):
  - create/destroy; `td_clipboard_set(cb, primary, mime, data, len)` copies
    bytes, replaces an existing mime, caps at 8 mimes/selection and 1 MiB, and
    pushes regular `text/plain*` entries into history (consecutive duplicates
    collapsed).
  - `td_clipboard_get` (IO when the output buffer is too small, NOTFOUND when the
    mime is absent), `td_clipboard_clear`, `td_clipboard_mime_count/_at`.
  - newest-first history (cap 8): `td_clipboard_history_count/_at`,
    `td_clipboard_history_select` (restores without duplicating).
  - previews turn newline/tab into spaces and drop control bytes.
- `libtd-wayland/tests/test-wayland-clipboard.c` (new): NULL safety, set/get,
  mime table + capacity, primary vs regular, oversize/invalid, clear, history
  dedupe/cap/order/select, preview sanitisation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-wayland` tests 5x: 23 PASS each time.
- `make verify` exit 0: 18 modules, **124 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **124/124 tests PASS**, no leaks.

Caveat: not wired into `wl_data_offer.receive`/`wl_data_source.send` (needs a
pipe tee + event loop) and there is no clipboard UI yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — fourteenth slice (silent hw-params playback path) — 2026-12-11

Drove the real ALSA playback path (hw-params -> prepare -> write -> drain) with
digital zeros, so it is silent.

- `libtd-audio/src/td-alsa.{h,c}` (extended):
  - `td_audio_play_silence(path, rate, channels, frames, *written)` opens with
    O_NONBLOCK (a busy device fails fast, nothing is stolen), builds
    `snd_pcm_hw_params` from an all-range baseline (ACCESS=RW_INTERLEAVED,
    FORMAT=S16_LE, SUBFORMAT=STD; CHANNELS/RATE/PERIOD_SIZE/BUFFER_SIZE exact),
    issues HW_PARAMS + PREPARE, writes the zero buffer (polling on EAGAIN), then
    requests DRAIN.  Frames queued are returned through `*written`.
  - errors: INVALID/NOTFOUND/IO/NOMEM.
- `libtd-audio/tests/test-alsa-probe.c` (extended): `play_silence` validation
  (NULL/empty path, rate/channels/frames = 0, missing node) plus an opt-in
  hardware write under `TD_TEST_AUDIO_HW=1` (the gates do not set it, so they
  stay deterministic).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-audio` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **123 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **123/123 tests PASS**, no leaks.

Evidence — real hardware (Fedora 44, kernel 7.3.6, AMD HDMI + ALC897):

```text
$ TD_TEST_AUDIO_HW=1 bash tools/module-test.sh modules/libtd-audio
test-alsa-probe: /dev/snd pcm entries=8
test-alsa-probe: HW silence /dev/snd/pcmC0D10p rc=0 frames=4800
```

4800 frames (100 ms @ 48 kHz, S16_LE stereo) of digital zeros were queued and a
drain was requested (non-blocking EAGAIN at drain is accepted).  This is silent;
it is not evidence of audible output or speaker quality.

Caveat: no audible playback and no hw mixer ioctls yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — thirteenth slice (real ALSA PCM probe) — 2026-12-11

Started the real-device half of `libtd-audio`: reading PCM nodes through the
kernel UAPI directly (no libasound).

- `libtd-audio/src/td-alsa.{h,c}` (new; declared in `td-audio.h`):
  - `td_audio_probe_pcm(path, *info)` opens O_RDWR|O_NONBLOCK, issues
    `SNDRV_PCM_IOCTL_INFO` from `<sound/asound.h>`, then closes — it never starts
    a stream, so it is silent.  Fills path/id/name/stream/device/subdevice/
    subdevices_count/avail.
  - `td_audio_probe_scan(dir, out, cap, *count)` enumerates
    `pcmC<card>D<dev><p|c>`, probes each, sorts by path and writes up to `cap`.
  - errors: bad args `TD_ERR_INVALID`, cannot open `TD_ERR_NOTFOUND`, not a PCM
    node `TD_ERR_IO`, cannot open the directory `TD_ERR_NOTFOUND`.
- `libtd-audio/tests/test-alsa-probe.c` (new): validation + missing node +
  `/dev/null` (IO) plus an optional real `/dev/snd` probe (skipped when absent).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-audio` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **123 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **123/123 tests PASS**, no leaks.

Evidence — real hardware (Fedora 44, kernel 7.3.6, card0 = AMD HDMI, card1 =
Realtek ALC897), probe only, no stream started:

```text
test-alsa-probe: /dev/snd pcm entries=8
test-alsa-probe: pcm /dev/snd/pcmC0D3p  id=HDMI 0 name=HDMI 0 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC0D7p  id=HDMI 1 name=HDMI 1 stream=playback subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC1D0c  id=ALC897 Analog name=ALC897 Analog stream=capture subdev=0/1
test-alsa-probe: pcm /dev/snd/pcmC1D0p  id=ALC897 Analog name=ALC897 Analog stream=playback subdev=0/1
(8 nodes total)
```

Caveat: probe only — no playback, no hw-params/mixer ioctls yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — twelfth slice (td-portal --dump covers Settings + Screenshot) — 2026-12-11

Extended the real `td-portal --dump` bring-up so it exercises all four portal
methods end to end.

- `td-portal/src/main.c` (`--dump`): after the existing OpenURI/FileChooser
  round-trips it now
  - builds a Settings store (color-scheme=prefer-dark, accent-color=#ff7900),
    builds/parses a `ReadAll(s)` + `a{sv}` response, then builds/parses a
    `Read(ss)` + `v` response, and prints the values;
  - builds/parses a `Screenshot(sa{sv})` request (parent=wayland:9,
    handle_token=shot1) and a `(ua{sv})` response
    (uri=file:///tmp/td-shot.png), and prints them.
- `td-portal/tests/test-portal-dump.c`: checks the settings namespace/count +
  both values, the settings-read line, and the screenshot parent/opts/uri.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 2 PASS each time.
- `td-portal --dump` prints openuri/response-u/filechooser/settings/
  settings-read/screenshot lines.
- `make verify` exit 0: 18 modules, **122 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **122/122 tests PASS**, no leaks.

Caveat: still no real D-Bus service binding and no dialog UI (codec round-trips
only).

## TD Desktop phase M7 (Portal/Tray/Audio) — eleventh slice (portal Screenshot codec) — 2026-12-11

Added the `org.freedesktop.impl.portal.Screenshot` backend codec, completing the
four portal methods in M7 scope (OpenURI, FileChooser, Settings, Screenshot).

- `libtd-dbus/src/td-portal.{h,c}` (extended):
  - `td_portal_parse_screenshot(body, len, parent, opts)` decodes
    `Screenshot(sa{sv})` (parent window + options).
  - `td_portal_build_screenshot_response(code, uri, ...)` encodes `(ua{sv})` with
    results["uri"] = s (a NULL uri / non-success code gives an empty dictionary).
  - `td_portal_parse_screenshot_response(...)` decodes `(ua{sv})` and returns the
    uri ("" when absent).
- `libtd-dbus/tests/test-portal-screenshot.c` (new): request parse + options,
  response round-trip (success/cancelled/NULL output), small buffer, wrong
  results key, errors/NULL.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 12 PASS each time.
- `make verify` exit 0: 18 modules, **122 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **122/122 tests PASS**, no leaks.

Caveat: no real D-Bus service binding and no dialog UI; the screenshot response
only understands results["uri"].

## TD Desktop phase M7 (Portal/Tray/Audio) — tenth slice (portal Settings codec + store) — 2026-12-11

Added the `org.freedesktop.impl.portal.Settings` backend (Read/ReadAll) on top of
the portal codec.

- `libtd-dbus/src/td-portal.{h,c}` (extended):
  - `td_portal_settings` store (namespace -> key -> string, up to
    `TD_PORTAL_MAX_SETTINGS` = 32, repeated names replace in place, "" is a valid
    value) + `create`/`destroy`/`set` (`TD_ERR_BUSY` when full)/`get` (NULL out =
    existence check)/`count`.
  - `td_portal_parse_settings_read_all` (body `s`) /
    `td_portal_parse_settings_read` (body `ss`).
  - `td_portal_build_settings_read_response`/`_parse_settings_read_response` — a
    variant `v` wrapping the string (a non-`s` variant is `TD_ERR_IO`).
  - `td_portal_build_settings_read_all_response` (a{sv} of strings for one
    namespace) / `_parse_settings_read_all_response` (truncates to the caller's
    capacity; an unknown namespace is an empty dictionary).
- `libtd-dbus/tests/test-portal-settings.c` (new): store set/replace/empty/
  full(BUSY)/validation, Read+ReadAll request parse, Read response round-trip +
  wrong variant, ReadAll round-trip + truncation + unknown namespace,
  errors/NULL.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 11 PASS each time.
- `make verify` exit 0: 18 modules, **121 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **121/121 tests PASS**, no leaks.

Caveat: settings are string-only and the D-Bus service is still not bound
(Screenshot has no body codec yet).

## TD Desktop phase M7 (Portal/Tray/Audio) — ninth slice (portal request handle + method dispatch) — 2026-12-11

Added the request-handling pieces the portal service binding will need on top of
the wire codec.

- `libtd-dbus/src/td-portal.{h,c}` (extended):
  - `TD_PORTAL_IMPL_SETTINGS`/`_SCREENSHOT` + `TD_PORTAL_DEFAULT_HANDLE_TOKEN`.
  - `td_portal_method` (OpenURI/OpenFile/ReadAll/Read/Screenshot/unknown) +
    `td_portal_method_name`/`_from_member` (case-sensitive) + `_interface`.
  - `td_portal_token_valid` (path element `[A-Za-z0-9_]`, 1/0).
  - `td_portal_request_path(sender, token, out, cap)` builds
    `/org/freedesktop/portal/desktop/request/<sender>/<token>` (drops a leading
    `:`, maps `.`/`-` to `_`; a small buffer is `TD_ERR_IO`).
  - `td_portal_options_handle_token(opts, ...)` uses the `handle_token` option
    (must be a valid token string) and falls back to `"t"`.
- `libtd-dbus/tests/test-portal-request.c` (new): method name/member/interface,
  token validation, request path (unique + well-known sender, small buffer, bad
  input), handle token (default/option/wrong kind/invalid/small buffer).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 10 PASS each time.
- `make verify` exit 0: 18 modules, **120 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **120/120 tests PASS**, no leaks.

Caveat: no real D-Bus service binding yet (model/codec only); Settings and
Screenshot have method/interface names but no body codec.

## TD Desktop phase M7 (Portal/Tray/Audio) — eighth slice (media-key -> audio bridge) — 2026-12-11

Connected the M5 media keys to the audio mixer model, so a volume/mute key has a
single pure call the shell can drive (and feed to the OSD).

- `libtd-audio/src/td-audio.{h,c}` (extended):
  - `td_audio_mixer_apply_media(m, control, action, step, *target, *level)` takes
    a `td_media` (from `td_media_from_key`): volume up/down steps by `step`
    percent (<= 0 treated as 1) with a 0..100 clamp, mute toggles; reports the
    affected `td_media_target` (volume/brightness/none) and the new level (%)
    for the OSD.  Brightness/none leave audio untouched (level = -1).  A missing
    control is `TD_ERR_NOTFOUND`, NULL arguments `TD_ERR_INVALID`.
- `libtd-audio/module.conf`: deps gained `libtd-config` (for `td_media`).
- `libtd-audio/tests/test-audio-media.c` (new): key->action mapping, up/down with
  step/clamp, mute toggle, brightness/none, NULL outputs, errors/NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-audio` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **119 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **119/119 tests PASS**, no leaks.

Caveat: no real evdev hookup and no OSD UI yet (the bridge is a pure model).

## TD Desktop phase M7 (Portal/Tray/Audio) — seventh slice (MPRIS player registry + active selection) — 2026-12-11

Extended the MPRIS model with a multi-player registry and the active-player
choice the panel needs.

- `libtd-widget/src/td-mpris.{h,c}` (on top of the player model):
  - `td_mpris_registry` + `create`/`destroy` (owns its players).
  - `td_mpris_registry_add(name)` returns the registry-owned player (an existing
    name returns the same player so its metadata can be refreshed); `remove`
    compacts and clears the active choice when the removed player was active.
  - `count`/`player(i)`/`find(name)`.
  - `set_active(name)` (absent name -> `TD_ERR_NOTFOUND`, keeps the old choice) /
    `active()` (falls back to the first player when unset or the chosen player is
    gone; NULL when empty).
- `libtd-widget/tests/test-mpris-registry.c` (new): add/replace/remove, active
  fallback + explicit selection + absent refusal, remove-active fallback,
  metadata round-trip through the active player, NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 35 PASS each time.
- `make verify` exit 0: 18 modules, **118 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **118/118 tests PASS**, no leaks.

Caveat: no D-Bus `org.mpris.MediaPlayer2` binding and no panel UI yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — sixth slice (td-portal --dump bring-up) — 2026-12-11

Made the real `td-portal` binary exercise the portal codec end to end (build a
request -> parse -> build/parse the responses).

- `td-portal/src/main.c` (rewritten): `--version`; `--dump` builds an
  OpenURI(ssa{sv}) body (parent=wayland:1, uri=https://example.test/, options
  handle_token/writable), decodes and prints it, then round-trips an OpenURI
  response `u` (success) and a FileChooser response `(ua{sv})` with two uris and
  prints them; the default (no flags) keeps the old stub line.
- `td-portal/tests/test-portal-dump.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks the openuri/parent/uri/opts line,
  `response-u success`, `filechooser urls=2` + `uri[0]`/`uri[1]`, and
  `--version`.

Evidence — fixture (repeatable), all PASS:

- Ran `td-portal` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **117 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **117/117 tests PASS**, no leaks.

Caveat: no real D-Bus service binding and no dialog UI yet (only the codec
round-trip).

## TD Desktop phase M7 (Portal/Tray/Audio) — fifth slice (portal request/response codec) — 2026-12-11

Added the xdg-desktop-portal backend codec in `libtd-dbus` (like the polkit
codec), so the portal service binding has a tested wire layer to build on.

- `libtd-dbus/src/td-portal.{h,c}` (new) + `#include` in `td-dbus.h`:
  - constants `TD_PORTAL_SERVICE`/`_PATH`/`_IMPL_FILECHOOSER`/`_IMPL_OPENURI`.
  - response codes `TD_PORTAL_SUCCESS`/`CANCELLED`/`OTHER` + name/parse.
  - `td_portal_options` (a{sv}; supports s/o, b, u/i variants) +
    `get_str`/`get_uint`/`get_bool`.
  - `td_portal_parse_open_uri(body, len, ...)` decodes `OpenURI(ssa{sv})`.
  - `td_portal_parse_file_chooser(body, len, ...)` decodes
    `FileChooser.OpenFile(ssa{sv})`.
  - `td_portal_build_response_u`/`td_portal_parse_response_u` for the bare `u`
    response.
  - `td_portal_build_file_chooser_response`/`_parse_file_chooser_response` for
    `(ua{sv})` with results["uris"] = `as` (round-trip; a small buffer truncates).
- `libtd-dbus/tests/test-portal.c` (new): response name/parse, OpenURI parse +
  typed option lookups (str/bool/uint + wrong-kind/missing), FileChooser parse,
  OpenURI response round-trip, FileChooser response round-trip + cancelled +
  truncation, errors/NULL.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 9 PASS each time.
- `make verify` exit 0: 18 modules, **116 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **116/116 tests PASS**, no leaks.

Caveat: no D-Bus service binding, no dialog UI; options support scalars only
(arrays such as filters are not decoded yet).

## TD Desktop phase M7 (Portal/Tray/Audio) — fourth slice (MPRIS media-player model) — 2026-12-11

Added the pure MPRIS media-player model in `libtd-widget` that the panel will
drive (and the MPRIS D-Bus client will feed).

- `libtd-widget/src/td-mpris.{h,c}` (new):
  - `td_mpris_status` (stopped/paused/playing) + `td_mpris_loop`
    (none/track/playlist) + name (NULL for a bad value) / parse
    (case-insensitive).
  - `td_mpris_player`: identity (name), metadata (title/album + up to 4 artists,
    duplicates ignored, full list = `TD_ERR_BUSY`), status/loop/shuffle, position
    (us, >= 0), volume (%, clamped 0..100).
  - capability flags `td_mpris_cap` (control/play/pause/go-next/go-previous/seek,
    all on by default) + `set_cap`/`cap`.
  - controls: `play`/`pause`/`play_pause` (toggle) / `stop` (rewinds) / `seek`
    (delta, clamped at 0) — each needs a name + `CAP_CONTROL` + its own cap, else
    `TD_ERR_NOTFOUND`.
  - `td_mpris_player_label` -> "Artist1, Artist2 - Title" (drops the empty parts).
- `libtd-widget/tests/test-mpris.c` (new): status/loop name/parse, defaults,
  identity/metadata, artists (duplicate/full/validation), label,
  status/loop/shuffle, position/volume (clamp), capability-gated controls
  (including the master gate), NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 34 PASS each time.
- `make verify` exit 0: 18 modules, **115 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **115/115 tests PASS**, no leaks.

Caveat: no D-Bus `org.mpris.MediaPlayer2` binding and no panel UI yet.

## TD Desktop phase M7 (Portal/Tray/Audio) — third slice (td-trayd --dump bring-up) — 2026-12-11

Made the real `td-trayd` binary use the tray model at bring-up.

- `td-trayd/src/main.c` (rewritten): `--version`; `--dump [--item
  id/icon[/title[/status]]]...` builds a tray from the (repeatable) `--item`
  flags and prints the item count, each item (`item[i] id=... icon=... title=...
  status=...`), `activate[i] <id>` and each item's context menu (`menu[i] |
  <label> | ...`; separators render as `---`) ending with "Close app"; the
  default (no flags) keeps the old stub line.
- `td-trayd/tests/test-trayd-dump.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks an empty tray (items 0), two items
  (app1/audio-x + app2/mail/Mail/needs-attention -> correct item/activate/menu
  lines) and `--version`.

Evidence — fixture (repeatable), all PASS:

- Ran `td-trayd` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **114 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **114/114 tests PASS**, no leaks.

Caveat: no D-Bus watcher, no real icons, no real app close yet (only the tray
given via flags).

## TD Desktop phase M7 (Portal/Tray/Audio) — second slice (tray/StatusNotifier model) — 2026-12-11

Added the pure tray (StatusNotifier/AppIndicator, no XEmbed) item + menu model in
`libtd-widget`.

- `libtd-widget/src/td-tray.{h,c}` (new):
  - `td_tray_status` (passive/active/needs-attention) + `td_tray_status_name`
    (NULL for a bad value) / `td_tray_status_parse` (case-insensitive).
  - `td_tray_menu` (normal/separator; a separator keeps no label) + `append`/
    `count`/`label_at`/`kind_at` + validation.
  - `td_tray` registry: `td_tray_register(id, title, icon_name, status)` (id and
    icon required; a duplicate id replaces in place and keeps its own menu) +
    `remove` (compacts) + `count`/`id_at`/`title_at`/`icon_at`/`status_at`/
    `index`/`set_status`/`count_status`.
  - left-click: `td_tray_activate(i)` returns the item's id (NULL out of range).
  - per-item menu: `td_tray_menu_add` + `td_tray_item_menu`.
  - right-click: `td_tray_context_menu(i, out)` clears `out` and fills it with
    the item's own entries followed by the `TD_TRAY_CLOSE_LABEL` ("Close app")
    entry (closing goes through the app, never SIGKILL).
- `libtd-widget/tests/test-tray.c` (new): status name/parse, menu (separator +
  validation), registry (register/replace/remove/status/activate), context menu
  (appends close; rebuild clears the previous contents) + NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 33 PASS each time.
- `make verify` exit 0: 18 modules, **113 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **113/113 tests PASS**, no leaks.

Caveat: no D-Bus watcher, no real icons, no real app close yet (registry/menu
model only).

## TD Desktop phase M7 (Portal/Tray/Audio) — first slice (libtd-audio PCM/mixer model) — 2026-12-11

Added the pure PCM/mixer model in `libtd-audio` that the real ALSA backend
(plan M7: ALSA userspace on `/dev/snd`, no libasound) will feed.

- `libtd-audio/src/td-audio.{h,c}`:
  - constants `TD_AUDIO_VOLUME_MAX`=100, `TD_AUDIO_DEFAULT_CHANNELS`=2,
    `TD_AUDIO_DEFAULT_RATE`=48000; enum `td_audio_dir` (playback/capture).
  - `td_audio_mixer` + `create`/`destroy`.
  - device registry: `td_audio_mixer_add_device(name, dir, channels, rate)`
    (duplicate name replaces in place; channels/rate must be > 0) +
    `device_count`/`device_name`/`device_dir`/`device_channels`/`device_rate`.
  - route: `td_audio_mixer_set_route(name)` (must be an existing playback
    device) / `td_audio_mixer_route`.
  - controls: `td_audio_mixer_add_control(name, min, max, value, mute)`
    (min < max, value in range; duplicate replaces) + accessors.
  - percent<->raw: `td_audio_volume_to_raw`/`td_audio_volume_to_pct` (clamp +
    round; a bad range is -1).
  - named helpers: `set_volume_pct`/`volume_pct`/`step_volume`/`set_mute`/
    `mute`/`toggle_mute` (missing control = `TD_ERR_NOTFOUND`).
- `libtd-audio/tests/test-audio.c`: added device registry + validation, route,
  controls + validation, percent<->raw (clamp/round/bad range), named helpers +
  NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-audio` tests 5x: 1 PASS each time.
- `make verify` exit 0: 18 modules, **112 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **112/112 tests PASS**, no leaks.

Caveat: no real `/dev/snd` open, no decode/playback yet (device/control model
only).

## TD Desktop phase M6 (Greeter/Session/Lock) — twelfth slice (td-greeter --dump bring-up) — 2026-12-11

Made the real `td-greeter` binary use the greeter user-list model at bring-up.

- `td-greeter/src/main.c` (rewritten): `--version`; `--dump [--user
  name[:display]]...` builds a greeter from the (repeatable) `--user` flags and
  prints the user count plus each row (`row[i] username label=...`) and the
  selection (starts at -1, auto-selects row 0 when there is at least one user);
  the default (no flags) keeps the old stub line.
- `td-greeter/tests/test-greeter-dump.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks an empty list (users 0 / selected -1), two
  users (alice + bob:Bob B. -> correct rows/labels), the first-row selection
  (selected 0) and `--version`.

Evidence — fixture (repeatable), all PASS:

- Ran `td-greeter` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **112 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **112/112 tests PASS**, no leaks.

Caveat: no real UI/PAM auth/user enumeration yet (only the user list given via
flags).

## TD Desktop phase M6 (Greeter/Session/Lock) — eleventh slice (polkit agent D-Bus codec) — 2026-12-11

Added the polkit authentication-agent D-Bus codec in `libtd-dbus`, complementing
the prompt model in `libtd-widget`.

- `libtd-dbus/src/td-polkit.{h,c}` (new) + `#include` in `td-dbus.h`:
  - constants `TD_POLKIT_SERVICE`/`_PATH`/`_AUTHORITY`/`_AGENT_IFACE`.
  - `td_polkit_parse_begin(body, len, &req)`: decodes the
    `BeginAuthentication(ssa{ss}s)` method call into action_id/message/icon_name
    + a details dict (capacity 8) + cookie.
  - `td_polkit_parse_cancel(body, len, out, cap)`: decodes
    `CancelAuthentication(s)`.
  - `td_polkit_build_register(session_id, locale, object_path, ...)`: encodes the
    `RegisterAuthenticationAgent((sa{sv})ss)` body with a `unix-session` subject.
  - `td_polkit_parse_register(...)`: decodes it back (round-trip; NULL outputs
    allowed, a small buffer truncates).
- `libtd-dbus/tests/test-polkit.c` (new): Begin round-trip (multiple details +
  empty dict), cancel, register build+parse round-trip + truncation + validation,
  malformed/NULL.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-dbus` tests 5x: 8 PASS each time.
- `make verify` exit 0: 18 modules, **111 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **111/111 tests PASS**, no leaks.

Caveat: no real system-bus / polkit-daemon connection yet (codec only).

## TD Desktop phase M6 (Greeter/Session/Lock) — tenth slice (wallpaper config file loader) — 2026-12-11

Added a real wallpaper-config file loader in `libtd-widget`, on top of
`td_wallpapers_parse`.

- `libtd-widget/src/td-wallpaper.c` + `td-widget.h`:
  - `td_wallpapers_load_file(ws, path)`: reads the file (fopen/fread, 1 MiB cap)
    and hands the contents to `td_wallpapers_parse`; returns `TD_OK` /
    `TD_ERR_IO` (cannot open/read) / `TD_ERR_INVALID` (parse error or too-large
    file) / `TD_ERR_NOMEM`.
- `libtd-widget/tests/test-wallpaper.c`: added the loader suite (writes a temp
  file with `mkstemp`, loads it and checks the entry; a malformed file is
  `TD_ERR_INVALID`; a missing file is `TD_ERR_IO`; NULL args are
  `TD_ERR_INVALID`).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 32 PASS each time.
- `make verify` exit 0: 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **110/110 tests PASS**, no leaks.

Caveat: no directory scanning / per-`color-scheme` file selection from a whole
directory and no real image decoding/drawing yet.

## TD Desktop phase M6 (Greeter/Session/Lock) — ninth slice (display-manager systemd unit model) — 2026-12-11

Added the display-manager systemd-unit model (plan G4: `td-greeter.service`) in
`libtd-core`, generalizing the INI reader to select a section.

- `libtd-core/src/td-session.c` + `td-core.h`:
  - refactored the INI reader (`kv_iter`/`ini_get`) to take a section name (it
    used to be hard-coded to `[Desktop Entry]`); `td_session_desktop_get` still
    behaves identically (section `Desktop Entry`) and its tests still pass.
  - `TD_DISPLAY_MANAGER_SERVICE`="td-greeter.service",
    `td_display_manager_service_file()`.
  - `td_display_manager_service_unit(out, cap, len)`: serializes the unit
    ([Unit] Description/After, [Service] Type/ExecStart=/usr/bin/td-greeter/
    Restart, [Install] WantedBy=graphical.target); a too-small buffer is
    `TD_ERR_IO` but still sets `*len`.
  - `td_display_manager_service_validate(text, len)`: requires a non-empty
    [Unit] Description, [Service] ExecStart and [Install] WantedBy.
- `libtd-core/tests/test-session.c`: added the unit suite (serialize/validate,
  small buffer + needed length, section-scoped lookup, rejecting missing
  Unit/Service/Install, NULL) — the existing desktop-entry tests still pass,
  proving the refactor is behaviour-preserving.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-core` tests 5x: 5 PASS each time.
- `make verify` exit 0: 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **110/110 tests PASS**, no leaks.

Caveat: no real unit file in the image / install step / service enable yet.

## TD Desktop phase M6 (Greeter/Session/Lock) — eighth slice (polkit agent + prompt model) — 2026-12-11

Added the pure polkit authentication-agent + prompt model (plan 4.6.6: a square
apps-tone prompt, 20em password field, centred square dots, no caret) in
`libtd-widget`.

- `libtd-widget/src/td-polkit.c` (new) + API in `td-widget.h`:
  - `TD_POLKIT_FIELD_EM`=20, `TD_POLKIT_DOT_PX`=10, `TD_POLKIT_DOT_GAP`=6.
  - `td_polkit_prompt_style()`: radius 0 (square), field_em 20, caret 0, scrim 0.
  - `td_polkit_field_width(em_px)` = 20*em (em <= 0 -> 0).
  - `td_polkit_dots(field_w, dot_px, gap_px, len, &count, &offset_x)`: capacity =
    (field_w+gap)/(dot+gap), count = min(len, capacity), offset_x centres the
    group of square dots.
  - a FIFO agent: `td_polkit_agent_create/destroy`,
    `td_polkit_agent_request` (action_id/message required, cookie defaults to "",
    a duplicate id replaces in place), `pending`/`active` (front of queue)/
    `action`/`message`/`cookie` (by id) and `td_polkit_agent_answer(result)`
    (AUTHENTICATE/CANCEL pops the front, returns its id; a bad result / empty
    queue -> -1).
- `libtd-widget/tests/test-polkit.c` (new): style, field width, dots
  (centre/clamp/empty/exact-fit/validation), queue add/duplicate-replace/order,
  lookups, answer (FIFO + invalid result + cancel) and NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 32 PASS each time.
- `make verify` exit 0: 18 modules, **110 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **110/110 tests PASS**, no leaks.

Caveat: no real polkit D-Bus (`org.freedesktop.PolicyKit1`) binding and no real
UI yet.

## TD Desktop phase M6 (Greeter/Session/Lock) — seventh slice (td-lock --dump bring-up) — 2026-12-11

Made the real `td-lock` binary use the lock/login model at bring-up.

- `td-lock/src/main.c` (rewritten): `--version`; `--dump [--width W] [--height H]`
  builds the layout (`td_lock_layout`) and prints the entry/button/user-row/chip
  boxes plus `glyph-advance`, then creates a `td_lock`, locks it, types 3 glyphs
  (prints only the glyph count, never the text), submits a wrong password
  (`attempts` increments, stays locked) and a right one (unlocks), printing the
  state; a bad size (0) exits non-zero; the default (no flags) keeps the old stub
  line.
- `td-lock/tests/test-lock-dump.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks the 1920x1080 layout (entry 740,524 440x82 /
  button 740,618 440x50 / user-row 740,412 440x100 / chip 740,412 110x100 /
  glyph-advance 50), the 800x600 re-centred layout, the state walk (locked ->
  entered 3 -> auth wrong=fail attempts=1 -> auth right=ok attempts=0 ->
  unlocked), the rejected 0 size and `--version`.

Evidence — fixture (repeatable), all PASS:

- Ran `td-lock` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **109 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **109/109 tests PASS**, no leaks.

Caveat: no real UI/PAM auth yet (only the layout + state model the binary uses).

## TD Desktop phase M6 (Greeter/Session/Lock) — sixth slice (td.desktop session entry) — 2026-12-11

Added the session `[Desktop Entry]` model (plan G4:
`wayland-sessions/td.desktop`) in `libtd-core`.

- `libtd-core/src/td-session.c` + `td-core.h`:
  - `TD_SESSION_ID`="td", `TD_SESSION_DESKTOP_NAME`="TD",
    `TD_SESSION_EXEC`="td-session".
  - `td_session_desktop_file()` = "td.desktop".
  - `td_session_desktop_entry(out, cap, len)`: serializes the `[Desktop Entry]`
    (Name=TD, Comment, Exec=td-session, Type=Application, DesktopNames=TD); a
    too-small buffer is `TD_ERR_IO` but still sets `*len` to the required length.
  - `td_session_desktop_get(text, len, key, &val, &vlen)`: reads a value from
    the `[Desktop Entry]` section only (keys before the section are ignored);
    absent -> `TD_ERR_NOTFOUND`.
  - `td_session_desktop_validate(text, len)`: requires a non-empty Name/Exec,
    Type=Application and DesktopNames listing TD (accepts a `;`-separated list).
- `libtd-core/tests/test-session.c`: added the entry suite (serialize/validate,
  small buffer + needed length, get/replace, key before the section,
  DesktopNames list, rejecting a wrong Name/Exec/Type/DesktopNames, NULL).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-core` tests 5x: 5 PASS each time.
- `make verify` exit 0: 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **108/108 tests PASS**, no leaks.

Caveat: no real systemd unit/service or image install step yet.

## TD Desktop phase M6 (Greeter/Session/Lock) — fifth slice (wallpaper config parse) — 2026-12-11

Added the wallpaper config parser (`/etc/tmos/wallpapers/<name>.json`) in
`libtd-widget`, on top of the wallpaper model.

- `libtd-widget/src/td-wallpaper.c`: `td_wallpapers_parse(ws, json, len)`:
  - accepts a top-level `[ {...}, {...} ]` array, a `{"wallpapers":[ ... ]}`
    object, or a single wallpaper object.
  - per object: `name`/`path` (required); `mode`/`scheme`/`kind` codes (omitted
    -> desktop/dark/still); `width`/`height` integers. Unknown keys are skipped
    and the common escapes (`\"` `\\` `\/` `\n` `\t` `\r` `\b` `\f`) are
    supported.
  - entries are added as each object completes; an over-budget animated entry is
    rejected; returns `TD_ERR_INVALID` (syntax/schema) or `TD_ERR_NOMEM`; an
    empty array/object is OK.
- `libtd-widget/tests/test-wallpaper.c`: added the parse suite (array + unknown
  key + escapes, defaults, object wrapper, single object, empty array/object and
  the errors: `[`, missing name/path, bad mode, over-large animated, `42`,
  trailing data, empty, NULL).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 31 PASS each time.
- `make verify` exit 0: 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **108/108 tests PASS**, no leaks.

Caveat: no real file loader (picking/reading files) and no image
decoding/animated drawing yet.

## TD Desktop phase M6 (Greeter/Session/Lock) — fourth slice (wallpaper player model) — 2026-12-11

Added the pure wallpaper-player model (spec 4.6.5) in `libtd-widget`.

- `libtd-widget/src/td-wallpaper.c` (new) + API in `td-widget.h`:
  - constants: `TD_WALLPAPER_FPS`=30, `TD_WALLPAPER_DECODE_W`=1280,
    `TD_WALLPAPER_DECODE_H`=720.
  - enums: `td_wallpaper_kind` (still/animated), `td_wallpaper_mode`
    (gdm/lock/desktop), `td_wallpaper_scheme` (dark/light) plus `*_name`/`*_parse`
    (case-insensitive).
  - `td_wallpaper_within_decode_limit`: stills always pass; an animated entry
    must be <= 1280x720.
  - `td_wallpapers` + `create/destroy`; `td_wallpapers_add` (name/path required;
    a duplicate name replaces in place; an over-budget animated entry is
    `TD_ERR_INVALID`) plus per-entry accessors.
  - `td_wallpapers_pick(mode, scheme)`: first exact match, else the first entry
    of that mode, else -1.
  - per-monitor override: `td_wallpapers_assign`/`assigned`/`for_monitor` (-1
    clears; an out-of-range index is `TD_ERR_NOTFOUND`; other negatives are
    `TD_ERR_INVALID`).
- `libtd-widget/tests/test-wallpaper.c` (new): constants, names, parse,
  decode-limit, registry + accessors, pick (exact/fallback), rejecting an
  over-large animated entry, duplicate replacement, per-monitor
  assign/replace/clear/validation and NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 31 PASS each time.
- `make verify` exit 0: 18 modules, **108 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **108/108 tests PASS**, no leaks.

Caveat: no `/etc/tmos/wallpapers/*.json` parsing and no real image
decoding/drawing yet (model only).

## TD Desktop phase M6 (Greeter/Session/Lock) — third slice (td-session plan + lifecycle) — 2026-12-11

Added the pure session plan + lifecycle model (plan 4.5.1/4.6.4) in `libtd-core`
and made the real `td-session` binary use it at bring-up.

- `libtd-core/src/td-session.c` (new) + API in `td-core.h`:
  - `td_session_plan` + `create/destroy`.
  - `td_session_plan_default`: the desktop plan in start order (compositor ->
    shell -> settingsd -> tray -> portal, all required), idempotent.
  - components: `td_session_plan_add` (name/exec required; a duplicate name
    replaces in place), `count`, `name_at`/`exec_at`/`required_at` and
    `stop_pos` (teardown is the reverse of start-up).
  - env: `td_session_plan_set_env`/`env`/`env_count`/`env_key_at`/
    `env_value_at` and `td_session_plan_default_env`
    (`XDG_CURRENT_DESKTOP=TD`, `XDG_SESSION_TYPE=wayland`,
    `XDG_SESSION_DESKTOP=td`, `XDG_SESSION_CLASS=user`).
  - lifecycle FSM: `td_session_plan_state`/`start`/`ready`/`stop`/`finish`
    (inactive -> starting -> running -> stopping -> stopped; a wrong-order call
    returns `TD_ERR_BUSY`) and `td_session_state_name`.
- `libtd-core/tests/test-session.c` (new): the default plan/order, stop order,
  add/replace, env defaults/set/replace/append, every FSM transition plus
  wrong-order calls, state names, validation and NULL safety.
- `td-session/src/main.c` (rewritten): `--dump` builds the plan + env then walks
  the whole FSM, printing `start[i]`/`stop[i]`/`env`/`state` (exit != 0 when the
  FSM fails). `--version`; default = stub line.
- `td-session/tests/test-session-plan.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks the start/stop order, the env, and all five
  states.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-core` tests 5x: 5 PASS; `td-session` tests 5x: 2 PASS.
- `make verify` exit 0: 18 modules, **107 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **107/107 tests PASS**, no leaks.

Caveat: no real component spawning / `systemd --user` / `logind` binding yet
(model only).

## TD Desktop phase M6 (Greeter/Session/Lock) — second slice (greeter user list) — 2026-12-11

Added the pure greeter user-list model (spec 4.6.4: 100px rows, 110px chips, 38px
names) in `libtd-widget`.

- `libtd-widget/src/td-greeter.c` (new) + API in `td-widget.h`:
  - `td_greeter` + `create/destroy`.
  - `td_greeter_add_user(username, display_name, avatar)`: `username` is required
    (empty/NULL -> `TD_ERR_INVALID`); `display_name`/`avatar` may be NULL (stored
    as ""); a duplicate `username` replaces in place.
  - `td_greeter_count`, `td_greeter_username_at`/`display_at`/`avatar_at` (NULL
    when out of range) and `td_greeter_label_at` (display name, or the username
    when the display name is empty).
  - selection: `td_greeter_selected` (-1 = none) and `td_greeter_select`
    (out of range -> `TD_ERR_NOTFOUND`; the previous selection is kept on
    failure).
- `libtd-widget/tests/test-greeter.c` (new): add users (with/without
  display+avatar), label fallback, duplicate replacement, selection +
  validation, and NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 30 PASS each time.
- `make verify` exit 0: 18 modules, **105 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **105/105 tests PASS**, no leaks.

Caveat: no real UI / PAM auth / user enumeration yet (the list is supplied).

## TD Desktop phase M6 (Greeter/Session/Lock) — first slice (lock/login geometry + lock state) — 2026-12-11

Started M6 with the pure lock-screen/login model (spec 4.6.4) in `libtd-widget`.

- `libtd-widget/src/td-lock.c` (new) + API in `td-widget.h`:
  - spec constants: `TD_LOCK_ENTRY_W`=440, `TD_LOCK_ENTRY_H`=82,
    `TD_LOCK_BUTTON_H`=50, `TD_LOCK_GLYPH_PX`=44, `TD_LOCK_GLYPH_SPACING`=6,
    `TD_LOCK_USER_ROW_H`=100, `TD_LOCK_USER_CHIP`=110, `TD_LOCK_USERNAME_PX`=38,
    `TD_LOCK_GAP`=12; `td_lock_glyph_advance` = 44+6 = 50 (letter-spacing).
  - `td_lock_layout(w,h,&boxes)`: the user row (100) above the entry (440x82),
    the submit button (440x50) `TD_LOCK_GAP` below the entry, centred on screen
    (clamped so it never goes negative).
  - lock state: `td_lock` + `create/destroy`, `td_lock_phase_of`/`is_locked`,
    `td_lock_lock`/`unlock`, `td_lock_type` (UTF-8; rejects 0, surrogates,
    > U+10FFFF and over-long entries), `td_lock_backspace`/`clear`/`length`
    (counts glyphs, not bytes), `td_lock_submit(expected)` (match -> unlock +
    reset attempts; mismatch -> stay locked + attempts++, clear entry) and
    `td_lock_attempts`.
- `libtd-widget/tests/test-lock.c` (new): constants, layout (1920x1080 + a small
  screen + validation), the state machine, a Thai glyph (one glyph; backspace
  drops the whole glyph), rejections, accept/reject submit, an over-long entry
  (NOMEM) and NULL safety.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 29 PASS each time.
- `make verify` exit 0: 18 modules, **104 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **104/104 tests PASS**, no leaks.

Caveat: no real UI / PAM auth / lock-mode blur/wallpaper yet.

## TD Desktop phase M5 (Config/Settings) — thirteenth slice (td-shell reads config) — 2026-12-11

Made the real `td-shell` binary load the config store and resolve the feature
toggles + shortcut table, building the `libtd-widget` keymap from them (closes
the M5 task "adjust td-shell to read from the config store instead of constants"
at bring-up level).

- `td-shell/src/main.c` (rewritten): `--dump [--config P]` = `td_config_new` +
  `load_or_empty` + `td_features_from_config` + `td_shortcuts_from_config` +
  `td_shortcuts_to_text` -> `td_keymap_parse`, then prints `feature <key>`,
  `shortcut-<action>`, `keymap-valid` and `keymap-count` (exit != 0 when a chord
  does not parse). `--version`; default = stub line (force-links the deps:
  `td_core`/`td_widget`/`td_config`/`td_dbus`).
- `td-shell/tests/test-shell-config.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks the defaults (4 features + 6 shortcuts +
  `keymap-valid=true` + `keymap-count=6`), overrides (`animations=true`,
  `notifications=true`, `shortcut-lock=Super+Q`), a missing config (defaults),
  and a bad chord (`Foo+Bar` -> `keymap-valid=false` + exit != 0).

Evidence — fixture (repeatable), all PASS:

- Ran `td-shell` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **103 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **103/103 tests PASS**, no leaks.

Caveat: the real shell only uses this at bring-up/`--dump`; no panel/overview
drawing with the real values yet (needs a real display).

## TD Desktop phase M5 (Config/Settings) — twelfth slice (feature toggles) — 2026-12-11

Added the feature-toggle model read from stored values (closes the M5 task
"toggle features from stored values").

- `libtd-config/src/td-features.c` (new) + API in `td-config.h`:
  - `td_feature` (animations, overview-blur, topbar-hidden, notifications),
    `td_feature_key` ("animations"/"overview-blur"/"topbar-hidden"/
    "notifications") and `td_feature_default` (0/1/1/0 per the plan — animations
    off, Overview blur on, top bar hidden, notifications off).
  - `td_features` + `create/destroy`, `td_features_set`/`td_features_enabled`,
    and `td_features_from_config` (an unparsable value keeps the current/default).
- `libtd-config/tests/test-features.c` (new): keys/defaults, the default
  registry, set, validation, and from-config (override/invalid/untouched/NULL).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 9 PASS each time.
- `make verify` exit 0: 18 modules, **102 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **102/102 tests PASS**, no leaks.

Caveat: `td-shell`/`td-compositor` do not read the toggles at runtime yet (model
only).

## TD Desktop phase M5 (Config/Settings) — eleventh slice (configurable shortcuts) — 2026-12-11

Added a config-driven shortcut model (`shortcut-<action>` config keys) and proved
it drives the real `libtd-widget` keymap through the `td-settings` binary.

- `libtd-config/src/td-shortcuts.c` (new) + API in `td-config.h`:
  - `td_shortcut` (6: control-center, launch-tmc, lock, screenshot,
    workspace-prev, workspace-next), `td_shortcut_action`,
    `td_shortcut_default_chord` (Super+A / Super+C / Super+L / Print /
    Super+PgUp / Super+PgDn) and `td_shortcut_parse`.
  - `td_shortcuts` + `create/destroy`, `td_shortcuts_set` (NULL/empty resets;
    rejects over-long chords and ones with `=`/newline), `td_shortcuts_chord`,
    `td_shortcuts_from_config` (key `shortcut-<action>`) and
    `td_shortcuts_to_text` (serializes `chord = action` lines for
    `td_keymap_parse`; returns `TD_ERR_IO` on a small buffer but still sets
    `*len`).
- `libtd-config/tests/test-shortcuts.c` (new): action/default chords, parse,
  override/reset, rejected chords, serialization (len 136 + small buffer), and
  from-config (override/empty/NULL).
- `td-settings/src/main.c`: a `--shortcuts [--config P]` mode that builds the
  text from config, runs `td_keymap_parse` into a real keymap, prints
  `shortcut-<action>`, and reports `keymap-valid`/`keymap-count` (exit != 0 when
  a chord does not parse).
- `td-settings/tests/test-settings-shortcuts.c` (new): execs the real binary and
  checks the defaults (6 chords, `keymap-valid=true`, `keymap-count=6`),
  overrides (`Super+Q`/`Super+S`), and a bad chord (`Foo+Bar` ->
  `keymap-valid=false` + exit != 0).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 8 PASS; `td-settings` tests 5x: 4 PASS.
- `make verify` exit 0: 18 modules, **101 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **101/101 tests PASS**, no leaks.

Caveat: `td-shell` does not read the shortcuts from config at runtime yet (only
the config -> text -> keymap path is proven).

## TD Desktop phase M5 (Config/Settings) — tenth slice (td-settings config get/set) — 2026-12-11

Made the real `td-settings` binary read and write config values (`--get`/`--set`)
and persist them to the file — the Settings backend.

- `td-settings/src/main.c`: added `--get KEY` (prints `key = value`, exit 1 when
  the key is unset) and `--set KEY VALUE` (needs `--config`, saves the file)
  using `td_config_new`/`load_or_empty`/`get`/`set`/`save`; kept `--list` /
  `--version`.
- `td-settings/tests/test-settings-config.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks a missing key -> exit != 0, a set-then-get
  round-trip through the file, overwriting a value, a second key preserved, the
  serialized file contents (`theme = classic`, `animations = false`), and
  `--set` without `--config` -> error.

Evidence — fixture (repeatable), all PASS:

- Ran `td-settings` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **99 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **99/99 tests PASS**, no leaks.

Caveat: still no real GUI (no panel/form drawing) — a CLI over the config store.

## TD Desktop phase M5 (Config/Settings) — ninth slice (td-settings --list) — 2026-12-11

Made the real `td-settings` binary build the visible Settings panel registry
(plan 4.6.6) from config and print it (`--list`) — end to end through the
program.

- `td-settings/src/main.c` (rewritten): uses the `libtd-config` registry
  (`td_panels_*`); `--list [--config P]` = `td_config_new` + `load_or_empty` +
  `td_panels_create` + `td_panels_from_config`, then prints `panel = <id>` in
  enum order for the visible panels only. `--version`; default = stub line
  (force-links every dep: `td_core`/`td_widget`/`td_config`/`td_dbus`).
- `td-settings/tests/test-settings-list.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks the default (wifi-network + mouse visible,
  no sound/applications), overrides (`panel-sound=true`, `panel-mouse=false` ->
  wifi-network + sound visible, no mouse), and a missing config (defaults).

Evidence — fixture (repeatable), all PASS:

- Ran `td-settings` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **98 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **98/98 tests PASS**, no leaks.

Caveat: no real GUI yet (no panel/form drawing) — it only prints the visible
panel list.

## TD Desktop phase M5 (Config/Settings) — eighth slice (td-settingsd --dump) — 2026-12-11

Made the real `td-settingsd` binary load a config store, apply schema defaults,
advance the schema version, validate, and print the resolved policy
(`--dump`) — end to end through the program, not just the library harness.

- `td-settingsd/src/main.c` (rewritten): a 6-field schema (`keyboard-layout`,
  `idle-dim`/`idle-blank`/`idle-lock`/`idle-suspend`, `idle-lock-on-blank`);
  `--dump [--config P]` = `td_config_new` + `load_or_empty` + `schema_defaults`
  + `get_version` -> `TD_CONFIG_VERSION_CURRENT` + `schema_validate` + resolve
  the power policy / layout, then print. `--version`; default = stub line
  (force-links every dep: `td_core`/`td_config`/`td_dbus`/`td_audio`).
- `td-settingsd/tests/test-settingsd-dump.c` (new): execs the real binary
  (`TD_TEST_MODULE_DIR`) and checks config overrides (`keyboard-layout=th`,
  `idle-dim=60` -> other values default to `600`/`0`/`false`,
  `defaults-applied=4`), a missing config (all defaults, `defaults-applied=6`),
  and a wrong-typed value (`idle-dim=soon` -> exit != 0 +
  `invalid value for idle-dim`).

Evidence — fixture (repeatable), all PASS:

- Ran `td-settingsd` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **97 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **97/97 tests PASS**, no leaks.

Caveat: no daemon loop yet (no real idle counting / live dim/blank/lock apply)
and no OSD/GUI wiring.

## TD Desktop phase M5 (Config/Settings) — seventh slice (settings panel registry) — 2026-12-11

Added the Settings-app panel registry per plan 4.6.6 (show only Wi-Fi/Network +
Mouse; hide the rest).

- `libtd-config/src/td-panels.c` (new) + API in `td-config.h`:
  - `td_panel` (14 panels: wifi-network, mouse, applications, appearance,
    notifications, sound, privacy, printers, online-accounts, accessibility,
    search, datetime, region-language, wellbeing), `td_panel_id` (stable id) and
    `td_panel_default_visible` (1 for wifi-network + mouse only).
  - `td_panels` + `create/destroy`, `td_panels_set`/`td_panels_visible`,
    `td_panels_list` (visible panels in enum order + count, small buffers safe)
    and `td_panels_from_config` (override key `panel-<id>` = true/false).
- `libtd-config/tests/test-panels.c` (new): ids/default visibility, the default
  registry (2 visible), toggling + display order, small output buffer,
  validation, and config overrides (true/false/unparsable/unknown key).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 7 PASS each time.
- `make verify` exit 0: 18 modules, **96 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **96/96 tests PASS**, no leaks.

Caveat: no real GUI panel (Wi-Fi/Mouse) or drawing yet.

## TD Desktop phase M5 (Config/Settings) — sixth slice (media keys) — 2026-12-11

Added the media-key model (volume/brightness) that the shell/settings daemon
feeds to the OSD (M4) and, later, `libtd-audio` (M7).

- `libtd-config/src/td-media.c` (new) + API in `td-config.h`:
  - `td_media` (volume up/down/mute, brightness up/down) and the evdev codes
    `TD_MEDIA_KEY_MUTE=113`, `VOLUMEDOWN=114`, `VOLUMEUP=115`,
    `BRIGHTNESSDOWN=224`, `BRIGHTNESSUP=225`.
  - `td_media_from_key` (keycode -> action), `td_media_name`,
    `td_media_target_of` (volume/brightness/none; the caller maps the target to
    its own OSD kind), `td_media_delta` (+1/-1/0) and `td_media_is_mute`.
- `libtd-config/tests/test-media.c` (new): key -> action (including 'a' = none),
  the evdev code values, names, targets, deltas and the mute flag.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 6 PASS each time.
- `make verify` exit 0: 18 modules, **95 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **95/95 tests PASS**, no leaks.

Caveat: not yet wired to the OSD (`td_osd_step`) or to a real volume/brightness
change.

## TD Desktop phase M5 (Config/Settings) — fifth slice (keyboard layout en/th + toggle) — 2026-12-11

Added the en/th keyboard-layout model and the Ctrl+Space toggle for
`td-settingsd` (M5 task "keyboard layout en/th, grp:ctrl_space_toggle").

- `libtd-config/src/td-kbd.c` (new) + API in `td-config.h`:
  - `td_kbd_layout` (EN/TH), `td_kbd_layout_name` ("en"/"th"),
    `td_kbd_layout_xkb` ("us"/"th") and `td_kbd_layout_parse` (accepts
    "en"/"us"/"th" or a locale's primary subtag, e.g. "th-TH", "en.UTF-8").
  - `td_kbd` + `create/destroy`, `td_kbd_active`, `td_kbd_select`,
    `td_kbd_toggle` (returns the new layout) and `td_kbd_other`.
  - the toggle chord `td_kbd_is_toggle(ctrl_down, keycode)` = Ctrl + Space
    (`TD_KBD_TOGGLE_KEYCODE` = 57 = KEY_SPACE), and `td_kbd_layout_from_config`
    (key `keyboard-layout`, default EN).
- `libtd-config/tests/test-kbd.c` (new): names/xkb, parsing (valid + rejected),
  the state machine (select/toggle), the chord (Ctrl+Space only), validation and
  from-config (default/override/invalid/NULL).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 5 PASS each time.
- `make verify` exit 0: 18 modules, **94 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **94/94 tests PASS**, no leaks.

Caveat: the layout is not yet applied for real (no libinput/XKB/evdev group
switch).

## TD Desktop phase M5 (Config/Settings) — fourth slice (power/idle/blank/lock policy) — 2026-12-11

Added the power/idle/blank/lock policy model for `td-settingsd` (M5 task
"power/idle/blank/lock policy").

- `libtd-config/src/td-power.c` (new) + API in `td-config.h`:
  - `td_power_action` (none/dim/blank/lock/suspend) and `td_power_policy`
    (`dim_sec`/`blank_sec`/`lock_sec`/`suspend_sec`/`lock_on_blank`; 0 disables a
    stage).
  - `td_power_policy_default` (dim 300s, blank 600s, no lock/suspend),
    `td_power_policy_from_config` (reads `idle-dim`/`idle-blank`/`idle-lock`/
    `idle-suspend`/`idle-lock-on-blank`; a negative stored value falls back to
    the default), `td_power_at` (the most advanced stage reached at a given idle
    time) and `td_power_action_name`.
- `libtd-config/tests/test-power.c` (new): defaults, the full idle timeline,
  lock-on-blank, disabled stages (0), names, and from-config (empty/override/
  negative/NULL).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 4 PASS each time.
- `make verify` exit 0: 18 modules, **93 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **93/93 tests PASS**, no leaks.

Caveat: no real idle-counting daemon and no logind dim/blank/lock/suspend
dispatch yet, and no en/th keyboard-layout switch yet.

## TD Desktop phase M5 (Config/Settings) — third slice (schema version + migration) — 2026-12-11

Added schema versioning and value migration to `libtd-config` (plan 4.6.6:
"migration of the old values").

- `libtd-config/src/td-migrate.c` (new) + API in `td-config.h`:
  - the version lives in the reserved key `config-version`
    (`TD_CONFIG_KEY_VERSION`, `TD_CONFIG_VERSION_CURRENT=1`);
    `td_config_get_version` (unset/unparsable -> 0) and
    `td_config_set_version`.
  - `td_config_migration` (`from_version`, `apply`, `user`) and
    `td_config_migrate(cfg, target, migs, n)`: walks v->v+1 one step at a time,
    requiring a step for every interval (else `TD_ERR_NOTFOUND`); the version is
    bumped only after a step succeeds (atomic — a failed step leaves the store at
    its previous version); a downgrade is `TD_ERR_INVALID`.
  - `td_config_apply_renames`, a reusable migration body that renames keys via
    `td_config_rename`/`td_config_rename_set` (copies the value before `set` to
    avoid invalidation; a missing source key is skipped).
- `libtd-config/tests/test-config-migrate.c` (new): version default/parse/
  set/reject, a two-step migration (0->1->2) with renames, no-op at target,
  downgrade, no-path (`NOTFOUND`), a failing step (atomicity), the rename helper,
  and validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **92 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **92/92 tests PASS**, no leaks.

Caveat: no real migration of legacy on-disk values (e.g. dconf) yet, it is not
auto-run on load yet, and the schemas are not yet declared by the modules.

## TD Desktop phase M5 (Config/Settings) — second slice (typed values + schema) — 2026-12-11

Added typed config values and a per-module schema to `libtd-config` (plan 4.6.6:
"define per-module schema").

- `libtd-config/src/td-schema.c` (new) + API in `td-config.h`:
  - `td_config_parse_int` (base 10, optional sign, surrounding blanks ignored,
    overflow/junk rejected) and `td_config_parse_bool` (true/false, yes/no,
    on/off, 1/0, case-insensitive).
  - `td_config_get_int`/`get_bool` (unset or unparsable -> fallback) and
    `td_config_set_int`/`set_bool` (canonical: base-10 int, "true"/"false").
  - `td_config_field` (`key`/`type`/`def`) + `td_config_schema`,
    `td_config_schema_defaults` (fills only unset keys, reports the count) and
    `td_config_schema_validate` (checks the set values against their type, and
    reports the first offending key).
- `libtd-config/tests/test-config-schema.c` (new): int/bool parsing (valid,
  rejected, INT_MIN/INT_MAX), typed get/set round-trip, fallback (unset/junk),
  schema defaults (missing-only + idempotent), and validation (pass,
  wrong-type, empty schema, NULL key).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-config` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **91 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **91/91 tests PASS**, no leaks.

Caveat: no migration (rename/transform of old values) yet, no D-Bus
watch/notify yet, and the schemas are not yet declared by the individual modules.

## TD Desktop phase M5 (Config/Settings) — first slice (shortcut table + parsing) — 2026-12-11

Ported the full legacy shortcut set (plan §7 M5) as a pure model in
`libtd-widget`, with chord/action parsing from config-style text (no gettext, no
XKB).

- `libtd-widget/src/td-keymap.c` (extended from the M4 slice-6 keymap) + API in
  `td-widget.h`:
  - `td_keymap_default` now binds all six: `Super+A`->control-center,
    `Super+C`->launch-tmc, `Super+L`->lock, `Print`->screenshot,
    `Super+PgUp`->workspace-prev, `Super+PgDn`->workspace-next, plus the evdev
    codes `TD_KEY_C=46`, `TD_KEY_PGUP=104`, `TD_KEY_PGDN=109`.
  - New actions `TD_ACTION_LAUNCH_TMC`, `TD_ACTION_WORKSPACE_NEXT`,
    `TD_ACTION_WORKSPACE_PREV` with `td_action_name`/`td_action_parse`.
  - `td_key_parse` (key names a-z/0-9/print/pgup/pgdn/super/space/tab/enter/esc,
    case-insensitive), `td_chord_parse` ("super+a", "ctrl+space",
    "super+shift+s", "print"; rejects "+a"/"a+"/"a++b"/"a+b"/bare modifiers) and
    `td_keymap_parse` (a `chord = action` table with `#` comments and atomic
    replace).
- `libtd-widget/tests/test-keymap.c` (extended): the six default bindings,
  exact-chord matching, add/replace, action round-trip, key/chord parsing plus
  rejections, and keymap_parse (valid / replace / malformed-atomic / clear).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 28 PASS each time.
- `make verify` exit 0: 18 modules, **90 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **90/90 tests PASS**, no leaks.

Caveat: not yet wired to the `libtd-config` store, and actions are not dispatched
to the compositor (still a pure model).

## TD Desktop phase M4 (Shell UI) — sixteenth slice (app registry + launch) — 2026-12-11

Added the app registry, the filtered view, and the launch command (plan 4.6:
open TM* apps from the app grid) as pure state — wired to the allowlist (slice 3)
and the search helper (slice 12).

- `libtd-widget/src/td-apps.c` (new) + API in `td-widget.h`: `td_apps` +
  `create/destroy/clear`, `td_apps_add` (id required; name/exec may be NULL; a
  duplicate id replaces), `count`, `id_at`/`name_at`/`exec_at`, `find` (index or
  -1), `name` (the label, or the id when the label is empty), `td_apps_filter`
  (allowlist + query filtering, writing indices + total count), `td_apps_launch`
  (the exec, or NULL).
- `libtd-widget/tests/test-apps.c` (new): add/lookup/replace, name fallback,
  filter (all/query/allowlist/`max` smaller than the matches), launch + no-exec,
  clear, and full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 28 PASS each time.
- `make verify` exit 0: 18 modules, **90 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **90/90 tests PASS**, no leaks.

Caveat: no real `.desktop` loading, no process spawning (the compositor does
that), and no icon/name drawing yet.

## TD Desktop phase M4 (Shell UI) — fifteenth slice (en/th UI strings) — 2026-12-11

Added the two-language (English/Thai) string table (plan §5) — the TD UI ships
exactly these two languages, switched in Settings, default English, no gettext.

- `libtd-widget/src/td-i18n.c` (new) + API in `td-widget.h`:
  - `td_lang` (en/th), `td_lang_default` (= en), `td_lang_code` ("en"/"th"),
    `td_lang_parse` (accepts "en", "en_US", "en-US", "en.UTF-8", "th-TH", ...
    by primary subtag, case-insensitive).
  - `td_string` (17 keys: overview/control-center/apps/search/wifi/bluetooth/
    dark-mode/dnd/airplane/volume/brightness/power/log-out/restart/power-off/
    cancel/screenshot) and `td_tr(lang, id)` (English fallback; NULL for a bad
    language/id).
  - A `_Static_assert` checks the table covers every id.
- `libtd-widget/tests/test-i18n.c` (new): default/codes, parsing (valid +
  rejected), every id present + distinct in both languages, spot checks
  (Wi-Fi->ไวไฟ, Power Off->ปิดเครื่อง, Brightness->ความสว่าง) and validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 27 PASS each time.
- `make verify` exit 0: 18 modules, **89 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **89/89 tests PASS**, no leaks.

Caveat: no real Kanit text rendering yet, the language switch is not wired to
Settings (M5), and the table is still small and hard-coded.

## TD Desktop phase M4 (Shell UI) — fourteenth slice (overlay layout) — 2026-12-11

Added the placement model for the shell's floating surfaces — the Control Center
popup, the OSD, and the power modal (plan 4.6.2 / 4.6.3) — as pure geometry,
reusing `td_popup_rect`.

- `libtd-widget/src/td-layout.c` (new) + API in `td-widget.h`:
  - `td_layout_top_right` (Control Center: under the panel, `margin` from the
    top/right edge; clamped so it never leaves the screen).
  - `td_layout_bottom_center` (OSD: bottom-centre + margin).
  - `td_layout_power_modal` (380px wide [`TD_CC_POWER_MODAL_W`], height =
    rows*`TD_CC_POWER_ROW_H` + 2*`TD_CC_POWER_PAD`, centred), plus the constants
    `TD_CC_POWER_ROW_H=56` and `TD_CC_POWER_PAD=12`.
- Verified: top-right (panel 32 / 0, clamping when too wide), bottom-centre
  (clamping), power modal with 3 rows (380x192, centred) and 0 rows (height 24).
- `libtd-widget/tests/test-layout.c` (new): every helper plus clamping and full
  validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 26 PASS each time.
- `make verify` exit 0: 18 modules, **88 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **88/88 tests PASS**, no leaks.

Caveat: no real panel space reservation or drawing yet, no multi-monitor offset,
and no RTL.

## TD Desktop phase M4 (Shell UI) — thirteenth slice (theme control colours) — 2026-12-11

Added a colour resolver that turns a (control, state) pair into the fill/border/
text colours from the "apps" theme, as a pure function so the drawing layer has a
single source (plan 4.6.1 / 4.6.3).

- `libtd-widget/src/td-theme.c` + API in `td-widget.h`:
  - `td_ui_state` (normal/hover/pressed/disabled/selected).
  - `td_control` (button/toggle/slider/list-row/cc-tile/cc-slider/power-row/
    panel).
  - `td_ui_colors` (fill/border/text, canonical 0xRRGGBBAA).
  - `td_theme_control(t, control, state, out)` -> TD_OK / TD_ERR_INVALID.
- Key mapping: button hover `#26262c`, pressed `#292929`, selected accent;
  toggle off elevated+muted / on accent+on-accent / pressed accent-active;
  slider pressed has an accent border, selected is the filled part (accent);
  list-row selected `#ff7900`; cc-tile/cc-slider use `#1a1a1e`; power-row orange
  `#ff8a1e` (hover `#ff9f3f`, active `#e26e00`); panel `#101010`.
- `libtd-widget/tests/test-theme.c`: added resolver checks across every control
  and the relevant states, plus validation (NULL / out-of-range).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 25 PASS each time.
- `make verify` exit 0: 18 modules, **87 tests** (assertions added, no new file),
  `check-deps: OK (21 artifacts, allow-ABI only)`.
- `make asan`: **87/87 tests PASS**, no leaks.

Caveat: no actual drawing yet, no gradients/animation (the spec forbids them), and
no light theme.

## TD Desktop phase M4 (Shell UI) — twelfth slice (app-grid layout + search) — 2026-12-11

Added the app-grid/dash layout model plus the search helper (plan 4.6: app grid +
dash; also reused by the Overview cards) as pure state — equal cells placed in a
rectangular area, centred on both axes, with hit-testing; the search is an ASCII
case-insensitive substring match.

- `libtd-widget/src/td-grid.c` (new) + API in `td-widget.h`:
  - `td_str_icontains` (ASCII case-insensitive; an empty needle matches all).
  - `td_grid` + `create/destroy`, `set_area` (x/y/w/h), `set_cell`
    (cell_w/cell_h/gap), `set_count`, `columns` (from area/cell/gap, >= 1 when
    valid), `rows` (ceil), `count`, `cell_rect` (centred; `TD_ERR_NOTFOUND` when
    i >= count), `hit` (index, or -1 outside / in a gap / a trailing empty cell).
- Behaviour: a cell wider than the area still yields one column; a hit in a gap,
  margin, or a trailing empty cell is -1.
- `libtd-widget/tests/test-grid.c` (new): search (case/substring/empty/NULL/
  near-miss), a 20-cell grid (columns=7, rows=3, centred cell rects with a 20px
  margin, hits in cells/gaps/edges/trailing-empty), a single-column case (cell
  wider than the area), the empty grid, and full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 25 PASS each time.
- `make verify` exit 0: 18 modules, **87 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **87/87 tests PASS**, no leaks.

Caveat: no grid-cell/icon/app-name drawing, no fuzzy/Unicode search, no real
`.desktop` loading, and no arrow-key cursor/selection yet.

## TD Desktop phase M4 (Shell UI) — eleventh slice (calendar month grid) — 2026-12-11

Added a month-grid model for the top-bar calendar popover (plan 4.6.2) as pure
state — a 6x7 grid whose cells hold the day-of-month (1..31) or 0 for padding,
using Hinnant's civil-day algorithm, with Bangkok's month from the clock model.

- `libtd-widget/src/td-calendar.c` (new) + API in `td-widget.h`: `td_calendar` +
  `create/destroy` (starts January 1970), `set_month` (month 1..12),
  `set_from_unix` (Bangkok month via `td_clock_date_bangkok`), `year`/`month`,
  `next_month`/`prev_month` (Dec<->Jan wrap), plus stateless helpers
  `td_calendar_days_in_month` (leap years), `td_calendar_first_weekday`
  (0=Sun..6=Sat), `td_calendar_cell` (1..31 or 0), `td_calendar_rows` (5 or 6).
- Verified: leap years (2024 / 2000 / 1900 / 2023); Jan 2022 starts Saturday = 6
  rows; Jan 2026 starts Thursday = 5 rows; Feb 2024 (leap) = 29 days; the
  Dec 2026 <-> Jan 2027 wrap.
- `libtd-widget/tests/test-calendar.c` (new): days-in-month/leap, first-weekday,
  the 6x7 grid + padding (Jan 2026/2022, Feb 2024), month navigation + wrap,
  set-from-unix (2026-12-11), and full validation.

Also fixed a bug that ASan caught in `td-entry.c` (slice 10): a buffer from
`realloc` is not zeroed, so the first `insert` copied an uninitialised NUL
terminator — now writes `e->text[0] = '\0'` before shifting the tail.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 24 PASS each time.
- `make verify` exit 0: 18 modules, **86 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **86/86 tests PASS**, no leaks.

Caveat: no calendar drawing/today highlight, no en/th locale, and no real events.

## TD Desktop phase M4 (Shell UI) — tenth slice (entry widget) — 2026-12-11

Added a single-line text-entry model for the shell's fields (search, login,
polkit): a byte buffer with a caret that moves by UTF-8 code point, so a
backspace never splits a multi-byte character, plus password masking.

- `libtd-widget/src/td-entry.c` (new) + API in `td-widget.h`: `td_entry` +
  `create/destroy`, `set_rect`/`rect`/`hit`, `set_focus`/`focused`, `insert`
  (UTF-8 at the caret; the caret advances), `backspace`/`delete` (whole code
  point), `move_caret` (by code point), `set_caret` (clamp + snap down to a
  boundary), `caret`, `text`, `length` (bytes), `codepoints`, `clear`,
  `set_password`/`is_password`, `display` (password = one `*` per code point).
- `libtd-widget/tests/test-entry.c` (new): ASCII editing (insert/backspace/
  delete/no-op/clamp), UTF-8 (ก is 3 bytes/1 code point, backspace removes the
  whole character, mixed "aกb", caret snapping), password masking + too-small
  buffer, and full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 23 PASS each time.
- `make verify` exit 0: 18 modules, **85 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **85/85 tests PASS**, no leaks.

Caveat: no entry/caret drawing yet, no keyboard/IME wiring, and no selection,
clipboard or wrapping (that comes with the shell/event loop).

## TD Desktop phase M4 (Shell UI) — ninth slice (widget set: list + popup) — 2026-12-11

Extended the widget models with a uniform-row list and popup/modal placement.

- list: `td_list` + `create/destroy`, `set_rect`/`rect`, `set_rows`
  (count + row_h), `rows`, `row_h`, `visible_rows` (floor), `row_rect` (clips the
  last partial row, `TD_ERR_NOTFOUND` past the end / scrolled out), `hit_row`
  (index or -1).
- popup/modal: `td_popup_rect` (centres in a parent area), and the constant
  `TD_CC_POWER_MODAL_W = 380` (the power modal width from plan 4.6.3).
- `libtd-widget/tests/test-widgets.c`: added `test_list` (visible/clip/hit/
  over-bounds + validation) and `test_popup` (odd-remainder centring, 380px,
  validation).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 22 PASS each time.
- `make verify` exit 0: 18 modules, **84 tests** (assertions added, no new file),
  `check-deps: OK (21 artifacts, allow-ABI only)`.
- `make asan`: **84/84 tests PASS**, no leaks.

Caveat: no entry widget yet, and no theme-driven list/popup drawing yet.

## TD Desktop phase M4 (Shell UI) — eighth slice (widget set) — 2026-12-11

Added the first widget models for the shell's controls, drawn from the "apps"
theme (square, no shadows) as pure geometry + interaction.  Hit-testing is
half-open (right/bottom exclusive), matching pointer coordinates.

- `libtd-widget/src/td-widgets.c` (new) + API in `td-widget.h`:
  - `td_rect_contains` (hit test).
  - button: `td_button` + `create/destroy`, `set_rect`/`rect`,
    `set_enabled`/`enabled`, `set_hover`, `state_of` (`td_button_state`
    NORMAL/HOVER/PRESSED/DISABLED), `press`, `release` (returns 1 when it
    activates: was PRESSED and released inside).
  - toggle: `td_toggle` + `create/destroy`, `set_rect`/`rect`, `set_on`/`on`,
    `hit`, `click` (flips when hit, returns the new state).
  - slider (0..100, square): `td_slider` + `create/destroy`, `set_rect`/`rect`,
    `set_value`/`value` (clamped), `value_at` (x->value, rounded), `set_from_x`,
    `thumb_rect` (travels within [x, x+w-thumb]), `hit`; `TD_SLIDER_THUMB_W=12`.
- Behaviour: hover does not cancel a press; press-inside/release-outside does not
  activate; a disabled button takes no press/hover; toggle/slider clamp; the
  thumb shrinks when the track is narrower than the thumb.
- `libtd-widget/tests/test-widgets.c` (new): rect contains (inclusive/exclusive
  edges, zero, NULL), button (hover/press/release/disabled/enable + validation),
  toggle (hit/click/outside/set_on), slider (mapping/border/clamp/thumb/narrow
  track/hit) plus full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 22 PASS each time.
- `make verify` exit 0: 18 modules, **84 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **84/84 tests PASS**, no leaks.

Caveat: no list/entry/popup/modal yet, no theme-driven drawing (geometry/state
only), no real pointer events wired, and no typography/labels yet.

## TD Desktop phase M4 (Shell UI) — seventh slice (screenshot UI state) — 2026-12-11

Added the screenshot-UI model (plan 4.6.6) as pure state — a whole-screen
capture or a user-dragged region, square with the orange accent.

- `libtd-widget/src/td-screenshot.c` (new) + API in `td-widget.h`: `td_shot_mode`
  (full/region), `td_screenshot` + `create/destroy`, `td_screenshot_begin`
  (w/h/mode), `td_screenshot_drag` (normalise + clamp), `td_screenshot_active`,
  `td_screenshot_mode`, `td_screenshot_rect`, `td_screenshot_confirm` (empty
  selection fails and stays active), `td_screenshot_cancel`,
  `td_screenshot_default_name` (Bangkok-time filename via the slice-4 clock).
- Region starts as the whole screen; a reversed drag normalises the same way; an
  out-of-bounds drag is clamped; a zero-area selection will not confirm; full
  mode ignores drags.
- `libtd-widget/tests/test-screenshot.c` (new): full lifecycle, region
  drag/normalise/clamp, zero-area, confirm-after-fix, cancel, no-op drag while
  inactive, default filename (07:00:00 and 08:34:12 Bangkok), too-small buffer,
  and full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 21 PASS each time.
- `make verify` exit 0: 18 modules, **83 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **83/83 tests PASS**, no leaks.

Caveat: no regional-selection overlay/orange frame drawing yet, no real pixel
capture or PNG writing (needs the compositor + an encoder), and the Print key is
not wired yet.

## TD Desktop phase M4 (Shell UI) — sixth slice (keymap + Super-tap) — 2026-12-11

Added the shell key-binding model (plan 4.6.2/4.6.3): Super+A opens the Control
Center, Super+L locks, Print screenshots, and a "Super tap" (Super pressed and
released with nothing in between) toggles Overview.

- `libtd-widget/src/td-keymap.c` (new) + API in `td-widget.h`:
  - `td_mod` (SHIFT/CTRL/ALT/SUPER), evdev keycodes (`TD_KEY_*`), `td_action`
    (none/overview-toggle/control-center/lock/screenshot), `td_keymap` +
    `create`/`default`/`destroy`, `td_keymap_add` (bind/replace),
    `td_keymap_lookup` (exact mods+keycode), `td_keymap_count`, `td_action_name`.
  - `td_super_tap` + `create`/`destroy`, `press`, `other` (another key cancels
    the tap), `release` (1 = tap, 0 = not), `active`.
- Keycodes are evdev codes (matching `libtd-input`), not XKB keysyms.
- `libtd-widget/tests/test-keymap.c` (new): the three default bindings, exact
  lookups (wrong mods/keycode -> none), add/replace, empty map, action names,
  and the Super-tap machine (tap, repeat tap, chord, release without press,
  clean after cancel) plus full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 20 PASS each time.
- `make verify` exit 0: 18 modules, **82 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **82/82 tests PASS**, no leaks.

Caveat: the map is not yet connected to real libtd-input/seat events, no physical
keyboard is attached, and there is no key-repeat/global pressed-state model yet
(that comes with the event loop).

## TD Desktop phase M4 (Shell UI) — fifth slice (OSD state) — 2026-12-11

Added the OSD (on-screen display) model for volume/brightness changes (plan 4.6)
as pure state — shown briefly then auto-hidden after a delay, with a level per
kind.

- `libtd-widget/src/td-osd.c` (new) + API in `td-widget.h`: `td_osd_kind`
  (volume/brightness), `td_osd` + `create/destroy`, `td_osd_show`
  (kind/level/now), `td_osd_step` (adjust ±, clamp, return new level),
  `td_osd_hide`, `td_osd_visible`, `td_osd_kind_of`, `td_osd_level`,
  `td_osd_level_of`, `td_osd_set_delay`/`td_osd_delay`, `td_osd_tick`,
  `td_osd_kind_name`.
- Defaults: hidden, volume 50, brightness 70, 2 s delay; level clamped 0..100;
  show/step reset the timer; `tick` hides once the delay elapses (a
  non-advancing clock never hides).
- `libtd-widget/tests/test-osd.c` (new): defaults, show + clamping, per-kind
  levels, the timer (before/at delay, reset on re-show, non-advancing clock), a
  configured delay, step (clamping, per-kind), hide, names, and full validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 19 PASS each time.
- `make verify` exit 0: 18 modules, **81 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **81/81 tests PASS**, no leaks.

Caveat: no actual OSD drawing yet (state only), no real volume/brightness keys,
no screenshot UI (Print), and no real audio/backlight control (M7).

## TD Desktop phase M4 (Shell UI) — fourth slice (shell chrome state + clock) — 2026-12-11

Added the shell chrome model from spec 4.6.2 (top bar hidden normally, shown only
while Overview is open, no Activities button, blur 60, workspace thumbnails
hidden) plus the top-bar 12-hour Asia/Bangkok clock (UTC+7, no DST) as pure
models — no locale/strftime, so deterministic and testable without a display.

- `libtd-widget/src/td-shellstate.c` (new) + API in `td-widget.h`:
  - `td_shellstate` + `create/destroy`, `td_shellstate_toggle_overview` (Super),
    `set_overview`, `overview_open`, `topbar_visible`, `blur_radius` (60 when
    open, 0 when closed), `thumbnails_visible` (0 per spec).
  - clock: `td_clock_hm12` ("h:mm AM/PM"), `td_clock_bangkok_hm`,
    `td_clock_format_bangkok`, `td_clock_date_bangkok` (year/month/day +
    weekday 0=Sunday), `td_clock_month_name`.
- Date uses Hinnant's civil-from-days; verified across a year rollover and a
  leap day.
- `libtd-widget/tests/test-shellstate.c` (new): Overview/top-bar/blur/thumbnails,
  clock format (midnight/noon/PM, too-small buffer), Bangkok conversion +
  format, civil dates (epoch 1970-01-01 Thursday, 2026-12-11 Friday, 2027-01-01
  rollover, 2024-02-29 leap day), month names, and full validation.
- Bug found and fixed: my earlier slice-1..4 test `main`s returned 0
  unconditionally, so `g_failures` was swallowed (the harness only checks the
  exit code). Fixed to return 1 on failure (test-theme/test-cc/test-appgrid/
  test-shellstate) and re-ran to confirm they genuinely pass.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 18 PASS each time.
- `make verify` exit 0: 18 modules, **80 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **80/80 tests PASS**, no leaks.

Caveat: no actual top-bar/Overview/calendar widget drawing yet (state + formatter
only), no timezone database (Asia/Bangkok hardcoded +7h), and the Super/Super+A
keys are not bound yet.

## TD Desktop phase M4 (Shell UI) — third slice (app-grid allowlist model) — 2026-12-11

Added the app-grid filtering model for `/etc/tmos/app-grid.conf` (line-oriented
`key = value`) as a pure model — parse, query and filter without a display or a
real `/etc` file (the caller reads the file and hands in the text).

- `libtd-widget/src/td-appgrid.c` (new) + API in `td-widget.h`: `td_appgrid_mode`
  (`TD_APPGRID_MODE_ALL`/`ALLOWLIST`), `td_appgrid`,
  `td_appgrid_create/destroy`, `td_appgrid_parse`, `td_appgrid_mode_of`,
  `td_appgrid_allow_count/allow_at`, `td_appgrid_allows`.
- Handles `mode = allowlist|all`, `allow = <app-id>` (repeatable), blank lines,
  `#` comments (including indented), unknown keys ignored (forward-compatible),
  CRLF, a final line with no newline, and whitespace around key/value.
- Default (no config) is mode ALL (show everything); allowlist matching is
  case-sensitive.
- `parse` is atomic: malformed input (no `=`, unknown mode, empty `allow`)
  returns `TD_ERR_INVALID` and leaves the previous state untouched (it parses
  into a scratch grid and commits only on success) — the test caught the
  non-atomic behaviour first, which was then fixed.
- `libtd-widget/tests/test-appgrid.c` (new): defaults, mode all, allowlist parse
  + entries, comment/blank/unknown/whitespace, replace-on-reparse, CRLF, no
  trailing newline, empty text, three malformed cases + atomicity, and full
  argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 17 PASS each time.
- `make verify` exit 0: 18 modules, **79 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **79/79 tests PASS**, no leaks.

Caveat: no app-grid/dash/search UI yet, and it does not read the real
`/etc/tmos/app-grid.conf` or enumerate installed apps from `.desktop` files
(that comes when the shell is wired) — this model only answers "should this app
id be shown?".

## TD Desktop phase M4 (Shell UI) — second slice (Control Center state) — 2026-12-11

Added the Control Center state (Super+A) from spec 4.6.3 as a pure model —
open/close, a separate power-modal page, quick toggles and the volume/brightness
sliders.

- `libtd-widget/src/td-cc.c` (new) + API in `td-widget.h`: `td_cc_toggle`
  (wifi/bluetooth/dark-mode/do-not-disturb/airplane), `td_cc_slider`
  (volume/brightness), `td_cc_page` (main/power), `td_cc` and
  `td_cc_create/destroy`, `td_cc_toggle_open` (Super+A), `td_cc_open`/`close`,
  `td_cc_is_open`, `td_cc_page_of`, `td_cc_open_power`/`close_power`,
  `td_cc_set_toggle`/`toggle_state`, `td_cc_set_slider`/`slider_value`,
  `td_cc_toggle_name`/`slider_name`.
- Defaults: closed, main page, all toggles off, volume 50, brightness 70
  (temporary — M5 wires the config store).
- Toggles normalise to 0/1; sliders clamp to 0..100; `close` always leaves the
  power page; `open_power` opens the CC too if it was closed.
- `libtd-widget/tests/test-cc.c` (new): defaults, the Super+A toggle, idempotent
  open/close, the power-page lifecycle, toggles + independence, slider clamping,
  names, and full argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 16 PASS each time.
- `make verify` exit 0: 18 modules, **78 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **78/78 tests PASS**, no leaks.

Caveat: no UI/drawing or real key bindings yet, no WiFi/NetworkManager, and the
dark-mode toggle does not actually switch the theme yet (M5/M7).

## TD Desktop phase M4 (Shell UI) — first slice (theme tokens "apps") — 2026-12-11

Laid the theme foundation for the shell/UI from spec 4.6.1 as a pure model in
`libtd-widget` (testable without a display), so every widget draws from one
palette.

- `libtd-widget/src/td-theme.c` (new) + API in `td-widget.h`: `td_theme_color`
  (19 tokens), `td_theme`, `td_theme_default`, `td_theme_color_name`,
  `td_theme_color_valid`, `td_theme_is_flat`.
- Values match the spec: panel `#101010`, menu `#171717`, elevated/cc-surface
  `#1a1a1e`, hover `#26262c`/`#292929`, cc-bg `#0e0e11`, border
  `#2c2c32`/`#303030`, text `#f1f1f4`/`#eee`, muted `#9c9ca6`/`#aaa`, error
  `#ff8b72`, accent `#ff8a1e`, selection `#ff7900`, accent-hover `#ff9f3f`,
  accent-active `#e26e00`, on-accent `#000000`; `radius = 0`,
  `border_width = 1`, `shadows = 0`, `animations = 0`.
- Colours are canonical `0xRRGGBBAA` (matching `td_vkcomp_frame_pixel`, so they
  can be drawn directly).
- `libtd-widget/tests/test-theme.c` (new): the palette matches every token,
  every token is defined + opaque, token names, validation, and `is_flat`
  (radius/shadows/animations make it 0, NULL = 0).

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 15 PASS each time.
- `make verify` exit 0: 18 modules, **77 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **77/77 tests PASS**, no leaks.

Caveat: no widget or screen uses these tokens yet, and there are no font
(Kanit/JetBrains Mono) or spacing/typography tokens in this model yet (to be
added with the widgets).

## TD Desktop phase M3 (Scene graph & WM) — twenty-third slice (td-compositor render-demo) — 2026-12-11

Wired the widget render stack into `td-compositor` for real: a `--render-demo`
mode builds a sample desktop and composites it on the GPU with self-checked
pixels — proving the program (not just the test harness) drives the renderer end
to end.

- `td-compositor/src/main.c`: `render_demo()` creates a headless `td_vkcomp`, a
  scene with two textured + decorated windows, a `td_wm` (work area + gap 8 + top
  edge reserve 20 for the panel), a white cursor, a SOLID top panel and an
  alt-tab switcher, then calls `td_desktop_render_panels` + `td_switcher_render`.
- Self-check: a 320x200 frame, panel `0x1E1E28FF`, red content `0xFF0000FF`,
  blue content `0x0000FFFF`, cursor `0xFFFFFFFF`; the switcher panel is located
  via `td_switcher_panel_rect`; prints `render-demo: OK` (exit 0) or `FAIL`
  (exit 1). With no Vulkan ICD it prints `skipped` and exits 0.
- `td-compositor/tests/test-compositor-render-demo.c` (new): execs
  `td-compositor --render-demo` through a pipe, checks exit 0 and
  `render-demo: OK`, and treats `skipped` as a skip.
- `td-compositor/module.conf`: degrade-note updated (20 globals + render-demo).
- Ran `td-compositor` tests 3x: 3 PASS each time (serve 20 globals + demo).
- `make verify` exit 0: 18 modules, **76 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **76/76 tests PASS**, no leaks.

Caveat: the widget stack is not yet wired into `--serve`/the event loop or real
client surfaces (no display), and render-demo is one-shot with no frame pacing.

## TD Desktop phase M3 (Scene graph & WM) — twenty-second slice (panel/overlay compositing) — 2026-12-11

Let the desktop renderer composite layer-shell-style surfaces (panel/wallpaper/
overlay) around the windows in the same bands as the scene layers — closing the
"layer surfaces are not composited into the desktop" gap.

- `libtd-widget/src/td-desktop-render.c` + API in `td-widget-render.h`:
  `td_panel_band` (`BACKGROUND`/`BOTTOM`/`TOP`/`OVERLAY`), `td_widget_panel`
  (SHM texture or flat colour + rect + band) and
  `td_desktop_render_panels(scene, wm, st, colors, cursor, panels, count, vk,
  w, h, out)` — draws BACKGROUND/BOTTOM under the windows, the windows, then
  TOP/OVERLAY, with the cursor on top; textures are cropped, never scaled.
- Refactored to an internal `desktop_render_impl`; `td_desktop_render`/
  `_shifted` and `_panels` share it (the shift only moves the desktop, not the
  panels).
- `libtd-widget/tests/test-scene-render.c`: on the real GPU (RADV) — a green
  background under the windows (the window wins), a red top over the background,
  a blue overlay over a window's content, the cursor over the top panel, a
  magenta texture panel drawn, `panels = NULL` equivalent to a plain desktop, and
  argument validation (NULL with count > 0, a negative count).

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: `td_wl_layer_info` is not mapped to `td_widget_panel` automatically in
`td-compositor`, and there is no anchor-based scaling/cropping (the caller
computes the rect).

## TD Desktop phase M3 (Scene graph & WM) — twenty-first slice (reserved-edge work area) — 2026-12-11

Let the WM reserve screen edges (e.g. a top/bottom panel) so maximize, snap,
tile and the move/resize clamp keep windows clear of that space — closing the
"exclusive zone does not cut the work area" gap.

- `libtd-widget/src/td-wm.c` + API in `td-widget.h`: `td_wm_edge`
  (`TOP`/`BOTTOM`/`LEFT`/`RIGHT`/`COUNT`) and
  `td_wm_set_reserve(wm, edge, size)` / `td_wm_reserve(wm, edge)` — size >= 0,
  0 = nothing reserved.
- `wm_inner` insets by the gap on every side plus the reserve on the matching
  sides (left/top move the origin, right/bottom shrink the size); it always
  clamps to at least 1px when a reserve exceeds the screen.
- `libtd-widget/tests/test-wm.c`: top 40 + left 50 gives a maximize of
  (50,40,750,560), right snap is half the inner area (425,40,375,560), a manual
  move clamps inside the reserved area, zeroing the reserve restores the space,
  an oversized reserve never makes a degenerate box, plus argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: the caller must map a layer surface's exclusive zone to
`td_wm_set_reserve` itself (not automatic in `td-compositor`), and there is no
logic to return the space when a panel disappears.

## TD Desktop phase M3 (Scene graph & WM) — twentieth slice (transition-aware desktop slide) — 2026-12-11

Wired the workspace-switch animation into rendering: render the desktop with
every layer slid horizontally by an offset (the same values
`td_transition_slide_offsets` produces).

- `libtd-widget/src/td-desktop-render.c` + API in `td-widget-render.h`:
  `td_desktop_render_shifted(scene, wm, st, colors, cursor, shift_x, vk, w, h,
  out)` shifts every layer (decoration, content and cursor) on the x axis; parts
  slid off the output are clipped by vkcomp.  `td_desktop_render` just calls it
  with shift 0.
- `libtd-widget/tests/test-scene-render.c`: a +5 shift on the real GPU (RADV)
  moves a window's border from x=11 to x=16 (the old pixel becomes background,
  the new one is the border) and the cursor from x=5 to x=10, plus argument
  validation.

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: fade cannot be done on this texture/SOLID blit path (no per-layer alpha
outside SOLID), so only slide is supported, and it is not yet wired into
`td-compositor`.

## TD Desktop phase M3 (Scene graph & WM) — nineteenth slice (cursor auto-hide) — 2026-12-11

Added hide-on-typing: the cursor hides after a configurable period without
activity and reappears on the next activity.

- `libtd-widget/src/td-cursor.c` + API in `td-widget.h`:
  `td_cursor_set_hide_delay`/`td_cursor_hide_delay` (0 disables and clears any
  timeout hide), `td_cursor_activity(cursor, now_ns)` (shows and re-arms the
  deadline), `td_cursor_tick(cursor, now_ns)` (hides once the armed deadline has
  passed) and `td_cursor_is_hidden`.
- The caller-controlled `visible` flag and the `hidden_by_timeout` flag are kept
  separate; `td_cursor_is_visible`/`td_cursor_rect`/`td_cursor_to_layer` use the
  combined effective visibility (visible && !hidden_by_timeout).
- Uses an injected ns time base like `td-frame`/`td-transition`, so it is
  testable without a display.
- `libtd-widget/tests/test-cursor.c`: a tick with no activity since arming does
  not hide; activity arms the deadline; a tick before the deadline does not hide
  and one past it does (rect = `NOTFOUND`, visible = 0); fresh activity shows it
  again; disabling the delay clears a timeout hide; `set_visible(0)` still hides
  regardless; plus argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: not wired to real keys/pointer in `td-compositor` (the caller drives
`activity`/`tick`), and it is not a hardware cursor plane.

## TD Desktop phase M3 (Scene graph & WM) — eighteenth slice (cursor shapes + theme) — 2026-12-11

Added a logical cursor shape and a theme mapping each shape to a glyph (texture
+ hotspot), so the compositor can switch the drawn cursor by context.

- `libtd-widget/src/td-cursor.c`: a `shape` field plus `td_cursor_set_shape` /
  `td_cursor_shape_of` (validated by `td_cursor_shape_valid`).
- `libtd-widget/src/td-cursor-theme.c` (new) + API in `td-widget.h`:
  `td_cursor_shape` (13 values matching the wp_cursor_shape_v1 names: default/
  text/pointer/grab/grabbing/move/ew-resize/ns-resize/nwse-resize/nesw-resize/
  crosshair/wait/not-allowed), `td_cursor_shape_name`,
  `td_cursor_theme_create`/`_destroy`, `td_cursor_theme_set`/`_lookup`/`_count`,
  and `td_cursor_apply_theme`.
- The theme stores a glyph per shape (textures are not owned); `lookup` writes no
  field when there is no entry (`NOTFOUND`); `apply_theme` sets the texture +
  hotspot for the cursor's shape and returns `NOTFOUND` when that shape has no
  glyph.
- `libtd-widget/tests/test-cursor.c`: shape name/valid, set/get shape, theme
  set/lookup/count/clear, apply_theme (sets the texture + hotspot and the rect
  moves with the new hotspot), a shape with no glyph = `NOTFOUND` and the old
  texture is kept, plus full argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: no hide-on-typing, the cursor shape is not yet bound to real clients
(wl_pointer set_cursor / the cursor-shape manager), and there is no on-disk theme
loader.

## TD Desktop phase M3 (Scene graph & WM) — seventeenth slice (grid tiling) — 2026-12-11

Added basic tiling (in M3's scope): arrange all non-minimized managed windows
into a row-major grid of `columns` columns inside the work area.

- `libtd-widget/src/td-wm.c` + API in `td-widget.h`: `td_wm_tile(wm, columns,
  &placed)` — rows = ceil(n / columns), the last column/row absorb the rounding
  remainder, the gap is respected, windows are made visible, snap/maximize state
  is dropped, minimized windows are skipped, and the number placed is returned
  through `placed`.  Reuses `wm_inner`/`win_unsnap` so it stays consistent with
  move/resize/maximize.
- `libtd-widget/tests/test-wm.c`: two columns / three windows = a 2x2 grid (the
  last row fills the remainder), tiling drops maximize, one column = full-width
  rows, minimized windows are excluded and left untouched, gap 10 gives the inner
  (10,10,780,580) area, an empty WM places 0, and argument validation.

Evidence — fixture (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: a uniform grid (no master/stack layout), no automatic reflow when
windows open/close (the caller re-runs `td_wm_tile`), and minimized windows are
skipped.

## TD Desktop phase M3 (Scene graph & WM) — sixteenth slice (alt-tab switcher popup rendering) — 2026-12-11

Draws the alt-tab switcher popup for real: a centred panel, one thumbnail box
per window (the window texture cropped to the box, or a flat fill when it has
none) and a highlight frame around the selected item.

- `libtd-widget/src/td-switcher-render.c` (new) + API in `td-widget-render.h`:
  `td_switcher_style` with `td_switcher_default_style`/`td_switcher_style_valid`,
  `td_switcher_panel_rect` (the centred panel for `count` items),
  `td_switcher_build_layers` (panel + thumbnails + highlight) and
  `td_switcher_render`.
- Factored the shared payload emit into `td-render-internal.h`
  (`td_render_emit_payload`/`td_render_emit_solid`), now used by
  `td-scene-render.c`, `td-desktop-render.c` and `td-switcher-render.c`.
- The highlight is a four-sided frame around the selected item, drawn on top of
  its thumbnail; an inactive switcher draws nothing, so `td_switcher_render`
  returns `NOTFOUND`.
- `libtd-widget/tests/test-switcher-render.c` (new): pure — style validation, the
  panel rect (centring/size), the layer count (7 = panel + 2 items + 4 highlight
  strips), each layer kind (SHM/SOLID) and inactive = 0; real GPU (RADV) — panel
  pixel, the red thumbnail, the green fill for the texture-less item, the
  highlight frame on the selected item (and not the other), transparent outside
  the panel, argument validation, and cancel = `NOTFOUND`.

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **75 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **75/75 tests PASS**, no leaks.

Caveat: not wired into `td-compositor`/real keys yet, there is no window-title
text, and thumbnails are cropped (no scaling).

## TD Desktop phase M3 (Scene graph & WM) — fifteenth slice (window + desktop composition) — 2026-12-11

Merged the decoration with the client content into a real window, and composed a
whole desktop (decorated windows + cursor) into one frame.

- `libtd-widget/src/td-desktop-render.c` (new) + API in `td-widget-render.h`:
  - `td_window_build_layers` — one window = decoration layers (border/title/
    buttons) followed by the client content drawn inside the content rect
    (cropped to the texture, no scaling).  The node geometry is the outer frame.
  - `td_desktop_render` — walks the scene in render order, decorates every node
    the WM manages (the focused window uses the active title colour), draws the
    rest plainly, then puts the cursor on top, and composites onto one frame.
    `wm`/`st`/`colors` may be NULL to draw nodes plainly.
- Content may be a texture (SHM) or a flat colour (SOLID); a window with neither
  draws only its decoration.
- `libtd-widget/tests/test-scene-render.c`: added
  - pure: `td_window_build_layers` = decoration + content (9 layers for a colour
    payload), no payload = 8 (decoration only), the content rect matches
    `td_decor_content_rect`, and argument validation;
  - real GPU (RADV): a two-window desktop — border/content pixels (red/blue),
    active title (0x2D5A88) vs inactive (0x4A4A4A), the cursor on top, the
    background, no-cursor still draws, `wm=NULL` draws plainly (no border), and
    argument validation + an empty scene = `NOTFOUND`.

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 13 PASS each time.
- `make verify` exit 0: 18 modules, **74 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **74/74 tests PASS**, no leaks.

Caveat: not yet wired into `td-compositor` (the frame is still a host-side BGRA8
image with no scanout/real vblank), the buttons carry no text/icon, there are no
shadows, and layer surfaces are not merged into the desktop.

## TD Desktop phase M3 (Scene graph & WM) — fourteenth slice (window decoration rendering) — 2026-12-11

Starting from the slice-6 decoration geometry, this draws the decoration for
real: border edges, title bar (active/inactive colour) and the three buttons as
SOLID vkcomp layers, composited on the GPU.

- `libtd-widget/src/td-decor-render.c` (new) + API in `td-widget-render.h`:
  `td_decor_colors` with `td_decor_default_colors`/`td_decor_colors_valid`,
  `td_decor_build_layers` (four border strips + inset title bar + buttons, in
  paint order) and `td_decor_render` (composites just the decoration onto a new
  frame; the content area stays transparent).
- The rects do not overlap: a top strip between the corner posts, full-height
  left/right posts, a full-width bottom, and a title bar inset by `border`;
  buttons are drawn on top of the title.  Zero `border`/`title_height`/`button`
  are all handled (degenerate rects are skipped).
- `libtd-widget/tests/test-decor.c`: default colours + validation, the layer
  count (8), the top/title/button rects, active vs inactive colour, the `max`
  cap, an undecorated frame (0 layers), and argument validation.
- Extended `libtd-widget/tests/test-scene-render.c`: on the real GPU (RADV) the
  border/title (active and inactive)/button land on the expected pixels and the
  content rect stays transparent, plus argument validation.

Evidence — fixture + real GPU (repeatable), all PASS:

- Ran `libtd-widget` tests 5x: 13 PASS each time.
- `make verify` exit 0: 18 modules, **74 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan`: **74/74 tests PASS**, no leaks.

Caveat: the decoration is not yet merged with the client content into one window
scene in `td-compositor`, and the buttons carry no text/icon.

## TD Desktop phase M2 (Wayland server) — first slice (server core) — 2026-12-10

Started M2.  M1's software side is done; its only open items are hardware-only
(modeset/page-flip/60 Hz on a connected output, live seat arbitration), which
this runner cannot exercise (`/dev/dri/card1` has 0 connectors).

M2 goal is a Wayland compositor TMB/Chromium can open.  First slice builds the
server core and proves a real Wayland client talks to it.

- `libtd-wayland` (was an M0 stub) now wraps a bare libwayland-server:
  - `td_wl_server_create/destroy` — own a `wl_display`.
  - `td_wl_server_add_socket(name)` — create `$XDG_RUNTIME_DIR/<name>` + lock.
  - `td_wl_server_attach(srv, td_loop)` — bind libwayland's **own epoll fd**
    (`wl_event_loop_get_fd`) into the libtd-core epoll loop (nested epoll).  The
    loop callback runs `wl_event_loop_dispatch(loop, 0)` then
    `wl_display_flush_clients`, so one reactor drives both.
  - `td_wl_server_detach`, `td_wl_server_dispatch`, `td_wl_server_flush`,
    `td_wl_server_client_count`, `td_wl_server_display`.
- Build-system / contract extension: `module.conf` gained `pkgconfig`
  (module system libs) and `test-pkgconfig` (test-only), resolved with
  `pkg-config`.  `tools/module-build.sh`, `tools/module-test.sh`,
  `tools/asan-test.sh` honor them; `tools/validate-module-conf.sh` rejects an
  unresolvable pkg-config module.  `docs/contracts/module-conf.md` documents them.
- `libtd-wayland`: `pkgconfig = wayland-server`, `test-pkgconfig = wayland-client`.
- `tools/check-deps.sh`: `libwayland-client`/`libwayland-server` were already
  allow-listed (plan 4.3); added `libffi` because both Fedora libwayland
  libraries pull `libffi.so.8` into their closure (and nothing else).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-server` (new, real integration): a private `XDG_RUNTIME_DIR`
  temp dir is set; the server creates the display + socket; the test forks a
  **real `libwayland-client`** child that `wl_display_connect`s and does a
  registry `wl_display_roundtrip()`, while the parent pumps `td_loop_run_once()`
  to accept/serve it.  Asserts the child exits 0, the server saw >= 1 client,
  double-attach is `TD_ERR_BUSY`, bad args are `TD_ERR_INVALID`, detach is
  idempotent, and `destroy` unlinks the socket file.
- `make verify` exit 0: 18 modules, **40 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **40/40 tests PASS**.
- `make tool-test`: 8/8, now including "bad pkgconfig rejected".

Note: this is a build/fixture result (real client, same process tree), not a
connected-display run.

Still open for M2: `wl_compositor`/`wl_surface`/`wl_region`, `wl_shm`,
`linux-dmabuf`, `wl_seat` + input dispatch, `xdg-shell`, `presentation-time`,
`xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`, and the
Chromium `--ozone-platform=wayland` DoD.

## TD Desktop phase M2 (Wayland server) — second slice (core protocol: compositor/shm) — 2026-12-10

Added the minimal core protocol object set a shm client needs to present a
frame.  No protocol code generation was needed: libwayland-server already
exports `wl_compositor_interface`/`wl_surface_interface`/`wl_region_interface`/
`wl_shm_interface`/`wl_shm_pool_interface`/`wl_buffer_interface` and the
installed `<wayland-server-protocol.h>` provides the vtables.

- `libtd-wayland/src/td-wl-core.c` (new):
  - `wl_compositor` global (v4) -> `wl_surface` (destroy/attach/damage/frame/
    set_opaque_region/set_input_region/commit/set_buffer_transform/
    set_buffer_scale/damage_buffer) and `wl_region` (destroy/add/subtract).
  - `wl_shm` global (v1) -> `wl_shm_pool` (create_buffer/destroy/resize) ->
    `wl_buffer` (destroy).  On bind it advertises ARGB8888/XRGB8888 via
    `wl_shm.format`.  Pools are `mmap(PROT_READ)`; pool + buffer are refcounted
    so a buffer keeps its backing alive after the pool is destroyed.
    `create_buffer` validates geometry/format and posts `WL_SHM_ERROR_*`.
  - `wl_surface.commit` records the committed buffer's width/height/stride/
    format, sends `wl_buffer.release` (we hold no reference past commit) and
    fires a pending frame `wl_callback.done`.
  - `td_wl_server_install_core` installs both globals (rejects a second call
    with `TD_ERR_BUSY`).
- public API added to `td-wayland.h`: `td_wl_server_install_core`,
  `td_wl_server_commit_count`, `td_wl_server_buffer_count`,
  `td_wl_server_last_commit` (+ `td_wl_commit_info`).
- new private header `td-wl-internal.h` holds the shared server/object structs.
- `libtd-wayland` degrade-note updated (core-only; real app windows still cannot
  map without xdg-shell).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-shm` (new, real integration): a forked `libwayland-client`
  binds `wl_compositor` (v4) and `wl_shm` (v1), creates a surface and a region,
  builds a shm pool + buffer (64x64, ARGB8888, stride 256) from a temp file,
  `attach`+`damage`+`commit`s it, and receives `wl_buffer.release`.  The parent
  (server) asserts `commit_count >= 1`, `buffer_count >= 1`, and
  `last_commit == {64,64,256,ARGB8888}`.
- `make verify` exit 0: 18 modules, **41 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **41/41 tests PASS**, no
  leaks (the pool/buffer refcounts are exercised).

Still open for M2: `linux-dmabuf` import, `wl_seat` + input dispatch,
`xdg-shell` (toplevel/popup + positioner), `presentation-time` frame pacing,
`xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`, multi-window
display, and the Chromium `--ozone-platform=wayland` DoD.

## TD Desktop phase M2 (Wayland server) — third slice (input: wl_seat/wl_output) — 2026-12-10

Added the input globals so clients can obtain a keyboard/pointer and receive
device events.  Real device plumbing (libtd-input) lands in a later slice; this
slice provides the protocol surface plus a server-side injection API and proves
it with a real client.

- `libtd-wayland/src/td-wl-input.c` (new):
  - `wl_seat` global (v5): bind sends `wl_seat.capabilities`
    (keyboard|pointer) and, at v2+, `wl_seat.name`.  `get_keyboard` creates a
    keyboard and sends a real `wl_keyboard.keymap` in **XKB_V1** form (the
    keymap string is written once to a private `mkstemp`+`unlink` fd that is
    kept for the server's lifetime) plus `repeat_info` at v4+; `get_pointer`
    creates a pointer event sink (`set_cursor`/`release` handled); `get_touch`
    is rejected with `WL_SEAT_ERROR_MISSING_CAPABILITY` (touch is not
    advertised).
  - `wl_output` global (v4): bind sends `geometry`, one `mode`
    (1920x1080@60, CURRENT|PREFERRED), and at v2+ `scale`/`done`; at v4+ `name`.
  - Injection API for the compositor / libtd-input: `td_wl_server_seat_key`
    (broadcasts `wl_keyboard.key`) and `td_wl_server_seat_pointer_motion`
    (`wl_pointer.motion`, plus `frame` at v5+).  With no xdg-shell there is no
    focus routing yet, so events are broadcast to every device of the seat.
  - `td_wl_server_install_seat` / `td_wl_server_install_output` install the
    globals (a second call is `TD_ERR_BUSY`).
- public API added to `td-wayland.h`: `td_wl_server_install_seat`,
  `td_wl_server_install_output`, `td_wl_server_keyboard_count`,
  `td_wl_server_pointer_count`, `td_wl_server_seat_key`,
  `td_wl_server_seat_pointer_motion`, `td_wl_server_key_count`,
  `td_wl_server_pointer_event_count`, `td_wl_server_last_input`.
- `td-wl-internal.h` now defines `td_wl_seat`/`td_wl_keyboard`/`td_wl_pointer`
  and the per-server input counters; `td-wayland.c` initialises the seat lists
  and closes the keymap fd on destroy.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-input` (new, real integration): a forked `libwayland-client`
  binds `wl_seat` and `wl_output`, asserts capabilities include
  keyboard|pointer, receives a keymap (format `XKB_V1`, >0 bytes readable from
  the fd) and `repeat_info`, and reads the output mode (1920x1080, CURRENT).
  The parent injects a KEY_A press and pointer motion (10.5, 20.25) once the
  client's devices exist; the client receives both.  The parent then asserts the
  key/pointer counters, `last_input == {KEY_A, PRESSED, 10.5, 20.25}`, and that
  the client's keyboard/pointer objects are unlinked after it disconnects.
- `make verify` exit 0: 18 modules, **42 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **42/42 tests PASS**, no
  leaks (the seat/keyboard/pointer lists are freed).
- exports `libtd-wayland`: 24 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: `linux-dmabuf` import, `xdg-shell` (toplevel/popup +
positioner), `presentation-time` frame pacing,
`xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`, multi-window
display, and the Chromium `--ozone-platform=wayland` DoD.  Touch is not yet
advertised.

## TD Desktop phase M2 (Wayland server) — fourth slice (xdg-shell) — 2026-12-10

Added xdg-shell so clients can create real desktop surfaces.  xdg-shell is not
part of core Wayland, so this slice also added protocol code generation using
`wayland-scanner`.

- Build tooling: `protocols/*.xml` convention.  New shared helpers
  `td_gen_protocols` / `td_protocol_cfiles` in `tools/td-module.sh` run
  `wayland-scanner` to emit `*-server-protocol.h`, `*-client-protocol.h` and
  `*-protocol.c`; `tools/module-build.sh` compiles the generated private-code
  into the module, and `tools/module-test.sh` / `tools/asan-test.sh` generate
  the client header + private-code for fixtures.  No generated code is
  committed.
- `libtd-wayland/protocols/xdg-shell.xml` vendored from `wayland-protocols`
  (stable).
- `libtd-wayland/src/td-wl-xdg.c` (new): `xdg_wm_base` global (v6) ->
  `xdg_positioner`, `xdg_surface` -> `xdg_toplevel` / `xdg_popup`.
  - The initial `wl_surface.commit` of an `xdg_surface` (no buffer) sends the
    toplevel/popup `configure` followed by `xdg_surface.configure(serial)`.
    Enforces `XDG_SURFACE_ERROR_NOT_CONSTRUCTED` (no role) and
    `XDG_SURFACE_ERROR_UNCONFIGURED_BUFFER` (buffer before configure);
    `ack_configure` validates the serial
    (`XDG_SURFACE_ERROR_INVALID_SERIAL`).
  - `get_popup` requires a valid positioner
    (`XDG_WM_BASE_ERROR_INVALID_POSITIONER`); title/app_id/min-max size are
    stored; `td_wl_server_xdg_ping` sends `xdg_wm_base.ping`.
- Hooks in `td-wl-core.c`: `wl_surface.commit` calls
  `td_wl_xdg_on_commit`; `wl_surface` destroy calls `td_wl_xdg_strip_role`.
- public API added to `td-wayland.h`: `td_wl_server_install_xdg`,
  `td_wl_server_xdg_{configure,ack,toplevel,popup,pong}_count`,
  `td_wl_server_xdg_ping`.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-xdg` (new, real integration): a forked `libwayland-client`
  binds `xdg_wm_base`, creates an `xdg_toplevel` (title/app_id/min/max size),
  commits, receives the toplevel + surface configure, acks the serial, attaches
  a shm buffer and commits (gets `wl_buffer.release`), then creates an
  `xdg_positioner` (size/anchor/gravity) and `xdg_popup`, receives the popup +
  surface configure and acks.  The parent pings once the toplevel exists; the
  client answers with pong.  Parent asserts configure >= 2, ack >= 2,
  toplevel >= 1, popup >= 1, pong >= 1.
- `make verify` exit 0: 18 modules, **43 tests**, `check-deps: OK (21 artifacts,
  allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **43/43 tests PASS**, no
  leaks (the xdg role state is freed on surface/role destroy).
- exports `libtd-wayland`: 33 `td_*`, 0 non-td (the generated xdg interfaces are
  hidden); NEEDED unchanged.

Still open for M2: `linux-dmabuf` import, `presentation-time` frame pacing,
`xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`, multi-window
display, and the Chromium `--ozone-platform=wayland` DoD.  Touch is not yet
advertised, and surfaces are not yet placed/composited onto the output.

## TD Desktop phase M2 (Wayland server) — fifth slice (linux-dmabuf) — 2026-12-10

Added `zwp_linux_dmabuf_v1` so clients can hand us real dma-buf fds and get
`wl_buffer`s back.  This is protocol-level import + validation; GPU sampling
and compositing are still later work.

- `libtd-wayland/protocols/linux-dmabuf-v1.xml` vendored from
  `wayland-protocols` (stable); the existing `td_gen_protocols` tooling emits
  its server/client headers + private-code at build/test time.
- `libtd-wayland/src/td-wl-dmabuf.c` (new): `zwp_linux_dmabuf_v1` global
  (advertised at v3) -> `zwp_linux_buffer_params_v1`.
  - `add(fd, plane, offset, stride, modifier)` keeps the received fd
    (libwayland passes ownership to the handler) and rejects bad/duplicate
    plane indices.
  - `create` -> `created(wl_buffer)` (server-allocated id); `create_immed` ->
    wl_buffer at the client-supplied id.
  - Validation: ARGB8888/XRGB8888 only, one plane, `stride >= width*4`,
    `offset + stride*height <= size` (via `lseek`), and the fd is probed with
    `DMA_BUF_IOCTL_SYNC` to confirm it is a real dma-buf.  A non-dmabuf yields
    a non-fatal `failed` event.
  - Formats/modifiers (LINEAR=0) are advertised on bind: `modifier` at v3,
    `format` at v1/v2.
- `td-wl-core.c`: `td_wl_buffer` now tracks kind (SHM/DMABUF) and planes;
  `td_wl_buffer_unref` closes every plane fd; committed dmabufs are recorded
  with `td_wl_dmabuf_remember`.
- public API added to `td-wayland.h`: `td_wl_server_install_dmabuf`,
  `td_wl_server_dmabuf_{buffer,failed}_count`, `td_wl_server_last_dmabuf`
  (plus `td_wl_dmabuf_info` / `td_wl_dmabuf_plane`).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-dmabuf` (new, real integration): the forked `libwayland-client`
  builds genuine dma-bufs from memfds via `/dev/udmabuf` (`UDMABUF_CREATE`) and
  passes the fds over the Wayland socket (SCM_RIGHTS).  It binds
  `zwp_linux_dmabuf_v1` v3 (checking the ARGB8888 modifier is advertised),
  does `create` -> `created` -> attach + commit, then sends a plain memfd
  (not a dma-buf) and expects the non-fatal `failed` event, then uses
  `create_immed` -> attach + commit.  The parent asserts `dmabuf_buffers >= 2`,
  `dmabuf_failed >= 1`, and `last_dmabuf` = ARGB8888 64x64, 1 plane,
  stride 256, offset 0, modifier 0, `is_dma_buf == 1`.
- Ran the module tests 5x: 6 PASS each time, no skip (the real udmabuf path
  ran).
- `make verify` exit 0: 18 modules, **44 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **44/44 tests PASS**, no
  leaks (plane fds are closed and buffer/params state freed).
- exports `libtd-wayland`: 40 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: GPU/Vulkan sampling of dmabufs, `presentation-time` frame
pacing, `xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`,
multi-window display, and the Chromium `--ozone-platform=wayland` DoD.  Touch
is not yet advertised, and surfaces are not yet placed/composited onto the
output.

## TD Desktop phase M2 (Wayland server) — sixth slice (presentation-time) — 2026-12-10

Added `wp_presentation` so clients can request presentation feedback for a
frame.  Timestamps are synthetic software pacing for now (real vblank timing
needs the KMS/Vulkan path).

- `libtd-wayland/protocols/presentation-time.xml` vendored from
  `wayland-protocols` (stable); the shared codegen emits its headers +
  private-code at build/test time.
- `libtd-wayland/src/td-wl-presentation.c` (new): `wp_presentation` global
  (advertised at v1) -> `wp_presentation_feedback`.
  - `feedback(surface)` queues a feedback object on the surface.
  - The next `wl_surface.commit` with a buffer sends `presented` with
    `CLOCK_MONOTONIC` (`tv_sec_hi/lo`, `tv_nsec`), a 60 Hz refresh
    (16666667 ns), a monotonic sequence number, and `flags=VSYNC`; a commit
    without a buffer sends `discarded`.
  - Destroying the surface first sends `discarded` to any queued feedback.
- `td-wl-core.c`: initialises the per-surface feedback list, calls
  `td_wl_presentation_on_commit` after commit, and
  `td_wl_presentation_on_destroy` on surface destroy.
- public API added to `td-wayland.h`: `td_wl_server_install_presentation`,
  `td_wl_server_presentation_{feedback,presented,discarded}_count`,
  `td_wl_server_last_presentation` (plus `td_wl_presentation_info`).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-presentation` (new, real integration): the forked
  `libwayland-client` binds `wp_presentation`, requests feedback, attaches a
  shm buffer and commits -> receives `presented` (sec > 0, nsec < 1e9,
  refresh > 0, seq > 0, flags = VSYNC); a no-buffer commit -> `discarded`; a
  feedback requested then its surface destroyed -> `discarded`.  The parent
  asserts feedback >= 3, presented >= 1, discarded >= 2, and
  `last_presentation` = refresh 16666667 ns, seq >= 1, flags 1.
- Ran the module tests 5x: 7 PASS each time.
- `make verify` exit 0: 18 modules, **45 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **45/45 tests PASS**, no
  leaks (feedback objects are unlinked/freed on surface or resource destroy).
- exports `libtd-wayland`: 47 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: GPU/Vulkan sampling of dmabufs and real vblank timestamps,
`xdg-decoration`/`viewporter`/`fractional-scale`/`cursor-shape`, multi-window
display, and the Chromium `--ozone-platform=wayland` DoD.  Touch is not yet
advertised, and surfaces are not yet placed/composited onto the output.

## TD Desktop phase M2 (Wayland server) — seventh slice (xdg-decoration + viewporter) — 2026-12-10

Added `zxdg_decoration_manager_v1` (so clients can ask who draws window
decorations) and `wp_viewporter` (crop/scale).  No server-side decorations and
no actual scaling yet: this is protocol-level behaviour + state capture.

- `libtd-wayland/protocols/xdg-decoration-unstable-v1.xml` and
  `libtd-wayland/protocols/viewporter.xml` vendored from `wayland-protocols`;
  the shared codegen emits their headers + private-code at build/test time.
- `libtd-wayland/src/td-wl-decoration.c` (new):
  `zxdg_decoration_manager_v1` global (advertised at v1) ->
  `zxdg_toplevel_decoration_v1`.
  - `get_toplevel_decoration(xdg_toplevel)` binds to the surface's xdg role;
    a second one yields `already_constructed`.
  - `set_mode`/`unset_mode` always answer `configure(client_side)` (no
    server-side decorations); a bad mode yields `invalid_mode`, and a dead
    toplevel yields `orphaned`.
  - Destroying the `xdg_surface` orphans the decoration, which the client can
    still destroy.
- `libtd-wayland/src/td-wl-viewporter.c` (new): `wp_viewporter` global
  (advertised at v1) -> `wp_viewport`.
  - `get_viewport(wl_surface)` is one-per-surface; a second yields
    `viewport_exists`.
  - `set_source(x,y,w,h)` (wl_fixed): all -1.0 unsets, negative/zero yields
    `bad_value`; `set_destination(w,h)`: -1,-1 unsets, zero/negative yields
    `bad_value`.
  - The latest crop/scale state is recorded for the compositor/tests, and
    `td_wl_viewport_strip` detaches it when the surface dies.
- public API added to `td-wayland.h`: `td_wl_server_install_decoration`,
  `td_wl_server_decoration_{count,configure_count}`,
  `td_wl_server_last_decoration_mode`; `td_wl_server_install_viewporter`,
  `td_wl_server_viewport_count`, `td_wl_server_last_viewport` (plus
  `td_wl_viewport_info`).

Evidence — fixtures (repeatable), all PASS:

- `test-wayland-decoration` (new, real integration): the forked
  `libwayland-client` creates an `xdg_toplevel`, binds
  `zxdg_toplevel_decoration_v1`, then `set_mode(client_side)`,
  `set_mode(server_side)` (falls back), and `unset_mode`, each answering
  `configure(client_side)`.  The parent asserts decoration >= 1, configure
  >= 3, last mode = 1 (client_side).
- `test-wayland-viewporter` (new, real integration): the client gets a viewport
  for a surface, sets source (8,8,16,16) + destination (64,64), then unsets
  both.  The parent asserts viewport >= 1 and the last state is the unset one
  (source x/y/w/h = -256, dest = -1).
- Ran the module tests 5x: 9 PASS each time.
- `make verify` exit 0: 18 modules, **47 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **47/47 tests PASS**, no
  leaks (decoration/viewport state is unlinked/freed on resource or surface
  destroy).
- exports `libtd-wayland`: 55 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: `fractional-scale`/`cursor-shape`, GPU/Vulkan sampling of
dmabufs and real vblank timestamps, multi-window display/compositing, and the
Chromium `--ozone-platform=wayland` DoD.  Touch is not yet advertised, and
surfaces are not yet placed/composited onto the output.

## TD Desktop phase M2 (Wayland server) — eighth slice (fractional-scale + single-pixel-buffer) — 2026-12-10

Added `wp_fractional_scale_manager_v1` (HiDPI scale hints) and
`wp_single_pixel_buffer_manager_v1` (1x1 solid-colour buffers).  Protocol-level
behaviour + state capture only: no per-output scale and no compositing yet.

- `libtd-wayland/protocols/fractional-scale-v1.xml` and
  `libtd-wayland/protocols/single-pixel-buffer-v1.xml` vendored from
  `wayland-protocols` (staging); the shared codegen emits their headers +
  private-code at build/test time.
- `libtd-wayland/src/td-wl-fractional-scale.c` (new):
  `wp_fractional_scale_manager_v1` global (advertised at v1) ->
  `wp_fractional_scale_v1`.
  - `get_fractional_scale(wl_surface)` is one-per-surface; a second yields
    `fractional_scale_exists`.
  - Sends `preferred_scale(120)` (= 1.0x) when the object is created (no real
    per-output scale yet).
  - `td_wl_fractional_scale_strip` detaches it when the surface dies.
- `libtd-wayland/src/td-wl-single-pixel.c` (new):
  `wp_single_pixel_buffer_manager_v1` global (advertised at v1).
  - `create_u32_rgba_buffer(r,g,b,a)` -> a 1x1 `wl_buffer` of kind
    `TD_WL_BUFFER_SOLID` (pre-multiplied RGBA); on commit the colour is
    recorded via `td_wl_solid_remember`.
- `td-wl-core.c`: added `TD_WL_BUFFER_SOLID`; a committed solid buffer is
  recorded, and surface destroy strips the fractional-scale object.
- public API added to `td-wayland.h`: `td_wl_server_install_fractional_scale`,
  `td_wl_server_fractional_scale_count`, `td_wl_server_last_fractional_scale`;
  `td_wl_server_install_single_pixel_buffer`,
  `td_wl_server_single_pixel_buffer_count`,
  `td_wl_server_last_single_pixel_buffer` (plus `td_wl_solid_buffer_info`).

Evidence — fixtures (repeatable), all PASS:

- `test-wayland-fractional-scale` (new, real integration): the forked
  `libwayland-client` gets a fractional-scale object for a surface and
  receives `preferred_scale`.  The parent asserts count >= 1 and last scale
  = 120.
- `test-wayland-single-pixel` (new, real integration): the client creates an
  RGBA(0x11223344,0x55667788,0x99aabbcc,0xddeeff00) buffer, attaches and
  commits, and gets `wl_buffer.release`.  The parent asserts count >= 1 and
  last colour = those values, 1x1.
- Ran the module tests 5x: 11 PASS each time.
- `make verify` exit 0: 18 modules, **49 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **49/49 tests PASS**, no
  leaks (fractional-scale state is freed on resource/surface destroy).
- exports `libtd-wayland`: 63 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: `cursor-shape`, GPU/Vulkan sampling of dmabufs and real
vblank timestamps, multi-window display/compositing, and the Chromium
`--ozone-platform=wayland` DoD.  Touch is not yet advertised, and surfaces are
not yet placed/composited onto the output.

## TD Desktop phase M2 (Wayland server) — ninth slice (cursor-shape) — 2026-12-10

Added `wp_cursor_shape_manager_v1` so clients can request named cursor shapes
for a pointer.  Validate/record only: no rendered cursor and no pointer focus
routing yet.

- `libtd-wayland/protocols/cursor-shape-v1.xml` (staging) vendored from
  `wayland-protocols`, plus `protocols/tablet-unstable-v2.xml`
  (unstable): the generated cursor-shape code references
  `zwp_tablet_tool_v2_interface`, so the tablet protocol must be generated
  alongside it or the link fails.
- `libtd-wayland/src/td-wl-cursor-shape.c` (new):
  `wp_cursor_shape_manager_v1` global (advertised at v1) ->
  `wp_cursor_shape_device_v1`.
  - `get_pointer(wl_pointer)` verifies the object is a real `wl_pointer` and
    builds a shape device (counted); `get_tablet_tool_v2` is accepted but not
    advertised by the seat.
  - `set_shape(serial, shape)` validates the shape with
    `WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_ENUM_IS_VALID`; a bad value yields
    `invalid_shape`, a good one records the latest shape.
- public API added to `td-wayland.h`: `td_wl_server_install_cursor_shape`,
  `td_wl_server_cursor_shape_device_count`,
  `td_wl_server_cursor_shape_count`, `td_wl_server_last_cursor_shape`.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-cursor-shape` (new, real integration): the forked
  `libwayland-client` binds `wl_seat` -> `wl_pointer`, gets a cursor-shape
  device, sets a valid shape (TEXT = 9), then an invalid one (0) and expects
  the server's `invalid_shape` error to break the connection.  The parent
  asserts device >= 1, set >= 1, last shape = 9.
- Ran the module tests 5x: 12 PASS each time.
- `make verify` exit 0: 18 modules, **50 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **50/50 tests PASS**, no
  leaks (the shape device is freed on resource destroy).
- exports `libtd-wayland`: 67 `td_*`, 0 non-td (the tablet/cursor interfaces
  are hidden); NEEDED unchanged.

Still open for M2: pixel compositing onto the output, GPU/Vulkan sampling of
dmabufs and real vblank timestamps, and the Chromium `--ozone-platform=wayland`
DoD.  Touch is not yet advertised, and there is no popup placement or
subsurface handling yet.

## TD Desktop phase M2 (Wayland server) — tenth slice (multi-window scene + focus routing) — 2026-12-10

Combined the per-surface commit path with a small window scene so multiple
toplevels coexist and receive routed input.  This is scene state + routing
only: pixels are still not composited onto an output.

- `libtd-wayland/src/td-wl-window.c` (new): a committed `xdg_toplevel` becomes
  a window.
  - Cascade placement (32px step, wraps every 8), size from the last buffer,
    `app_id`/`title` copied from the xdg_toplevel.
  - Stacking bottom->top; a new commit raises the window.
  - Keyboard focus follows the top-most window; `td_wl_focus_window` sends
    `wl_keyboard.enter`/`leave` per client.
  - Pointer motion resolves the top-most window under the cursor
    (`td_wl_window_at_point`) and sends enter/leave/motion in window-local
    coordinates.
  - Pointer press raises + focuses that window (click-to-focus), then sends
    the button only to its client.
  - With no mapped windows the previous broadcast behaviour is kept, so the
    seat/output fixture is unaffected.
- public API added to `td-wayland.h`: `td_wl_server_window_count`,
  `td_wl_server_window_info`, `td_wl_server_window_at`,
  `td_wl_server_seat_pointer_button`, `td_wl_server_pointer_enter_count`,
  `td_wl_server_pointer_leave_count`, `td_wl_server_focus_change_count`.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-windows` (new, real integration): two forked
  `libwayland-client` children each map an xdg_toplevel + shm buffer and wait
  for a key.  The parent asserts: two 64x64 windows cascaded by 32px with the
  right app ids and the top one focused; `window_at` resolves the overlap to
  the top window and exclusive points to the right window; a key reaches only
  the focused client; motion produces 2 enters / 1 leave; clicking the lower
  window raises + focuses it (focus change = 3), changes `window_at`, and the
  next key reaches the newly focused client.
- Ran the module tests 5x: 13 PASS each time.
- `make verify` exit 0: 18 modules, **51 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **51/51 tests PASS**, no
  leaks.
- exports `libtd-wayland`: 79 `td_*`, 0 non-td; NEEDED unchanged.

Still open for M2: GPU/Vulkan sampling of dmabufs with real vblank timestamps,
pixel compositing onto the output, popup placement/subsurface handling, and
the Chromium `--ozone-platform=wayland` DoD.

## TD Desktop phase M2 (Wayland server) — eleventh slice (Vulkan transfer compositor) — 2026-12-10

Added the GPU pixel-compositing core in `libtd-render`, using Vulkan transfers
only (no shaders/pipelines/descriptors): client buffers are placed and stacked
on the GPU and read back as a real pixel image.  Not yet wired into
`libtd-wayland`.

- `libtd-render/src/td-vkcomp.h` + `td-vkcomp.c` (new): a transfer-only
  compositor over a dlopen'd ICD (libvulkan is never linked).
  - Layers: SHM uploaded through a host staging buffer
    (`vkCmdCopyBufferToImage`); DMABUF imported as a `VkImage` with
    `VK_EXT_external_memory_dma_buf` + `VK_EXT_image_drm_format_modifier`
    (LINEAR); SOLID a 1x1 cleared image.
  - Composition: clear a BGRA8 output image, `vkCmdBlitImage` each layer in
    bottom->top order, then `vkCmdCopyImageToBuffer` into a host-coherent
    buffer.
  - Output byte order is BGRA8 (the memory order of `wl_shm` ARGB8888 and DRM
    AR24); `td_vkcomp_frame_pixel()` returns canonical `0xRRGGBBAA`.
  - Public API: `td_vkcomp_create`/`destroy`/`device_name`/`is_software`,
    `td_vkcomp_render`, `td_vkcomp_frame_size`/`pixels`/`pixel`/`free`, and the
    pure `td_vkcomp_clip_rect`/`shm_vk_format`/`drm_vk_format`.
- `libtd-render/tests/test-vkcomp.c` (new): pure helper checks, then (with an
  ICD) a 64x64 composite of two `wl_shm` layers, a SOLID layer and a real
  `/dev/udmabuf` layer, asserting composed pixels and stacking order.

Root cause of the "composited output all zeros" symptom (found with stage
markers — `vkCmdFillBuffer` probes recorded around each command): the test's
`/dev/udmabuf` fixture used a 128-byte row stride, but RADV's LINEAR layout
requires a 256-byte pitch, so the imported dma-buf was half the size RADV
expected and the `vkCmdBlitImage` from it read out of bounds and aborted the
rest of the command buffer, dropping the readback copy.  Fixes:

- Fixture creates the udmabuf with a 256-byte stride (and size 256*32).
- The output image is created as BGRA8 to match the BGRA source images, so the
  blit is a raw same-format copy (was RGBA8, an incompatible blit format).
- `test-vkcomp` blue-only probe moved from (20,20) — covered by the dma-buf
  layer — to (20,10), a pixel not covered by the SOLID or dma-buf layers.
- `libtd-render/tests/aux/vk_mock2.c`: fixed the mock memory-properties struct
  field order to the real Vulkan layout (`types[]` before `memory_heap_count`,
  matching the corrected `td_vk_phys_memory`), which `test-vulkan` depends on.

Evidence — fixture (repeatable), all PASS:

- `test-vkcomp` runs on the real hardware device `AMD Radeon RX 6600 (RADV
  NAVI23)` (`software=0`, RADV, not lavapipe) and asserts red/blue/green/
  background/dma-buf pixels after a real udmabuf import.
- Ran the module tests 5x: 8 PASS each time.
- `make verify` exit 0: 18 modules, **52 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan` (AddressSanitizer, `detect_leaks=1`): **52/52 tests PASS**, no
  leaks.  Added `tools/lsan.supp` + wiring in `tools/asan-test.sh` to suppress
  a one-time, process-lifetime thread-local allocation made inside the dlopen'd
  Mesa ICD (via `__pthread_once`); it is driver-owned, not a libtd defect, and
  everything allocated by libtd-* is still leak-checked.
- exports `libtd-render`: 54 `td_*` (12 new `td_vkcomp_*`), 0 non-td.

Caveat: this proves the composited pixels on the GPU with a synthetic udmabuf,
not a real client dma-buf export, and uses no real display/vblank.  Next:
retain committed buffers in `libtd-wayland`, composite them via `td_vkcomp`,
and expose a composited-frame getter for the Chromium `--ozone-platform=wayland`
path.

## TD Desktop phase M2 (Wayland server) — twelfth slice (compositing the window scene) — 2026-12-10

Wired libtd-render's transfer-only Vulkan compositor (`td-vkcomp`) into
`libtd-wayland`, so the committed window scene is now composited into a real
pixel frame on the GPU (still headless: no display/scanout, no real vblank).

- `libtd-wayland/module.conf`: added `libtd-render` to `deps`, so the compositor
  links `libtd-render` (NEEDED now lists `libtd-render.so.1`).
- `libtd-wayland/src/td-wl-internal.h`:
  - `struct td_wl_window` gains a retained `struct td_wl_buffer *buffer`
    (the last committed buffer).
  - `struct td_wl_server` gains the lazily-created `td_vkcomp`, its readiness
    flags, the last `td_vkcomp_frame`, a composite counter and the
    `CLOCK_MONOTONIC` time of the last composite.
  - declared `td_wl_buffer_ref()`.
- `libtd-wayland/src/td-wl-core.c`: implemented `td_wl_buffer_ref()` (refcount
  increment) so a committed buffer can outlive the client's `wl_buffer.release`.
- `libtd-wayland/src/td-wl-window.c`: `td_wl_window_on_commit()` retains the
  committed buffer (dropping the previous one); `td_wl_window_on_surface_destroy()`
  drops it.  This keeps shm pools mapped and dma-buf fds open for the compositor.
- `libtd-wayland/src/td-wl-composite.c` (new): `td_wl_server_composite()` builds a
  layer per mapped window (bottom->top) — SHM from the pool mmap, DMABUF from the
  plane fd, SOLID from the single-pixel colour — and renders them with
  `td_vkcomp_render()`.  Public getters: `td_wl_server_composited_pixel()`
  (`0xRRGGBBAA`), `td_wl_server_composite_count()`,
  `td_wl_server_composite_time_ns()`, `td_wl_server_composite_device()`,
  `td_wl_server_composite_is_software()`.  Returns `TD_ERR_NOTFOUND` when no
  usable ICD/device exists.
- `libtd-wayland/src/td-wayland.c`: `td_wl_server_destroy()` frees the retained
  frame and destroys the `td_vkcomp`.
- `libtd-wayland/tests/test-wayland-composite.c` (new, real integration): two
  forked `libwayland-client` children map an xdg_toplevel with an shm buffer
  filled red and blue.  The parent composites the 128x128 scene and asserts:
  each window's exclusive region shows its colour, the overlap shows the top
  window, the background is black, a click on the lower window raises it
  (click-to-focus) and the overlap then shows the raised window.  Skips (exit 0)
  when no ICD is present.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-composite` runs on the real hardware device `AMD Radeon RX 6600
  (RADV NAVI23)` (`software=0`, RADV) and asserts the composed pixels above.
- Ran `libtd-wayland` tests 5x: 14 PASS each time.
- `make verify` exit 0: 18 modules, **53 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **53/53 tests PASS**, no leaks.
- exports `libtd-wayland`: 86 `td_*` (6 new `td_wl_server_composite*`), 0 non-td;
  NEEDED now includes `libtd-render.so.1`.

Caveat: the composite target is a host-side BGRA8 frame read back to memory, not
a scanout buffer; the clients export shm buffers (the sibling slice-11 test
covers a real udmabuf import), and there is no real display/vblank timestamp.

## TD Desktop phase M2 (Wayland server) — thirteenth slice (core wl_subcompositor / wl_subsurface) — 2026-12-10

Added the core `wl_subcompositor` / `wl_subsurface` protocol (Chromium's Wayland
backend creates a subsurface for its content/decoration split).  The slice
implements the protocol and records the placement state so the scene model can
expose it; child pixels are not yet composited into the parent.

- `libtd-wayland/src/td-wl-internal.h`:
  - `struct td_wl_surface` gains a `subsurface` role pointer and a
    `subsurfaces` child list.
  - new `struct td_wl_subsurface` (child, parent, x/y, sync, list links).
  - `struct td_wl_server` gains `subcompositor_global`,
    `subsurfaces_created`/`_positions`/`_places`/`_sync_sets` counters and the
    last placement fields.
  - declared `td_wl_subsurface_strip()`.
- `libtd-wayland/src/td-wl-subsurface.c` (new): implements the
  `wl_subcompositor` (`get_subsurface`) and `wl_subsurface`
  (`destroy`/`set_position`/`place_above`/`place_below`/`set_sync`/`set_desync`)
  implementation tables.  Validation: `bad_surface` for a surface that already
  has a role, `bad_parent` for self/descendant parents, `bad_surface` for an
  invalid restack sibling.  Public API: `td_wl_server_install_subcompositor()`,
  `td_wl_server_subsurface_count()`, `td_wl_server_subsurface_position_count()`,
  `td_wl_server_subsurface_place_count()`, `td_wl_server_last_subsurface()`,
  `td_wl_subsurface_strip()`.
- `libtd-wayland/src/td-wl-core.c`: `surface_resource_destroy()` calls
  `td_wl_subsurface_strip()`; the surface is initialised with an empty child
  list; `td_wl_server_install_core()` now also installs the subcompositor global
  (core protocol).
- `libtd-wayland/src/td-wayland.c`: initialises `srv->subsurfaces`.
- `libtd-wayland/src/td-wayland.h`: public subsurface API + `td_wl_subsurface_info`.
- `libtd-wayland/tests/test-wayland-subsurface.c` (new, real integration): a real
  `libwayland-client` child makes a surface a subsurface of another, sets its
  position (10,20), restacks it above the parent and toggles sync/desync; the
  parent asserts the counters, the recorded placement (x/y, sync=1 as the last
  call) and that the subsurface object disappears when the client disconnects.

Evidence — fixture (repeatable), all PASS:

- `test-wayland-subsurface` runs against a real libwayland client and asserts
  the placement state and clean teardown.
- Ran `libtd-wayland` tests 5x: 15 PASS each time.
- `make verify` exit 0: 18 modules, **54 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **54/54 tests PASS**, no leaks.
- exports `libtd-wayland`: 92 `td_*` (6 new `td_wl_*subsurface*`), 0 non-td.

Caveat: this records subsurface placement/z-order/sync but does not yet composite
child pixels into the parent (no sub-surface rendering path).

## TD Desktop phase M2 (Wayland server) — fourteenth slice (client dma-buf composited on the GPU) — 2026-12-10

Closed the last gap in the M2 DoD bullet "import dmabuf from a client without a
CPU copy": a real client's dma-buf now flows through the compositor and lands in
the composited pixels.  Slice 11 proved udmabuf -> `td_vkcomp` and slice 12
proved client-shm -> `td_vkcomp`, but not a genuine client dma-buf over the
Wayland socket -> GPU -> readback.

- `libtd-wayland/tests/test-wayland-composite-dmabuf.c` (new, real integration):
  one forked `libwayland-client` child binds `wl_compositor`,
  `zwp_linux_dmabuf_v1` and `xdg_wm_base`, maps an `xdg_toplevel`, and commits a
  buffer whose storage is a real dma-buf (a memfd exported through
  `/dev/udmabuf`, passed over the socket with `zwp_linux_dmabuf_v1`; 64x64
  ARGB8888, stride 256) filled with opaque green.  The parent composites the
  128x128 scene through `td_vkcomp` (which imports the client dma-buf as a
  `VkImage` via `VK_EXT_image_drm_format_modifier`, LINEAR) and asserts the
  imported colour appears in the frame (`(10,10)` and `(40,40)` green) with a
  black background (`(120,120)`); the buffer is destroyed only after the
  composite, and the child exits 0.  Skips cleanly when `/dev/udmabuf` is
  unavailable (exit 77) or no Vulkan ICD exists (exit 0).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-composite-dmabuf` runs on the real hardware device `AMD Radeon
  RX 6600 (RADV NAVI23)` (`software=0`, RADV) and asserts the pixels above.
- Ran `libtd-wayland` tests 5x: 16 PASS each time.
- `make verify` exit 0: 18 modules, **55 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **55/55 tests PASS**, no leaks.

Caveat: the dma-buf is produced by `/dev/udmabuf` (a CPU-visible memfd exported
as a genuine dma-buf), not a GPU client's native buffer (e.g. gbm/EGL); the
composited frame is still read back to host memory rather than scanned out, and
there is no real display/vblank.

## TD Desktop phase M3 (Scene graph & WM) — second slice (libtd-widget workspace model) — 2026-12-11

M3 continues inside `libtd-widget`: a workspace model on top of the scene graph.
A workspace set holds a fixed number of workspaces, each an ordered list of
scene nodes; exactly one is active and drives which nodes are visible.

- `libtd-widget/src/td-workspace.c` (new) + `td-widget.h`: `td_workspace_set_
  create`/`destroy` (1..64 workspaces), `td_workspace_count`,
  `td_workspace_active`, `td_workspace_switch`, `td_workspace_assign`,
  `td_workspace_unassign`, `td_workspace_of`, `td_workspace_node_count`.
- The active workspace shows its own nodes and hides the others; switching
  applies visibility through `td_scene_node_set_visible`, so only nodes that
  actually changed get damaged.  Switching to the already-active workspace is a
  no-op and marks nothing damaged.
- `assign` moves a node out of any workspace it was in first, so a node belongs
  to at most one workspace; the set does not own nodes, so callers `unassign`
  before removing a node from its scene.
- `libtd-widget/tests/test-workspace.c` (new): assignment and visibility per
  active workspace, damage on switch, the no-op re-switch, moving a node then
  hiding it, unassign, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-workspace` added; `test-scene` and `test-widget` still pass.
- Ran `libtd-widget` tests 5x: 3 PASS each time.
- `make verify` exit 0: 18 modules, **63 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **63/63 tests PASS**, no leaks.

Caveat: no switch transition/animation and no compositor/input wiring yet.

## TD Desktop phase M3 (Scene graph & WM) — first slice (libtd-widget scene graph + damage) — 2026-12-11

M3 begins: `libtd-widget` (until now a bare M0 stub) now owns the scene graph
the compositor will render — an ordered, layered node list plus damage tracking
so a frame only redraws what changed.  This slice is software-only; texture
upload/drawing, the WM policy (workspaces/snap/maximize), multi-monitor and
cursor rendering are still to come.

- `libtd-widget/src/td-scene.c` (new) + `td-widget.h`: `td_scene_create`/
  `destroy`, `td_scene_add`/`remove`, `td_scene_node_set_geometry`/`layer`/
  `visible`/`opaque`/`texture`, `td_scene_node_raise`/`lower`,
  `td_scene_node_get_info`, `td_scene_render_node` (index 0 = bottom-most) and
  `td_scene_node_at` (top-most visible node containing a point).
- Six render layers, painted BACKGROUND → BOTTOM → NORMAL → TOP → OVERLAY →
  LOCK.  Nodes are kept in render order, so layer changes and raise/lower
  reorder the array directly.
- Damage: every mutation marks the affected rectangle; `td_scene_take_damage`
  returns the bounding box of everything touched since the last take and clears
  it, and returns `TD_ERR_NOTFOUND` when nothing changed — the basis for
  "no needless redraw".  A geometry change damages the union of the old and new
  rects; `td_scene_invalidate_all` forces a full redraw.
- `libtd-widget/tests/test-scene.c` (new): render ordering across layers,
  raise/lower, layer moves, hit testing (top-most visible wins), node-state
  round-trip, damage bounding box incl. the geometry union, invalidate_all,
  the no-op redraw case, and argument validation.

Evidence — fixture (repeatable), all PASS:

- `test-scene` verifies ordering, hit testing and damage-box math; `test-widget`
  still passes.
- Ran `libtd-widget` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **62 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **62/62 tests PASS**, no leaks.

Caveat: software only — no texture upload, no drawing on `libtd-render`, no
vblank/frame pacing (needs a real display) and no compositor wiring yet.

## TD Desktop phase M2 (Wayland server) — twentieth slice (pointer-constraints + relative-pointer) — 2026-12-11

Added the two pointer extensions games, remote-desktop and Chromium use to take
over or track the cursor: pointer constraints (lock/confine) and the relative
pointer.  The behaviour is driven from the compositor's motion path, so it is
observable end to end.

- `libtd-wayland/protocols/pointer-constraints-unstable-v1.xml` and
  `protocols/relative-pointer-unstable-v1.xml`: vendored.
- `libtd-wayland/src/td-wl-pointer-constraints.c` (new):
  `zwp_pointer_constraints_v1` (`lock_pointer`/`confine_pointer`/`destroy`,
  validating the surface and posting `ALREADY_CONSTRAINED`), the
  `zwp_locked_pointer_v1`/`zwp_confined_pointer_v1` objects, and
  `zwp_relative_pointer_manager_v1` (`get_relative_pointer`, validating the
  pointer) with `zwp_relative_pointer_v1`.  Lock/confine take effect immediately
  (`locked`/`confined` on creation); `td_wl_pointer_constraints_strip` sends
  `unlocked`/`unconfined` if the wl_surface dies first.
- `libtd-wayland/src/td-wl-input.c`: the motion path now emits
  `relative_motion` on every motion (delta from the previous position, 64-bit
  time split hi/lo), suppresses `wl_pointer.motion` while a lock is active, and
  clamps the pointer to the entered surface while a confine is active.
- `libtd-wayland/src/td-wayland.{c,h}` + `td-wl-core.c`: list init, public API
  (`install_pointer_constraints`/`install_relative_pointer`, counts/event
  counters, `td_wl_server_last_relative_motion`) and the surface-destroy strip.
- `libtd-wayland/tests/test-wayland-pointer-constraints.c` (new, real
  integration, command/response handshake): baseline motion; lock -> `locked`
  received, motion suppressed while `relative_motion` still arrives with the
  exact 20/15 px delta; release -> motion resumes; confine -> an out-of-window
  motion is clamped to the 64x64 surface edge; clean teardown.
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: install/assert
  both globals (now **19 globals**).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-pointer-constraints` verifies lock suppression, relative
  deltas and confine clamping with a real client.
- Ran `libtd-wayland` tests 5x: 21 PASS each time.
- `make verify` exit 0: 18 modules, **61 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **61/61 tests PASS**, no leaks.

Caveat: the lock/confine region argument is not used for geometry (surfaces
have no stored region), so a lock applies to the whole seat and a confine clamps
to the surface rectangle; there is still no pointer warp and no real display.

## TD Desktop phase M2 (Wayland server) — nineteenth slice (xdg-activation-v1) — 2026-12-11

Added xdg-activation, the focus hand-off protocol Chromium (and toolkits that
launch helpers/portals) uses to lend user interaction to another surface.  The
data path is real: a token is issued and later validated once when a client
activates a target window.

- `libtd-wayland/protocols/xdg-activation-v1.xml`: vendored from
  `/usr/share/wayland-protocols/staging/xdg-activation/`.
- `libtd-wayland/src/td-wl-activation.c` (new): `xdg_activation_v1`
  (`get_activation_token`/`activate`/`destroy`) and
  `xdg_activation_token_v1` (`set_serial`/`set_app_id`/`set_surface`/`commit`/
  `destroy`).  `commit` issues a token (`td-act-N`) and sends `done(token)`;
  `activate` looks the token up, consumes it (single-use), and raises + focuses
  the target window through the same path click-to-focus uses.  Unknown or
  already-used tokens are ignored, as the protocol permits.
- `libtd-wayland/src/td-wl-internal.h`: `td_wl_activation_token`,
  `td_wl_issued_token`, `td_wl_activation` structs + server lists/counters.
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_activation`, `..._activation_token_count`,
  `..._activation_token_done_count`, `..._activation_request_count`,
  `td_wl_server_last_activation` + `td_wl_activation_info`).
- `libtd-wayland/tests/test-wayland-activation.c` (new, real integration): a
  real client maps two toplevels (the second starts on top + focused), requests
  an activation token for the first surface, and activates it; the parent
  asserts focus moved to the first window, the recorded
  token/app_id, that a repeated (single-use) token is ignored, and full teardown.
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: install/assert
  `xdg_activation_v1` (now **17 globals**).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-activation` exercises token issue + single-use activation and
  focus hand-off.
- Ran `libtd-wayland` tests 5x: 20 PASS each time.
- `make verify` exit 0: 18 modules, **60 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **60/60 tests PASS**, no leaks.

Caveat: activation requires a previously issued token (no external
portal-provided tokens), and it still cannot put pixels on a real display or
tie to a real vblank.

## TD Desktop phase M2 (Wayland server) — eighteenth slice (zwp_primary_selection_device_manager_v1) — 2026-12-11

Added primary selection (middle-click paste), the companion to the core
data-device clipboard.  It mirrors the selection path without any of the
drag-and-drop / action machinery primary selection lacks, and transfers data for
real: `offer.receive(mime, fd)` is forwarded as `source.send(mime, fd)` to the
source client, so the bytes travel through a pipe over the Wayland socket.

- `libtd-wayland/protocols/primary-selection-unstable-v1.xml`: vendored from
  `/usr/share/wayland-protocols/unstable/primary-selection/`.
- `libtd-wayland/src/td-wl-primary-selection.c` (new):
  `zwp_primary_selection_device_manager_v1` (`create_source`/`get_device`/
  `destroy`), `zwp_primary_selection_source_v1` (`offer`/`destroy`),
  `zwp_primary_selection_device_v1` (`set_selection` broadcasts offer + mime +
  `selection` to every other device, `destroy`),
  `zwp_primary_selection_offer_v1` (`receive` forwards to `source.send` and
  closes the server's fd, `destroy`).
- `libtd-wayland/src/td-wl-internal.h`: `td_wl_primary_{source,offer,device}`
  structs + server lists/counters/`primary_source`/`have_primary_selection`.
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_primary_selection`, `..._primary_{source,device,offer}
  _count`, `..._primary_receive_count`, `..._primary_set_selection_count`,
  `td_wl_server_primary_selection` reusing `td_wl_selection_info`).
- `libtd-wayland/tests/test-wayland-primary-selection.c` (new, real integration):
  a real client offers two mime types and sets the selection through one device;
  a second device gets the offer + both mime types + selection, calls `receive`,
  and reads back the payload the forwarded `send` delivered; the parent asserts
  live counts, the recorded selection, and full teardown on disconnect.
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: install/assert
  `zwp_primary_selection_device_manager_v1` (now **16 globals**).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-primary-selection` transfers the payload over the Wayland socket
  and verifies clean teardown.
- Ran `libtd-wayland` tests 5x: 19 PASS each time.
- `make verify` exit 0: 18 modules, **59 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **59/59 tests PASS**, no leaks.

Caveat: only the selection path is implemented (no drag-and-drop, which primary
selection does not define); it still does not render a cursor or scan out.

## TD Desktop phase M2 (Wayland server) — seventeenth slice (xdg-output / zxdg_output_manager_v1) — 2026-12-11

Added xdg-output, which Chromium's Wayland backend uses to enumerate displays and
learn each output's logical geometry/identity (things `wl_output` alone cannot
express once scale/transform matter).  There is one virtual output, so every
`zxdg_output_v1` reports the same fixed logical position, size, name and
description.

- `libtd-wayland/protocols/xdg-output-unstable-v1.xml`: vendored from
  `/usr/share/wayland-protocols/unstable/xdg-output/`; server/client headers and
  private code are generated at build time.
- `libtd-wayland/src/td-wl-xdg-output.c` (new): `zxdg_output_manager_v1`
  (`destroy`/`get_xdg_output` with a `wl_output` interface check) and
  `zxdg_output_v1` (`destroy`).  On creation it sends `logical_position` (0,0),
  `logical_size` (1920x1080), `name` (`TD-1`) and `description`; it sends `done`
  only for version < 3 (deprecated in v3).
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_xdg_output`, server fields
  (global, list, counters, last info), and shared `TD_WL_OUTPUT_WIDTH/HEIGHT/
  NAME/DESCRIPTION` constants now also used by the `wl_output` global in
  `td-wl-input.c` so the two views cannot drift.
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_xdg_output`, `td_wl_server_xdg_output_count`,
  `td_wl_server_xdg_output_created_count`, `td_wl_server_last_xdg_output` +
  `td_wl_output_info`).
- `libtd-wayland/tests/test-wayland-xdg-output.c` (new, real integration): a real
  client binds `wl_output` + a v3 manager, checks logical 0,0/1920x1080,
  name `TD-1`, a non-empty description, and **no** `done`; a v2 manager gets
  `done`.  The parent asserts two live objects, the recorded last info, and full
  cleanup on disconnect.
- `td-compositor/src/main.c` + `tests/test-compositor-serve.c`: install/assert
  `zxdg_output_manager_v1` (now **15 globals**).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-xdg-output` drives a real client through both protocol versions.
- Ran `libtd-wayland` tests 5x: 18 PASS each time.
- `make verify` exit 0: 18 modules, **58 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **58/58 tests PASS**, no leaks.

Caveat: the output is still a single fixed virtual output; xdg-output reports
static geometry (no hotplug, no multi-output), and frames are neither composited
to a display nor tied to a real vblank.

## TD Desktop phase M2 (Wayland server) — sixteenth slice (td-compositor `--serve` hosts real clients) — 2026-12-11

Closed the M2 deliverable "td-compositor รับ client ได้จริง": the program itself,
not just the library harness, now runs as a Wayland compositor.  A new `--serve`
mode installs every supported global and accepts real clients until SIGINT/SIGTERM.

- `td-compositor/src/main.c`: `--serve [--socket NAME]` (default
  `$WAYLAND_DISPLAY`, else `wayland-td`).  `install_globals()` installs core
  (`wl_compositor`/`wl_shm`/`wl_subcompositor`), `wl_seat`, `wl_output`,
  `xdg_wm_base`, `zwp_linux_dmabuf_v1`, `wp_presentation`,
  `zxdg_decoration_manager_v1`, `wp_viewporter`,
  `wp_fractional_scale_manager_v1`, `wp_single_pixel_buffer_manager_v1`,
  `wp_cursor_shape_manager_v1`, `wl_data_device_manager`.  The loop runs on
  `td_loop_run_once`, SIGINT/SIGTERM trigger a clean shutdown, and client
  connect/disconnect transitions are logged.  The M1 bring-up probes remain the
  default mode.
- `td-compositor/tests/test-compositor-serve.c` (new, end-to-end): execs the
  built `build/td-compositor --serve` program in a private `XDG_RUNTIME_DIR`,
  waits for its socket, connects a real `libwayland-client`, round-trips the
  registry, asserts all 14 globals are present, binds `wl_compositor`/`wl_shm`
  and creates a surface/region, then sends SIGTERM and expects exit 0.
- `td-compositor/module.conf`: `test-pkgconfig = wayland-client` (fixture only).
- `tools/module-test.sh`, `tools/asan-test.sh`: export `TD_TEST_MODULE_DIR` so a
  fixture can exec its module's build artifact.

Evidence — fixture (repeatable), all PASS:

- `test-compositor-serve` launches the real program, drives a real client, and
  verifies 14 globals + clean SIGTERM shutdown.
- Ran `td-compositor` tests 5x: 2 PASS each time.
- `make verify` exit 0: 18 modules, **57 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **57/57 tests PASS**, no leaks.

Caveat: `--serve` accepts clients and speaks every protocol global, but there is
still no compositing/scanout to a display and no real vblank, so a client's
frames are not shown on screen.  weston clients are not installed and Chromium
end-to-end still needs a real display.

## TD Desktop phase M2 (Wayland server) — fifteenth slice (core wl_data_device_manager clipboard) — 2026-12-10

Added the clipboard/selection half of libwayland's core data-device protocol
(`wl_data_device_manager` v3) — a global Chromium's Wayland backend requires and
which needs no extra XML (it lives in the core protocol).  The data transfer path
is real: a destination's `wl_data_offer.receive(mime, fd)` is forwarded as
`wl_data_source.send(mime, fd)` to the source client, so the bytes travel through
a pipe over the Wayland socket (no server-side buffering).

- `libtd-wayland/src/td-wl-data-device.c` (new):
  - `wl_data_device_manager`: `create_data_source`, `get_data_device`, `release`.
  - `wl_data_source`: `offer`, `destroy`, `set_actions` (with
    `invalid_action_mask` validation).
  - `wl_data_device`: `set_selection` (broadcasts a new `wl_data_offer` +
    offered mime types + `selection` to every *other* device on the seat, with
    `used_source` validation), `start_drag` (recorded; no DnD session yet),
    `release`.
  - `wl_data_offer`: `accept`, `receive` (forwards to the source, closes its
    copy of the fd), `destroy`, `finish`, `set_actions`.
- `libtd-wayland/src/td-wl-internal.h`: `struct td_wl_data_source` /
  `td_wl_data_offer` / `td_wl_data_device` + server lists and counters
  (`data_sources`/`data_devices`/`data_offers`, `selection_source`,
  `data_*_created`, `data_set_selections`, `data_receives`, `have_selection`).
- `libtd-wayland/src/td-wayland.{c,h}`: list init + public API
  (`td_wl_server_install_data_device`, `td_wl_server_data_source_count`/
  `_device_count`/`_offer_count`, `td_wl_server_data_receive_count`,
  `td_wl_server_set_selection_count`, `td_wl_server_selection` /
  `td_wl_selection_info`).
- `libtd-wayland/tests/test-wayland-data-device.c` (new, real integration): a
  real `libwayland-client` child offers "text/plain"+"text/html" from a
  `wl_data_source` and sets it as the selection via one `wl_data_device`; a
  second data device of the same client receives `data_offer` + both mime types +
  `selection`, calls `receive("text/plain", fd)`, and reads the string the
  forwarded `wl_data_source.send` delivered.  The parent asserts the live
  source/device/offer counts, the recorded selection, and that every object is
  released when the client disconnects (no FD leak).

Evidence — fixture (repeatable), all PASS:

- `test-wayland-data-device` round-trips the clipboard string over the Wayland
  socket via a real libwayland client, then verifies clean teardown.
- Ran `libtd-wayland` tests 5x: 17 PASS each time.
- `make verify` exit 0: 18 modules, **56 tests**, `check-deps: OK (21
  artifacts, allow-ABI only)`.
- `make asan`: **56/56 tests PASS**, no leaks.

Caveat: only the selection path is exercised; drag-and-drop requests are
recorded but do not yet start a DnD session, and there is no primary-selection
(middle-click) manager yet.

## TMB redirect-loop help link — 2026-11-11

- Removed the Chromium `ERR_TOO_MANY_REDIRECTS` “Try deleting your cookies” suggestion and its `https://support.google.com/chrome?p=rl_error` destination from the TMB source, localized string table, and en-GB translation. The removal patch is idempotent and runs for both new checkouts and incremental TMB builds.
- Incremental TMB builds now also reapply the screen-capture patch; previously that patch was only applied by source finalization.
- Regression tests passed for the redirect-loop link removal, screen capture rejection, desktop handoff isolation, and mailto behavior (4/4). The rebuilt Chromium binary and packaged `tmb-bin` have the same SHA-256 (`014dcf1fca7d76c7ed5faf076e4ac356727ed02120f6e748cf5f49e91a5bab4a`); the TMB archive is `TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (235,680,223 bytes, 2026-11-11 19:58 +07). The string and redirect URL are absent from packaged locale resources and the target binary.
- Build log: `TMOS-data/log/scripts/build_tmb/20261111-195629-50349/output.log`; package log: `TMOS-data/log/TMA/pack/20261111-195843-50233/output.log`.
- A source scan still finds unrelated upstream Google links in other browser surfaces (for example extension store, accessibility, and Safe Browsing help resources). This change verifies the reported redirect-loop link specifically; it does not certify that every possible browser UI action to a Google service has been removed. Ordinary links in websites remain outside this browser-UI removal scope.

## Authorized release build — 2026-11-07

The user explicitly requested tests, a full image build and a project backup. This supersedes the earlier no-automatic-Chromium-build constraint for this release run only. Historical sections below describe earlier checks; the following are new actual build results.

- TMB rebuilt and packaged, including the reload/shortcut, YouTube adapter and scrollbar changes. TMF updated/packaged, including audio seek/duration/lifecycle, external file reveal and square audio icons.
- TMS Chromium shell now **compiled and linked successfully** against Chromium 155; packaged native bridge diagnostic passed (`TMS_GPU_BRIDGE=3 preview=2 overlay=2`). This is a real shell build, not a placeholder fixture or syntax-only check.
- The real build exposed a duplicate GN anchor, a private media dependency, and unsafe formatted/buffer operations. The setup now patches only the browser visibility list, depends on public `//media`, parses geometry with bounded decimal input and uses Chromium spans for IPC buffers. The managed-app singleton patch is retained in the staged sources.
- Actual shell build: `TMOS-data/log/TMOS/build/20261107-094017-107288/`; shell staging: `20261107-094210-107579/`; app packaging: `TMOS-data/log/TMS/pack/20261107-094211-107578/`.
- Final regressions: project 36 passed; TMF/TMS JavaScript 256 passed; installer tests passed. Native fixtures: thirteen earlier fixtures plus the new bounded title-parser fixture passed. The new PTY regression confirms a batch invocation with redirected streams does not wait for Enter, while interactive invocations retain the existing close prompt.
- **No AMD pixel/FPS, real UI preview/overlay, RTMP/A/V or hardware soak acceptance is claimed.** The runner still lacks `/dev/dri`; the original hardware acceptance work remains open.
- The new 1.0.0 image passed the complete standalone verifier (exit 0, `TMOS-data/log/TMOS/verify-usb/20261107-095031-139030/`) after correcting stale verifier accounting/unit expectations. See `docs/release-1.0.0-2026-11-07.md` for build history, checksum and backup layout. No installed application was replaced.

## Latest source delivery — privacy pause, native overlays and editor layering (2026-11-03)

- Removed the external CDP/PNG overlay browser, PNG HTTP route/pump and unused CPU compositor/frame-conversion helpers. Node now persists configuration only; enabled layers report `configured`, not fabricated frame readiness/FPS. FrameSink supplies pixels inside TMS, with a maximum of four overlays and shared 30/60 FPS for newly added layers too.
- Broker capture pauses without disconnecting when the bound session is locked/inactive/unknown. Every request is revalidated (no 100 ms active-state cache), and the session/process is checked again after DRM export. Frames exported during a lock transition are discarded and their FDs closed. The authenticated connection stays bound to the original session.
- Client distinguishes nonfatal pause from failure and rejects paused replies containing image data/FDs. Screen and Android media paths emit fresh opaque black GPU frames while paused. Android retains one latest decoded surface and uses an independent monotonic output/input-poll loop, so a quiet phone cannot prevent lock checks. Source decode/repeated-frame counters are separate from output FPS.
- Native preview is stacked below the HTML editor. A transparent, geometry-matched preview aperture exposes it while keeping the rest of the page opaque; clipped/hidden previews close the aperture. This is still a Views DMA-BUF surface, **not** the originally proposed raw MediaStream API. Actual stacking/transparency and hit-testing still require the rebuilt TMS shell and real GPU verification.
- Added a native 30/60 frame-clock fixture covering near-vblank work, skipping a long stall without catch-up bursts, and privacy/output wakeups with an open but silent input pipe. Preview clears old GPU resources on disconnect, rejects stale/future frames, and clears a stale surface after 250 ms when the UI timer runs. Privacy transitions reset a full preview lease queue and reconnect without normal backoff; import failures clear rather than retaining the last image. Real UI/compositor latency remains unmeasured.
- Overlay editor geometry no longer creates a canvas or applies image opacity to handles. Lazy module startup follows current capture state and cannot reopen a closing page. The unused browser-side CPU compositor was removed too. Pack/update fixture seeds obsolete CPU helper files and verifies removal from the updated bundle and archive.
- Compatibility markers: shell `TMS_GPU_BRIDGE=3 preview=2 overlay=2`; media `TMS_KMS_MEDIA_PROTOCOL=4 preview=2`; compositor ABI is 3. Broker RPM source release is 16. Old top-layer shells/media are rejected by pack/update guards. No installed broker or TMS app was changed.
- Latest completed verification: 143 JavaScript tests passed, zero failed/skipped; twelve native fixtures passed; native pack/update fixture passed with placeholder Chromium files; six TMA translation units passed syntax checking. Privacy fixture executes the real broker/client serve loop with mocked session/Polkit/DRM, including lock during export, zero-FD pause and pinned-session resume. GL fixture verifies black clear/export control flow, not hardware pixels.
- Evidence: `/tmp/tms-lock-overlay-js.log`, `/tmp/tms-lock-overlay-native.log`, `/tmp/tms-lock-overlay-package.log`, `/tmp/tms-lock-overlay-chromium-syntax.log`. Malicious paused-FD rejection/leak cleanup also passed the client fixture separately after the native batch.
- Remaining: real Chromium link/UI test; AMD XR30/DCC GPU import/copy and pixel correctness; actual lock/unlock and quiet-Android pacing/latency; overlay alpha/animation and editor interaction; FFmpeg VAAPI/RTMP/audio/60 FPS acceptance. Two synchronous session checks per active capture must be profiled on the host; do not assume the 60 FPS target is met. No full Chromium/image build or hardware capture was started.

## Offline hardware-test preparation (2026-11-03)

- Added exact monotonic nanosecond timestamps to native status JSONL, without changing existing status consumers or protocol guards.
- Added `App/TMS/scripts/summarize-media-status.mjs`: streaming counter-delta report, warm-up/measurement windows, separate composition/preview drops, and strict rejection of resets, missing timestamps and FPS changes. Paused/disconnected, incomplete or gapped recordings cannot pass. A telemetry pass explicitly keeps hardware acceptance unverified; repeated KMS samples are not evidence of new frames.
- Usage and recording limitations: `docs/tms-media-telemetry.md`. This prepares the remaining AMD checks; it does not replace numbered-frame, pixel, latency or A/V tests.
- Native media rebuilt successfully against the verified TMOS FFmpeg SDK into `/tmp/tms-kms-media-status-check`; no installed files changed. Full JavaScript regression: 149 passed, zero failed/skipped (including six new telemetry tests); evidence `/tmp/tms-status-js.log`. CLI help and C17 strict native compilation passed. The runner still has no `/dev/dri`, so no hardware result is claimed.

## Goal

Make TMS usable on AMD/Wayland with DRM/KMS as the only screen-capture path, TMOS-provided FFmpeg for media, GPU composition and in-app preview, Android and browser overlays, PipeWire audio, shared 30/60 FPS modes, and RTMP publishing. Completion requires real AMD hardware verification; passing fixtures or requesting 60 FPS is not sufficient.

Do not build Chromium or the full TMOS image automatically, and do not replace the installed TMS bundle as part of this work.

## Verified progress

- Chromium codec switches remain disabled for TMS in `App/TMB/scripts/setup_chromium.sh`: `media_use_ffmpeg = false`, `media_use_openh264 = false`, `proprietary_codecs = false`, and `use_vaapi = false`.
- TMS source uses the TMOS FFmpeg runtime and contains a native DRM/KMS media engine, an EGL/GLES compositor, a TMA DMA-BUF preview bridge, and a FrameSink capture/overlay bridge.
- The broker RPM was installed and restarted on the development machine during this work. User-provided host output confirms the broker listed active DP-1 and HDMI-A-1 displays and successfully captured HDMI-A-1 (`00000001000001da`) at 1920×1080/60 Hz. The sample contained one XR30 primary plane and one DMA-BUF FD.
- A temporary Vulkan probe on the host imported and bound the captured AMD DCC DMA-BUF on RADV. It used the driver's chosen layout; it does not prove that the explicit framebuffer layout, image conversion, or presentation is correct.
- `bash App/TMS/scripts/build-kms-media.sh /tmp/tms-kms-media-check` passed and linked against the verified TMOS FFmpeg SDK (n8.1.3, commit `1041abdc962f4cc4f394aa8de9dc5236c0c3b9e7`).
- Latest full TMS JavaScript regression suite (2026-11-03): 143 passed, 0 failed, 0 skipped (latest native-overlay source regression).
- Native fixtures passed: KMS client protocol, Polkit subject, FFmpeg DRM frame adapter, overlay DMA-BUF socket, and scrcpy protocol.
- Targeted preview, scrcpy, and FFmpeg-runtime tests passed.
- No Chromium build, full image build, disk write, or replacement of the installed TMS bundle was performed.

## Current blocker

The real KMS capture has an XR30 framebuffer with AMD DCC modifier `0200000018767b03`. EGL import on the host returned `EGL_BAD_MATCH`. A Vulkan GPU-blit path into an EGL-owned RGB texture is now implemented, but has not been verified with hardware pixels. In particular, the source modifier's required memory-plane count and explicit offsets/strides must agree with the broker metadata. The new code refuses guessed or incomplete layouts. Successful end-to-end composition and delivery to FFmpeg/TMS preview remain unproven.

The current execution runner has no `/dev/dri`; direct broker/GPU probes from it fail with permission errors. Hardware checks must be run in the active desktop session on the development machine. Do not report the full goal as complete until those checks pass.

## Changes and checks on 2026-11-02

- Added `App/TMS/src/media/kms-vulkan-copy.c` and `.h`. The copier selects the exact AMD DRM render node used by EGL, queries support for each format/modifier/layout, imports explicit DMA-BUF memory planes, and GPU-blits into an EGL-owned RGB texture. There is no CPU pixel mapping/readback or Portal fallback.
- Added foreign queue ownership barriers, prior-producer fence waits, and an exported Vulkan completion sync FD attached to the source/destination DMA-BUF reservation objects. GPU completion is awaited before GLES samples the texture or resources are released. Failure paths preserve caller-owned FDs and release imported resources.
- EGL import or RGB texture-binding failure now tries this GPU copy path. Re-importing the snapshot as a fresh EGLImage sibling makes the foreign write visible to GLES. Fixed binding the actual plane texture before drawing cached overlay textures.
- Compositor ABI was 2 in this earlier pass (now 3 for the zero-plane black-frame contract); the probe reports `vulkanCopies`. Media-engine build identity includes `gpu_abi`, and startup/update guards reject a stale media engine even if its FFmpeg identity matches.
- Added Vulkan compilation/linking to media/probe/library pack and update builds, Vulkan build packages to TMS, and `vulkan-loader` to installed-system package roots.
- Rebuilt the media engine, shared compositor and GPU probe with C17/`-Wall -Wextra -Werror`. TMOS FFmpeg SDK identity verification passed. Shell syntax checks passed for the changed scripts.
- New Vulkan fixture passed: explicit offsets/strides, missing auxiliary planes, incompatible objects/features, import FD ownership, foreign ownership barriers, GPU blit submission, completion fences and failure cleanup. These use mocked Vulkan/ioctl replies and do not verify rendered pixels.
- FFmpeg DRM frame-adapter fixture and targeted FFmpeg runtime/ABI regression tests passed.
- New native package fixture ran the real `pack.sh` and `update.sh` in a disposable tree with placeholder Chromium files. Native tools and archives were built, ABI markers and Vulkan linkage checked, and the placeholder Chromium executable was unchanged. No real app bundle or installed app was updated. Log: `/tmp/tms-native-package-fixture.log`.
- `--gpu-only` still refuses the runner because no AMD EGL render node is exposed. Address/undefined sanitizer execution was unavailable because the runner's ASan/UBSan runtime libraries are missing.

Next hardware command (temporary probe built from the current sources):

```bash
# Rebuild the probe from current sources using HANDOFF.md first.
# Discover a fresh display ID on the target host, then use --compose-once.
```

Success must report the exported output and `vulkanCopies` if the DCC path was used. An explicit layout mismatch is a real capability/metadata failure to investigate; do not bypass the check with an inferred layout. The command alone does not prove correct pixels or 60 FPS.

## Remaining work

### Non-hardware work completed in the latest pass (2026-11-02)

- [x] Screen and Android use one sanitized media environment and canonical per-user preview **and overlay** socket paths. Invalid/oversized runtime paths discard inherited socket overrides.
- [x] Concurrent capture starts keep only the newest request. Old publisher handles cannot restart preview over a newer session. Failed startup reports cannot be accepted as ready merely because earlier frames were captured. Direct FPS changes during native publishing are rejected.
- [x] Each composited output uses a fresh GPU texture allocation, so an exported frame is never overwritten while FFmpeg or preview retains it. A reusable pool is intentionally deferred until explicit release/lifetime is verified on hardware.
- [x] Preview IPC is extracted into `preview-frame-socket.c`: at most three outstanding frames, nonblocking send, bounded reconnect, matching ACKs, duplicate/unknown ACK protection, peer-UID validation, and disconnect cleanup. Slow preview does not block encoding.
- [x] Preview wire protocol 2 distinguishes buffer release from actual compositor presentation feedback. `previewFps` counts distinct successful presentation timestamps; returning a buffer no longer counts as displayed. Native feedback callbacks/ACK FDs are bounded while minimized.
- [x] Added the TMS-only `--version-tms-media` diagnostic (`TMS_GPU_BRIDGE=3 preview=2 overlay=2`) and preflight guards for pack/update/start. Stale shells are rejected before payload/archives are changed. Media identity is now `TMS_KMS_MEDIA_PROTOCOL=4 preview=2` with compositor ABI 3.
- [x] Native overlay crop affects both source pixels and destination geometry; negative original placement is accepted only when its cropped visible region is valid. Viewport changes update FrameSink resolution constraints. Bridge controls are limited to the baked-in TMS origin, including its port.
- [x] FFmpeg/Chromium validate DMA-BUF object size against offset/stride/dimensions and preserve the actual allocation size, including modifier padding.
- [x] Syntax-checked six current TMA translation units against the existing Chromium checkout, with the TMS bridge enabled. Ninja was used only to read compiler flags; no Chromium target was built. This proves compilation syntax/API compatibility, not linked/runtime behavior.
- [x] Latest native fixtures passed: KMS protocol, Polkit types, FFmpeg DRM adapter, overlay socket, preview socket, scrcpy protocol, Vulkan import/blit/fences, GPU output allocation lifetime (mocked GL), and overlay crop geometry.
- [x] Real native pack/update fixture passed with placeholder Chromium files in an isolated temporary tree, including rejection of a stale shell before source/archive mutation.
- [x] Vulkan mock fixture also passed AddressSanitizer/UndefinedBehaviorSanitizer using the existing Chromium Clang runtimes. LeakSanitizer was disabled; this does not prove GPU/driver resource lifetime.

Latest evidence logs:

```text
/tmp/tms-js-regression.log                 142 pass, 0 fail, 1 skip
/tmp/tms-native-regression.log             9 native fixtures passed
/tmp/tms-native-package-fixture.log        isolated pack/update passed
/tmp/tms-chromium-bridge-syntax.log         6 TMA source syntax checks passed
```

### Source/integration work still required before hardware acceptance

These are implementation gaps, **not** AMD/VAAPI tests already waiting to run:

- [x] Removed legacy CDP/PNG overlay transport and unused CPU helpers; native FrameSink integration still needs the real rebuilt shell test.
- [x] Implemented pinned-session pause/black/resume and quiet-Android independent pacing; broker/client and black-clear fixtures pass. Real hardware behavior and latency remain unverified.
- [x] Implemented a Views surface below HTML with a transparent aperture and editor-only overlay rectangles. Geometry and Chromium syntax checks pass; actual pixels, transparency and hit-testing still need the real shell. A raw MediaStream API remains unimplemented.
- [ ] Build/link the TMS Chromium shell with the bridge, then test the native UI/FrameSink integration. A syntax-only audit and placeholder package fixture are not a Chromium build or runtime test. Full Chromium build still requires the user's build step and was not started automatically.

### 1. Complete AMD KMS-to-GPU composition

- Verify the new Vulkan-to-EGL GPU path on the host's XR30/DCC capture buffer, including exact memory-plane layout and pixel correctness. Optimize texture/import allocation and reuse only after ownership and lifetime are proven. Keep full-resolution frames on the GPU.
- Handle DMA-BUF synchronization/ownership, fences, source-buffer lifetime, rotation, crop, alpha, cursor and direct-scanout cases. Return a clear capability error for unsupported formats/modifiers; never silently fall back to Portal/PipeWire video.
- Extend diagnostic tools and fixtures to report exact DRM format/modifier, Vulkan/EGL import support, copy result, output layout, and synchronization failures.
- On the development host, run the KMS GPU probe for the successful display ID and verify an actual composed frame is exported with correct pixels and timestamps.

### 2. Finish the native preview and browser-overlay path

- Rebuild/test the existing TMA FrameSink capture, DMA-BUF overlay bridge, and SharedImage preview bridge against the current Chromium checkout without enabling Chromium video codecs. A Chromium rebuild is required before claiming the bridge works, but must not be started automatically.
- Verify the replacement native FrameSink path after the legacy CDP/PNG and CPU composition paths were removed. Confirm overlay pixels are composed once and HTML contains editor controls only.
- Verify HTML/CSS/Canvas/WebGL overlay transparency, crop, opacity, placement, multiple layers, 30/60 pacing, frame leases, backpressure, and clean shutdown.
- Verify the preview receives the composed frame through TMA's GPU bridge and remains live when the browser UI is busy or obscured.

### 3. Verify Android, FFmpeg, audio and RTMP together

- Confirm scrcpy protocol/version handling and H.264 PTS into the TMOS FFmpeg VA-API decoder; confirm Android composition uses the same GPU compositor without JPEG/CPU full-frame conversion.
- Verify the TMOS FFmpeg binary, shared-library ABI, VA-API decoder/encoder, DMA-BUF import/export, H.264 encode, Matroska handoff, publisher `-c:v copy`, AAC, and RTMP timestamps on the target host.
- Verify PipeWire remains audio-only and existing DSP, limiter, A/V sync, reconnect and shutdown behavior remain correct.
- Verify the shared 1080p30/1080p60 mode, default 30 FPS, lock while streaming, requested versus measured FPS, dropped/repeated frames, and bounded queues.

### 4. Package and lifecycle verification

- Check build, pack, update, installer and image integration for broker RPM/policy, native media binary, protocol/ABI checks and the exact TMOS FFmpeg runtime. Check that the privileged broker is root-owned and its Polkit/session checks restrict capture correctly.
- Run pack/update in a disposable output/staging fixture; do not replace the installed TMS app. Check app close, UI crash, broker disconnect, session lock/unlock, display hotplug, and cleanup of sockets, DMA-BUF FDs, media engine and publisher.
- Confirm no runtime video capture path through ScreenCast portal or PipeWire remains, and no Chromium VA-API/H.264/FFmpeg codec flags are enabled for TMS.

### 5. Required real-hardware acceptance

- On AMD/Wayland with a ≥60 Hz display, verify numbered moving frames for screen, Android and overlay individually and together at 1080p60 for at least 2 minutes after warm-up: capture/encode/preview average ≥59 FPS and dropped frames ≤1%, with no repeated numbered frames passing as new frames.
- Verify preview P95 latency ≤150 ms; A/V sync error ≤80 ms after 10 minutes; run a 30-minute soak including direct scanout, window switching, lock/unlock, and two displays selected one at a time.
- Keep fixture, Chromium build and hardware results separate. A hardware result is still missing for GPU composition, Chromium preview/overlay, end-to-end 60 FPS, RTMP, A/V sync and soak testing.

## Commands already exercised

```bash
bash App/TMS/scripts/build-kms-media.sh /tmp/tms-kms-media-check
bash App/TMS/tests/kms/run-client-protocol-fixture.sh
bash App/TMS/tests/kms/run-privacy-pause-fixture.sh
bash App/TMS/tests/kms/run-polkit-subject-fixture.sh
bash App/TMS/tests/media/run-ffmpeg-drm-frame-fixture.sh
bash App/TMS/tests/media/run-overlay-frame-socket-fixture.sh
bash App/TMS/tests/media/run-scrcpy-protocol-fixture.sh
bash App/TMS/tests/media/run-kms-vulkan-copy-fixture.sh
bash App/TMS/tests/media/run-native-package-fixture.sh
bash App/TMS/tests/media/run-preview-frame-socket-fixture.sh
bash App/TMS/tests/media/run-frame-clock-fixture.sh
bash App/TMS/tests/media/run-preview-timing-fixture.sh
bash App/TMS/tests/media/run-gpu-output-lifetime-fixture.sh
bash App/TMS/tests/media/run-overlay-geometry-fixture.sh
node App/TMS/tests/media/check-chromium-bridge.cjs
find App/TMS/tests -type f -name '*.test.js' -print0 | xargs -0 node --test
```

Unix-socket fixtures need local socket permissions and passed outside the restricted sandbox. The latest full JavaScript run reported 143 passing tests and no skipped tests.

## Fedora 45 / Intel / Plymouth continuation (2026-11-08)

### Implemented in this continuation

- Version selection now acquires the shared image-build lock before resolving versions and uses a 30-second default timeout for upstream tag lookups. Every selected run has a unique manifest; a successful image writes its final dependency fingerprints and checksum into both the run manifest and the default successful manifest.
- Intel Mesa uses Gallium `iris,crocus` and Vulkan `intel,intel_hasvk`. The payload is staged at its real `/usr` root, DRI driver symlinks count as files, and the verifier checks both Intel Vulkan libraries and ICDs. No GLX library is enabled by this builder.
- TMS VA-API discovery now recognizes AMD and Intel PCI vendors, selects `radeonsi`, `iHD`, or legacy `i965` for the selected Intel IDs, and still requires an actual H.264 VA-API encode/decode probe. The FFmpeg stack manifest now has the vendor-neutral name `media-stack-versions.txt` throughout build, package, runtime guard, and app code.
- Firmware pruning now takes an explicit GPU policy. Live/initramfs retain both GPU families; installed AMD/Intel profiles keep the chosen `amdgpu` or `i915`/`xe` firmware, retain wired-network firmware, and preserve the shared `intel/` firmware directory instead of deleting it wholesale. A fixture covers AMD, Intel, both, Wi-Fi-on, and missing selected Intel firmware.
- The live installer Plymouth readiness service no longer sleeps for 15 seconds. It waits for the display readiness helper, sends one status update in the existing session, and does not hold installer startup. The installer shutdown/reboot path already draws a stationary logo and hides its caption/stage/haze.
- GCR, GCR3 and GNOME Keyring RPM release suffixes and verifier patterns are target-Fedora aware. Their current source/build logic still needs a Fedora 45 target-build integration and version audit before Fedora 45 can be declared supported.
- The source regression suite was updated to match current verifier totals and Intel staging rules.

### Verification completed

- `bash tests/test-prune-firmware.sh` passed.
- `node App/TMS/tests/stream/ffmpeg.test.js` passed (15 tests); `node App/TMS/tests/stream/ffmpeg-runtime.test.js` passed (8 tests).
- `node tests/test-mesa-scripts.cjs` passed (10 tests) outside the restricted sandbox because those fixtures spawn Bash subprocesses.
- Bash syntax checks passed for the changed build/installer scripts; `node --check` passed for both changed TMS modules.
- No RPM build, full image build, QEMU installation, or real Intel GPU test was run in this continuation.

Additional 2026-11-08 checks:

- A read-only host check confirmed `/dev/kvm` is available outside the restricted shell and QEMU advertises KVM acceleration. The build must not depend on Mock; target isolation will use Fedora DNF `--installroot` and a target userspace instead.
- Added Intel media RPM packaging and installer/image integration. A disposable fake-payload RPM build passed and verified `/usr/lib64/dri/iHD_drv_video.so`, `/usr/lib64/dri/i965_drv_video.so`, and GmmLib paths.
- Current source checks passed: 23 TMS FFmpeg/runtime tests, firmware-pruning fixture, and 11 build/installer script regression tests. Bash and Node syntax checks also passed.
- A real Intel media source build, full image build, visible QEMU installation, and KMS/Plymouth tests have not run yet.

Latest continuation notes:

- TMB's incognito download bubble no longer adds the shared-device visibility notice. The browser Downloads menu now targets `tmb://downloads/`; the patch is re-applied by setup, finalization, and incremental TMB build. The first Chromium compile caught an unused helper after hiding the notice; the source patch now removes that helper and the incremental rebuild is being retried.
- Regression test `node --test tests/test-tmb-downloads-patch.cjs` passes, including idempotent re-application. The TMB incremental Chromium build and package both completed successfully; the updated bundle is at `TMOS-data/work/apps/TMB/browser`.
- The Intel media build independently clones the exact GmmLib source tag from `https://github.com/intel/gmmlib.git`, verifies it against the selected run manifest, builds and stages GmmLib itself, then builds iHD against that staged SDK. GCC 16 required a narrow `-Wno-error=dangling-pointer` adjustment and a source-specific `-Wno-error=array-bounds` for its libstdc++ false positive in the upstream HEVC DDI. The HEVC file then compiled successfully. The next link exposed that GmmLib's generated `igdgmm.pc` used host `/usr/lib64`; the build now rewrites include/lib dirs relative to the staged prefix and passes the staged library dir to the media-driver linker.
- Added a cache gate so a completed Intel media payload is reused only when Fedora, libva, iHD/i965 tags and all three locked source commits match the manifest and required libraries are present.
- The next full retry compiled and linked iHD to 100%, then failed while rewriting the generated GmmLib `igdgmm.pc`. Replaced the shell in-place edit with a Node-based write-to-temp/rename so the staged metadata rewrite cannot be parsed as an attempt to execute the `.pc` file.
- Added an interactive upstream version choice for Fedora, Mesa, FFmpeg, libva, and GmmLib; GmmLib accepts `--gmmlib VERSION` and is checked against the currently verified libva pairing before build. The run manifest records its tag and commit. Fedora latest is checked against official Fedora release metadata; source releases use stable upstream tags only.
- The Intel VA stack now declares weighted, concise substeps for GmmLib, iHD, i965, and payload verification. CMake compilation uses the CLI's percentage parser; Ninja and Git phases use their matching progress parsers. The top-level stage is shortened to `Intel VA drivers`, and the overall plan uses the correct `/12` denominator.
- Added `tests/test-build-version-selection.cjs` for GmmLib manifest/pairing validation and short Intel progress labels. It and the TMB download patch regression both pass; Bash syntax checks pass. A new full image build has not yet been run with these changes.

### Remaining before the plan is complete

- Fedora 45 is **not yet a supported build target** on this Fedora 44 host. The pipeline still has host-ABI steps that refuse a mismatched target. The replacement design is a DNF `--installroot` Fedora userspace, with target build tools and libraries invoked inside that userspace; select target GNOME packages and isolate output/cache/RPM payloads by Fedora and dependency fingerprint before allowing Fedora 45 to pass preflight.
- Intel VA-API build/package wiring is now present: the selector pins media-driver/GmmLib to the official libva pairing, `build-intel-media-stack.sh` stages iHD+i965 and its manifest, `build-intel-media-rpm.sh` packages the drivers, and USB/installer/verifier paths include that RPM only for Intel installs. A disposable RPM fixture verifies the expected `/usr/lib64/dri` and GmmLib paths. The actual upstream source build and hardware decode/encode remain untested. The i965 repository is archived by Intel and will not receive maintenance or security fixes from Intel.
- Intel support remains incomplete in the installed app/runtime package set and native TMS compositor/preview path. The TMS JavaScript selection change is fixture-tested only; Intel hardware encode/decode and DRM/KMS surfaces still need runtime qualification on the N100 and HD Graphics 2500 systems.
- The installed-system Plymouth theme still uses Fedora's two-step firmware-background watermark; it does not yet switch to TMOS artwork on a KMS-ready event inside the existing session. The live installer has a display-ready status event, but this does not satisfy the installed-system handoff. Static shutdown behavior of the actual two-step target theme also needs a boot test.
- Reconcile the selected Fedora release with GNOME Keyring/GCR source versions, signing keys, package manifest, GNOME resource overlays and target kernel/initramfs; then run version-selector/retry/concurrency fixtures, full verifier, QEMU/KVM installs for Fedora 44/45 profiles, and image SHA-256. `/dev/kvm` is visible outside the sandbox, but not from the restricted shell.
- Real AMD, Intel N100, and i5-3470 tests are still separate acceptance items; QEMU cannot substitute for those GPU tests.

## Generic TMT window cleanup and source cleanup (2026-11-09)

### Implemented

- Closing a TMT window sends DELETE for that window's terminal session. If the request is lost, an SSE disconnect starts a 5-second reconnect grace; a reconnect cancels it, and expiry closes only that session.
- PTY helper protocol revision 2 adds a session shutdown frame. The helper is a Linux child subreaper, finds processes owned by the isolated shell session and its descendants, verifies `/proc` start times before signaling, then sends HUP, waits up to 2 seconds, sends TERM, waits up to 3 seconds, and KILLs only remaining owned processes. Parent death and stdin EOF use the same cleanup.
- Pipe sessions now start in their own session and retain process identities across cleanup stages so descendants that change process group/session are still signaled safely. Closing one session leaves other TMT windows and their sessions running.
- TMT server shutdown awaits cleanup. Helper protocol mismatches force a rebuild; TMT update and pack check and ship the current helper. Restarting a terminal awaits DELETE before creating the replacement session.
- Root discovery in TMA/TMB/TMG/TMF/TMT/TMSSH scripts now uses `config/release.conf` plus `build/tmos-cli.sh`. The ISO network-audit reference now points to USB, and the obsolete TMS local WebSocket audit row now describes its loopback HTTP API.

### Verification

- C helper strict syntax check (`-Wall -Wextra -Werror -fsyntax-only`) and Node/Bash syntax checks passed.
- `node --test --test-reporter=spec App/TMT/tests/*.test.js` passed **79/79**. Added integration coverage confirms ignored HUP/TERM background commands are killed for pipe and PTY, an SSE reconnect within grace preserves the session, and closing one session leaves another running. Tests ran outside the restricted sandbox because loopback listeners are denied inside it.
- `bash App/TMT/update.sh` completed successfully twice (final log: `TMOS-data/log/TMT/update/20261109-163401-14196/output.log`). It refreshed the existing TMT bundle and tarball while preserving the Chromium shell. The packed helper reports protocol revision 2 and passes `--probe`; the archive contains the updated helper, server source and UI.

### Approved source cleanup (completed)

- `runtime/config/plymouth/tmos-installer/loader-0.png` … `loader-49.png`, `creator.png`, `wordmark.png`, `haze.png`, `caption.png`, `logo.png`.
- `runtime/config/plymouth/tmos/loader-0.png` … `loader-49.png`, `creator.png`, `wordmark.png`, `haze.png`, `logo.png`, `tmos.plymouth`.
- `ffbuild/config.log`, `installer/tt-installer`, `installer/tests/test-installer`, root `cli-box.sh`, `build/build-iso.sh`, `build/verify-iso.sh`, `build/prepare-repo-tools.sh`, `config/repos/fedora-offline.repo`, `runtime/config/amd-only/etc/modprobe.d/tmos-amd-only.conf`, `App/TMS/web/js/mjpeg-canvas.js`, `App/TMS/src/ws/websocket.js`, and `App/TMS/tests/ws/websocket.test.js`.
- Total: **122 files removed** after the user approved the exact deletion set. A post-removal existence check confirmed none of those targets remain. The Plymouth generator creates the required PNG and `.plymouth` files in TMOS-data; generated-staging cleanup names are intentional. Installer binaries are built into TMOS-data and the build scripts continue to use that external path. The obsolete TMS WebSocket implementation and its paired test were removed together.
- Post-cleanup syntax checks passed for the installer splash generator, network audit, and all edited shell scripts. A source scan found no live imports or build references to the removed ISO scripts, repository file, AMD-only modprobe file, or TMS capture/WebSocket implementation. The remaining `installer/tt-installer` paths refer to the generated binary under TMOS-data, not a missing source-tree executable.

## TMB external-app handoff isolation (2026-11-09)

- `appstream://org.kde.dolphin.desktop` and every non-file, non-mail URI are intercepted in both Chromium external-protocol entrypoints before default-handler lookup or platform dispatch. User gestures show `Opening external apps is not supported in TMB.`; repeated script requests are limited by Chromium's existing anti-flood state. `mailto:` keeps its compose-and-send-yourself notice.
- The Linux status tray factory now returns no icon, so it does not register a tray item with the desktop session. Existing TMB patches still disable notifications, MPRIS, global shortcuts, location/NetworkManager lookup, keyring providers, dynamic launchers, screenshot portal and printing. File open/save and show-in-folder paths were left intact.
- The patch script rejects unknown edits under existing policy markers and migrates the previous silent URI block. Regression tests cover appstream and other custom schemes, both entrypoints, mailto, unchanged file portal code, status tray, migration, idempotence and preflight failure.
- `bash App/TMB/scripts/build_tmb.sh --jobs 8 /home/timeandtime/chromium-tmb/src /home/timeandtime/chromium-tmb/src/out/TMB chrome` completed successfully (158 s). The TMB archive was rebuilt at `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz`.
- SHA-256 matches for the build output, staged runtime binary, and `tmb-bin` extracted from the archive: `bad4ff2f00bba6148d5673deb571555153e0e055695b2082f6eaaccb301dd5c2`. The packaged binary contains the unsupported-app notice string.
- `node --check` passed for the patch and regression test; the desktop-isolation and mailto suites passed 2/2. The real-window URI test could not complete in this command environment: the temporary TMB process exited before DevTools became available with `zygote` `Broken pipe (32)`. No successful GUI/D-Bus interaction test is claimed; it should be rerun from a normal desktop terminal if runtime click verification is required.

## Fedora release discovery and Polkit password-entry layout (2026-11-09)

### Implemented

- Fedora choices are now discovered from the official Bodhi releases API (`state=current`), restricted to numeric Fedora releases >=44, and verified against the official x86_64 Everything repository before selection. The menu lists the actual release numbers, allows a numeric custom selection, and retries discovery failures without silently selecting another Fedora.
- `--non-interactive` now requires `--fedora VERSION` or an explicit `TMOS_FEDORA_RELEASE`. A selected argument takes precedence over the environment. Previous successful manifests may supply a default only for the interactive menu; an archived or unsupported value is rejected.
- The host/target preflight now reports that cross-release image builds are not ready while target compilation still uses host tools. This prevents a future Fedora selection from reaching compilation and being mislabeled as supported.
- The Polkit administrator password field now applies the same width, height, border and padding in normal, hover, focus, active and insensitive states, disables geometry transitions, and reserves trailing icon space. This CSS does not record or inspect the password.
- Added selector fixtures for current/archived/future release entries, argument/environment precedence, and non-interactive requirements, plus a stylesheet regression for fixed field geometry.

### Verification and remaining work

- `bash -n build.sh build/check-host.sh build/select-build-versions.sh` passed.
- `node --test tests/test-build-version-selection.cjs tests/test-prompt-entry-layout.cjs` passed (2 test files, 0 failures).
- Network access from this runner could not resolve Bodhi, so the live API and repository checks were not exercised here; the dynamic path was verified with fixture data.
- Fedora 44+ support is **not complete**: build steps still compile with or read RPM/kernel/firmware/GNOME assets from the host. The preflight deliberately blocks mismatched host/target builds. Remaining work is to create a Fedora DNF `--installroot` per target, execute target-dependent compiler/SDK/RPM work there, resolve target repositories and artifacts there, and use the selected target kernel/modules for initramfs and live-root assembly. Keep the host/target mismatch guard until these routes and Fedora 44/45 verification are complete. This workflow must not require Mock.
- The Polkit CSS regression verifies rules and declared dimensions, not actual GNOME actor geometry. The dialog still needs a visible run through correct/wrong password, Enter/click, error/busy states and scaling on the target GNOME versions to establish whether the remaining movement comes from the entry icon actor or parent layout.
- No Fedora image build, QEMU install, GNOME dialog geometry capture, or target system modification was performed in this continuation.

## Fedora target build and image compose direction (2026-11-10)

- The current decision is recorded in [the offline image plan](docs/plan-fedora-offline-image.md): select a supported Fedora target, download its complete RPM closure and repodata, then embed them in the existing TMOS USB image.
- Compile custom components on the development host, record host and target separately, and stop if RPM/ELF/API/startup checks against target runtime artifacts fail. Do not add Mock or a target compilation buildroot. Disposable installroots/chroots remain permitted for package resolution, runtime verification and installation.
- Keep the custom tt-install/USB workflow and make installation transactions local-only, including GNOME and its Steam launcher payload. The new plan also requires target RPM kernel/modules, pre-format local payload checks, atomic image publication and network-disconnected QEMU installs.
- These are updated requirements, not implementation results. Existing source still downloads mainly installer-runtime RPMs and fetches installed-system/GNOME packages online; the host/target guards and kernel/GCR host dependencies still need the planned changes.

## Offline Fedora snapshot and GNOME 51 compatibility work (2026-11-10)

### Implemented in source

- `build/resolve-packages.sh` now resolves Fedora RPM closures for the installed system, installer, GNOME, Server, Wi-Fi and TMOS runtime provider manifests into a target-Fedora-scoped payload. It stores a separate smaller installer-live RPM set, extracts the selected Fedora signing key, checks RPM signatures, and rejects unexpected architecture or missing target `/usr/bin/gresource` provider.
- `build/build-usb.sh` stages the Fedora RPM closure and repodata under `repo/fedora-rpms`, checksums the snapshot, embeds Steam launcher assets, records RPM hashes and host/target releases in a package snapshot, and records actual target GNOME Shell/Mutter/GJS RPM versions. The extension metadata is generated from one supported-shell registry.
- `tt-install-target` verifies the embedded repository and required local package/assets before formatting, then uses file-backed Fedora/TMOS repositories for installation. GNOME no longer checks or upgrades packages from the network during install; the embedded Steam launcher is checksum-verified. Fedora online repositories are restored for updates after installation.
- Added a GNOME compatibility adapter for popup argument changes, Meta.Laters scheduling/removal, contract checks, and centralized method overrides. Fixed the Meta import used by the later promise and captured the extension wallpaper controller in the lock-dialog callback. GNOME 50 and 51 are in the shared support registry; the manifest uses RPM versions rather than inferring GNOME from the Fedora number.
- Added static regression coverage for the target GNOME manifest/metadata and offline installer flow. Updated the GNOME installer progress test to match the snapshot-only transactions.
- Corrected the USB verifier's installer progress denominator to 28 actual checks (including the 5-check overlay test and the five-panel loop), so it reaches 100% at completion instead of stopping short.
- Hardened the compatibility adapter's missing-object error and its Meta.Later removal guard; added a regression that checks the GNOME 51 adapter and the corrected UnlockDialog wallpaper-controller reference.

### Verification completed

- `bash -n` passed for the changed resolver, USB/verifier, live-root/initramfs, installer, and test scripts. `node --check` passed for the GNOME adapter and manifest/metadata tools.
- `node --test tests/test-offline-fedora-gnome-compat.cjs tests/test-build-version-selection.cjs tests/test-prompt-entry-layout.cjs tests/test-tmb-downloads-patch.cjs` passed 4/4 test files, with the offline/GNOME test covering four assertions groups.
- `bash tests/test-install-dnf-progress.sh` passed.
- `bash tests/test-resolve-packages.sh` passed retry, cancel, and exhausted-retry fixtures.

### Qualification still outstanding after the Fedora 44 build

- Fedora 45 image builds are deliberately blocked on a Fedora 44 host by the matching-host policy. Build the same source on a Fedora 45 host; this is the intended path, not a cross-release compatibility claim.
- Fedora RPM dependency closure for custom local TMOS RPMs has not yet been validated through a disposable target installroot transaction. The source resolver includes declared runtime providers, but that is not equivalent to a verified complete RPM dependency closure.
- The Fedora 44 `.img` build and embedded repository verifier passed. An offline installroot transaction, QEMU installation/first boot, GNOME 50/51 Shell session, and physical hardware test were not run in this continuation.
- GNOME 51 compatibility has static/syntax coverage only; popup, Meta.Laters, wallpaper, lock/unlock, and enable/disable behavior still need a Fedora 45/GNOME 51 session test. GNOME 52 is not advertised as supported and must be added only after an actual GNOME 52 package and runtime test are available.
- No-network QEMU installation matrix and end-to-end installer transaction remain outstanding. Do not treat source fixtures or image-content verification as runtime qualification.

## Fedora 44/45 matching-host build and preflight (2026-11-10)

### Implemented in source

- Fedora target now defaults to the detected build-host release. `--fedora` and `TMOS_FEDORA_RELEASE` remain accepted for existing automation, but the version selector rejects any value that does not match the host before resolving upstream source tags.
- Added a shared Fedora host/target policy used by the selector and host check. It requires x86_64, Fedora 44 or newer, and matching host/target release; this enables Fedora 45 builds when the same source tree is run on an actual Fedora 45 host, and prevents 44→45 cross-release builds.
- Expanded host checks to cover build commands, native helper inputs, package manifests, disk free space/inodes, and whether QEMU/KVM is available for follow-up testing. Low storage fails before compilation; QEMU/KVM unavailability is reported as a note rather than blocking image creation.
- Added a pre-build regression stage before compilation. It checks Bash/Node syntax and runs the version/host policy, GNOME/offline repository, installer progress, RPM resolver, firmware, UI, and TMB patch fixtures.
- Updated the build plan to the matching-host approach. Fedora version discovery remains available to report stable releases, but builds cannot target a different Fedora than the one running the build.
- The current host is Fedora 44 (`rpm -E %fedora`), so a local build here can produce Fedora 44 only. Fedora 45 build execution still requires running this source on a Fedora 45 host.

### Verification and open work

- Completed: full preflight suite passed outside the restricted sandbox, followed by a complete Fedora 44 image build, embedded image verification, and SHA-256 check (details in the completion section below).
- Pending: actual Fedora 45 host build and GNOME 51 runtime/QEMU installation. A fixture that simulates host 45 verifies only selection/policy logic.
- Pending: RPM dependency closure for custom TMOS RPMs, successful offline install, QEMU boot and application checks. The added pre-build checks do not replace image verification.
- Added `examples/plymouth-static-preview.gif`, a 640×360 two-second GIF generated from the actual TMOS Plymouth logo on black. All ten frames are identical, matching the requested static Plymouth design; this is only a preview and does not change boot assets.
- The first sandboxed preflight run found an environment limitation in `tests/test-write-usb-ui.cjs`: its child Node process is denied with `EPERM` by the restricted runner. The full suite, including that USB writer test, passed when run outside the sandbox.

### Fedora 44 build completed — 2026-11-10

- Pinned build: Fedora 44, Mesa `mesa-26.2.6`, FFmpeg `n8.1.3`, libva `2.24.1`, GmmLib `22.10.2`.
- Added a host-keyring signature check: it compares the target Fedora primary-key fingerprint extracted from the resolved `fedora-gpg-keys` RPM with the trusted fingerprint in the host RPM database, then verifies every cached RPM. This avoids a temporary RPM database that could not create its transaction lock under the TMT command runner. The live-installer URL-only DNF resolution disables duplicate package-signature checks; the resolved RPM set is still checked against the trusted Fedora key before packaging.
- Full preflight completed outside the restricted sandbox: 23/23 Node test groups passed, plus resolver retry/cancel/exhausted-retry, DNF progress, shell/JavaScript syntax, and firmware-pruning fixtures.
- Full Fedora 44 image build completed successfully in 335 seconds. All 13 top-level stages passed, including RPM resolution/checksums, initramfs, compressed live root, USB assembly, and image verification. The embedded repository includes the Fedora GNOME comps group used by the offline installer. Final verifier output: `Verified single-partition UEFI USB image`.
- Release image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img` (3.1 GiB). This release directory contains one `.img`; the SHA-256 sidecar check passed. SHA-256: `113264d919b7a18dca2ce35744c131d297331b3ae2a0759e0bcf28bb9a855650`.
- The previous sandbox-only USB writer test failure was environmental: its `spawnSync` child Node invocation returned `EPERM`. It passed in the full preflight run outside the sandbox; the test source retains its original expectation.
- A KVM boot smoke was attempted after the release build. The release image reached the UEFI USB boot entry but produced no serial installer prompt because it was not built with serial-console boot output. The repository's serial-console test image was then built separately; its boot smoke still did not reach the expected serial prompt within the test window. No installation disk was written. The temporary test image and test QEMU runtime links were removed; the release directory was rechecked and contains only the release `.img`.
- Fedora 45 remains unbuilt here because this host is Fedora 44 and the build policy requires matching host and target. Run the same pinned source on Fedora 45 to produce and verify the Fedora 45 image. This Fedora 44 build does not count as a Fedora 45/GNOME 51 or Intel-hardware qualification.
- `examples/plymouth-static-preview.gif` is verified as 640×360, 10 frames, 2 seconds; its frames are static to demonstrate the requested no-animation Plymouth design.

## QEMU Fedora-target build implementation (2026-11-10)

### Implemented in source

- `build.sh` now selects the Fedora/media stack on the development host, then dispatches the full existing build pipeline to a Fedora Cloud guest. `TMOS_BUILD_GUEST=1` is the internal entry path; it reads the copied selection manifest and refuses to resolve versions again.
- Added `build/run-qemu-build.sh`: it requires KVM and a graphical session, opens GNOME Terminal to install missing host QEMU utilities, downloads the selected Fedora Cloud Base qcow2, verifies Fedora's signed CHECKSUM and SHA-256, creates a per-run qcow2 overlay, provisions cloud-init with per-run SSH keys, pins the guest SSH host key, and checks that the booted guest release matches the selection.
- Build source is snapshotted, checksummed, copied into the guest, and verified before extraction. The guest runs the normal build pipeline as an unprivileged build account with passwordless sudo only inside this disposable VM. Logs stream back to the host; progress updates mark each of the 13 build stages. Guest caches are copied back after a successful build.
- Release images return through a staging path, are checked against the guest checksum and successful manifest, then replace the host release atomically. The output USB directory is pruned to one `.img`. The manifest records host/guest Fedora, Cloud image URL/hash, VM resources, and source snapshot hash.
- `build/build-initramfs.sh` now collects a non-strict driver set and forces AMD, Intel, NVMe, AHCI, USB, wired, and virtio drivers so the installer initramfs is not limited to the builder VM's devices. QEMU launch and serial installation/boot tests reject TCG.
- Added `build/audit-chromium-shells.cjs`: it records the packaged TMB Chromium binary hash before entering the guest and verifies that exact archive/member/hash both before and after the build. The build does not invoke a Chromium build.
- Progress reporting now appends every guest stage event and the host consumes the event stream in order, so short RUN/DONE stages cannot disappear between polls. The visible QEMU path now checks GTK display support and installs `qemu-ui-gtk` with the other host tools when missing.
- QEMU smoke tests now default to the actual `work/TMOS/qemu-runtime` path produced by `build/prepare-qemu.sh`, while allowing host QEMU/OVMF overrides for KVM validation.
- Added `tests/test-qemu-build-controller.cjs`, `tests/test-chromium-shell-audit.cjs`, and updated Fedora target-selection and host/guest-policy fixtures. No Chromium build command was added; the packaged shell remains the existing binary.

### Verification and remaining qualification

- `bash -n` passed for the changed build entrypoint, QEMU controller, version selector, host/guest policy, initramfs, and QEMU launcher. Node syntax checks passed for the QEMU smoke tests.
- Bash syntax checks passed. `node --check` passed for the QEMU smoke tests and new audit helper. Targeted selector, host/guest policy, QEMU-controller, and Chromium-shell audit fixtures passed (**4/4 test files**).
- Full `bash build/preflight-tests.sh` passed outside the restricted runner: **29/29 Node test groups**, DNF progress tests, package resolver retry/cancel/exhaustion fixtures, firmware-pruning fixture, and shell/JavaScript syntax checks.
- Host check confirms Fedora 44, writable `/dev/kvm`, GTK QEMU display support, and the required commands including `cloud-localds`. No install transaction was needed.
- First visible retry verified Fedora 44's Cloud CHECKSUM signature but exposed a parser mismatch: Fedora signs cleartext rows in `SHA256 (filename) = digest` form. The controller now parses this signed format for fresh and cached images, and it reuses an existing `.part` only after its SHA-256 matches the signed digest.
- The corrected retry passed the Fedora checksum and promoted the already-downloaded qcow2 image. Bootstrap then exposed `cloud-localds`'s missing `genisoimage` dependency before launching QEMU. The host-tool check and GNOME Terminal installer now include `genisoimage`; installation is waiting for sudo in the visible terminal.
- A Fedora 44/45 guest build, KVM guest boot, cache round-trip, release return, and installer installation have not completed yet. Real KMS/VA-API still require AMD/Intel hardware.
- The previous Fedora 44 release image remains the last verified release until the QEMU pipeline completes end to end. Do not treat the new controller's static checks as a replacement for that run.
- The selected version tuple from the initial attempt was Fedora 44, Mesa `mesa-26.2.6`, FFmpeg `n8.1.3`, libva `2.24.1`, and GmmLib `22.10.2`; the retry uses the same selection. After the host dependency is installed, the next step is to rerun the build and confirm that the Fedora Cloud guest boots before the media build begins.

## Fedora 45 QEMU/KVM image build completed (2026-11-11)

- Built in the Fedora 45 Cloud guest from the selected manifest: Mesa `mesa-26.3.0`, FFmpeg `n8.1.3`, libva `2.24.1`, GmmLib `22.10.2`, Intel media `26.3.5`; the development host is Fedora 44. No Chromium shell rebuild was performed.
- Fixed `build/build-amd-mesa-rpm.sh` to include payload files outside `/usr` in the RPM file list, so `/etc/OpenCL/vendors/tmos-rusticl.icd` is packaged. Added regression coverage.
- Fixed `build/verify-usb.sh` to scope its private SquashFS `LD_LIBRARY_PATH` to SquashFS tools; system Node had been loading an incompatible `libm` from that directory. Updated GNOME Keyring verification to accept the target Fedora's actual RPM version (Fedora 45 provides GNOME Keyring 51.1 rather than the old hard-coded 50.0). Added regression coverage.
- Reassembled the USB image from the locked manifest and existing payloads, then passed the full USB verifier and separate Chromium shell hash audit. Mesa/Intel-media/libva/FFmpeg/TMS KMS and GNOME runtime RPM checksums passed; UEFI signatures, initramfs, live-root hardware policy, GNOME resource overlay, and TMT archive checks passed.
- Release image copied atomically to `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`. The USB release directory contains exactly one `.img`. SHA-256: `56ee913c72260d0b378965c8c2b8625b3780b12afb61a65fc51474c998275af8`; the host-side checksum check passed. Build manifest status is `success` and records Fedora 45 and the selected media versions.
- Verification run passed in Fedora 45 QEMU/KVM builder VM. The built installer image itself was not booted through installation in a separate test VM, and no AMD/Intel physical GPU, VA-API, or OpenCL execution test was performed; those remain qualification items. The host builder VM was cleanly shut down after verification.

## OpenCL profile cleanup (2026-11-11)

- Removed `rocm-opencl` and the duplicate common `ocl-icd` entries from the GNOME profile and GNOME install script. Intel GNOME installs no longer request either package from these shared lists.
- Kept `ocl-icd` in `amd-profile.txt` and as an RPM requirement of `tmos-amd-mesa`; Rusticl remains the AMD OpenCL implementation bundled with Mesa. This preserves the AMD OpenCL path while removing ROCm OpenCL from the default desktop profile.
- Added a regression test covering both package lists and the RPM requirement. Mesa/GNOME tests passed 21/21; DNF progress and package resolver fixtures passed. The already-built Fedora 45 image predates this source change and needs image assembly to include the updated profile.

## OpenCL initial test before rebuild (historical, superseded 2026-11-11)

The findings below describe the state before the Mesa and FFmpeg rebuild recorded in the next section; they are retained as debugging history, not current status.

- On the development AMD GPU, the OpenCL loader found the installed ROCm platform `AMD Accelerated Parallel Processing` and device `gfx1032` (OpenCL 2.0). A direct OpenCL C API test compiled and ran a 256-work-item vector-add kernel; all output values matched.
- This is a successful ROCm hardware test, not a Rusticl test. The host's `/etc/OpenCL/vendors/amdocl64.icd` points to `libamdocl64.so.7.1`; there was no Rusticl ICD in the host runtime.
- The Rusticl payload currently in `gpu-amd/mesa` failed `build/verify-amd-mesa-payload.sh` because `libRusticlOpenCL.so` is missing. The `TMOS-data/output/TMOS/packages/tmos-amd-mesa.rpm` artifact was built on 2026-11-10 and also lacks Rusticl/ICD files and `Requires: ocl-icd`. The source builder/spec now enable and package these items, so the payload/RPM need a fresh Mesa build before claiming Rusticl works in the image.
- FFmpeg's `-init_hw_device opencl=ocl` probe failed with `-12: Cannot allocate memory`; direct OpenCL kernel execution succeeded, so FFmpeg's OpenCL integration remains a separate unresolved test.
- Detailed explanation and follow-up acceptance criteria: [docs/opencl-rusticl-rocm.md](docs/opencl-rusticl-rocm.md).
- At the user's request, removed the superseded Mesa layout plan, temporary OpenCL probe files, and the stale AMD Mesa generated payload/RPM copies and RPM work cache that failed the Rusticl verifier. Kept all source/build scripts and release `.img` files. The AMD Mesa payload must be rebuilt before image assembly.

## OpenCL Rusticl and FFmpeg validation completed (2026-11-11)

- Rebuilt AMD Mesa `26.2.6` and packaged the Rusticl runtime. Removed Mesa's generic duplicate `rusticl.icd`; the payload/RPM now registers only `/etc/OpenCL/vendors/tmos-rusticl.icd`.
- Tested the new Mesa payload on the development AMD Radeon RX 6600 with Fedora 44 and kernel `7.2.11-200.fc44.x86_64`. Rusticl/RadeonSI enumerated, compiled and ran a 256-item vector-add kernel successfully. Mesa printed a warning that patched Mesa libclc was not detected; other workloads still need qualification.
- Rebuilt FFmpeg `n8.0` with `--enable-opencl`, added the `ocl-icd-devel`/OpenCL headers build requirements, and made the FFmpeg RPM depend on the shared `ocl-icd` loader. The resulting `tmos-ffmpeg-8.0-2.fc44.x86_64` RPM hash check passed.
- Ran the FFmpeg smoke pipeline with an isolated ICD directory pointing only to the rebuilt Rusticl library: device initialization and `avgblur_opencl` upload/filter/download completed successfully on RX 6600. This resolves the earlier `-12 / Cannot allocate memory` result for the old FFmpeg build, which had no OpenCL support enabled.
- `build/check-ffmpeg-payload.sh` passed, shell syntax checks and `node --check tests/test-mesa-scripts.cjs` passed, and the Mesa/FFmpeg regression suite passed **19/19**.
- Logs: `../TMOS-data/log/TMOS/opencl-validation-20261111/retest.log` (Rusticl API) and `../TMOS-data/log/TMOS/opencl-validation-20261111/ffmpeg-rebuild-retry2.log` (FFmpeg build, GPU smoke, RPM hash and tests). Details: [docs/opencl-rusticl-rocm.md](docs/opencl-rusticl-rocm.md).
- This validates Fedora 44 artifacts on the AMD RX 6600 only. It does not establish Fedora 45 package/image integration, Intel OpenCL, broad OpenCL application compatibility, or performance across workloads.

## First-boot diagnostics for real-machine installs (2026-11-11)

- Added an enabled one-shot `tmos-first-boot-test.service` to the installed target. It writes `/var/test/log/latest.log` and a timestamped report, then leaves a marker so normal subsequent boots do not rerun it.
- The read-only suite checks TMOS/profile identity, RPM database, root/EFI mounts, target, required media RPMs, system services, failed units, network device state without MAC/IP data, app launcher executables, and the selected GPU's DRM render node. It runs VA-API encode smoke and AMD Rusticl/OpenCL filter smoke where relevant; GNOME session-only and interactive screen capture checks are explicitly marked SKIP.
- Installer verifies diagnostic file checksums before formatting, stages the files in the image, installs and enables the service, and registers the additional installer TODO. USB verifier checks that staged files and the one-shot unit are present and checksum-valid.
- Added `/usr/libexec/tmos-remove-first-boot-test` to remove only this test's unit, scripts, marker and generated logs, plus documentation covering collection, rerun and removal. Copy the log out before removal.
- `node --test tests/test-first-boot-diagnostics.cjs`, shell syntax checks, and an offline `systemctl --root enable` fixture passed. The full preflight suite reaches the existing `tests/test-write-usb-ui.cjs` but that test's `spawnSync` child process is denied by this restricted test environment; its failure is unrelated to the new diagnostics. No release image has been rebuilt yet, so an existing installer image does not contain this feature.

## TMB Google-owned browser UI links removed and rebuilt (2026-11-11)

- Removed the Chromium redirect-loop “Try deleting your cookies” help link from the error page and stripped the corresponding localized anchors.
- Removed browser-owned outbound controls for the Accessibility Web Store link, About-page Google help/privacy actions, extension Web Store/review links and MV2 help links, the Bookmarks Help Center command, remote Google Payments/Wallet edit links, and the passkey upgrade bubble help link. Kept the remaining feature text and local card/edit functions.
- Added `App/TMB/scripts/remove_google_ui_links_tmb.cjs` and wired it into both TMB build and setup flows. It validates expected source anchors, handles localized strings, and is repeatable. Existing TMB desktop-isolation, mailto, site-controls and redirect-loop fixtures passed; the patch passed a second run without adding changes.
- Built the TMB Chromium shell and packaged it through `package_tmb.sh` and `App/TMB/pack.sh browser`. The final archive is `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (225 MiB). Archive integrity passed. The built, staged and packaged `tmb-bin` SHA-256 values match: `07cd8192a2e7fbb30ca3924050644c559d304c06981591841556b989dbf70fb5`.
- Confirmed the cookie suggestion and selected removed Google UI URLs are absent from the built binary/English UI resources. This was a TMB-only incremental build; no TMOS image was assembled. A visual interactive run of every browser page was not performed.

## TMB and Fedora 45 release image completed (2026-11-12)

- Rebuilt TMB Chromium `//chrome:chrome` incrementally and packaged the matching runtime. Build log: `/home/timeandtime/Documents/EDIT/TMOS-data/log/TMA/build/20261112-091133-17745/output.log`; final archive: `/home/timeandtime/Documents/EDIT/TMOS-data/output/apps/TMB/browser/tmb-1.0.0.tar.gz` (235,676,799 bytes). The archive's `tmb-bin` SHA-256 matches the build output: `fd233b832fd9371e3878abffdc2dafc40abc2df2d35a9225070fd5e6a54e6efc`.
- Built Fedora 45 in the QEMU/KVM Cloud guest for run `20261112T022432Z-22045`, using Mesa `26.3.0`, FFmpeg `n8.1.3`, libva `2.24.1`, GmmLib `22.10.2`, Intel media `26.3.5`. The log records TMB staging and `Verified single-partition UEFI USB image`.
- The first host finalization stopped after image verification because `build.sh` looked for Intel Mesa metadata in `usr/share`; the payload's actual path is `share/tmos/mesa-build-manifest.json`. Corrected the path and added `tests/test-build-version-selection.cjs` coverage. Recovered the already-verified guest image, checked its SHA-256 and partition layout again, and published it with a success manifest. No source package/image rebuild was needed for this metadata-path-only correction.
- Release image: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/usb/tmos-1.0.0-x86_64.img`, size 3,047,161,856 bytes, SHA-256 `8a216d71d3e932fc6aa10b0779ad748463529bbe93e8b27f0062925c9b2b97e4`. The output directory has one `.img`; sidecar checksum verifies. `node build/usb-image.cjs check` confirms one FAT32 partition labeled/named TMOS. Success manifest: `/home/timeandtime/Documents/EDIT/TMOS-data/output/TMOS/build-manifest.json`.
- `node --test tests/test-build-version-selection.cjs tests/test-tmb-redirect-loop-link.cjs`, `bash -n build.sh`, and `node --check App/TMB/scripts/remove_google_ui_links_tmb.cjs` passed. This tests relevant regressions; it does not replace the complete preflight, an interactive TMB GUI test, installation in an installer-test VM, or GPU hardware acceptance.
- The release image itself was not booted/installed in a second VM in this run. No AMD/Intel physical GPU, VA-API, OpenCL-in-image, GNOME 51 full-session, Wi-Fi, or first-boot test is claimed. The QEMU builder VM and duplicate staging image were removed after release checks; guest build logs were retained.
- The image file was copied to a temporary file, verified, then renamed over the release filename. The checksum and manifest were updated afterward as separate files; this was not a multi-file atomic transaction.
- Current summary and next steps: [docs/project-status-2026-11-12.md](docs/project-status-2026-11-12.md) and [docs/development-handoff.md](docs/development-handoff.md).

## TD Desktop — M8 installed desktop image boots and is usable in QEMU (2026-12-15)

### Implemented in source

- `libtd-input` (`td-evdev`): pure seat glue helpers + tests — `td_evdev_axis_to_screen()` (0..32767 tablet axis → pixel, clamped), `td_evdev_modifier_bit()` (shift/caps/ctrl/alt/super mask), `td_evdev_is_button()` (BTN_LEFT..BTN_TASK). `test-evdev` covers scaling bounds, modifier bits and button classification.
- `td-compositor`: real input path `--evdev` — opens every `/dev/input/event*` through `td_evdev_open()`, decodes with the pure parser, routes KEY/REL/ABS to `td_wl_server_seat_key/_modifiers/_pointer_motion/_pointer_button` (modifier ordering, REL accumulation, ABS scaling, cursor clamp) and prints first-event markers plus totals. New `--auto` desktop mode = scanout if a DRM output is drivable, otherwise headless fallback (never aborts the session), and evdev on. First flipped frame now prints `scanout: frame WxH nonblack=N hash=...` as pixel evidence.
- `td-session`: `--desktop` builds the installed session plan (`compositor = td-compositor --serve --auto --socket wayland-td`, `shell = td-shell --panel --socket wayland-td --height 24`), defaults `--wait-path` to `$XDG_RUNTIME_DIR/wayland-td`, and keeps ordered start/stop. New `modules/td-session/systemd/td-session.service` (RuntimeDirectory 0700, session env, log to `/run/tmos-session.log`, restart-on-failure, `Conflicts=td-compositor.service`).
- `td-shell`: `modules/td-shell/systemd/td-shell.service` for the headless-compositor entry point (same XDG_RUNTIME_DIR/socket as `td-compositor.service`). `validate-module-conf` no longer reports td-shell/td-session as pending. Overview search now prints `apps: query="..." visible=N` on every filter change, so the installed gate can prove a typed key reached the shell (not only the compositor).
- `tools/m8-rootfs.sh` desktop profile (`M8_DESKTOP=1`, default 0): adds td-session to the payload, stages the Vulkan loader + Mesa lavapipe ICD (`/usr/share/vulkan/icd.d/lvp_icd.x86_64.json`) with recursive `ldd` deps, decompresses the kernel's virtio-gpu/virtio-input modules into `/lib/modules/$KVER/tmos/` in dependency order, installs `tmos-gpu-load.service` (insmod, console-visible), mounts `/dev/shm`, enables `tmos-gpu-load.service` + `td-session.service` (not the headless compositor), and selects `desktop-check.sh` as the boot check. Both check scripts now power off through `/proc/sysrq-trigger` so QEMU exits by itself (the minimal image has no poweroff.target); `/usr/bin/sync` and `/usr/sbin/insmod` are staged.
- New `tools/qemu-m8-desktop.sh` + `tools/qmp-input.py`: boot the desktop image with virtio-gpu/-keyboard/-tablet, serial to a file, QMP on a unix socket; when the guest prints `[desk] input window ready`, inject an absolute pointer move + left click (Overview dot at 16,12), a real KEY_G (Overview search) and Return (launch the selected entry) through QMP, then require `[desk] RESULT PASS`. `--negative` skips injection and requires the input checks to FAIL. `--interactive` boots straight to `multi-user.target` on a visible QEMU display (`TD_QEMU_DISPLAY`, default gtk) with no check unit and no auto poweroff, so the desktop can be used by hand. Make targets: `make m8-desktop`, `make m8-desktop-negative`, `make m8-desktop-run`; `make acceptance DESKTOP_LOG=...` now forwards `--desktop-log`.
- `tools/m9-acceptance.sh` already accepted `--desktop-log`; the installed-desktop gate is now backed by a real run instead of a missing log.

### Verification (fixture)

- `make` — 27 modules build.
- `make test` — 27 modules OK (includes new `test-evdev` scaling/modifier/button assertions).
- `make verify` — `tool-test: OK`, `check-compose: OK (27 pinned modules)`, `check-deps: OK (33 artifacts, allow-ABI only)`, `verify: M0 gate passed`.
- `bash -n tools/m8-rootfs.sh tools/qemu-m8-desktop.sh tools/m9-acceptance.sh`, `python3 -m py_compile tools/qmp-input.py` pass.

### Verification (QEMU — systemd installed image, NOT hardware)

- `make m8-desktop` (log `/tmp/opencode/desk-final3.log`, serial `/tmp/opencode/qemu-m8-desktop-final/serial.log`): PASS, ~39 s wall clock, QEMU exit rc=0. 25 guest checks pass, including
  `[desk] PASS drm-card0`, `PASS scanout-flip`, `PASS scanout-pixels`
  (`scanout: frame 1280x800 nonblack=30720 hash=59838d40acb1dd2b`),
  `PASS panel-up` (`td-shell: panel up (1280x24, exclusive 24, ...)`),
  `PASS evdev-open` (`input: evdev 6/6 device(s)`),
  `PASS input-motion`, `PASS input-button` (`button=272 state=1`),
  `PASS input-key`, `PASS overview-open` (`layer: ..., visible=2` after the QMP click),
  `PASS input-search` (`apps: query="g" visible=1` — the typed KEY_G reached the shell),
  `PASS app-launch` (`launch: td-tmgit` — Return ran the selected .desktop entry),
  `PASS svc-tmc-health`.
  The guest is systemd PID 1 from the ext4 image; `td-session.service` started the compositor (`scanout: 1280x800 on Virtual-1 (75 Hz)`, `hotplug: initial 1 output(s)`) and the panel; `tmos-gpu-load.service` insmod'd virtio-gpu/virtio-input; the host injected input through QMP → virtio-tablet/keyboard → compositor evdev → wl_seat → shell.
- `make m8-desktop-negative` (log `/tmp/opencode/desk-neg3.log`): no injection ⇒ `[desk] FAIL input-motion` … `FAIL app-launch` … `RESULT FAIL`, harness PASSes the negative control. The positive gate is therefore not passing because nothing ran.
- `make m8-boot` (base boot-verification image, log `/tmp/opencode/m8-boot-full.log`): `[m8] RESULT PASS`, 48 checks, negative control failed as designed; QEMU now exits rc=0 instead of timing out.
- `make acceptance QEMU_LOG=/tmp/opencode/m1-final.log DESKTOP_LOG=/tmp/opencode/qemu-m8-desktop-final/serial.log`: `gates=12/12`, `installed-desktop (systemd image) = pass`, `hardware = NOT RUN`.
- `make m8-desktop-run` (`--interactive`; smoke-tested with `TD_QEMU_DISPLAY=none QEMU_TIMEOUT=40`, log `/tmp/opencode/i-run.log`): boots with `systemd.unit=multi-user.target`, `td-session.service` starts, `Reached target multi-user.target`, no check unit and no auto poweroff (display backend is gtk by default for manual use).

### Limits / open

- This is QEMU/virtio-gpu + Mesa lavapipe only. AMD RX 6600 and Intel N100 remain **NOT RUN**: GNOME holds DRM master on the development machine and the desktop image stages lavapipe only. The compositor's `--auto` path is the same code that would drive RADV/ANV, but no hardware claim is made.
- The installed image has no session D-Bus daemon, so `td-settingsd`/`td-trayd`/`td-portal` units are not created/started (would need an approved package decision); app windows are not yet part of M0.5. Notification (MOD2), a11y and IME stay out of scope.

## TD M8 — full Fedora GNOME-free image boots TD desktop in QEMU (2026-12-15)

### Implemented in source

- `App/TD/tools/td-full-rootfs.sh`: rootless full-distro compose. It resolves
  the M8 desktop profile (`config/packages/desktop-profile.txt`) plus the
  minimal Fedora boot set with `dnf download --resolve` against an **empty
  `--installroot`** (host rpmdb excluded; `--exclude=*.i686`), rejects any
  GNOME/nodejs/pipewire/steam/GTK/dconf/X-server package in the closure, and
  extracts 147 RPMs. Then layers the TD payload (18 programs + libtd libs),
  module units, `td-session.service`, app units, virtio modules,
  `tmos-gpu-load.service`, the desktop check, and
  `/usr/lib/tmos/{package,rpm}-manifest.txt`.
- `App/TD/tools/rpm-extract.py`: cpio(newc) extractor for an unprivileged user
  that keeps package directories owner-writable (`cpio -idm` cannot unpack
  `/usr/lib64` mode 0555 as non-root). Modes, symlinks and hard links kept.
- `App/TD/tools/check-desktop-clean.sh`: `node`/`nodejs` now match whole file
  names, so `kmod-static-nodes.service` and
  `tmpfiles.d/static-nodes-permissions.conf` are no longer false positives;
  selftest also proves `usr/bin/node` is still caught.
- `runtime/config/install/desktop.sh`: enables `td-session.service` when the
  unit exists (full payload) and keeps `td-compositor.service` only as the
  fallback; `tests/test-install-desktop-profile.sh` asserts both paths.
- `App/TD/tools/td-desktop-check.sh` is now a real file (was a heredoc) shared
  by the M8 and full images; it also verifies the package manifest is present
  and GNOME-free when the image has one.
- `App/TD/tools/td-hw-gate.sh`: bare-metal gate (card identity, connector
  state, DRM-master holder check, session markers, real pointer/key input).
  `--dry-run` is safe and reports whether another display server holds the
  card.
- `tools/qemu-m8-desktop.sh --full` + `make td-full-image/td-full-desktop/
  td-full-negative`; `make acceptance DESKTOP_LOG=...` still summarises it.
- `docs/package-policy.md` §3b records the desktop-profile package set and its
  sizes/impact (user instruction 2026-12-15: build the full image per plan).

### Verification (fixture)

- `make verify`: 27 module tests OK, tool tests OK, `check-desktop: selftest
  OK`, `check-compose: OK (27 pinned modules)`,
  `check-deps: OK (33 artifacts, allow-ABI only)`.
- `tests/test-install-desktop-profile.sh` OK (td-session preferred +
  compositor fallback).
- `td-full-rootfs.sh`: 549 MiB tree, 147 packages, 8418 files, GNOME-free
  tree+manifest gates pass.

### Verification (QEMU, full image — NOT hardware)

- `make td-full-desktop` (log `/tmp/opencode/tdfull-run3.log`, serial
  `/tmp/opencode/qemu-tdfull/serial.log`, evidence
  `docs/td/evidence/qemu-full-image-2026-12-15.log`): 27/27 guest checks PASS,
  QEMU exit 0. Highlights: systemd PID 1, `td-session.service`,
  `/dev/dri/card0`, `scanout: frame 1280x800 nonblack=30720
  hash=107b6f0d7a67a783`, `td-shell: panel up (1280x24, exclusive 24)`,
  `input: evdev 6/6`, QMP click → Overview (`visible=2`), typed `g` →
  `query="g" visible=1`, Return → `launch: td-tmgit`,
  `package-manifest (147 packages)`, `package-manifest-gnome-free`.
- `make td-full-negative` (no QMP input): input checks FAIL and RESULT FAIL as
  designed (`/tmp/opencode/tdfull-neg.log`).
- Base M8 image regression: `m8-boot --skip-negative` → 48 checks PASS.
- `make acceptance QEMU_LOG=/tmp/opencode/m1-final.log
  DESKTOP_LOG=/tmp/opencode/qemu-tdfull/serial.log` → 12/12 gates.

### Hardware (AMD RX 6600 / Intel N100) — still NOT RUN

- AMD RX 6600 is present: `0000:03:00.0`, `1002:73ff`, amdgpu, DP-1 + HDMI-A-1
  connected. Its RADV Vulkan path passes the compositor pixel self-check:
  `render-demo: device 'AMD Radeon RX 6600 (RADV NAVI23)' software=0 ... OK`
  (`docs/td/evidence/amd-radv-render-demo-2026-12-15.log`).
- The desktop cannot run on it while GNOME/gdm/Xwayland hold DRM master:
  `tools/td-hw-gate.sh --dry-run` → `BLOCKED (fuser=[2292 22340]
  processes=[gnome-shell gdm Xwayland])`
  (`docs/td/evidence/hardware-blocked-amd-2026-12-15.log`).
- Intel N100 is absent (host CPU: AMD Ryzen 5 7500F).
- These need a user action: log out of GNOME / stop gdm on the AMD machine
  (or boot to `multi-user.target`) and an N100 machine to test.  No hardware
  claim is made from QEMU.

### Release USB/installer — blocked on sudo

- `./build.sh` prompts for a sudo password on this host (`sudo -n` fails). The
  official USB image also still needs the TD payload staged into
  `build/build-usb.sh` (it currently stages `install/desktop.sh` + profile but
  no `/opt/tmos` payload or TD units), which is the next integration step once
  the build can run.

### Phase status

- M0: closed (unchanged).
- M2: DoD is fully checked in the M2 document (QEMU/llvmpipe: EGL client,
  TMB Chromium window/input, dmabuf import, no FD leak).  The docs/td table
  now marks it **เสร็จ 2026-12-14 (QEMU)**, matching the phase document; real
  AMD/Intel display remains an M1/M9 item, not an M2 DoD item.
- M8: full-image build/no-GNOME/session-boot DoD items now proven in QEMU;
  greeter→login, app GUIs + TMB (DRM content), TMS KMS broker and hardware are
  open, so the phase is not closed.
- M9: QEMU acceptance 12/12 (now backed by the full image); hardware/soak open.

## TD M6/M4 — real wallpaper + boot greeter→login→shell in the full image (2026-12-15)

### Implemented in source

- `libtd-widget`: new `td-image.c` — pure binary-PPM (P6) loader + nearest
  scaler into the shell's 0xAARRGGBB buffers (no image library, ABI guard
  intact). `tests/test-image.c` covers comments/whitespace in the header,
  pixel order, scaling corners, missing/malformed files.
- `td-shell`: the panel now creates a **BOTTOM layer wallpaper surface**
  (`td-shell-wallpaper`, no exclusive zone, keyboard NONE). It loads
  `$TD_WALLPAPER` or `/usr/share/tmos/wallpaper/default.ppm`, scales it, and
  falls back to a dark vertical gradient with the accent glow. This is the
  first real desktop wallpaper (the model existed; nothing painted it).
- Wallpaper asset: `Wallpaper/TimeAndTime-Night.svg` rendered at 1280x800
  (`rsvg-convert` + `ffmpeg`) to
  `runtime/config/desktop/usr/share/tmos/wallpaper/default.ppm` (3.0 MiB).
- `td-full-rootfs.sh` copies the `runtime/config/desktop` overlay (wallpaper,
  Kanit fonts, fontconfig/polkit data) and installs the login wrapper. A
  leftover empty `etc/systemd/system/gdm.service.d` directory in that overlay
  was removed so the GNOME-free tree gate stays honest.
- `td-greeter`: new `td-greeter.service` + `services = td-greeter.service`
  (`Conflicts=` the session/compositor units) and `tools/td-desktop-login.sh`:
  compositor (scanout + evdev) → `td-greeter --ui` (demo account `td`/`td`,
  fallback backend) → tear the greeter compositor down → `exec td-session
  --desktop`. Full image enables `td-greeter.service` instead of
  `td-session.service`; the M8 bring-up image keeps the direct session.
- `tools/td-desktop-check.sh` is profile-aware: it waits for greeter unit →
  `greeter: users=` → prints `[desk] login ready` → waits for `greeter: login
  ok`, `td-desktop-login: login ok`, `session: desktop mode`, then the normal
  scanout/panel/input checks. `enabled-td-session` becomes the enabled unit of
  the active login path.
- `tools/qmp-input.py --login`: types `t`, `d`, Return through QMP →
  virtio-keyboard → evdev → greeter. `tools/qemu-m8-desktop.sh` logs in when it
  sees the marker, then injects the desktop click/key as before. The negative
  control still logs in (login is not the input under test) and skips only the
  desktop input, so it fails exactly the input checks.
- Layer counts in shell tests moved by one for the wallpaper
  (`test-shell-panel`, `test-shell-lock`, `test-shell-overview-launch`), and
  the m1 Chromium gate now expects `visible=5` (wallpaper+panel+calendar+CC+
  Overview). `test-shell-panel` waits for the panel's exclusive zone instead of
  "any mapped layer" so the wallpaper mapping cannot satisfy it early.

### Verification (all QEMU, not hardware)

- Full GNOME-free image + greeter + wallpaper:
  `tools/qemu-m8-desktop.sh --full` → **30/30 checks PASS**, QEMU exit 0.
  Greeter path: `PASS greeter-unit`, `greeter-up`, `greeter-login`,
  `greeter-handoff`, `session-after-login`; `wallpaper: .../default.ppm
  1280x800`; frame `nonblack=1024000` (1280x800 = every pixel non-black),
  panel `1280x24`, evdev 6/6, click→Overview (`visible=3`), `query="g"
  visible=1`, Return→`launch: td-tmgit`; 147-package manifest GNOME-free.
  Evidence: `docs/td/evidence/qemu-greeter-wallpaper-2026-12-15.log`.
- `--full --negative`: logs in, no desktop input → `FAIL input-motion`,
  `input-button`, `input-search`, `app-launch` and `RESULT FAIL` as designed.
- M8 desktop image (no greeter, gradient wallpaper): `make m8-desktop` passes
  24 checks; base `m8-boot --skip-negative` still 48 checks.
- In-memory gate: `tools/qemu-m1-guest.sh` → all 11 gates PASS with the new
  layer (hotplug, EGL, Chromium/WM, latency, lock, session, tray, audio,
  portal, greeter, integration).
- `make verify` → 27 module test groups (libtd-widget 41 incl. test-image,
  td-shell 37), tool tests, `check-desktop` selftest, `check-compose`,
  `check-deps` all pass.
- `make acceptance QEMU_LOG=/tmp/opencode/m1-wall.log
  DESKTOP_LOG=/tmp/opencode/qemu-greeter-final/serial.log` → 12/12 gates.

### Phase status after this round

- M2: **closed** (DoD fully checked in QEMU; table updated).
- M6 DoD: boot→greeter→login→shell **[x]**, Super+L lock/unlock **[x]**,
  wallpaper **[~]** (desktop real; gdm/lock still palette, no animation);
  switch-user/logout and polkit prompt remain open.
- M8: greeter login is now part of the installed image; TMB/DRM content,
  TMS broker and the official USB build remain open.
- Hardware (AMD/Intel) remains **NOT RUN**: `td-hw-gate.sh --dry-run` reports
  GNOME/gdm holding the AMD card; no N100 here.

## TD M6 — logout returns to the greeter, then logs in again (2026-12-15)

### Implemented in source

- `td-session --logout-file PATH`: the supervisor checks the file in its 100 ms
  loop and, when present, prints `session: logout requested` and stops the plan
  in reverse order (shell then compositor). Exit is clean (rc 0).
- `tools/td-desktop-login.sh` is now a login loop: compositor + greeter →
  after login, `td-session --desktop --logout-file /run/tmos/session/logout` →
  on clean exit prints `td-desktop-login: logout -> returning to greeter` and
  starts a fresh greeter cycle. SIGTERM kills both children.
- `td-shell`: **Super+Shift+Q** creates `$TD_LOGOUT_FILE` and logs
  `logout: requested` (only outside the lock screen). This is the user-facing
  logout action for the bring-up shell.
- `tools/qmp-input.py --logout` sends Super+Shift+Q through QMP; the desktop
  gate now drives login → desktop input → logout → second login in one boot.
- `tools/td-desktop-check.sh`: the logout round-trip runs only for the greeter
  image (the M8 bring-up image has no greeter). New checks `logout-request`,
  `logout-greeter`, `relogin-session`, `relogin-panel`; it prints `logout
  ready` and a second `login ready` for the host to act on.
- `td-greeter` module contract documents the boot/login/logout path.

### Verification (QEMU, not hardware)

- `tools/qemu-m8-desktop.sh --full` → **34/34 checks PASS**, QEMU exit 0.
  Sequence observed: greeter unit/up → `login ready` → QMP password → `greeter:
  login ok` → handoff → session (wallpaper frame `nonblack=1024000`, panel
  1280x24, 6/6 evdev, click→Overview, `query="g" visible=1`, launch tmGit) →
  QMP Super+Shift+Q → `logout: requested` → greeter back → `login ready` →
  second login → `session: desktop mode` ×2 → `td-shell: panel up` ×2.
  Evidence: `docs/td/evidence/qemu-logout-relogin-2026-12-15.log`,
  `/tmp/opencode/qemu-logout-final/serial.log`.
- `--full --negative`: logs in, no desktop input, no logout → input checks and
  the logout round-trip FAIL, `RESULT FAIL` (harness negative passes).
- M8 desktop image (direct session, no greeter): 24/24 checks PASS; the logout
  block is skipped there by design.
- Base `m8-boot --skip-negative`: 48 checks PASS.
- `make verify`: 27 module groups, tool tests, desktop/compose/deps gates PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make acceptance QEMU_LOG=/tmp/opencode/m1-logout.log
  DESKTOP_LOG=/tmp/opencode/qemu-logout-final/serial.log` → 12/12 gates;
  JSON `docs/td/evidence/acceptance-2026-12-15c.json`.

### M6 status

- boot→greeter→login→shell [x]; Super+L lock [x]; wallpaper [~];
  logout→greeter→login [~: logout+re-login done, multi-account switch and
  cross-logout FD/socket audit open]; polkit prompt [ ].
- Hardware remains NOT RUN (AMD held by GNOME/gdm, no N100 here).

## TD M4/M5 — config-driven shortcut dispatch (Super tap, Super+A, …) (2026-12-15)

### Implemented in source

- `td-shell` now keeps a real `td_keymap` built from the config store:
  `td_keymap_default()` + `td_shortcuts_from_config()` +
  `td_shortcuts_to_text()` + `td_keymap_parse()` in `load_shortcuts()`, called
  from `panel_apply_config()` so `shortcut-<action>` edits apply on live reload.
- `kbd_key()` maps the Wayland modifier mask to `TD_MOD_*` and looks up the
  action before the legacy hard-coded keys.  Dispatch:
  - **Super tap** → Overview toggle (`td_super_tap` press/release, cancelled by
    any other key);
  - **Super+A** → Control Center toggle (same model/overlay as the dot);
  - **Super+C** → spawn `td-tmc`;
  - **Super+L** → lock (`lock: locked via super+l`);
  - **Print** → logs `shortcut: screenshot (capture not implemented)` and a
    status line (capture is M7/M9 work);
  - **Super+PgUp/PgDn** → logged (compositor workspace switching is not wired
    through the shell yet).
- Fixed a real keycode bug found by the new lookup: the compositor's
  `--inject-lock` Super+L used evdev **46 (KEY_C)** while the shell's old
  hard-coded check also used 46, so "Super+L" was actually Super+C. Both the
  injector and `test-shell-lock` now use **38 (KEY_L)**.
- `tools/qmp-input.py --shortcuts` sends Escape → Super tap → Escape → Super+A.
  The desktop gate prints `[desk] shortcuts ready` and requires
  `shortcut-overview` + `shortcut-control-center` before the logout round-trip.
- ANSI escapes from systemd status can prefix guest lines; the QEMU harness and
  `m9-acceptance.sh` now match `[desk]` markers without a `^` anchor (the
  negative control had produced `ESC[K[desk] FAIL input-motion`, which the old
  anchored grep missed).

### Verification (QEMU, not hardware)

- Full GNOME-free image: `tools/qemu-m8-desktop.sh --full` → **36/36 checks
  PASS**, QEMU exit 0. Sequence: greeter/login → desktop input → `shortcuts
  ready` → Super tap opens Overview, Super+A opens Control Center → logout →
  greeter → second login → panel again. Evidence:
  `docs/td/evidence/qemu-shortcuts-2026-12-15.log`,
  `/tmp/opencode/qemu-short-final/serial.log`.
- Negative control: login only; desktop/shortcut/logout inputs are absent →
  input + shortcut + logout checks FAIL, harness negative passes.
- M8 desktop image (no greeter): 26/26 checks PASS (shortcut phase included).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: **11/11 gates PASS** (lock gate caught the
  46→38 keycode regression and passes after the fix).
- `make verify`: 27 module groups, tool tests, desktop/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15e.json`.

### M status

- M4 DoD "Super/Super+A ทำงาน" **[x]** (QEMU).
- M5 DoD shortcut item **[~]**: Super tap/A/C/L dispatched from the config
  store; Print/workspace actions still stubs; Settings UI and persistence tests
  remain open.
- M6: boot→greeter→login→shell [x], Super+L [x], wallpaper [~], logout+relogin
  [~], multi-account switch/polkit open.
- Hardware AMD/Intel remains NOT RUN (GNOME holds the AMD card, no N100).

## TD M5 Settings UI + M7 D-Bus (dbus-broker) in the full image (2026-12-15)

### Implemented in source

- **`td-settings --ui`** is a real xdg-toplevel client (wl_compositor + wl_shm +
  xdg-shell + libtd-widget bitmap text, no GTK): it lists the Settings panel
  registry plus Animations and Clock 24-hour, supports pointer click, Up/Down/
  Space/Enter/Esc, and persists every change through
  `td-config_set_bool`/`td-panels_set` + `td-config_save` to
  `/etc/tmos/td-shell.conf` (the file the shell live-reloads).
  `modules/td-settings/protocols/xdg-shell.xml` + `pkgconfig=wayland-client`;
  deps now include libtd-wayland for the server-backed test.
- Fixed two real client bugs found by the new test: the seat listener was
  registered with the `wl_seat` as data instead of the UI state (pointer and
  keyboard were never created), and `ack_configure` was sent from the
  configure handler, which the strict server rejects when a newer serial
  arrives first; acks now happen after the event batch drains.
- New `tests/test-settings-ui.c`: a real td-wl-server spawns `td-settings --ui`,
  waits for the mapped/focused 520×420 "Settings" window, sends Space, and
  requires `animations = false` in the config file.
- `td-shell`: **Super+S** opens Settings (`td_apps_spawn("td-settings --ui")`);
  Settings is also the 7th seed app in the Overview. The Overview resets its
  search query on open (a previous query no longer leaks into the next).
  `td-settings: window up` is written to `/dev/console` so the QEMU gate can
  time its toggle. Debug marker `overview: key` remains for the gate.
- **dbus-broker** (user-approved) added to `config/packages/desktop-profile.txt`
  and to the rootless closure (149 RPMs). The full image enables `dbus.socket`
  via `/etc/systemd/system/sockets.target.wants/` and creates the
  `dbus.service` → `dbus-broker.service` alias; the login wrapper exports
  `DBUS_SESSION_BUS_ADDRESS=DBUS_SYSTEM_BUS_ADDRESS=unix:path=/run/dbus/system_bus_socket`
  for session children. Nothing is installed on the host.
- QEMU harness: staged actions with guest markers — Overview click → console
  marker `td-shell: overview open` → type g/Return; Super+S → console marker
  `td-settings: window up` → Space/Esc; then logout/login again.

### Verification (QEMU, not hardware)

- Full GNOME-free image: **42/42 checks PASS**, QEMU exit 0. New checks:
  `settings-window`, `settings-persist` (`settings: set animations=false
  saved=1`), `settings-config-file` (`/etc/tmos/td-shell.conf` contains
  `animations = false`), `dbus-socket`, `logind-active`, `dbus-system-bus`
  (`busctl --system list`).
  Evidence: `docs/td/evidence/qemu-settings-dbus-2026-12-15.log`,
  `/tmp/opencode/qemu-set-final/serial.log`.
- logind now starts (`New seat seat0`, `Started systemd-logind.service`) instead
  of failing without a bus.
- Negative control (login only): desktop/Settings/logout inputs absent → those
  checks FAIL, harness negative passes.
- M8 desktop image (no greeter/settings payload): 26 checks PASS (Settings and
  logout blocks skipped when the binaries/units are absent).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups (td-settings now 5 including the UI test),
  tool tests, desktop/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15f.json`.

### M status

- M5: Settings UI exists and persists toggles; shortcuts dispatched from config.
  Wi-Fi/Mouse backends and reboot persistence still open.
- M7: system D-Bus + logind are real; settingsd/trayd/portal are not yet
  started as session services (next step on top of this bus).
- Hardware AMD/Intel remains NOT RUN.

## TD M7 — settingsd/trayd/portal running on the dbus-broker bus (2026-12-15)

### Implemented in source

- `td-trayd` and `td-portal` accept `--bus ADDRESS` (in addition to
  socket-activated `--bus-fd N`): `td_dbus_connect()` performs the Unix
  connect + EXTERNAL auth, then Hello/RequestName as before. Idle service loops
  now poll the bus fd and `continue` on timeout instead of treating an idle
  read as an error (they previously exited after the first 5 s). Serve banners
  are flushed so the installed check can see them.
- `td-settingsd --serve --bus ADDRESS [--config P]`: connects, owns
  `th.tmos.TD.Settings1`, applies schema defaults and validates the store at
  start-up, then stays on the bus. (Get/Set method handling is the next M5
  slice; this makes the daemon a real peer.)
- `td-session --desktop` adds optional `settingsd`, `tray`, `portal`
  components after the panel, using `$DBUS_SESSION_BUS_ADDRESS`:
  `td-settingsd --serve --bus ...`, `td-trayd --serve --bus ... --max-calls
  100000000`, `td-portal --serve --bus ... --max-calls 100000000`. They are
  optional, so images without the payload or without a bus still boot.
- D-Bus policy `etc/dbus-1/system.d/th.tmos.TD.conf` (image glue) allows root to
  own `th.tmos.TD.Settings1`, `th.tmos.TD.Portal1`,
  `org.freedesktop.portal.Desktop` and `org.kde.StatusNotifierWatcher` on the
  system bus; the stock system policy denies arbitrary ownership.
- The installed check waits for `serve name=` markers from all three and
  verifies `org.freedesktop.portal.Desktop` is owned (`busctl --system list`).

### Verification (QEMU, not hardware)

- Full GNOME-free image: **46/46 checks PASS**, QEMU exit 0. New checks:
  `session-settingsd`, `session-trayd`, `session-portal`, `session-bus-names`;
  bus list shows `th.tmos.TD.Settings1`, `org.freedesktop.portal.Desktop`,
  `org.kde.StatusNotifierWatcher`. Evidence:
  `docs/td/evidence/qemu-m7-session-services-2026-12-15.log`,
  `/tmp/opencode/qemu-m7g/serial.log`.
- Negative control (login only) passes its harness guard.
- M8 desktop image (no services): 26 checks PASS (service block skipped).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15g.json`.

### Remaining M7 work

- Real tray icons/menu drawn on the panel; portal file-dialog UI wired to the
  shell; audio playback (ALSA path is probed but not driven by the session);
  clipboard/MPRIS panel integration. Hardware AMD/Intel still NOT RUN.

## TD M7 — tray icons on the panel + activate path (2026-12-15)

### Implemented in source

- `td-trayd`: `--state PATH` / `--cmd PATH` / `--seed-item SPEC`.
  - after registration changes it publishes one item spec per line to
    `/run/tmos/tray/items`;
  - the idle poll loop reads `/run/tmos/tray/cmd` (`activate|menu|close SPEC`),
    dispatches Activate/ContextMenu to real StatusNotifierItems through the
    existing `tray_dispatch_action()` path, removes closed items, republishes.
  - `:seed/StatusNotifierItem` is a built-in indicator used by the image until
    a real app registers one (dispatch is simulated for it).
- `td-session --desktop` starts trayd with the state/cmd paths + seed; the login
  wrapper creates `/run/tmos/tray`.
- `td-shell`: the top bar loads `/run/tmos/tray/items`, draws up to three 10×10
  tiles left of the clock, left click writes `activate <spec>`, right click
  writes `menu <spec>`, and logs `tray: activate spec=...`.
- QEMU harness: `[desk] tray ready` → QMP click at (990,12); the guest check
  requires `tray-state` (published seed) and `tray-activate` (panel command
  reached trayd).

### Verification (QEMU, not hardware)

- Full GNOME-free image: **48/48 checks PASS**, QEMU exit 0. New:
  `tray-state`, `tray-activate`; existing session/settings/dbus/login/logout
  checks remain green. Evidence:
  `docs/td/evidence/qemu-tray-2026-12-15.log`,
  `/tmp/opencode/qemu-tray/serial.log`.
- Negative control: no panel click → tray/input/settings checks FAIL as
  designed; harness guard passes.
- M8 desktop image (no tray payload): 26 checks PASS (tray block skipped).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15h.json`.

### Remaining M7

- Real icon-theme icons and a drawn popup menu (today the menu request is sent
  to the item), portal FileChooser dialog UI in the shell, audio playback,
  clipboard/MPRIS panel wiring. Hardware is still NOT RUN.

## TD M7 — portal FileChooser dialog in the shell (2026-12-15)

### Implemented in source

- `td-portal --serve` with `TD_PORTAL_DIALOG=1` (set by the session plan):
  a frontend `org.freedesktop.portal.FileChooser.OpenFile` still replies with
  the request handle, then writes
  `/run/tmos/portal/request` (`request=`, `title=`, `dir=/run/tmos/portal/files`)
  instead of sending an empty Response. The idle loop polls
  `/run/tmos/portal/response` (`request=`, `path=` or `cancel=1`), builds the
  FileChooser Response with `file://<path>` (or cancelled) and emits
  `org.freedesktop.portal.Request.Response`.
- `td-shell`: a hidden full-screen OVERLAY layer (`td-shell-portal-dialog`)
  polls the request file every 400 ms, lists up to 8 entries of the request
  directory, and answers with Enter/Space (current row), pointer click, Up/Down
  selection, or Esc (cancel). It writes the response file and hides. Logs
  `portal: dialog open`, `portal: select path=...`, `portal: cancel`.
- QEMU check: creates `/run/tmos/portal/files/td-open-target.txt`, makes a real
  `busctl --system call ... FileChooser.OpenFile ssa{sv}` call, waits for the
  dialog, prints `[desk] portal ready`, then the host sends Return; the check
  requires `portal: select path=`, `td-portal: dialog select`, i.e. the full
  selection round-trip back to `Request.Response`.

### Verification (QEMU, not hardware)

- Full GNOME-free image: **51/51 checks PASS**, QEMU exit 0. New:
  `portal-dialog`, `portal-select`, `portal-response`.
  Evidence: `docs/td/evidence/qemu-portal-dialog-2026-12-15.log`,
  `/tmp/opencode/qemu-pdlg/serial.log`.
- Negative control (no dialog acceptance): portal/input/settings checks FAIL as
  designed; harness negative passes.
- M8 desktop image (no portal payload): 26 checks PASS (portal block skipped).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15i.json`.

### Remaining M7

- Multi-select/filters/multi-directory browsing in the dialog, real tray
  icon-theme icons and a drawn popup menu, audio playback, clipboard/MPRIS
  panel. Hardware remains NOT RUN.

## TD M7 — multi-select FileChooser + drawn tray menu (2026-12-15)

### Implemented in source

- Portal FileChooser multi-select: `td-portal` reads the `multiple` option and
  writes it into the dialog request; `td-shell` marks rows with Space/click,
  and the response carries one `path=` line per marked file; `td-portal` builds
  the Response with all `file://` URIs (`uris=N`) and logs it.
- Tray popup menu: right-clicking a tray tile opens a drawn OVERLAY menu
  (`td-shell-tray-menu`, 160×72, top-right) with **ACTIVATE** and **CLOSE**
  rows; clicking a row writes the corresponding command to td-trayd, Esc
  closes it. Left click still activates directly.
- QEMU check: second `FileChooser.OpenFile` call with `multiple=true 2` files
  selected via QMP (Space/Down/Space/Return) must produce `uris=2`; tray
  right-click must open the menu and CLOSE must reach td-trayd
  (`tray: close spec=`).
- `TimeoutStartSec` for the installed check raised to 480 s (the negative run
  now exercises many timeout paths).

### Verification (QEMU, not hardware)

- Full GNOME-free image: **54/54 checks PASS**, QEMU exit 0. New:
  `portal-multi`, `tray-menu`, `tray-menu-close`; all prior checks green.
  Evidence: `docs/td/evidence/qemu-multiselect-tray-menu-2026-12-15.log`,
  `/tmp/opencode/qemu-tmenu4/serial.log`.
- Negative control passes the harness guard (input checks fail as designed).
- M8 desktop image: 26 checks PASS (skips payload-specific blocks).
- Base `m8-boot --skip-negative`: 48 checks PASS.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15j.json`.

### Remaining M7

- File type filters and multi-directory browsing; real icon-theme tray icons
  and full DBusMenu layout; audio playback; clipboard/MPRIS panel. Hardware
  remains NOT RUN.

## TD M7 — portal multi-directory browsing (2026-12-15)

### Implemented in source

- `td-shell` FileChooser overlay now lists `..` plus subdirectories (trailing
  `/`, muted colour). Clicking a directory or pressing Enter/Space on it
  navigates (`portal: navigate dir=...`), while files keep single/multi select.
  The initial selection is the first non-directory so keyboard Enter does not
  land on `..`.
- Multiple selections are confirmed with Enter (Space/click toggles marks);
  Enter on a directory navigates instead of responding.
- `td-portal` now calls the dialog response poll on **every** loop iteration,
  not only when the bus is idle (a busy bus could starve the file-based
  response); the check allows 90 s for the nested selection to complete.
- The installed check raises `TimeoutStartSec` to 900 s (negative runs traverse
  many timeout paths) and the negative gate uses a 700 s QEMU timeout.

### Verification (QEMU, not hardware)

- Full GNOME-free image: **56/56 checks PASS**, QEMU exit 0. New:
  `portal-navigate` (entered `sub/`) and `portal-nested` (Response for
  `/run/tmos/portal/files/sub/nested.txt`); existing multi-select and tray
  menu checks remain green. Evidence:
  `docs/td/evidence/qemu-portal-multidir-2026-12-15.log`,
  `/tmp/opencode/qemu-dir11/serial.log`.
- Negative control passes its harness guard.
- M8 desktop image: 26 checks PASS; base `m8-boot --skip-negative`: 48 checks.
- In-memory `qemu-m1-guest`: 11/11 gates PASS.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15k.json`.

### Remaining M7

- File-type filters (`filters` option) in the dialog, icon-theme tray icons and
  full DBusMenu layout, audio playback, clipboard/MPRIS panel. Hardware remains
  NOT RUN.

## TD M7 — portal FileChooser file-type filters (2026-12-15)

### Implemented in source

- `libtd-dbus` parses the standard `filters` option `a(sa{sv})` into
  `td_portal_options.filters` (space/pipe-joined `glob` values) and exposes
  `td_portal_options_filters()`. `ay` options (e.g. `current_folder`) are
  skipped instead of failing the whole call.
- Fixed two real parser bugs found by the new unit test:
  `td_dbus_r_variant_header()` was called with an 8-byte signature buffer, so
  `a(sa{sv})` (9 bytes) failed the call; and `opts->filters` was never reset
  between parses, so the first glob landed after stale bytes. Both fixed;
  `test-portal.c` now builds single and double filter bodies with the writer
  and asserts `*.txt` / `*.txt|*.md`.
- `td-portal` forwards `filters=` in the dialog request.
- `td-shell` parses `filters=` and applies `fnmatch(3)` per `|`-separated glob
  to files (directories are always listed); logs
  `portal: filter=*.txt dir=... files=N`.
- QEMU check: a real `FileChooser.OpenFile` call with
  `filters a(sa{sv}) 1 "Text files" 1 "glob" s "*.txt"` must show the filter
  in the dialog and return a Response after accept.

### Verification (QEMU + unit, not hardware)

- Full GNOME-free image: **58/58 checks PASS**, QEMU exit 0. New:
  `portal-filters`, `portal-filter-response`; all prior checks green.
  Evidence: `docs/td/evidence/qemu-portal-filters-2026-12-15.log`,
  `/tmp/opencode/qemu-filter2/serial.log`.
- `test-portal` (libtd-dbus) covers the filters parser: single/multiple globs.
- Negative control passes the harness guard; M8 desktop 26 checks; base
  `m8-boot --skip-negative` 48 checks; in-memory `qemu-m1-guest` 11/11.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15l.json`.

### Remaining M7

- Icon-theme tray icons + full DBusMenu layout, audio playback/OSD,
  clipboard/MPRIS panel. Hardware remains NOT RUN.

## TD M7 — media keys -> audio mixer model -> OSD (2026-12-15)

### Implemented in source

- `td-shell` creates a `td_audio_mixer` model (Master 0..100 at 50, routed) and
  a `td_osd` at start-up. Media keycodes 113 (mute), 114/115 (volume) and
  224/225 (brightness) are handled before all other keys:
  `td_audio_handle_media_key(..., ctl_path=NULL)` updates the model and returns
  level/muted; brightness uses `td_osd_step`.
- New bottom-centre OVERLAY layer `td-shell-osd` (240×54, margin 48) draws the
  kind + percentage and an accent bar; it maps on a key, repaints per update,
  and auto-hides through `td_osd_tick` in the main loop (2 s). Logs
  `osd: volume key=... level=... muted=...`, `osd: mute key=...`,
  `osd: brightness ...`, `osd: hide`.
- QEMU gate: `[desk] audio ready` → QMP `volumeup`, `volumeup`, `audiomute`
  (QEMU's qcode is `audiomute`, not `mute`); check requires `audio-osd` and
  `audio-mute`.
- No ALSA control card is written yet (`ctl_path` is NULL) and the image has no
  `/dev/snd`; real playback remains hardware work.

### Verification (QEMU, not hardware)

- Full GNOME-free image: **60/60 checks PASS**, QEMU exit 0. New:
  `audio-osd` (`osd: volume key=115 level=60`), `audio-mute`
  (`osd: mute key=113 muted=1`). Evidence:
  `docs/td/evidence/qemu-audio-osd-2026-12-15.log`,
  `/tmp/opencode/qemu-audio3/serial.log`.
- Negative control passes the harness guard; M8 desktop image 28 checks; base
  `m8-boot --skip-negative` 48 checks; in-memory `qemu-m1-guest` 11/11.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15m.json`.

### Remaining M7

- Real ALSA playback/control writes on hardware, icon-theme tray icons + full
  DBusMenu, clipboard/MPRIS panel. Hardware remains NOT RUN.

## TD M7 — MPRIS panel control (2026-12-15)

### Implemented in source

- `td-trayd` accepts `--mpris-state`, `--mpris-cmd` and
  `--seed-mpris NAME:STATUS:TITLE`. With a seed it creates a demo
  `td_mpris_player`, publishes `name=`, `status=`, `title=` to
  `/run/tmos/mpris/state`, and applies panel commands from
  `/run/tmos/mpris/cmd` (`playpause` toggles playing/paused, `stop`), then
  republishes and logs `td-trayd: mpris cmd=... status=...`.
- `td-shell` reads the state every paint, draws an 8px status dot (accent =
  playing, grey = paused, dark = stopped) plus an 18-char truncated title left
  of the tray tiles, and a click in that region writes `playpause` and logs
  `mpris: playpause title=...`.
- `td-session --desktop` starts trayd with the MPRIS paths and the demo player
  `TD-Player:playing:Song One`; the login wrapper creates `/run/tmos/mpris`.
- QEMU gate: `[desk] mpris ready` → QMP click at (840,12); checks require
  `mpris-state`, `mpris-toggle`, `mpris-paused` (state file flips to paused).

### Verification (QEMU, not hardware)

- Full GNOME-free image: **63/63 checks PASS**, QEMU exit 0. New:
  `mpris-state`, `mpris-toggle` (`td-trayd: mpris cmd=playpause status=paused`),
  `mpris-paused`. Evidence: `docs/td/evidence/qemu-mpris-2026-12-15.log`,
  `/tmp/opencode/qemu-mpris/serial.log`.
- Negative control passes the harness guard; M8 desktop image 28 checks; base
  `m8-boot --skip-negative` 48 checks; in-memory `qemu-m1-guest` 11/11.
- `make verify`: 27 module groups + tool/compose/deps PASS.
- `make acceptance` → 12/12 gates;
  `docs/td/evidence/acceptance-2026-12-15n.json`.

### Remaining M7

- Discover real MPRIS players on the bus (currently a seeded demo player),
  real ALSA playback, icon-theme tray icons + full DBusMenu, clipboard panel.
  Hardware remains NOT RUN.

## Decision D12 — single account only (2026-12-15)

- User instruction: "ให้ account 1 only ไม่ต้องมี multi[ -account] แก้แผน".
- Amended `docs/tmos-desktop-c-only-plan-2026-12-10.md` (D12): exactly one
  account; no multi-account / switch-user. The greeter shows one account and
  logout returns to the greeter to log the same account back in.
- M6 DoD updated: logout→greeter→login (single account) is the requirement;
  multi-account switching is out of scope. `td-greeter` contract note updated.
- Implementation already matches: the image's demo account `td` is the only
  greeter row, and the logout→greeter→re-login round-trip is verified in the
  QEMU desktop gate; no user enumeration/switch code is planned.

## M3 slice 24 — per-window workspace visibility (2026-12-15)

- User asked what a workspace is and the plan requires real switching, so the
  compositor now hides windows that belong to another workspace instead of
  only changing an index.
- `libtd-wayland`: per-window `workspace` + server `active_workspace`
  (`TD_WL_MAX_WORKSPACES` = 8); new API `td_wl_server_set_active_workspace`,
  `td_wl_server_window_workspace`, `td_wl_server_window_set_workspace`,
  `td_wl_server_visible_window_count`; `td_wl_window_info` carries
  `workspace`/`visible`.
- Hidden windows are skipped by GPU compositing, hit-testing and focus; a
  switch moves focus to the top-most window of the new workspace (or none).
- `td-compositor` workspace command drives the Wayland server and publishes
  `active`/`count`/`visible` in `/run/tmos/workspace/state` and the log line
  `workspace: active=N visible=M`.
- New fixture `libtd-wayland/tests/test-wayland-workspace.c` covers hide/show,
  hit test, focus drop and bounds (module suite 40/40). QEMU gate adds
  `workspace-visibility` next to `workspace-switch`.
- Post-D13 full-image gate (screenshot removed) was green at **70 checks**
  before this slice; with `workspace-visibility` added the full-image gate is
  green at **71/71 checks** (`docs/td/evidence/qemu-workspace-2026-12-15.log`).
  The remaining negative/m8/m1/acceptance chain is running.
- Still open for M3: moving windows between workspaces from the UI, and wiring
  alt-tab/snap/maximize into the `--serve` event loop.

## Verification chain round 2 — fixes found by the first full chain (2026-12-15)

- The first chained run reported `neg=2` with a bash syntax error at
  `qemu-m8-desktop.sh` line 320: the harness script was edited **while the
  negative QEMU run was executing it**, so bash resumed at a shifted file
  offset.  Process rule: never edit `tools/*.sh` while a QEMU gate is running.
- `make m8-desktop` failed `workspace-switch` / `workspace-visibility`: the
  minimal M8 image has no `td-desktop-login` helper creating runtime dirs, so
  the shell's workspace command file could not be written.  `td-shell` now
  `mkdir("/run/tmos/workspace")` before writing the command (the full image
  already created it).
- The new `audio-output` gate is now conditional on `/dev/snd` existing, so
  the minimal desktop image skips it while the full image (intel-hda staged)
  and real hardware must pass it.
- `td-trayd --audio-play` retries the `/dev/snd` scan for ~3 s because the HDA
  codec probes asynchronously.
- m8-boot (48/48 baseline), m1 guest gate and `make acceptance` (12/12 gates,
  hardware NOT RUN) passed in the first chain; they are rerun after the fixes.

## Real ALSA output in QEMU — AC97 (2026-12-15)

- Intel HDA emulation was unusable with the guest kernel: `pc`+`intel-hda`,
  `q35`+`ich9-intel-hda`, `hda-duplex` and `hda-output` all logged
  `snd_hda_intel: Cannot probe codecs, giving up` (STATESTS never set), with
  and without `probe_mask=1`.
- Switched the QEMU audio device to AC97 (`-device AC97,audiodev=snd0
  -audiodev none,id=snd0`) and stage `snd_intel8x0` + `snd-ac97-codec` +
  `ac97_bus` (+ `snd-pcm`, which modprobe hides behind an `install` rule).
- `td-trayd --audio-play` opens `/dev/snd/pcmC0D0p`, writes a 440 Hz S16_LE
  tone (4800 frames) and publishes `/run/tmos/audio/playback`.
- The full image now carries `/etc/tmos/expect-audio`, so the desktop gate
  requires `audio-output` there (the minimal M8 image skips it).
- Evidence: `docs/td/evidence/qemu-audio-workspace-2026-12-15.log` —
  **72/72 desktop checks passed**, `audio: play pcm=/dev/snd/pcmC0D0p
  frames=4800 rc=0`, `workspace: active=1 visible=0`.
- The rest of the chain (negative, m8-desktop, m8-boot, m1, acceptance) is
  rerunning after this change.

## Decision D14 — English-only UI, Thai only in the keyboard (2026-12-16)

- User instruction: keep reports short in English; "เอาระบบภาษาไทยในระบบออก
  เหลือแค่ใน keyboard".
- Removed the Settings "Language (EN/TH)" row, the shell `TD_LANG`/config
  language wiring, the Thai bitmap glyph table/generator and its bitmap tests.
  The Overview title is the static English string again.
- Thai remains only as a keyboard layout (`td-config` kbd en/th + Ctrl+Space).
- Plan N2 amended; `td-i18n` stays in libtd-widget as an unused data table.

## Verification chain green after D14 (2026-12-16)

- Removed the leftover `dbg:` stderr prints from `td-shell`.
- Full chain on the English-only tree:
  - `make` → 27 modules; `make verify` → M0 gate passed (33 artifacts).
  - `make m8-desktop` → 36/36 desktop checks.
  - Full GNOME-free image → **72/72 desktop checks** (workspace visibility,
    polkit prompt/response/body, real ALSA `pcmC0D0p frames=4800 rc=0`).
  - Negative control → failed as designed (no injected input).
  - `m8-boot-test --skip-negative` → PASS (boot only).
  - `qemu-m1-guest.sh` → rc=0.
  - `make acceptance` → 12/12 gates, installed-desktop pass, hardware NOT RUN.
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16.log`.
- A confirmation run (clean build after the debug-print removal) is in flight.
- Still open: tray DBusMenu/icon-theme, real MPRIS discovery, TMB DRM/EME,
  TMS broker, official USB image; AMD/N100 hardware NOT RUN.

## MPRIS discovery + full chain 73/73 (2026-12-16)

- `td-trayd --discover-mpris`: `org.freedesktop.DBus.ListNames` →
  `org.mpris.MediaPlayer2.*` → `Properties.GetAll` per player, tracked through
  `NameOwnerChanged` (appear/lost).  Adds players to the registry/panel model.
- Fixture `td-trayd/tests/test-trayd-mpris-discover.c` (mock bus, answers by
  member name): PASS — `mpris discover name=...`,
  `mpris discover players=1 active=...`.  td-trayd suite 7/7.
- Session plan runs `td-trayd --audio-play --discover-mpris --serve ...`.
- QEMU gate adds `mpris-discover`; on the real dbus-broker it reports
  `players=0 active=-` (no player installed), proving ListNames ran.
- Chain: build OK, m8-desktop 36/36, full image **73/73**, negative designed
  fail, m8-boot PASS, acceptance 12/12 (hardware NOT RUN).
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16-mpris.log`.
- Next open: tray DBusMenu live wiring/icon theme (needs an image decoder
  decision for real theme icons), TMB DRM/EME, TMS broker, USB image.

## Live tray menus + symbolic tray icons (2026-12-16)

- Live DBusMenu: `td-trayd` remembers each item's bus name + menu path, writes
  the real rows to `/run/tmos/tray/menu`, and forwards runtime
  `menu-click <menu-id> <item-id>` as `com.canonical.dbusmenu.Event(clicked)`.
  `td-shell` loads those rows for the popup and draws the real labels (embedded
  Activate/Close remains the fallback).  Fixture extends `test-trayd-serve`
  (published rows for `:1.77`, Open/Mute) — PASS.
- Symbolic tray icons (no bitmap decoder): `td_tray_icon_symbol()` maps theme
  icon names to symbols; `td-trayd` publishes `spec|id|icon|status`; the shell
  draws 16x16 wifi/speaker/battery/chat/terminal/download/app glyphs.
  libtd-widget 41/41, td-shell 37/37.
- r8 chain (live menus only): build OK, m8-desktop 36/36, full image 73/73,
  negative designed fail, acceptance pass.
- r9 chain (menus + symbolic icons): build OK, m8-desktop 36/36, full image
  73/73, negative designed fail, acceptance pass
  (`docs/td/evidence/qemu-chain-2026-12-16-tray.log`).
- r10 adds a `tray-symbols` gate check (state has icon field + panel parsed it)
  and reruns the chain.
- Real PNG/SVG icon-theme bitmaps still need an image-decoder dependency
  decision from the user.

## D15 — symbolic tray icons, single Close menu, TMS broker status (2026-12-16)

- User decision: do not add an icon-theme package, and do not map icon names
  to symbolic glyphs.  The tray tile shows the app's own tile (a square with
  the first letter of the app title); the tray publishes
  `spec|id|icon|title|status`.
- Right-click tray menu simplified to a single **CLOSE** row (no Activate, no
  DBusMenu rows in the panel); the tray model still publishes live dbusmenu
  rows for future use.
- TMS DRM/KMS broker built (`tools/td-tms-kms.sh`: broker + client) and
  installed into the full image with its unit + polkit policy.
- QEMU finding: `tms-kms-client --list` is rejected by the broker because TD's
  session is a system unit with no logind Wayland session
  ("Caller is not in the active, unlocked local Wayland session").  The gate
  now passes only when the broker is active and enforcing that policy, and
  logs the denial; making TD a logind session is the next design step.

## r14 — 75/75 with single Close menu + TMS broker (2026-12-16)

- Full image: **75/75 desktop checks** (`tray-symbols` moved before the menu
  actions, `tms-kms-broker` passes because the broker is active and enforces
  its logind-session policy; the check records the denial instead of faking a
  display list).
- Right-click tray menu is a single **CLOSE** row; QMP clicks it and the shell
  sends `close <spec>` to td-trayd.
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16-tms-close.log`.
- Next tree (r15) changes the tray tile to the app-letter tile
  (`spec|id|icon|title|status`) and must be re-gated.

## r16 — UI fixes gated green (2026-12-16)

- Text colour bug fixed: `td_bitmap_text_draw` now takes 0xAARRGGBB (matching
  the rest of the shell); accent text is orange instead of pink/translucent.
- New gradient wallpaper (no random stars / clipped logo).
- Overview redesign: centred 44x44 icon tile + centred label + accent ring.
- `td-settings`: event loop rewritten (no hand-rolled prepare_read/cancel_read),
  window 520x560 with a border; manual capture shows it stays open (no ABRT).
- Full r16 chain: build OK, m8-desktop 36/36, full image **75/75**, negative
  designed fail, m8-boot PASS, m1 rc=0, acceptance 12/12 (hardware NOT RUN).
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16-ui.log`.
- USB: payload resolved; live-root needs the patched Plymouth plugin (host
  package approval or skip-splash decision pending).  TMS broker still needs a
  logind Wayland session for TD.

## Correction — TMB DRM is implemented, not missing (2026-12-16)

- `App/TMB/TMB_PENDING.md` records that the TMB (Chromium) build bundles the
  Widevine CDM 4.10.3112.0, enables EME/proprietary codecs and the required
  ffmpeg branding; the earlier TD notes that called TMB DRM "unimplemented"
  were wrong.
- Real status: DRM/EME is built into TMB; what is still missing is a TD/QEMU
  playback test (and the hardware test on AMD/Intel).  No DRM implementation
  work belongs in TD itself.

## TMS broker now authorizes TD (systemd-pam + td-login) — 2026-12-16

- Added `systemd-pam` to the TD full-image package list (and the official
  installed-system manifest) so `pam_systemd.so` exists.
- `td-login` opens a PAM/logind session with XDG_SESSION_TYPE=wayland around
  `td-session`; the image installs `/etc/pam.d/tmos-session`.
- pam4 QEMU run: 75/75 checks and `tms-kms-client --list` is now answered by
  the broker (`{"backend":"drm-kms","displays":[`) instead of being rejected
  with "not in the active, unlocked local Wayland session".
- In QEMU the display array is empty because the broker filters AMD/Intel
  cards and the VM exposes virtio-gpu (`cards=0`); on AMD/Intel hardware it
  will list the real connector.
- Builder fix: the RPM cache now carries a hash of the package-root list, so a
  newly added root (like systemd-pam) triggers a refresh instead of silently
  reusing the old set.
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16-pam-session.log`.

## r18 — launch UX + builder cache + TMS session (2026-12-16)

- Overview TM* entries are detected as installed background services (PATH
  lookup) and show "<name>: background service" instead of a silent spawn;
  missing binaries still take the failed-launch path.
- r18 chain: build OK, m8-desktop 36/36, full image **75/75**
  (`launch: no-gui td-tmgit`), negative designed fail, acceptance 12/12.
- Evidence: `docs/td/evidence/qemu-chain-2026-12-16-r18.log`.
- Official USB build still needs `App/TMC/src/index.js` (pipeline aborts at the
  TMC bundle step); an older 2026-12-10 image exists.

## td-terminal investigation (2026-12-16)

- Implemented a PTY terminal client (xdg-toplevel + wl_shm + bitmap text) and
  wired a TERMINAL card into Overview; it launches but never maps.
- Tracing shows it reaches `globals bound`, `surface created`,
  `xdg_surface created`, `toplevel created`, `committed; roundtrip` and then
  blocks: no `xs configure`/`top configure` is dispatched.  TD sends configure
  from `td_wl_xdg_on_commit` on the first commit, so the missing piece is on the
  client/compositor handshake, not the image.
- Decision for now: revert the TERMINAL seed and the image install so the
  verified 75/75 tree stays clean; the module source stays in the tree for a
  later focused fix (each QEMU iteration costs ~5 min).

## Terminal handshake trace + decision (2026-12-16)

- Compositor trace proves the server DOES run the xdg first-commit path for the
  terminal surface (`xdg: first commit built=1 had=0 top=1`) and sends the
  configure, yet the client never dispatches `xs configure` (blocks in the
  post-commit roundtrip).  The client-side cause remains unidentified after
  several cycles (each QEMU iteration ~5 min).
- Decision: drop the TERMINAL card and its image install again so the verified
  tree stays at 75/75; `modules/td-terminal` remains in the tree for a later
  focused fix (the roundtrip/callback path is the suspect).
- Removed the temporary compositor debug print.
