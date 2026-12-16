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
| HTTP server on 127.0.0.1:8250 + web assets | `td-tmc-http.c` | done (server + static) |
| `/api/health` | `td-tmc-http.c` | done |
| `/api/apps` catalog | `td-tmc` apps model + desktop scan | done |
| `/api/launch` (spawn, terminal/managed) | `td-tmc-http.c` + `td-apps-spawn` | done |
| `/api/blacklist` get/set | `td-tmc-http.c` | done |
| `/api/mirrors` + `/api/mirrors/plan` | `td-tmc-http.c` + mirrors model | done |
| `/api/wallpapers` + desktop apply | `td-tmc-http.c` + wallpaper save | done |
| `/api/services` list/stop | `td-tmc-http.c` + services model | done |
| managed app lifecycle shell helpers | `td-tmc` state files | **gap**: verify parity of stop/kill semantics |
| wallpaper live preview / animated limits | `td-tmc` wallpaper model | **gap**: preview path not ported |
| DNF mirror selection UX quirks | C plan model | **gap**: verify the web UI against C responses |
| process identity / close plan | C process identity | **gap**: verify TMB launch hand-off |

Next concrete work: finish the three “gap” rows above, then run the TMC web UI
against `td-tmc` in QEMU and diff behaviour before deleting `App/TMC`.

## Remaining apps (checklists to be written after TMC)

TMT, TMF, TMG, TML, TMS, TMV — same format: routes/features, C module, status.