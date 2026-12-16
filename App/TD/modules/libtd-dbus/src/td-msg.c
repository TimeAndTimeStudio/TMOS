/* td-msg.c — little-endian D-Bus wire marshaller (no libdbus).
 *
 * Reference: D-Bus specification, "Type system" and "Message format".  Every
 * value is aligned to its natural boundary relative to the start of the message
 * (offset 0 is the first byte of the fixed header). */
#include "td-msg.h"

#include <string.h>

#include "td-error.h"

/* --- little-endian scalar helpers ---------------------------------------- */

static void put_u16(unsigned char *p, uint16_t v) {
  p[0] = (unsigned char)(v & 0xffu);
  p[1] = (unsigned char)((v >> 8) & 0xffu);
}

static void put_u32(unsigned char *p, uint32_t v) {
  p[0] = (unsigned char)(v & 0xffu);
  p[1] = (unsigned char)((v >> 8) & 0xffu);
  p[2] = (unsigned char)((v >> 16) & 0xffu);
  p[3] = (unsigned char)((v >> 24) & 0xffu);
}

static void put_u64(unsigned char *p, uint64_t v) {
  for (int i = 0; i < 8; i++) {
    p[i] = (unsigned char)((v >> (8 * i)) & 0xffu);
  }
}

static uint16_t get_u16(const unsigned char *p) {
  return (uint16_t)((uint16_t)p[0] | ((uint16_t)p[1] << 8));
}

static uint32_t get_u32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

static uint64_t get_u64(const unsigned char *p) {
  uint64_t v = 0;
  for (int i = 7; i >= 0; i--) {
    v = (v << 8) | (uint64_t)p[i];
  }
  return v;
}

size_t td_dbus_type_alignment(char type) {
  switch (type) {
    case 'y':
    case 'g':
    case 'v':
      return 1;
    case 'n':
    case 'q':
      return 2;
    case 'b':
    case 'i':
    case 'u':
    case 'h':
    case 's':
    case 'o':
    case 'a':
      return 4;
    case 'x':
    case 't':
    case 'd':
    case '(':
    case '{':
      return 8;
    default:
      return 0; /* not a basic/container type we marshal */
  }
}

/* --- writer --------------------------------------------------------------- */

void td_dbus_writer_init(td_dbus_writer *w, void *buf, size_t cap) {
  if (w == NULL) {
    return;
  }
  w->buf = (unsigned char *)buf;
  w->cap = buf ? cap : 0;
  w->len = 0;
  w->failed = 0;
}

static int w_raw(td_dbus_writer *w, const void *p, size_t n) {
  if (w == NULL || w->failed) {
    return TD_ERR_INVALID;
  }
  if (n > w->cap - w->len) {
    w->failed = 1;
    return TD_ERR_IO;
  }
  if (n != 0) {
    memcpy(w->buf + w->len, p, n);
  }
  w->len += n;
  return TD_OK;
}

int td_dbus_w_align(td_dbus_writer *w, size_t align) {
  if (w == NULL || align == 0 || (align & (align - 1u)) != 0) {
    return TD_ERR_INVALID;
  }
  size_t pad = (align - (w->len % align)) % align;
  static const unsigned char zeros[8] = {0};
  return w_raw(w, zeros, pad);
}

int td_dbus_w_byte(td_dbus_writer *w, uint8_t v) {
  return w_raw(w, &v, 1);
}

int td_dbus_w_bool(td_dbus_writer *w, int v) {
  return td_dbus_w_u32(w, v ? 1u : 0u);
}

int td_dbus_w_u16(td_dbus_writer *w, uint16_t v) {
  int rc = td_dbus_w_align(w, 2);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[2];
  put_u16(b, v);
  return w_raw(w, b, sizeof(b));
}

int td_dbus_w_u32(td_dbus_writer *w, uint32_t v) {
  int rc = td_dbus_w_align(w, 4);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[4];
  put_u32(b, v);
  return w_raw(w, b, sizeof(b));
}

int td_dbus_w_u64(td_dbus_writer *w, uint64_t v) {
  int rc = td_dbus_w_align(w, 8);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[8];
  put_u64(b, v);
  return w_raw(w, b, sizeof(b));
}

int td_dbus_w_double(td_dbus_writer *w, double v) {
  uint64_t bits = 0;
  memcpy(&bits, &v, sizeof(bits));
  return td_dbus_w_u64(w, bits);
}

