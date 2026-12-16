// TMGit — hand-written multipart/form-data (RFC 7578 subset) parser.
// Streaming only: never buffers more than one boundary's worth of body.
import { AppError } from "./errors.js";

const CRLF = "\r\n";
const MAX_FIELD_BYTES = 4096;
const MAX_HEADER_BYTES = 16 * 1024;

const S_PREAMBLE = 0;
const S_SUFFIX = 1;
const S_HEADERS = 2;
const S_BODY = 3;
const S_EPILOGUE = 4;

function hasControlChars(value) {
  for (let i = 0; i < value.length; i++) {
    const c = value.charCodeAt(i);
    if (c < 32 || c === 127) return true;
  }
  return false;
}

/** Content-Type → { kind: "ok", boundary } | { kind: "not-multipart" | "bad-boundary" }. */
export function multipartBoundary(contentType) {
  const raw = String(contentType || "");
  if (!/^multipart\/form-data\b/i.test(raw)) return { kind: "not-multipart" };
  let boundary = null;
  for (const part of raw.split(";").slice(1)) {
    const eq = part.indexOf("=");
    if (eq < 0) continue;
    if (part.slice(0, eq).trim().toLowerCase() !== "boundary") continue;
    let value = part.slice(eq + 1).trim();
    if (value.length >= 2 && value.startsWith('"') && value.endsWith('"')) value = value.slice(1, -1);
    boundary = value;
  }
  if (!boundary || boundary.length > 70 || hasControlChars(boundary)) {
    return { kind: "bad-boundary" };
  }
  return { kind: "ok", boundary };
}

function headerValue(head, wanted) {
  for (const line of head.split(CRLF)) {
    const colon = line.indexOf(":");
    if (colon < 0) continue;
    if (line.slice(0, colon).trim().toLowerCase() === wanted) return line.slice(colon + 1).trim();
  }
  return null;
}

/** `form-data; name="path"; filename="a.txt"` → { name, filename }. */
function parseDisposition(raw) {
  const out = { name: null, filename: null };
  const typeEnd = raw.indexOf(";");
  if (typeEnd < 0) return out;
  let i = typeEnd + 1;
  const len = raw.length;
  while (i < len) {
    while (i < len && (raw[i] === ";" || raw[i] === " " || raw[i] === "\t")) i++;
    const eq = raw.indexOf("=", i);
    if (eq < 0) break;
    const key = raw.slice(i, eq).trim().toLowerCase();
    i = eq + 1;
    let value;
    if (raw[i] === '"') {
      i++;
      value = "";
      while (i < len && raw[i] !== '"') {
        if (raw[i] === "\\" && i + 1 < len) i++;
        value += raw[i];
        i++;
      }
      i++;
    } else {
      const semi = raw.indexOf(";", i);
      const end = semi < 0 ? len : semi;
      value = raw.slice(i, end).trim();
      i = end;
    }
    if (key === "name") out.name = value;
    else if (key === "filename") out.filename = value;
  }
  return out;
}

/**
 * Five-state boundary scanner. Calls back into `handlers`:
 *   onError(err) · onField(name, value) · onFileStart(name, filename) → sink
 *   onFileData(sink, chunk) · onFileEnd(sink)
 * @param {string} boundary
 * @param {{files:number, fields:number, parts:number}} limits
 */
export class MultipartParser {
  constructor(boundary, limits, handlers) {
    this.first = Buffer.from(`--${boundary}`);
    this.marker = Buffer.from(`${CRLF}--${boundary}`);
    this.sep = Buffer.from(CRLF + CRLF);
    this.limits = limits;
    this.h = handlers;
    this.state = S_PREAMBLE;
    this.buf = Buffer.alloc(0);
    this.parts = 0;
    this.fileCount = 0;
    this.fieldCount = 0;
    this.sink = null;
    this.field = null;
    this.stopped = false;
  }

  stop() {
    this.stopped = true;
  }

  fail(err) {
    if (this.stopped) return;
    this.stopped = true;
    this.h.onError(err);
  }

  feed(chunk) {
    if (this.stopped || this.state === S_EPILOGUE) return;
    this.buf = this.buf.length ? Buffer.concat([this.buf, chunk]) : chunk;
    this.pump();
  }

  /** true when the body ended exactly on the closing boundary. */
  finish() {
    return !this.stopped && this.state === S_EPILOGUE;
  }

