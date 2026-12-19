# Installer TUI display system — plan

Status: core implemented (2026-12-19)
Done: `installer/src/tui.c` (cell buffer/diff renderer/box/progress), every
wizard step draws a full-screen `TMOS SETUP` frame, `test-tui` passes.
Done: the wizard now uses `tui_screen_push/frame/pop`; `tui_list_draw` and
`tui_field_draw` exist with tests. Pending: field/list widgets are not yet used
for every wizard value and the progress FIFO protocol is not wired.
Scope: `installer/` (the TMOS text installer) and its console hand-off on the
live image.

## Problems to solve

1. The wizard is line-oriented. Previous steps scroll upward and boot messages
   (`[ OK ] Started ...`) can appear between prompts.
2. The progress screen is a separate alternate-screen UI, so the transition
   between wizard and progress is a mode switch rather than one screen stack.
3. Console ownership is implicit: the unit writes to `/dev/tty1` while systemd
   and getty also own that VT.
4. Rendering is direct `printf`; there is no cell model, so cursor position,
   clipping, redraw and testing are ad hoc.

## Goals

- One full-screen cell UI from the first prompt to the final result.
- Never show boot/systemd output inside the installer screen.
- Identical behaviour on VGA/fbcon and serial (`TTYPath=/dev/ttyS0`).
- Deterministic screens that can be snapshot-tested without a VM.
- No new runtime dependency on ncurses/newt; keep the static installer binary.

## Architecture

```
input source (tty fd / escape parser)
        |
     event queue
        |
  screen router (stack)  <── installer state machine
        |
  widget tree (list, text field, password, switch, progress, modal)
        |
  cell buffer (rows x cols, char + fg/bg/bold)
        |
  diff renderer -> terminal backend (ANSI/fbcon, serial)
```

### 1. Terminal backend

- `tui_term` detects size with `TIOCGWINSZ`, defaults to 80x25.
- Capabilities: colour, alternate screen, cursor visibility, bracketed paste.
- Writes only through one buffered writer; a single `tui_flush()` per frame.
- Backend variants: `ansi` (tty1, serial) and `dumb` (tests: plain rows).

### 2. Cell buffer + diff renderer

- 2D array of `{char32, fg, bg, attr}`.
- `tui_clear`, `tui_put`, `tui_text`, `tui_box`, `tui_fill`.
- Renderer compares the previous frame and emits cursor moves plus changed
  runs only; full repaint on resize.
- No scrolling: every screen is drawn at absolute coordinates. Old content
  cannot leak between steps.

### 3. Widgets

| Widget | Use |
|---|---|
| `list` | disk list, profile, graphics target |
| `field` | display name, username, hostname |
| `password` | password + confirm, masked |
| `switch` | Wi-Fi, Bluetooth, TMGit |
| `confirm` | `[Y] next / [r] re-enter / [b] back` |
| `progress` | 21 fixed stage rows, `TODO/RUN/DONE/FAIL` |
| `result` | success/failure + reboot prompt |

Each widget has `draw`, `handle(event)`, `validate`; focus is explicit.

### 4. Screen router

- `push(screen)` / `pop(result)` stack.
- Wizard screens push the next step; `back` pops with the stored value.
- Progress replaces the wizard frame, but the stack keeps the review screen so
  a failure can return to it if the user chooses.
- One owner of the terminal; no alternate-screen toggle between steps.

### 5. Progress protocol

- Do not parse child stdout for stage names.
- Installer writes `stage <id> <state>` lines to a FIFO (or `sd_notify`
  `STATUS=` plus a small state file).
- TUI reads the pipe in the event loop and repaints only the changed rows.
- Stage list is fixed at build time (same order as today's 21 steps).

### 6. Console ownership and boot-log hygiene

- Keep `TTYPath=/dev/tty1` (or ttyS0 for serial images) and
  `Conflicts=getty@tty1.service`.
- Keep `quiet loglevel=0 systemd.show_status=0 rd.systemd.show_status=0` on the
  live kernel command line.
- Wait (bounded, e.g. 20 s) for `systemctl is-system-running --wait`, then
  clear `\033[H\033[2J\033[3J` once before the first frame.
- Because the UI repaints absolute cells, later journal lines cannot corrupt
  the form; optionally redirect the unit's stdout/stderr to the journal, not
  the VT, once the TUI owns the tty.
- On exit: show cursor, leave alternate screen if used, restore the VT.

### 7. Testing

- Unit tests for cell buffer, diff output and widget validation.
- A PTY harness (`tests/test-installer-tui.cjs`) feeds keystrokes and compares
  the rendered rows with golden text frames.
- QEMU smoke reads the framebuffer screenshot and asserts that no `[ OK ]`
  string appears on the first wizard screen.
- Serial run (`TT_SERIAL_CONSOLE=1`) uses the same frames at 80x24.

## Migration steps

1. Add `tui_term`, `tui_cell`, `tui_render` and a `--tui-selftest` mode.
2. Port the review screen as the first absolute screen; compare against today.
3. Port disk/profile/graphics/identity/password screens to widgets.
4. Port progress to the stage protocol; delete the alternate-screen switch.
5. Add the bounded boot-settle wait and console clear.
6. Add PTY golden tests and the QEMU `[ OK ]` assertion.
7. Remove the old `ui_printf` wizard paths once all screens are ported.

## Non-goals

- Mouse support.
- Theming beyond the current box/colour palette.
- Replacing the shell-based install body; the TUI only renders state.