int td_dbus_w_string(td_dbus_writer *w, const char *s) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(s);
  if (n > 0xFFFFFFFFu) {
    return TD_ERR_INVALID;
  }
  int rc = td_dbus_w_u32(w, (uint32_t)n);
  if (rc != TD_OK) {
    return rc;
  }
  rc = w_raw(w, s, n);
  if (rc != TD_OK) {
    return rc;
  }
  return w_raw(w, "", 1); /* trailing NUL */
}

int td_dbus_w_signature(td_dbus_writer *w, const char *sig) {
  if (sig == NULL) {
    return TD_ERR_INVALID;
  }
  size_t n = strlen(sig);
  if (n > 255u) {
    return TD_ERR_INVALID;
  }
  uint8_t len = (uint8_t)n;
  int rc = w_raw(w, &len, 1);
  if (rc != TD_OK) {
    return rc;
  }
  rc = w_raw(w, sig, n);
  if (rc != TD_OK) {
    return rc;
  }
  return w_raw(w, "", 1); /* trailing NUL */
}

int td_dbus_w_struct_begin(td_dbus_writer *w) { return td_dbus_w_align(w, 8); }

int td_dbus_w_dict_entry_begin(td_dbus_writer *w) {
  return td_dbus_w_align(w, 8);
}

int td_dbus_w_variant_header(td_dbus_writer *w, const char *sig) {
  if (w == NULL || sig == NULL || !td_dbus_type_alignment(sig[0])) {
    return TD_ERR_INVALID;
  }
  /* A variant is the SIGNATURE of its single complete type, then the value.
   * The signature is 1-byte aligned; the value aligns naturally. */
  return td_dbus_w_signature(w, sig);
}

int td_dbus_w_array_open(td_dbus_writer *w, char elem_type,
                         td_dbus_array_mark *mark) {
  if (w == NULL || mark == NULL) {
    return TD_ERR_INVALID;
  }
  size_t ea = td_dbus_type_alignment(elem_type);
  if (ea == 0) {
    return TD_ERR_INVALID;
  }
  int rc = td_dbus_w_align(w, 4); /* array length is a UINT32 */
  if (rc != TD_OK) {
    return rc;
  }
  mark->len_off = w->len;
  rc = td_dbus_w_u32(w, 0u); /* placeholder */
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_align(w, ea); /* first element alignment */
  if (rc != TD_OK) {
    return rc;
  }
  mark->data_off = w->len;
  return TD_OK;
}

int td_dbus_w_array_close(td_dbus_writer *w, td_dbus_array_mark *mark) {
  if (w == NULL || mark == NULL || w->failed) {
    return TD_ERR_INVALID;
  }
  size_t len = w->len - mark->data_off;
  if (len > 0xFFFFFFFFu) {
    return TD_ERR_INVALID;
  }
  put_u32(w->buf + mark->len_off, (uint32_t)len);
  return TD_OK;
}

/* --- reader --------------------------------------------------------------- */

void td_dbus_reader_init(td_dbus_reader *r, const void *buf, size_t len) {
  if (r == NULL) {
    return;
  }
  r->buf = (const unsigned char *)buf;
  r->len = buf ? len : 0;
  r->pos = 0;
  r->failed = 0;
}

static int r_raw(td_dbus_reader *r, void *p, size_t n) {
  if (r == NULL || r->failed) {
    return TD_ERR_INVALID;
  }
  if (n > r->len - r->pos) {
    r->failed = 1;
    return TD_ERR_IO;
  }
  if (n != 0 && p != NULL) {
    memcpy(p, r->buf + r->pos, n);
  }
  r->pos += n;
  return TD_OK;
}

int td_dbus_r_align(td_dbus_reader *r, size_t align) {
  if (r == NULL || align == 0 || (align & (align - 1u)) != 0) {
    return TD_ERR_INVALID;
  }
  size_t pad = (align - (r->pos % align)) % align;
  return r_raw(r, NULL, pad);
}

int td_dbus_r_byte(td_dbus_reader *r, uint8_t *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  return r_raw(r, out, 1);
}

int td_dbus_r_bool(td_dbus_reader *r, int *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  uint32_t v = 0;
  int rc = td_dbus_r_u32(r, &v);
  if (rc != TD_OK) {
    return rc;
  }
  *out = v ? 1 : 0;
  return TD_OK;
}

int td_dbus_r_u16(td_dbus_reader *r, uint16_t *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int rc = td_dbus_r_align(r, 2);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[2];
  rc = r_raw(r, b, sizeof(b));
  if (rc != TD_OK) {
    return rc;
  }
  *out = get_u16(b);
  return TD_OK;
}

int td_dbus_r_u32(td_dbus_reader *r, uint32_t *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int rc = td_dbus_r_align(r, 4);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[4];
  rc = r_raw(r, b, sizeof(b));
  if (rc != TD_OK) {
    return rc;
  }
  *out = get_u32(b);
  return TD_OK;
}

