// TMSystem — Security Guards and Headers
// Date: 2026-11-16

import os from 'node:os';
import { sendJson } from './errors.js';

function localInterfaceHosts() {
  const hosts = new Set();
  try {
    const hn = os.hostname();
    if (hn) hosts.add(hn.toLowerCase());
    const ifaces = os.networkInterfaces();
    for (const addrs of Object.values(ifaces)) {
      if (!Array.isArray(addrs)) continue;
      for (const a of addrs) {
        if (a && a.address) hosts.add(a.address.toLowerCase());
      }
    }
  } catch {
  }
  return hosts;
}

function extractHostname(hostHeader) {
  if (!hostHeader) return '';
  const trimmed = hostHeader.trim().toLowerCase();
  // IPv6 [::1]:port
  if (trimmed.startsWith('[')) {
    const endBracket = trimmed.indexOf(']');
    if (endBracket !== -1) {
      return trimmed.slice(1, endBracket);
    }
  }
  return trimmed.split(':')[0];
}

export function isAllowedHost(hostHeader, config) {
  if (!hostHeader) return false;
  const raw = hostHeader.trim().toLowerCase();
  const hostname = extractHostname(raw);

  const loopbackSet = new Set(['127.0.0.1', 'localhost', '::1']);
  if (loopbackSet.has(hostname) || loopbackSet.has(raw)) {
    return true;
  }

  if (config.host) {
    const configHost = config.host.toLowerCase().trim();
    if (hostname === configHost || raw === configHost) {
      return true;
    }
    if ((configHost === '0.0.0.0' || configHost === '::') && localInterfaceHosts().has(hostname)) {
      return true;
    }
  }

  if (Array.isArray(config.allowedHosts)) {
    for (const allowed of config.allowedHosts) {
      const a = allowed.toLowerCase().trim();
      if (a === '*' || hostname === a || raw === a) {
        return true;
      }
    }
  }

  return false;
}

export function hostGuard(req, res, config) {
  const host = req.headers.host;
  if (!isAllowedHost(host, config)) {
    sendJson(res, 403, {
      code: 'FORBIDDEN_HOST',
      message: 'Host header not allowed',
    });
    return false;
  }
  return true;
}

export function originGuard(req, res) {
  const origin = req.headers.origin;
  if (!origin) return true; // Origin header is optional for same-origin GETs or direct tool requests

  try {
    const parsedOrigin = new URL(origin);
    const hostHeader = (req.headers.host || '').toLowerCase().trim();
    if (parsedOrigin.host.toLowerCase() !== hostHeader) {
      sendJson(res, 403, {
        code: 'FORBIDDEN_ORIGIN',
        message: 'Origin header does not match Host',
      });
      return false;
    }
  } catch {
    sendJson(res, 403, {
      code: 'FORBIDDEN_ORIGIN',
      message: 'Malformed Origin header',
    });
    return false;
  }

  return true;
}

export function customHeaderGuard(req, res) {
  const method = req.method.toUpperCase();
  if (method === 'GET' || method === 'HEAD') {
    return true;
  }

  if (req.headers['x-tmsystem-request'] !== '1') {
    sendJson(res, 403, {
      code: 'FORBIDDEN_ORIGIN',
      message: 'Missing or invalid X-TMSystem-Request header',
    });
    return false;
  }

  return true;
}

export function setSecurityHeaders(res, isApiOrTmt = false) {
  res.setHeader(
    'Content-Security-Policy',
    "default-src 'self'; style-src 'self' 'unsafe-inline'; img-src 'self' data:; object-src 'none'; base-uri 'none'; frame-ancestors 'none'"
  );
  res.setHeader('X-Content-Type-Options', 'nosniff');
  res.setHeader('Referrer-Policy', 'no-referrer');

  if (isApiOrTmt) {
    res.setHeader('Cache-Control', 'no-store');
  }
}
