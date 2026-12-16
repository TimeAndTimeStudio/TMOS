# TM* app migration checklist (Node.js → C)

Status: in progress (2026-12-16). Node code stays until each app is ported 100 %
and its checklist is green in QEMU; only then are the Node sources removed.

Rules:
- TMB (Chromium) is out of scope (stays on its packed bundle).
- TMA stays as the shared browser/app tooling.
- One app at a time: fill the C gaps, run the app, compare behaviour, then delete.
- Every ported route/feature needs a C unit test or a CLI self-test.

## TMC (App/TMC → App/TD/modules/td-tmc)

| Node feature | C module | Status |
|---|---|---|
| HTTP server + static web assets | `td-tmc-http.c` | done (JSON API + path-safe static; unit serves 8650 = the TMA startup URL) |
| `/api/health` | `td-tmc-http.c` | done |
| `/api/apps` catalog | `td-tmc` apps model + desktop scan | done (crash on .desktop without trailing newline fixed; regression test) |
| `/api/launch` (spawn, terminal/managed) | `td-tmc-http.c` + `td-apps-spawn` | done |
| `/api/blacklist` get/set | `td-tmc-http.c` | done |
| `/api/mirrors` + `/api/mirrors/plan` | `td-tmc-http.c` + mirrors model | done |
| `/api/wallpapers` + desktop apply | `td-tmc-http.c` + wallpaper save | done |
| `/api/services` list/stop | `td-tmc-http.c` + services model | done |
| managed app lifecycle shell helpers | `td-tmc` state files | **gap**: verify parity of stop/kill semantics |
| wallpaper live preview / animated limits | `td-tmc` wallpaper model | **gap**: preview path not ported |
| DNF mirror selection UX quirks | C plan model | **gap**: verify the web UI against C responses |
| process identity / close plan | C process identity | **gap**: verify TMB launch hand-off |

Verified on the host (2026-12-16): `td-tmc --serve /usr/share/applications`
with `TD_TMC_WEB_DIR=<bundle>/web` answers `/` 200 (2718 B,
`<title>TMC · App Center</title>`), `/js/app.js` 200 (12692 B),
`/css/style.css` 200, `/wallpaper.html` `/dnf.html` `/servers.html` 200,
`/api/health|apps|blacklist|mirrors|wallpapers|services` 200, and
`/../state/...` 404 (traversal blocked). Remaining parity gap: the Node API
also returns `iconUrl` + `workingDirectory` and serves `/api/icons/<id>`
(native C returns 404 there, so the UI simply renders without icons).

Next concrete work: finish the three “gap” rows above, then diff the C
responses against Node field-by-field (icons/working directory first).

## Remaining apps (checklists to be written after TMC)

TMT, TMF, TMG, TML, TMS, TMV — same format: routes/features, C module, status.