int td_dbus_r_u64(td_dbus_reader *r, uint64_t *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  int rc = td_dbus_r_align(r, 8);
  if (rc != TD_OK) {
    return rc;
  }
  unsigned char b[8];
  rc = r_raw(r, b, sizeof(b));
  if (rc != TD_OK) {
    return rc;
  }
  *out = get_u64(b);
  return TD_OK;
}

int td_dbus_r_double(td_dbus_reader *r, double *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  uint64_t bits = 0;
  int rc = td_dbus_r_u64(r, &bits);
  if (rc != TD_OK) {
    return rc;
  }
  memcpy(out, &bits, sizeof(bits));
  return TD_OK;
}

int td_dbus_r_string(td_dbus_reader *r, char *out, size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  uint32_t n = 0;
  int rc = td_dbus_r_u32(r, &n);
  if (rc != TD_OK) {
    return rc;
  }
  if ((size_t)n + 1u > r->len - r->pos) {
    r->failed = 1;
    out[0] = '\0';
    return TD_ERR_IO;
  }
  size_t copy = n;
  int truncated = 0;
  if (copy > cap - 1u) {
    copy = cap - 1u;
    truncated = 1;
  }
  if (copy != 0) {
    memcpy(out, r->buf + r->pos, copy);
  }
  out[copy] = '\0';
  r->pos += (size_t)n + 1u; /* bytes + NUL */
  return truncated ? TD_ERR_IO : TD_OK;
}

int td_dbus_r_signature(td_dbus_reader *r, char *out, size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  uint8_t n = 0;
  int rc = r_raw(r, &n, 1);
  if (rc != TD_OK) {
    return rc;
  }
  if ((size_t)n + 1u > r->len - r->pos) {
    r->failed = 1;
    out[0] = '\0';
    return TD_ERR_IO;
  }
  size_t copy = n;
  int truncated = 0;
  if (copy > cap - 1u) {
    copy = cap - 1u;
    truncated = 1;
  }
  if (copy != 0) {
    memcpy(out, r->buf + r->pos, copy);
  }
  out[copy] = '\0';
  r->pos += (size_t)n + 1u;
  return truncated ? TD_ERR_IO : TD_OK;
}

/* --- message envelope ----------------------------------------------------- */

int td_dbus_r_struct_begin(td_dbus_reader *r) { return td_dbus_r_align(r, 8); }

int td_dbus_r_dict_entry_begin(td_dbus_reader *r) {
  return td_dbus_r_align(r, 8);
}

int td_dbus_r_variant_header(td_dbus_reader *r, char *sig, size_t cap) {
  return td_dbus_r_signature(r, sig, cap);
}

int td_dbus_r_array_open(td_dbus_reader *r, char elem_type, size_t *data_end) {
  if (r == NULL || data_end == NULL) {
    return TD_ERR_INVALID;
  }
  size_t ea = td_dbus_type_alignment(elem_type);
  if (ea == 0) {
    return TD_ERR_INVALID;
  }
  uint32_t n = 0;
  int rc = td_dbus_r_u32(r, &n);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_r_align(r, ea);
  if (rc != TD_OK) {
    return rc;
  }
  if ((size_t)n > r->len - r->pos) {
    return TD_ERR_IO;
  }
  *data_end = r->pos + n;
  return TD_OK;
}

