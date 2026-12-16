// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700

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
      status: 500,
      expose: true,
    });
  }
}

export function toAppError(err) {
  if (err instanceof AppError) return err;
  if (err instanceof Error) {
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
