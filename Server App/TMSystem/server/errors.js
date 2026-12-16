// TMSystem — Error Handling
// Date: 2026-11-16

export class AppError extends Error {
  constructor(status, code, message, extra = {}) {
    super(message);
    this.name = 'AppError';
    this.status = status;
    this.code = code;
    this.extra = extra;
  }
}

export function sendJson(res, status, data, headers = {}) {
  if (res.writableEnded) return;
  const body = JSON.stringify(data);
  res.writeHead(status, {
    'Content-Type': 'application/json; charset=utf-8',
    'Content-Length': Buffer.byteLength(body),
    ...headers,
  });
  res.end(body);
}

export function handleError(res, err) {
  if (res.writableEnded) return;

  if (err instanceof AppError) {
    const payload = {
      code: err.code,
      message: err.message,
      ...err.extra,
    };
    sendJson(res, err.status, payload);
    return;
  }

  // Unexpected internal errors: log details, expose only generic message
  console.error('[TMSystem:InternalError]', err);
  sendJson(res, 500, {
    code: 'INTERNAL',
    message: 'An internal error occurred',
  });
}