static void copy_name(char *dst, size_t cap, const char *src) {
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1u;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static int write_field_str(td_dbus_writer *w, uint8_t code, char variant,
                           const char *value) {
  int rc = td_dbus_w_align(w, 8);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_byte(w, code);
  if (rc != TD_OK) {
    return rc;
  }
  char sig[2] = {variant, '\0'};
  rc = td_dbus_w_signature(w, sig); /* variant type: "o", "s" or "g" */
  if (rc != TD_OK) {
    return rc;
  }
  if (variant == 'g') {
    return td_dbus_w_signature(w, value);
  }
  return td_dbus_w_string(w, value);
}

static int write_field_u32(td_dbus_writer *w, uint8_t code, uint32_t value) {
  int rc = td_dbus_w_align(w, 8);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_byte(w, code);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_w_signature(w, "u");
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_w_u32(w, value);
}

static int build_envelope(uint8_t type, uint8_t flags, uint32_t serial,
                          const char *path, const char *interface,
                          const char *member, const char *error_name,
                          const char *destination, const char *sender,
                          int has_reply_serial, uint32_t reply_serial,
                          const char *signature, const void *body,
                          size_t body_len, void *out, size_t cap,
                          size_t *out_len) {
  if (out == NULL || out_len == NULL || type < TD_DBUS_METHOD_CALL ||
      type > TD_DBUS_SIGNAL) {
    return TD_ERR_INVALID;
  }
  if (body_len != 0 && body == NULL) {
    return TD_ERR_INVALID;
  }
  if (body_len > 0xFFFFFFFFu) {
    return TD_ERR_INVALID;
  }

  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);

  int rc = td_dbus_w_byte(&w, 'l'); /* little-endian */
  if (rc == TD_OK) rc = td_dbus_w_byte(&w, type);
  if (rc == TD_OK) rc = td_dbus_w_byte(&w, flags);
  if (rc == TD_OK) rc = td_dbus_w_byte(&w, 1u); /* protocol version */
  if (rc == TD_OK) rc = td_dbus_w_u32(&w, (uint32_t)body_len);
  if (rc == TD_OK) rc = td_dbus_w_u32(&w, serial);
  if (rc == TD_OK) rc = td_dbus_w_u32(&w, 0u); /* header-fields length (patch) */
  if (rc == TD_OK) rc = td_dbus_w_align(&w, 8); /* array data starts at 16 */
  if (rc != TD_OK) {
    return rc;
  }

  size_t fields_start = w.len;
  if (path != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_PATH, 'o', path);
  }
  if (rc == TD_OK && interface != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_INTERFACE, 's', interface);
  }
  if (rc == TD_OK && member != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_MEMBER, 's', member);
  }
  if (rc == TD_OK && error_name != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_ERROR_NAME, 's', error_name);
  }
  if (rc == TD_OK && has_reply_serial) {
    rc = write_field_u32(&w, TD_DBUS_FIELD_REPLY_SERIAL, reply_serial);
  }
  if (rc == TD_OK && destination != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_DESTINATION, 's', destination);
  }
  if (rc == TD_OK && sender != NULL) {
    rc = write_field_str(&w, TD_DBUS_FIELD_SENDER, 's', sender);
  }
  if (rc == TD_OK && signature != NULL && signature[0] != '\0') {
    rc = write_field_str(&w, TD_DBUS_FIELD_SIGNATURE, 'g', signature);
  }
  if (rc != TD_OK) {
    return rc;
  }
  size_t fields_len = w.len - fields_start;
  if (fields_len > 0xFFFFFFFFu) {
    return TD_ERR_INVALID;
  }
  /* Patch the header-fields array length (offset 12, little-endian). */
  put_u32(w.buf + 12, (uint32_t)fields_len);

  rc = td_dbus_w_align(&w, 8); /* body alignment */
  if (rc != TD_OK) {
    return rc;
  }
  if (body_len != 0) {
    rc = w_raw(&w, body, body_len);
    if (rc != TD_OK) {
      return rc;
    }
  }
  *out_len = w.len;
  return TD_OK;
}

int td_dbus_build_message(uint8_t type, uint8_t flags, uint32_t serial,
                          const char *path, const char *interface,
                          const char *member, const char *destination,
                          const char *signature, const void *body,
                          size_t body_len, void *out, size_t cap,
                          size_t *out_len) {
  return build_envelope(type, flags, serial, path, interface, member, NULL,
                        destination, NULL, 0, 0, signature, body, body_len, out,
                        cap, out_len);
}

int td_dbus_build_message_from(uint8_t type, uint8_t flags, uint32_t serial,
                               const char *sender, const char *path,
                               const char *interface, const char *member,
                               const char *destination, const char *signature,
                               const void *body, size_t body_len, void *out,
                               size_t cap, size_t *out_len) {
  if (sender == NULL) {
    return TD_ERR_INVALID;
  }
  return build_envelope(type, flags, serial, path, interface, member, NULL,
                        destination, sender, 0, 0, signature, body, body_len,
                        out, cap, out_len);
}

int td_dbus_build_reply(uint8_t type, uint8_t flags, uint32_t serial,
                        uint32_t reply_serial, const char *destination,
                        const char *error_name, const char *signature,
                        const void *body, size_t body_len, void *out,
                        size_t cap, size_t *out_len) {
  if (reply_serial == 0) {
    return TD_ERR_INVALID;
  }
  return build_envelope(type, flags, serial, NULL, NULL, NULL, error_name,
                        destination, NULL, 1, reply_serial, signature, body,
                        body_len, out, cap, out_len);
}

