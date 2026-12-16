// Owner: Time And Time Studio
// Date: 2026-10-16 11:00 +0700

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

export class HttpError extends AppError {}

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
      status: 404,
      expose: true,
    });
  }
}

export class MethodNotAllowedError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'METHOD_NOT_ALLOWED',
      status: 405,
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

export class CorruptDataError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'INVALID_DATA',
      status: 500,
      expose: true,
    });
  }
}

// Stream lifecycle: 409 while a stream is already up / already down, 503 when
// ffmpeg or the RTMP target cannot be reached at all.
export class StreamError extends AppError {
  constructor(message, options = {}) {
    super(message, {
      ...options,
      code: options.code ?? 'STREAM_ERROR',
      status: options.status ?? 409,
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
