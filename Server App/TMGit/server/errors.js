// TMGit — application errors and the JSON error middleware.
// Every response body is { code, message }; stderr and paths never leave the server.

export const ERROR_TABLE = {
  INVALID_REQUEST: { status: 400, message: "The request was not understood." },
  INVALID_REPO_NAME: {
    status: 400,
    message:
      "Use letters, digits, '.', '_' or '-' (max 64), starting with a letter or digit.",
  },
  INVALID_PATH: { status: 400, message: "Invalid file path." },
  DUPLICATE_PATH: { status: 400, message: "The same path appears twice." },
  NO_FILES: { status: 400, message: "Select at least one file." },
  MESSAGE_TOO_LONG: { status: 400, message: "Commit message is too long." },
  INVALID_COMMIT: { status: 400, message: "Invalid version identifier." },
  INVALID_TAG_NAME: {
    status: 400,
    message: "Use letters, digits, '.', '_' or '-' (max 64), starting with a letter or digit.",
  },
  FORBIDDEN_HOST: { status: 403, message: "Request blocked." },
  FORBIDDEN_ORIGIN: { status: 403, message: "Request blocked." },
  REPO_NOT_FOUND: { status: 404, message: "Repository not found." },
  FILE_NOT_FOUND: { status: 404, message: "File not found." },
  RELEASE_NOT_FOUND: { status: 404, message: "Release not found." },
  ASSET_NOT_FOUND: { status: 404, message: "Asset not found." },
  COMMIT_NOT_FOUND: {
    status: 404,
    message: "That version does not exist in this repository.",
  },
  NOT_FOUND: { status: 404, message: "Unknown endpoint." },
  METHOD_NOT_ALLOWED: { status: 405, message: "Method not allowed." },
  REPO_EXISTS: {
    status: 409,
    message: "A repository with this name already exists.",
  },
  TAG_EXISTS: {
    status: 409,
    message: "A release with this tag already exists.",
  },
  ASSET_EXISTS: {
    status: 409,
    message: "An asset with this name already exists in this release.",
  },
  REPO_NO_COMMITS: {
    status: 409,
    message: "This repository has no commits yet.",
  },
  REPO_DIRTY: {
    status: 409,
    message:
      "The repository has changes made outside this app. Commit or discard them first.",
  },
  PATH_CONFLICT: { status: 409, message: "Path conflicts with an existing file or folder." },
  ALREADY_AT_VERSION: {
    status: 409,
    message: "The repository already matches that version.",
  },
  REPO_BUSY: {
    status: 409,
    message: "Another Git process is using this repository. Try again.",
  },
  UNSUPPORTED_MEDIA_TYPE: { status: 415, message: "Unsupported media type." },
  FILE_TOO_LARGE: { status: 413, message: "File too large." },
  UPLOAD_TOO_LARGE: { status: 413, message: "Upload too large." },
  TOO_MANY_FILES: { status: 413, message: "Too many files." },
  GIT_NOT_AVAILABLE: {
    status: 503,
    message: "Git is not available on this machine.",
  },
  GIT_FAILED: { status: 500, message: "Git could not complete the operation." },
  ROLLBACK_FAILED: {
    status: 500,
    message:
      "The operation failed and the repository could not be restored automatically. Check it manually.",
  },
  INTERNAL: { status: 500, message: "Unexpected server error." },
};

export class AppError extends Error {
  constructor(code, detail) {
    const entry = ERROR_TABLE[code] ?? ERROR_TABLE.INTERNAL;
    super(detail || entry.message);
    this.name = "AppError";
    this.code = ERROR_TABLE[code] ? code : "INTERNAL";
    this.status = entry.status;
    this.expose = true;
    this.detail = detail;
  }
}

export function toErrorResponse(err) {
  if (err instanceof AppError) {
    return { status: err.status, body: { code: err.code, message: err.message } };
  }
  return { status: 500, body: { code: "INTERNAL", message: ERROR_TABLE.INTERNAL.message } };
}

// 404 for unknown /api routes + the terminal error handler.
export function notFoundHandler(req, res) {
  res.status(404).json({ code: "NOT_FOUND", message: ERROR_TABLE.NOT_FOUND.message });
}

export function errorHandler(err, req, res, _next) {
  const { status, body } = toErrorResponse(err);
  if (status >= 500) {
    console.error(
      `[error] ${req.method} ${req.originalUrl} -> ${body.code}:`,
      err && err.stack ? err.stack : err,
    );
  }
  if (res.headersSent) return;
  res.status(status).json(body);
}
