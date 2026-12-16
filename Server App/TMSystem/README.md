# TMSystem (Time Mini System)

> A zero-dependency web control panel for Linux servers featuring safe file management, boot-time startup commands in persistent tmux sessions, and absorbed web terminal access via TMT (*Time Mini Terminal*).

---

## ⚠️ Security Notice: No Authentication By Design

**TMSystem contains NO built-in authentication.**

By default, TMSystem binds strictly to `127.0.0.1` (loopback only).

Any user or process capable of opening a connection to TMSystem's port has full authority to:
- **Browse, upload, rename, and delete files** within `FILES_ROOT`.
- **Configure persistent startup commands** that execute at machine boot.
- **Access an interactive Linux shell** as the user running the TMSystem process via the integrated `/terminal`.

### If You Expose TMSystem Beyond `localhost`:
1. **Never expose TMSystem directly to the public Internet.**
2. Secure the access path using one of the following:
   - **VPN / Overlay Network:** Tailscale, WireGuard, or NetBird.
   - **SSH Port Forwarding / Tunnel:** `ssh -L 8005:127.0.0.1:8005 user@server`
   - **Authenticated Reverse Proxy:** Nginx, Caddy, or Traefik with TLS and external authentication (OAuth2 / OIDC proxy, Authelia, Cloudflare Access, or HTTP Basic Auth).
3. To bind a non-loopback network interface, you must explicitly set `ALLOW_REMOTE=1`. If TMSystem is behind a reverse proxy using a custom domain name, add that domain to `ALLOWED_HOSTS`.

---

## Requirements

- **Linux Operating System** (x86_64, aarch64, or armv7)
- **Node.js 22 LTS or newer** (tested on Node.js 22; minimum 20.x)
- **tmux ≥ 3.0** (required for startup commands)
- **C compiler (`cc` / `gcc` / `clang`)** (used to build TMT's native PTY helper binary)

### Zero Dependencies — No Install Step
TMSystem is built strictly with Node.js built-in standard libraries (`node:http`, `node:fs`, `node:crypto`, `node:child_process`, `node:stream`). There is **no `node_modules` directory**, no `npm install` step, and no frontend bundler or build tool.

---

## Quick Start

Clone or copy the repository onto your server:

```bash
cd TMSystem

# Start TMSystem (binds 127.0.0.1:8005)
npm start
# or directly:
node server/index.js
```

Open your browser to:
[http://127.0.0.1:8005](http://127.0.0.1:8005)

---

## Architecture & Features

### 1. File Manager (`#files`)
- Browse files and directories in `FILES_ROOT` with natural sorting (directories first).
- Drag-and-drop file and directory uploads with recursive folder structure preservation.
- Four-call chunkless streaming upload protocol (`POST /api/uploads` → 4-way parallel `PUT` raw streams → `POST commit` with conflict detection).
- Overwrite protection: prompts confirmation before replacing existing files.
- Atomic rename and recursive delete operations with path-jail isolation.

### 2. Startup Commands (`#startup`)
- Configure persistent commands that start automatically when the system boots.
- Each command runs in its own dedicated tmux session named `tm-st-<id>` inside a private tmux server socket (`-L tmsystem`).
- View last 200 lines of read-only output snapshots directly in the UI.
- Direct terminal attach chip provided for standard shell access: `tmux -L tmsystem attach -t tm-st-<id>`.
- One-click **"Open in terminal ↗"** opens a live web terminal pre-attached to the command's session.

### 3. Integrated Terminal (`/terminal`)
- Directly contains and runs absorbed **TMT** (*Time Mini Terminal*).
- Spawns as a detached background service on `127.0.0.1:8655` (`TMT_URL`) and persists across TMSystem restarts.
- Streams live terminal input, resize events, and SSE output through TMSystem's `/tmt/*` proxy with allow-listed routing and header filtering.

---

## Configuration

Configuration is supplied via environment variables:

| Variable | Default | Description |
|---|---|---|
| `PORT` | `8005` | HTTP listen port. |
| `HOST` | `127.0.0.1` | Network bind address. Binding a non-loopback IP requires `ALLOW_REMOTE=1`. |
| `ALLOW_REMOTE` | *(unset)* | Must be set to `1` to authorize binding a non-loopback host. |
| `ALLOWED_HOSTS` | *(empty)* | Comma- or space-separated list of additional allowed `Host` header values (e.g. `panel.example.com`). |
| `TRUST_PROXY` | *(unset)* | Set to `1` to read client IP from `X-Forwarded-For` in the audit log. |
| `DATA_DIR` | `./data` | Directory storing `startup.json`, `audit.log`, `tmux.conf`, and `tmt/` state. |
| `FILES_ROOT` | `/` | Root directory managed by the File Manager. |
| `SHELL_BIN` | `$SHELL` or `/bin/bash` | Default shell binary for startup commands. |
| `TMUX_BIN` | `tmux` | Path to the tmux executable. |
| `TMT_URL` | `http://127.0.0.1:8656` | Base URL of the absorbed TMT backend. |
| `MAX_STARTUP` | `50` | Maximum number of startup entries allowed. |
| `MAX_FILE_MB` | `500` | Maximum size for an individual uploaded file (in MB). |
| `MAX_TOTAL_MB` | `2000` | Maximum aggregate upload size per upload session (in MB). |
| `MAX_FILES` | `5000` | Maximum number of files per upload session. |
| `UPLOAD_TTL_MIN` | `60` | Inactivity expiration time for staged upload sessions (in minutes). |

---

## Systemd Service Deployment

To run TMSystem as a persistent system service:

1. Create a dedicated system user:
   ```bash
   sudo useradd -r -s /bin/bash -d /opt/tmsystem tmsystem
   ```

2. Copy the project into `/opt/tmsystem` and assign ownership:
   ```bash
   sudo cp -r . /opt/tmsystem
   sudo chown -R tmsystem:tmsystem /opt/tmsystem
   ```

3. Install the systemd unit file from `deploy/tmsystem.service`:
   ```bash
   sudo cp deploy/tmsystem.service /etc/systemd/system/
   sudo systemctl daemon-reload
   sudo systemctl enable --now tmsystem
   ```

> [!IMPORTANT]
> The service file specifies `KillMode=process`. This ensures that when TMSystem restarts or updates, active tmux sessions and the background TMT terminal server are **preserved and not terminated**.

---

## Audit Logging & Log Rotation

Every mutating operation (upload, rename, delete, startup add/update/run/stop/remove) is appended as a JSON-lines entry to `<DATA_DIR>/audit.log`:

```json
{"ts":"2026-11-16T18:30:00.000Z","ip":"127.0.0.1","action":"upload","target":"servers","result":"ok","extra":{"files":2,"created":2,"overwritten":0}}
```

To rotate audit logs, create `/etc/logrotate.d/tmsystem`:
```
/var/lib/tmsystem/audit.log {
    weekly
    rotate 12
    compress
    missingok
    notifempty
    copytruncate
}
```

---

## Stopping the TMT Backend Manually

Because the TMT terminal backend runs as a detached child process to preserve active shell sessions across TMSystem restarts, stopping TMSystem does not kill the terminal backend.

To stop the TMT backend manually:
```bash
# Discover TMT PID
ps aux | grep "tmt/src/index.js"

# Kill by PID
kill <PID>
```

---

## Running Tests

Automated tests run with Node.js built-in test runner (`node:test`):

```bash
# Run all tests
npm test
# or
node --test test/*.test.js
```

---

## License

ISC License.
