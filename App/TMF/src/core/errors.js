// Owner: Time And Time Studio
// Date: 2026-10-11 19:30 +0700

import os from 'node:os';

// Node fs errors carry a stable errno string in `code`. Surfacing them as
// meaningful HTTP responses keeps permission problems out of the generic
// "Internal server error" bucket (an unreadable file used to return 500).
const FS_ERROR_RULES = {
  EACCES: { status: 403, message: 'Permission denied' },
  EPERM: { status: 403, message: 'Permission denied' },
  EROFS: { status: 403, message: 'Read-only file system' },
  ENOENT: { status: 404, message: 'Not found' },
  ELOOP: { status: 400, message: 'Too many levels of symbolic links' },
  EISDIR: { status: 400, message: 'Is a directory' },
  ENOTDIR: { status: 400, message: 'Not a directory' },
  ENOSPC: { status: 507, message: 'No space left on device' },
  EDQUOT: { status: 507, message: 'No space left on device' },
};

// Keep home directories out of API messages.
function displayPath(value) {
  if (typeof value !== 'string' || value === '') return '';
  const home = os.homedir();
  if (home && value === home) return '~';
  if (home && value.startsWith(`${home}/`)) return `~${value.slice(home.length)}`;
  return value;
}

function fsErrorToAppError(err, rule) {
  const target = displayPath(err.path ?? err.dest ?? '');
  const message = target ? `${rule.message}: ${target}` : rule.message;
  return new AppError(message, {
    code: typeof err.code === 'string' ? err.code : rule.status >= 500 ? 'INTERNAL_ERROR' : 'FS_ERROR',
    status: rule.status,
    expose: true,
    cause: err,
  });
}

export class AppError extends Error {
  constructor(message, options = {}) {
    super(message, options.cause ? { cause: options.cause } : undefined);
    this.name = this.constructor.name;
    this.code = options.code ?? 'INTERNAL_ERROR';
    this.status = options.status ?? 500;
    this.details = options.details;
    this.expose = options.expose ?? this.status < 500;
  }

  toJSON() {
    const body = { code: this.code, message: this.message };
    if (this.details !== undefined) body.details = this.details;
    return body;
  }
}

export class ValidationError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'VALIDATION_ERROR',
      status: options.status ?? 400,
      expose: true,
    });
  }
}

export class NotFoundError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'NOT_FOUND',
      status: options.status ?? 404,
      expose: true,
    });
  }
}

export class ForbiddenError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'FORBIDDEN',
      status: options.status ?? 403,
      expose: true,
    });
  }
}

export class MethodNotAllowedError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'METHOD_NOT_ALLOWED',
      status: options.status ?? 405,
      expose: true,
    });
    this.allow = options.allow ?? [];
  }
}

export class ConfigError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'CONFIG_ERROR',
      status: options.status ?? 500,
      expose: true,
    });
  }
}

export class CorruptDataError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'INVALID_DATA',
      status: options.status ?? 500,
      expose: true,
    });
  }
}

export function toAppError(err) {
  if (err instanceof AppError) return err;
  if (err instanceof Error) {
    const rule = typeof err.code === 'string' ? FS_ERROR_RULES[err.code] : undefined;
    if (rule) return fsErrorToAppError(err, rule);
    return new AppError('Internal server error', {
      code: 'INTERNAL_ERROR',
      status: 500,
      expose: false,
      cause: err,
    });
  }
  return new AppError('Internal server error', {
    code: 'INTERNAL_ERROR',
    status: 500,
    expose: false,
    details: { value: String(err) },
  });
}