int td_dbus_parse_message(const void *buf, size_t len, td_dbus_message *out) {
  if (buf == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));

  td_dbus_reader r;
  td_dbus_reader_init(&r, buf, len);

  uint8_t endian = 0, type = 0, flags = 0, version = 0;
  uint32_t body_len = 0, serial = 0, fields_len = 0;
  int rc = td_dbus_r_byte(&r, &endian);
  if (rc != TD_OK) return rc;
  if (endian != 'l') {
    return TD_ERR_NOTFOUND; /* big-endian messages unsupported */
  }
  if ((rc = td_dbus_r_byte(&r, &type)) != TD_OK) return rc;
  if ((rc = td_dbus_r_byte(&r, &flags)) != TD_OK) return rc;
  if ((rc = td_dbus_r_byte(&r, &version)) != TD_OK) return rc;
  if ((rc = td_dbus_r_u32(&r, &body_len)) != TD_OK) return rc;
  if ((rc = td_dbus_r_u32(&r, &serial)) != TD_OK) return rc;
  if ((rc = td_dbus_r_u32(&r, &fields_len)) != TD_OK) return rc;
  if (version != 1u) {
    return TD_ERR_NOTFOUND;
  }
  if ((rc = td_dbus_r_align(&r, 8)) != TD_OK) return rc;

  size_t fields_end = r.pos + fields_len;
  if (fields_end > len) {
    return TD_ERR_IO;
  }

  out->type = type;
  out->flags = flags;
  out->version = version;
  out->serial = serial;
  out->body_len = body_len;

  while (r.pos < fields_end) {
    if ((rc = td_dbus_r_align(&r, 8)) != TD_OK) return rc;
    if (r.pos >= fields_end) {
      break;
    }
    uint8_t code = 0;
    if ((rc = td_dbus_r_byte(&r, &code)) != TD_OK) return rc;
    char vsig[8];
    if ((rc = td_dbus_r_signature(&r, vsig, sizeof(vsig))) != TD_OK) return rc;

    switch (vsig[0]) {
      case 'o':
      case 's': {
        char tmp[TD_DBUS_NAME_MAX];
        int trc = td_dbus_r_string(&r, tmp, sizeof(tmp));
        if (trc != TD_OK) return trc;
        switch (code) {
          case TD_DBUS_FIELD_PATH:
            copy_name(out->path, sizeof(out->path), tmp);
            break;
          case TD_DBUS_FIELD_INTERFACE:
            copy_name(out->interface, sizeof(out->interface), tmp);
            break;
          case TD_DBUS_FIELD_MEMBER:
            copy_name(out->member, sizeof(out->member), tmp);
            break;
          case TD_DBUS_FIELD_ERROR_NAME:
            copy_name(out->error_name, sizeof(out->error_name), tmp);
            break;
          case TD_DBUS_FIELD_DESTINATION:
            copy_name(out->destination, sizeof(out->destination), tmp);
            break;
          case TD_DBUS_FIELD_SENDER:
            copy_name(out->sender, sizeof(out->sender), tmp);
            break;
          default:
            break; /* unknown string field: ignore */
        }
        break;
      }
      case 'g': {
        char tmp[TD_DBUS_NAME_MAX];
        int grc = td_dbus_r_signature(&r, tmp, sizeof(tmp));
        if (grc != TD_OK) return grc;
        if (code == TD_DBUS_FIELD_SIGNATURE) {
          copy_name(out->signature, sizeof(out->signature), tmp);
        }
        break;
      }
      case 'u': {
        uint32_t v = 0;
        if ((rc = td_dbus_r_u32(&r, &v)) != TD_OK) return rc;
        if (code == TD_DBUS_FIELD_REPLY_SERIAL) {
          out->has_reply_serial = 1;
          out->reply_serial = v;
        } else if (code == TD_DBUS_FIELD_UNIX_FDS) {
          out->unix_fds = v;
        }
        break;
      }
      case 'b': {
        int v = 0;
        if ((rc = td_dbus_r_bool(&r, &v)) != TD_OK) return rc;
        break;
      }
      case 'y': {
        uint8_t v = 0;
        if ((rc = td_dbus_r_byte(&r, &v)) != TD_OK) return rc;
        break;
      }
      case 'n':
      case 'q': {
        uint16_t v = 0;
        if ((rc = td_dbus_r_u16(&r, &v)) != TD_OK) return rc;
        break;
      }
      case 'x':
      case 't': {
        uint64_t v = 0;
        if ((rc = td_dbus_r_u64(&r, &v)) != TD_OK) return rc;
        break;
      }
      default:
        return TD_ERR_NOTFOUND; /* unsupported header-field value type */
    }
  }

  out->body_offset = (fields_end + 7u) & ~(size_t)7u;
  if (out->body_offset + body_len > len) {
    return TD_ERR_IO;
  }
  return TD_OK;
}