  pump() {
    while (!this.stopped) {
      if (this.state === S_PREAMBLE) {
        const at = this.buf.indexOf(this.first);
        if (at < 0) {
          const keep = this.first.length - 1;
          if (this.buf.length > keep) this.buf = this.buf.subarray(this.buf.length - keep);
          return;
        }
        this.buf = this.buf.subarray(at + this.first.length);
        this.state = S_SUFFIX;
        continue;
      }

      if (this.state === S_SUFFIX) {
        if (this.buf.length < 2) return;
        const a = this.buf[0];
        const b = this.buf[1];
        if (a === 0x2d && b === 0x2d) {
          this.buf = this.buf.subarray(2);
          this.state = S_EPILOGUE;
          continue;
        }
        if (a === 0x0d && b === 0x0a) {
          this.buf = this.buf.subarray(2);
          this.state = S_HEADERS;
          continue;
        }
        this.fail(new AppError("INVALID_REQUEST"));
        return;
      }

      if (this.state === S_HEADERS) {
        const at = this.buf.indexOf(this.sep);
        if (at < 0) {
          if (this.buf.length > MAX_HEADER_BYTES) {
            this.fail(new AppError("INVALID_REQUEST"));
            return;
          }
          return;
        }
        const head = this.buf.subarray(0, at).toString("latin1");
        this.buf = this.buf.subarray(at + 4);
        this.beginPart(head);
        if (this.stopped) return;
        this.state = S_BODY;
        continue;
      }

      // S_BODY — look for the next boundary; keep a boundary-sized tail back.
      const at = this.buf.indexOf(this.marker);
      if (at < 0) {
        const keep = this.marker.length - 1;
        if (this.buf.length > keep) {
          const cut = this.buf.length - keep;
          this.emit(this.buf.subarray(0, cut));
          this.buf = this.buf.subarray(cut);
          if (this.stopped) return;
        }
        return;
      }
      const after = at + this.marker.length;
      if (this.buf.length < after + 2) {
        if (at > 0) {
          this.emit(this.buf.subarray(0, at));
          this.buf = this.buf.subarray(at);
          if (this.stopped) return;
        }
        return;
      }
      const c = this.buf[after];
      const d = this.buf[after + 1];
      const isBoundary = (c === 0x0d && d === 0x0a) || (c === 0x2d && d === 0x2d);
      if (!isBoundary) {
        // False alarm: those bytes belong to the file.
        this.emit(this.buf.subarray(0, after));
        this.buf = this.buf.subarray(after);
        if (this.stopped) return;
        continue;
      }
      this.emit(this.buf.subarray(0, at));
      this.buf = this.buf.subarray(after);
      if (this.stopped) return;
      this.endPart();
      if (this.stopped) return;
      this.state = S_SUFFIX;
    }
  }

  beginPart(head) {
    this.parts += 1;
    if (this.parts > this.limits.parts) {
      this.fail(new AppError("TOO_MANY_FILES"));
      return;
    }
    const disposition = headerValue(head, "content-disposition");
    const info = disposition ? parseDisposition(disposition) : null;
    if (!info || info.name === null) {
      this.fail(new AppError("INVALID_REQUEST"));
      return;
    }
    if (info.filename !== null) {
      this.fileCount += 1;
      if (this.fileCount > this.limits.files) {
        this.fail(new AppError("TOO_MANY_FILES"));
        return;
      }
      const sink = this.h.onFileStart(info.name, info.filename);
      if (!sink) return;
      this.sink = sink;
      return;
    }
    this.fieldCount += 1;
    if (this.fieldCount > this.limits.fields) {
      this.fail(new AppError("TOO_MANY_FILES"));
      return;
    }
    this.field = { name: info.name, chunks: [], bytes: 0 };
  }

  emit(chunk) {
    if (chunk.length === 0) return;
    if (this.sink) {
      this.h.onFileData(this.sink, chunk);
      return;
    }
    if (this.field) {
      const room = MAX_FIELD_BYTES - this.field.bytes;
      if (room > 0) {
        const slice = chunk.length <= room ? chunk : chunk.subarray(0, room);
        this.field.chunks.push(slice);
        this.field.bytes += slice.length;
      }
    }
  }

  endPart() {
    if (this.sink) {
      const sink = this.sink;
      this.sink = null;
      this.h.onFileEnd(sink);
      return;
    }
    if (this.field) {
      const { name, chunks } = this.field;
      this.field = null;
      this.h.onField(name, Buffer.concat(chunks).toString("utf8"));
    }
  }
}
