// TMSystem — Minimal Router & Request Utilities
// Date: 2026-11-16

import { AppError, sendJson } from './errors.js';

export async function readJson(req, maxBytes = 4096) {
  return new Promise((resolve, reject) => {
    let bytes = 0;
    const chunks = [];

    req.on('data', (chunk) => {
      bytes += chunk.length;
      if (bytes > maxBytes) {
        req.destroy();
        reject(new AppError(400, 'INVALID_REQUEST', `Request body exceeds limit of ${maxBytes} bytes`));
        return;
      }
      chunks.push(chunk);
    });

    req.on('end', () => {
      if (chunks.length === 0) {
        resolve({});
        return;
      }
      const raw = Buffer.concat(chunks).toString('utf8').trim();
      if (!raw) {
        resolve({});
        return;
      }
      try {
        const data = JSON.parse(raw);
        resolve(data);
      } catch {
        reject(new AppError(400, 'INVALID_REQUEST', 'Malformed JSON body'));
      }
    });

    req.on('error', (err) => {
      reject(err);
    });
  });
}

function patternToRegExp(pattern) {
  const paramNames = [];
  const normalized = pattern.replace(/\/+$/, '') || '/';
  const regexStr = normalized
    .replace(/:([a-zA-Z0-9_]+)/g, (_, name) => {
      paramNames.push(name);
      return '([^/]+)';
    });

  const regex = new RegExp(`^${regexStr}/?$`);
  return { regex, paramNames };
}

export class Router {
  constructor() {
    this.routes = [];
  }

  add(method, pattern, handler) {
    const { regex, paramNames } = patternToRegExp(pattern);
    this.routes.push({
      method: method.toUpperCase(),
      pattern,
      regex,
      paramNames,
      handler,
    });
  }

  get(pattern, handler) { this.add('GET', pattern, handler); }
  post(pattern, handler) { this.add('POST', pattern, handler); }
  put(pattern, handler) { this.add('PUT', pattern, handler); }
  patch(pattern, handler) { this.add('PATCH', pattern, handler); }
  delete(pattern, handler) { this.add('DELETE', pattern, handler); }

  async handle(req, res, context = {}) {
    const parsedUrl = new URL(req.url, 'http://localhost');
    req.pathname = parsedUrl.pathname;
    req.query = Object.fromEntries(parsedUrl.searchParams);

    const method = req.method.toUpperCase();
    let pathMatchedAnyMethod = false;

    for (const route of this.routes) {
      const match = route.regex.exec(req.pathname);
      if (match) {
        pathMatchedAnyMethod = true;
        if (route.method === method || (method === 'HEAD' && route.method === 'GET')) {
          const params = {};
          for (let i = 0; i < route.paramNames.length; i++) {
            params[route.paramNames[i]] = decodeURIComponent(match[i + 1]);
          }
          await route.handler(req, res, params, context);
          return true;
        }
      }
    }

    if (pathMatchedAnyMethod) {
      throw new AppError(405, 'METHOD_NOT_ALLOWED', `Method ${method} not allowed for ${req.pathname}`);
    }

    return false;
  }
}
