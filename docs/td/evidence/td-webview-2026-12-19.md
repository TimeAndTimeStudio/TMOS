# td-web-view original-UI render — 2026-12-19

Local host test (no QEMU), original TMC HTML/CSS/JS, real `/api/apps` from the
legacy server:

```
TD_WEB_BASE=http://127.0.0.1:8650 \
LD_LIBRARY_PATH=<module build dirs> \
td-web-view --run --dump /tmp/tmc.ppm --title TMC App/TMC/web/index.html
```

OCR of the dump shows content from the original page and API:

```
WALLPAPERS        APP SERVERS        DNF MIRROR
CHATGPT ... DARKTABLE ... GNOME DISKS ... FEDORA MEDIA WRITER
```

- Arrow functions, template literals and async/await in the original `app.js`
  execute through the C engine.
- `fetch('/api/apps')` resolves through `TD_WEB_BASE`; the grid is populated.
- Screenshot: `td-webview-tmc-2026-12-19.png`.

The shell now launches `td-web-view` with the per-app base URL
(`TMC 8650`, `TMF 8254`, `TML 8257`, `TMS 8256`, `TMT 8252`, `TMV 8255`).

Still missing for the engine plan: flex/grid fidelity, `position`/`overflow`,
DOM event dispatch and the full QEMU gate.
