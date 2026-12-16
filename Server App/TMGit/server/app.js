// TMGit — HTTP server on node:http only: guards, static files, /api dispatch, errors.
// No framework: middleware is a tiny promise chain, responses use res.status().json().
import fs from "node:fs";
import fsp from "node:fs/promises";
import path from "node:path";
import http from "node:http";
import config from "./config.js";
import { hostGuard, securityHeaders, originGuard, customHeaderGuard } from "./security.js";
import { AppError, toErrorResponse } from "./errors.js";
import { handleApi } from "./routes.js";

const MIME = {
  ".html": "text/html; charset=utf-8",
  ".css": "text/css; charset=utf-8",
  ".js": "text/javascript; charset=utf-8",
  ".mjs": "text/javascript; charset=utf-8",
  ".json": "application/json; charset=utf-8",
  ".map": "application/json; charset=utf-8",
  ".svg": "image/svg+xml",
  ".png": "image/png",
  ".jpg": "image/jpeg",
  ".jpeg": "image/jpeg",
  ".gif": "image/gif",
  ".ico": "image/x-icon",
  ".webp": "image/webp",
  ".txt": "text/plain; charset=utf-8",
  ".woff": "font/woff",
  ".woff2": "font/woff2",
  ".ttf": "font/ttf",
};

const PUBLIC_ROOT = path.join(config.root, "public");
const JSON_LIMIT = 4096;

/** res.status(code) / res.json(value) — the two helpers the routes use. */
function decorate(req, res) {
  res.status = (code) => {
    res.statusCode = code;
    return res;
  };
  res.json = (value) => {
    const payload = Buffer.from(JSON.stringify(value), "utf8");
    if (!res.headersSent) {
      res.setHeader("Content-Type", "application/json; charset=utf-8");
      res.setHeader("Content-Length", String(payload.length));
    }
    if (req.method === "HEAD") res.end();
    else res.end(payload);
    return res;
  };
}

/** Run one (req, res, next) middleware as a promise. */
function run(mw, req, res) {
  return new Promise((resolve, reject) => {
    mw(req, res, (err) => (err ? reject(err) : resolve()));
  });
}

/** JSON body parsing for /api (4 KB request cap). */
async function readJsonBody(req) {
  const type = String(req.headers["content-type"] || "").trim();
  if (!/^application\/json(?:;|$)/i.test(type)) return;
  const chunks = [];
  let size = 0;
  for await (const chunk of req) {
    size += chunk.length;
    if (size > JSON_LIMIT) throw new AppError("INVALID_REQUEST");
    chunks.push(chunk);
  }
  const text = Buffer.concat(chunks).toString("utf8");
  if (text.trim() === "") return;
  try {
    req.body = JSON.parse(text);
  } catch {
    throw new AppError("INVALID_REQUEST");
  }
}

async function serveFile(req, res, file, stat) {
  const ext = path.extname(file).toLowerCase();
  res.setHeader("Content-Type", MIME[ext] || "application/octet-stream");
  const etag = `W/"${stat.size.toString(16)}-${Math.floor(stat.mtimeMs).toString(16)}"`;
  res.setHeader("ETag", etag);
  res.setHeader("Cache-Control", "no-store");
  const inm = String(req.headers["if-none-match"] || "");
  if (inm && inm.split(",").some((tag) => tag.trim() === etag)) {
    res.statusCode = 304;
    res.end();
    return true;
  }
  if (req.method === "HEAD") {
    res.setHeader("Content-Length", String(stat.size));
    res.end();
    return true;
  }
  res.setHeader("Content-Length", String(stat.size));
  await new Promise((resolve) => {
    const stream = fs.createReadStream(file);
    const done = () => {
      stream.destroy();
      resolve();
    };
    stream.on("error", () => {
      if (res.headersSent) res.destroy();
      else {
        res.removeHeader("Content-Length");
        res.statusCode = 500;
        res.end();
      }
      resolve();
    });
    res.on("finish", resolve);
    res.on("close", done);
    stream.pipe(res);
  });
  return true;
}

/** Serve public/ … returns true when the response was produced. */
async function serveStatic(req, res) {
  if (req.method !== "GET" && req.method !== "HEAD") return false;
  let decoded;
  try {
    decoded = decodeURIComponent(req.path);
  } catch {
    return false;
  }
  if (decoded.includes("\0")) return false;
  let rel = decoded.replace(/^\/+/, "");
  if (rel === "" || rel.endsWith("/")) rel += "index.html";
  const target = path.resolve(PUBLIC_ROOT, rel);
  const inside = path.relative(PUBLIC_ROOT, target);
  if (inside.startsWith("..") || path.isAbsolute(inside)) return false;
  let stat = await fsp.stat(target).catch(() => null);
  if (!stat) return false;
  if (stat.isDirectory()) {
    const index = path.join(target, "index.html");
    stat = await fsp.stat(index).catch(() => null);
    if (!stat) return false;
    return serveFile(req, res, index, stat);
  }
  return serveFile(req, res, target, stat);
}

async function handle(req, res) {
  const rawUrl = typeof req.url === "string" && req.url ? req.url : "/";
  const qAt = rawUrl.indexOf("?");
  req.path = qAt === -1 ? rawUrl : rawUrl.slice(0, qAt);
  req.originalUrl = rawUrl;
  req.query = Object.fromEntries(new URLSearchParams(qAt === -1 ? "" : rawUrl.slice(qAt + 1)));
  req.body = undefined;

  // 1. Host allow-list (DNS rebinding defence)  2. response security headers
  await run(hostGuard, req, res);
  await run(securityHeaders, req, res);

  // 3. /api: CSRF guards → JSON body → route table
  if (req.path === "/api" || req.path.startsWith("/api/")) {
    await run(originGuard, req, res);
    await run(customHeaderGuard, req, res);
    await readJsonBody(req);
    await handleApi(req, res);
    return;
  }

  // 4. static front end, 5. everything else
  if (await serveStatic(req, res)) return;
  res.statusCode = 404;
  res.setHeader("Content-Type", "text/plain; charset=utf-8");
  res.setHeader("Cache-Control", "no-store");
  if (req.method === "HEAD") res.end();
  else res.end("Not found");
}

/** Build the unlistened http.Server (index.js calls listen()). */
export function createServer() {
  return http.createServer((req, res) => {
    decorate(req, res);
    const start = process.hrtime.bigint();
    res.on("finish", () => {
      const ms = Number(process.hrtime.bigint() - start) / 1e6;
      console.log(`${req.method} ${req.originalUrl ?? req.url} ${res.statusCode} ${ms.toFixed(1)}ms`);
    });
    handle(req, res).catch((err) => {
      if (err && err.aborted) return; // client hung up — nothing left to send
      const { status, body } = toErrorResponse(err);
      if (status >= 500) {
        console.error(`[error] ${req.method} ${req.url} -> ${body.code}:`, err?.stack ?? err);
      }
      if (res.writableEnded || res.destroyed) return;
      if (res.headersSent) {
        res.destroy();
        return;
      }
      res.statusCode = status;
      res.setHeader("Content-Type", "application/json; charset=utf-8");
      res.end(JSON.stringify(body));
    });
  });
}

export default createServer;
