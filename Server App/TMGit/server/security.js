// TMGit — security middleware (SPEC §12).
// Loopback-only by default: Host allow-list, Origin check, custom-header check,
// and strict response headers. CORS headers are never sent.
import { AppError } from "./errors.js";
import os from "node:os";
import config from "./config.js";

const LOOPBACK_HOSTS = new Set(["localhost", "127.0.0.1", "[::1]", "::1"]);

/** Split "host:port" into { host, port } (IPv6 literals arrive bracketed). */
function parseHost(raw) {
  if (typeof raw !== "string" || raw === "") return null;
  const value = raw.trim().toLowerCase();
  let host = value;
  let port = "";
  if (value.startsWith("[")) {
    const close = value.indexOf("]");
    if (close < 0) return null;
    host = value.slice(0, close + 1);
    port = value.slice(close + 2);
  } else {
    const idx = value.lastIndexOf(":");
    if (idx > 0) {
      host = value.slice(0, idx);
      port = value.slice(idx + 1);
    }
  }
  return { host, port, value };
}

function allowedHostSet() {
  const set = new Set(LOOPBACK_HOSTS);
  for (const h of config.allowedHosts) set.add(h.toLowerCase());
  if (config.host === "0.0.0.0" || config.host === "::") {
    try {
      const hn = os.hostname();
      if (hn) set.add(hn.toLowerCase());
      for (const addrs of Object.values(os.networkInterfaces())) {
        if (!Array.isArray(addrs)) continue;
        for (const a of addrs) {
          if (a && a.address) set.add(a.address.toLowerCase());
        }
      }
    } catch {
    }
  }
  return set;
}

/** Rejects any request whose Host header is not this server (DNS rebinding defence). */
export function hostGuard(req, _res, next) {
  const parsed = parseHost(req.headers.host);
  const allowed = allowedHostSet();
  if (!parsed || (!allowed.has("*") && !allowed.has(parsed.host))) {
    return next(new AppError("FORBIDDEN_HOST"));
  }
  // When bound to a specific port, a port in the Host header must match it.
  const expected = String(config.port);
  if (config.host !== "0.0.0.0" && parsed.port && parsed.port !== expected) {
    return next(new AppError("FORBIDDEN_HOST"));
  }
  next();
}

/** The server's own origin, derived from the request's Host header. */
function selfOrigin(req) {
  const host = req.headers.host;
  const proto = req.socket && req.socket.encrypted ? "https" : "http";
  return `${proto}://${host}`;
}

/**
 * Non-GET /api requests must either carry no Origin (same-origin GET-style
 * requests never do) or an Origin equal to our own, and must always carry the
 * custom header X-TMGit-Request: 1 — a cross-origin page cannot add it
 * without a preflight, and we never answer preflights.
 */
export function originGuard(req, _res, next) {
  const origin = req.headers.origin;
  if (origin && origin !== "null" && origin !== selfOrigin(req)) {
    return next(new AppError("FORBIDDEN_ORIGIN"));
  }
  next();
}

export function customHeaderGuard(req, _res, next) {
  if (req.method === "GET" || req.method === "HEAD" || req.method === "OPTIONS") {
    return next();
  }
  if (req.headers["x-tmgit-request"] !== "1") {
    return next(new AppError("FORBIDDEN_ORIGIN"));
  }
  next();
}

const CSP =
  "default-src 'self'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'";

/** Security response headers. `/api` responses additionally get `no-store`. */
export function securityHeaders(req, res, next) {
  res.setHeader("Content-Security-Policy", CSP);
  res.setHeader("X-Content-Type-Options", "nosniff");
  res.setHeader("Referrer-Policy", "no-referrer");
  res.setHeader("X-Frame-Options", "DENY");
  res.setHeader("Permissions-Policy", "camera=(), microphone=(), geolocation=()");
  res.setHeader("Cross-Origin-Resource-Policy", "same-origin");
  if (req.path.startsWith("/api")) res.setHeader("Cache-Control", "no-store");
  next();
}
