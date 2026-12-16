// TMGit — test helpers: real server on an ephemeral port, temp DATA_DIR,
// real Git repositories, no mocks.
import { spawn } from "node:child_process";
import fs from "node:fs/promises";
import os from "node:os";
import path from "node:path";
import net from "node:net";
import { fileURLToPath } from "node:url";

export const ROOT = path.resolve(path.dirname(fileURLToPath(import.meta.url)), "..");

function freePort() {
  return 20000 + Math.floor(Math.random() * 20000);
}

/** Start `server/index.js` with its own (or a supplied) data directory. */
export async function startServer(opts = {}) {
  const dataDir = opts.dataDir ?? (await fs.mkdtemp(path.join(os.tmpdir(), "tmgit-test-")));
  await fs.mkdir(path.join(dataDir, "repos"), { recursive: true });
  const port = freePort();
  const child = spawn(process.execPath, [path.join(ROOT, "server", "index.js")], {
    cwd: ROOT,
    env: { ...process.env, PORT: String(port), DATA_DIR: dataDir },
    stdio: ["ignore", "pipe", "pipe"],
  });

  const base = `http://127.0.0.1:${port}`;
  let stderr = "";
  child.stderr.on("data", (d) => {
    stderr += d;
  });

  const ready = await new Promise((resolve, reject) => {
    const timer = setTimeout(() => reject(new Error(`server did not start: ${stderr}`)), 15000);
    child.stdout.on("data", (d) => {
      if (String(d).includes("TMGit running")) {
        clearTimeout(timer);
        resolve();
      }
    });
    child.on("exit", (code) => {
      clearTimeout(timer);
      reject(new Error(`server exited with ${code}: ${stderr}`));
    });
  });
  await ready;

  return {
    base,
    port,
    dataDir,
    reposDir: path.join(dataDir, "repos"),
    tmpDir: path.join(dataDir, "tmp"),
    child,
    async stop({ keepData = false } = {}) {
      child.removeAllListeners("exit");
      child.kill("SIGKILL");
      if (!keepData) await fs.rm(dataDir, { recursive: true, force: true }).catch(() => {});
    },
  };
}

export async function get(base, urlPath, headers = {}) {
  const res = await fetch(`${base}${urlPath}`, { headers: { Accept: "application/json", ...headers } });
  const text = await res.text();
  let body = null;
  try {
    body = text ? JSON.parse(text) : null;
  } catch {
    body = text;
  }
  return { status: res.status, body, headers: res.headers };
}

export async function post(base, urlPath, body, headers = {}) {
  const res = await fetch(`${base}${urlPath}`, {
    method: "POST",
    headers: {
      Accept: "application/json",
      "X-TMGit-Request": "1",
      ...(body === undefined ? {} : { "Content-Type": "application/json" }),
      ...headers,
    },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  const text = await res.text();
  let parsed = null;
  try {
    parsed = text ? JSON.parse(text) : null;
  } catch {
    parsed = text;
  }
  return { status: res.status, body: parsed, headers: res.headers };
}

export async function del(base, urlPath, body, headers = {}) {
  const res = await fetch(`${base}${urlPath}`, {
    method: "DELETE",
    headers: {
      Accept: "application/json",
      "X-TMGit-Request": "1",
      ...(body === undefined ? {} : { "Content-Type": "application/json" }),
      ...headers,
    },
    body: body === undefined ? undefined : JSON.stringify(body),
  });
  const text = await res.text();
  let parsed = null;
  try {
    parsed = text ? JSON.parse(text) : null;
  } catch {
    parsed = text;
  }
  return { status: res.status, body: parsed, headers: res.headers };
}

/**
 * Multipart upload built from `{ path: Uint8Array|string }` entries.
 * @param {{path: string, content?: Uint8Array|string, message?: string}} opts
 */
export async function upload(base, repoName, entries, extra = {}) {
  const fd = new FormData();
  if (extra.message !== undefined) fd.append("message", extra.message);
  for (const entry of entries) {
    fd.append("path", entry.path);
    const bytes = typeof entry.content === "string" ? Buffer.from(entry.content) : entry.content ?? Buffer.from("x");
    fd.append("file", new Blob([bytes]), "file.bin");
  }
  const res = await fetch(`${base}/api/repos/${encodeURIComponent(repoName)}/uploads`, {
    method: "POST",
    headers: { Accept: "application/json", "X-TMGit-Request": "1", ...(extra.headers || {}) },
    body: fd,
  });
  const text = await res.text();
  let body = null;
  try {
    body = text ? JSON.parse(text) : null;
  } catch {
    body = text;
  }
  return { status: res.status, body };
}

/** Raw HTTP request (needed for a Host header fetch will not let us set). */
export function rawRequest(port, requestLines) {
  return new Promise((resolve, reject) => {
    const socket = net.connect(port, "127.0.0.1", () => {
      socket.write(requestLines.join("\r\n") + "\r\n\r\n");
    });
    let data = "";
    socket.setTimeout(5000, () => {
      socket.destroy();
      reject(new Error("timeout"));
    });
    socket.on("data", (chunk) => {
      data += chunk;
    });
    socket.on("close", () => resolve(data));
    socket.on("error", reject);
  });
}

export async function git(repoDir, args, env) {
  const { execFile } = await import("node:child_process");
  const { promisify } = await import("node:util");
  const run = promisify(execFile);
  const out = await run("git", args, {
    cwd: repoDir,
    env: env ? { ...process.env, ...env } : process.env,
  });
  return out.stdout;
}

export async function exists(p) {
  try {
    await fs.stat(p);
    return true;
  } catch {
    return false;
  }
}

export async function tmpIsEmpty(dir) {
  try {
    const entries = await fs.readdir(dir);
    return entries.length === 0;
  } catch {
    return true;
  }
}
