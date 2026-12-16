/* td-portal.c — xdg-desktop-portal backend codec (OpenURI / FileChooser). */
#include "td-portal.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"
#include "td-msg.h"

const char *td_portal_response_name(int code) {
  switch (code) {
  case TD_PORTAL_SUCCESS:
    return "success";
  case TD_PORTAL_CANCELLED:
    return "cancelled";
  case TD_PORTAL_OTHER:
    return "other";
  default:
    return NULL;
  }
}

static int ci_eq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    char ca = *a;
    char cb = *b;
    if (ca >= 'A' && ca <= 'Z') {
      ca = (char)(ca - 'A' + 'a');
    }
    if (cb >= 'A' && cb <= 'Z') {
      cb = (char)(cb - 'A' + 'a');
    }
    if (ca != cb) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

int td_portal_response_parse(const char *code, int *out) {
  if (code == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (ci_eq(code, "success")) {
    *out = TD_PORTAL_SUCCESS;
    return TD_OK;
  }
  if (ci_eq(code, "cancelled")) {
    *out = TD_PORTAL_CANCELLED;
    return TD_OK;
  }
  if (ci_eq(code, "other")) {
    *out = TD_PORTAL_OTHER;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

static const td_portal_option *find_option(const td_portal_options *o,
                                           const char *key);

static void filters_append(td_portal_options *opts, const char *glob) {
  if (opts == NULL || glob == NULL || glob[0] == '\0') return;
  size_t used = strlen(opts->filters);
  size_t add = strlen(glob);
  if (used > 0) {
    if (used + 1 >= sizeof(opts->filters)) return;
    opts->filters[used++] = '|';
    opts->filters[used] = '\0';
  }
  if (used + add >= sizeof(opts->filters)) return;
  memcpy(opts->filters + used, glob, add + 1);
}

/* Parse an a{sv} into `opts` (capacity TD_PORTAL_MAX_OPTIONS; extras dropped).
 * Scalars (s/o, b, u/i) are stored; the FileChooser `filters` array is parsed
 * into opts->filters; `ay` (e.g. current_folder) is skipped. */
static int parse_options(td_dbus_reader *r, td_portal_options *opts) {
  size_t data_end = 0;
  if (td_dbus_r_array_open(r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r->pos < data_end) {
    if (td_dbus_r_dict_entry_begin(r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_DBUS_NAME_MAX];
    if (td_dbus_r_string(r, key, sizeof(key)) != TD_OK) {
      return TD_ERR_IO;
    }
    char sig[64];
    if (td_dbus_r_variant_header(r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    td_portal_option opt;
    memset(&opt, 0, sizeof(opt));
    snprintf(opt.key, sizeof(opt.key), "%s", key);
    switch (sig[0]) {
    case 's':
    case 'o':
      opt.kind = TD_PORTAL_OPT_STRING;
      if (td_dbus_r_string(r, opt.str, sizeof(opt.str)) != TD_OK) {
        return TD_ERR_IO;
      }
      break;
    case 'b': {
      int b = 0;
      if (td_dbus_r_bool(r, &b) != TD_OK) {
        return TD_ERR_IO;
      }
      opt.kind = TD_PORTAL_OPT_BOOL;
      opt.b = b;
      break;
    }
    case 'u': {
      uint32_t u = 0;
      if (td_dbus_r_u32(r, &u) != TD_OK) {
        return TD_ERR_IO;
      }
      opt.kind = TD_PORTAL_OPT_UINT;
      opt.u = u;
      break;
    }
    case 'i': {
      /* Signed, stored as its two's-complement uint32. */
      uint32_t u = 0;
      if (td_dbus_r_u32(r, &u) != TD_OK) {
        return TD_ERR_IO;
      }
      opt.kind = TD_PORTAL_OPT_UINT;
      opt.u = u;
      break;
    }
    case 'a':
      if (sig[1] == 'y') {
        uint32_t len = 0;
        if (td_dbus_r_u32(r, &len) != TD_OK) return TD_ERR_IO;
        if (r->pos + len > r->len) return TD_ERR_IO;
        r->pos += len;
        opt.kind = TD_PORTAL_OPT_STRING;
        opt.str[0] = '\0';
      } else if (sig[1] == '(') {
        size_t data_end = 0;
        if (td_dbus_r_array_open(r, '(', &data_end) != TD_OK) {
          return TD_ERR_IO;
        }
        while (r->pos < data_end) {
          if (td_dbus_r_struct_begin(r) != TD_OK) {
            return TD_ERR_IO;
          }
          char fname[TD_DBUS_NAME_MAX];
          if (td_dbus_r_string(r, fname, sizeof(fname)) != TD_OK) {
            return TD_ERR_IO;
          }
          td_portal_options inner;
          memset(&inner, 0, sizeof(inner));
          if (parse_options(r, &inner) != TD_OK) {
            return TD_ERR_IO;
          }
          const td_portal_option *g = find_option(&inner, "glob");
          if (g != NULL && g->kind == TD_PORTAL_OPT_STRING) {
            filters_append(opts, g->str);
          }
        }
        opt.kind = TD_PORTAL_OPT_STRING;
        opt.str[0] = '\0';
      } else {
        return TD_ERR_IO; /* unsupported array element type */
      }
      break;
    default:
      return TD_ERR_IO; /* unsupported variant type */
    }
    if (opts != NULL && opts->count < TD_PORTAL_MAX_OPTIONS) {
      opts->items[opts->count++] = opt;
    }
  }
  if (r->pos != data_end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static const td_portal_option *find_option(const td_portal_options *o,
                                           const char *key) {
  if (o == NULL || key == NULL) {
    return NULL;
  }
  for (size_t i = 0; i < o->count; i++) {
    if (strcmp(o->items[i].key, key) == 0) {
      return &o->items[i];
    }
  }
  return NULL;
}

int td_portal_options_get_str(const td_portal_options *o, const char *key,
                              char *out, size_t cap) {
  const td_portal_option *it = find_option(o, key);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  if (it->kind != TD_PORTAL_OPT_STRING) {
    return TD_ERR_INVALID;
  }
  snprintf(out, cap, "%s", it->str);
  return TD_OK;
}

int td_portal_options_get_uint(const td_portal_options *o, const char *key,
                               uint32_t *out) {
  const td_portal_option *it = find_option(o, key);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  if (it->kind != TD_PORTAL_OPT_UINT) {
    return TD_ERR_INVALID;
  }
  *out = it->u;
  return TD_OK;
}

int td_portal_options_get_bool(const td_portal_options *o, const char *key,
                               int *out) {
  const td_portal_option *it = find_option(o, key);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  if (it->kind != TD_PORTAL_OPT_BOOL) {
    return TD_ERR_INVALID;
  }
  *out = it->b;
  return TD_OK;
}

static int parse_open_uri_body(td_dbus_reader *r, char *parent_window,
                               size_t pcap, char *uri, size_t ucap,
                               td_portal_options *opts) {
  char pw[TD_DBUS_NAME_MAX];
  char u[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(r, pw, sizeof(pw)) != TD_OK ||
      td_dbus_r_string(r, u, sizeof(u)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parse_options(r, opts) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parent_window != NULL) {
    snprintf(parent_window, pcap, "%s", pw);
  }
  if (uri != NULL) {
    snprintf(uri, ucap, "%s", u);
  }
  return TD_OK;
}

int td_portal_parse_open_uri(const void *body, size_t body_len,
                             char *parent_window, size_t pcap, char *uri,
                             size_t ucap, td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  return parse_open_uri_body(&r, parent_window, pcap, uri, ucap, opts);
}

int td_portal_parse_open_uri_backend(const void *body, size_t body_len,
                                     char *handle, size_t hcap,
                                     char *parent_window, size_t pcap,
                                     char *uri, size_t ucap,
                                     td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char h[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, h, sizeof(h)) != TD_OK) {
    return TD_ERR_IO;
  }
  int rc = parse_open_uri_body(&r, parent_window, pcap, uri, ucap, opts);
  if (rc != TD_OK) {
    return rc;
  }
  if (handle != NULL) {
    snprintf(handle, hcap, "%s", h);
  }
  return TD_OK;
}

static int parse_file_chooser_body(td_dbus_reader *r, char *parent_window,
                                   size_t pcap, char *title, size_t tcap,
                                   td_portal_options *opts) {
  char pw[TD_DBUS_NAME_MAX];
  char t[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(r, pw, sizeof(pw)) != TD_OK ||
      td_dbus_r_string(r, t, sizeof(t)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parse_options(r, opts) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parent_window != NULL) {
    snprintf(parent_window, pcap, "%s", pw);
  }
  if (title != NULL) {
    snprintf(title, tcap, "%s", t);
  }
  return TD_OK;
}

int td_portal_parse_file_chooser(const void *body, size_t body_len,
                                 char *parent_window, size_t pcap, char *title,
                                 size_t tcap, td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  return parse_file_chooser_body(&r, parent_window, pcap, title, tcap, opts);
}

int td_portal_parse_file_chooser_backend(
    const void *body, size_t body_len, char *handle, size_t hcap,
    char *parent_window, size_t pcap, char *title, size_t tcap,
    td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char h[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, h, sizeof(h)) != TD_OK) {
    return TD_ERR_IO;
  }
  int rc = parse_file_chooser_body(&r, parent_window, pcap, title, tcap, opts);
  if (rc != TD_OK) {
    return rc;
  }
  if (handle != NULL) {
    snprintf(handle, hcap, "%s", h);
  }
  return TD_OK;
}

int td_portal_build_response_u(int code, void *out, size_t cap, size_t *out_len) {
  if (out == NULL || out_len == NULL || td_portal_response_name(code) == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_u32(&w, (uint32_t)code);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_portal_parse_response_u(const void *body, size_t body_len, int *code) {
  if (body == NULL || code == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  uint32_t u = 0;
  if (td_dbus_r_u32(&r, &u) != TD_OK) {
    return TD_ERR_IO;
  }
  *code = (int)u;
  return TD_OK;
}

int td_portal_build_file_chooser_response(int code, const char *const *uris,
                                          size_t n, void *out, size_t cap,
                                          size_t *out_len) {
  if (out == NULL || out_len == NULL || td_portal_response_name(code) == NULL) {
    return TD_ERR_INVALID;
  }
  if (n > 0 && uris == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark_outer;
  td_dbus_array_mark mark_inner;
  int rc;
  if ((rc = td_dbus_w_struct_begin(&w)) != TD_OK ||
      (rc = td_dbus_w_u32(&w, (uint32_t)code)) != TD_OK ||
      (rc = td_dbus_w_array_open(&w, '{', &mark_outer)) != TD_OK ||
      (rc = td_dbus_w_dict_entry_begin(&w)) != TD_OK ||
      (rc = td_dbus_w_string(&w, "uris")) != TD_OK ||
      (rc = td_dbus_w_variant_header(&w, "as")) != TD_OK ||
      (rc = td_dbus_w_array_open(&w, 's', &mark_inner)) != TD_OK) {
    return rc;
  }
  for (size_t i = 0; i < n; i++) {
    if ((rc = td_dbus_w_string(&w, uris[i])) != TD_OK) {
      return rc;
    }
  }
  if ((rc = td_dbus_w_array_close(&w, &mark_inner)) != TD_OK ||
      (rc = td_dbus_w_array_close(&w, &mark_outer)) != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_portal_parse_file_chooser_response(const void *body, size_t body_len,
                                          int *code,
                                          char uris[][TD_PORTAL_STR_MAX],
                                          size_t cap, size_t *count) {
  if (body == NULL || code == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  uint32_t u = 0;
  if (td_dbus_r_struct_begin(&r) != TD_OK || td_dbus_r_u32(&r, &u) != TD_OK) {
    return TD_ERR_IO;
  }
  *code = (int)u;

  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_DBUS_NAME_MAX];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK) {
      return TD_ERR_IO;
    }
    char sig[64];
    if (td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "uris") == 0 && sig[0] == 'a') {
      size_t uris_end = 0;
      if (td_dbus_r_array_open(&r, 's', &uris_end) != TD_OK) {
        return TD_ERR_IO;
      }
      while (r.pos < uris_end) {
        char one[TD_PORTAL_STR_MAX];
        if (td_dbus_r_string(&r, one, sizeof(one)) != TD_OK) {
          return TD_ERR_IO;
        }
        if (uris != NULL && *count < cap) {
          snprintf(uris[*count], TD_PORTAL_STR_MAX, "%s", one);
          (*count)++;
        }
      }
      if (r.pos != uris_end) {
        return TD_ERR_IO;
      }
    } else {
      return TD_ERR_IO; /* only results["uris"] is understood */
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* --- request handles + method dispatch --- */

const char *td_portal_method_name(td_portal_method m) {
  switch (m) {
  case TD_PORTAL_METHOD_OPEN_URI:
    return "OpenURI";
  case TD_PORTAL_METHOD_FILE_CHOOSER:
    return "OpenFile";
  case TD_PORTAL_METHOD_SETTINGS_READ_ALL:
    return "ReadAll";
  case TD_PORTAL_METHOD_SETTINGS_READ:
    return "Read";
  case TD_PORTAL_METHOD_SCREENSHOT:
    return "Screenshot";
  default:
    return NULL;
  }
}

#define TD_PORTAL_QUEUE_MAX 16

struct td_portal_queue {
  td_portal_request_entry items[TD_PORTAL_QUEUE_MAX];
  uint32_t count;
};

td_portal_queue *td_portal_queue_create(void) {
  td_portal_queue *q = calloc(1, sizeof(*q));
  return q;
}

void td_portal_queue_destroy(td_portal_queue *q) { free(q); }

static int queue_find_index(const td_portal_queue *q, const char *path) {
  for (uint32_t i = 0; i < q->count; i++) {
    if (strcmp(q->items[i].path, path) == 0) {
      return (int)i;
    }
  }
  return -1;
}

int td_portal_queue_push(td_portal_queue *q, const td_portal_request_entry *e) {
  if (q == NULL || e == NULL || e->path[0] == '\0') {
    return TD_ERR_INVALID;
  }
  if (q->count >= TD_PORTAL_QUEUE_MAX) {
    return TD_ERR_BUSY;
  }
  if (queue_find_index(q, e->path) >= 0) {
    return TD_ERR_INVALID;
  }
  q->items[q->count++] = *e;
  return TD_OK;
}

int td_portal_queue_pop(td_portal_queue *q, td_portal_request_entry *out) {
  if (q == NULL || q->count == 0) {
    return TD_ERR_NOTFOUND;
  }
  if (out != NULL) {
    *out = q->items[0];
  }
  for (uint32_t i = 0; i + 1 < q->count; i++) {
    q->items[i] = q->items[i + 1];
  }
  q->count--;
  return TD_OK;
}

int td_portal_queue_remove(td_portal_queue *q, const char *path,
                           td_portal_request_entry *out) {
  if (q == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  int idx = queue_find_index(q, path);
  if (idx < 0) {
    return TD_ERR_NOTFOUND;
  }
  if (out != NULL) {
    *out = q->items[idx];
  }
  for (uint32_t i = (uint32_t)idx; i + 1 < q->count; i++) {
    q->items[i] = q->items[i + 1];
  }
  q->count--;
  return TD_OK;
}

int td_portal_queue_find(const td_portal_queue *q, const char *path,
                         td_portal_request_entry *out) {
  if (q == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  int idx = queue_find_index(q, path);
  if (idx < 0) {
    return TD_ERR_NOTFOUND;
  }
  if (out != NULL) {
    *out = q->items[idx];
  }
  return TD_OK;
}

uint32_t td_portal_queue_count(const td_portal_queue *q) {
  return q != NULL ? q->count : 0;
}

int td_portal_build_cancelled(uint32_t code, void *out, size_t cap,
                              size_t *out_len) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  if (td_dbus_w_u32(&w, code) != TD_OK ||
      td_dbus_w_array_open(&w, '{', &mark) != TD_OK ||
      td_dbus_w_array_close(&w, &mark) != TD_OK) {
    return TD_ERR_IO;
  }
  if (out_len != NULL) {
    *out_len = w.len;
  }
  return TD_OK;
}

uint32_t td_portal_interface_version(const char *iface) {
  if (iface == NULL) {
    return 0;
  }
  if (strcmp(iface, TD_PORTAL_IMPL_SETTINGS) == 0 ||
      strcmp(iface, TD_PORTAL_IMPL_OPENURI) == 0 ||
      strcmp(iface, TD_PORTAL_IMPL_FILECHOOSER) == 0 ||
      strcmp(iface, TD_PORTAL_IMPL_SCREENSHOT) == 0 ||
      strcmp(iface, TD_PORTAL_FRONTEND_SETTINGS) == 0 ||
      strcmp(iface, TD_PORTAL_FRONTEND_OPENURI) == 0 ||
      strcmp(iface, TD_PORTAL_FRONTEND_FILECHOOSER) == 0 ||
      strcmp(iface, TD_PORTAL_FRONTEND_SCREENSHOT) == 0 ||
      strcmp(iface, "org.freedesktop.portal.Desktop") == 0) {
    return 1;
  }
  return 0;
}

int td_portal_parse_property_get(const void *body, size_t body_len, char *iface,
                                 size_t icap, char *prop, size_t pcap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char iface_tmp[TD_DBUS_NAME_MAX];
  char prop_tmp[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, iface_tmp, sizeof(iface_tmp)) != TD_OK ||
      td_dbus_r_string(&r, prop_tmp, sizeof(prop_tmp)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (iface != NULL && icap > 0) {
    snprintf(iface, icap, "%s", iface_tmp);
  }
  if (prop != NULL && pcap > 0) {
    snprintf(prop, pcap, "%s", prop_tmp);
  }
  return TD_OK;
}

int td_portal_build_version_variant(uint32_t version, void *out, size_t cap,
                                    size_t *out_len) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  if (td_dbus_w_variant_header(&w, "u") != TD_OK ||
      td_dbus_w_u32(&w, version) != TD_OK) {
    return TD_ERR_IO;
  }
  if (out_len != NULL) {
    *out_len = w.len;
  }
  return TD_OK;
}

int td_portal_build_version_dict(uint32_t version, void *out, size_t cap,
                                 size_t *out_len) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  if (td_dbus_w_array_open(&w, '{', &mark) != TD_OK ||
      td_dbus_w_align(&w, 8) != TD_OK ||
      td_dbus_w_string(&w, "version") != TD_OK ||
      td_dbus_w_variant_header(&w, "u") != TD_OK ||
      td_dbus_w_u32(&w, version) != TD_OK ||
      td_dbus_w_array_close(&w, &mark) != TD_OK) {
    return TD_ERR_IO;
  }
  if (out_len != NULL) {
    *out_len = w.len;
  }
  return TD_OK;
}

int td_portal_path_is_request(const char *path) {
  static const char prefix[] = "/org/freedesktop/portal/desktop/request/";
  return path != NULL && strncmp(path, prefix, sizeof(prefix) - 1) == 0;
}

td_portal_method td_portal_method_from_member(const char *member) {
  if (member == NULL) {
    return TD_PORTAL_METHOD_UNKNOWN;
  }
  if (strcmp(member, "OpenURI") == 0) {
    return TD_PORTAL_METHOD_OPEN_URI;
  }
  if (strcmp(member, "OpenFile") == 0) {
    return TD_PORTAL_METHOD_FILE_CHOOSER;
  }
  if (strcmp(member, "ReadAll") == 0) {
    return TD_PORTAL_METHOD_SETTINGS_READ_ALL;
  }
  if (strcmp(member, "Read") == 0) {
    return TD_PORTAL_METHOD_SETTINGS_READ;
  }
  if (strcmp(member, "Screenshot") == 0) {
    return TD_PORTAL_METHOD_SCREENSHOT;
  }
  return TD_PORTAL_METHOD_UNKNOWN;
}

const char *td_portal_method_interface(td_portal_method m) {
  switch (m) {
  case TD_PORTAL_METHOD_OPEN_URI:
    return TD_PORTAL_IMPL_OPENURI;
  case TD_PORTAL_METHOD_FILE_CHOOSER:
    return TD_PORTAL_IMPL_FILECHOOSER;
  case TD_PORTAL_METHOD_SETTINGS_READ_ALL:
  case TD_PORTAL_METHOD_SETTINGS_READ:
    return TD_PORTAL_IMPL_SETTINGS;
  case TD_PORTAL_METHOD_SCREENSHOT:
    return TD_PORTAL_IMPL_SCREENSHOT;
  default:
    return NULL;
  }
}

int td_portal_token_valid(const char *token) {
  if (token == NULL || token[0] == '\0') {
    return 0;
  }
  size_t n = strlen(token);
  if (n > TD_DBUS_NAME_MAX - 1) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = token[i];
    int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
             (c >= '0' && c <= '9') || c == '_';
    if (!ok) {
      return 0;
    }
  }
  return 1;
}

int td_portal_request_path(const char *sender, const char *token, char *out,
                           size_t cap) {
  if (sender == NULL || token == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  const char *s = sender;
  if (s[0] == ':') {
    s++;
  }
  if (s[0] == '\0' || !td_portal_token_valid(token)) {
    return TD_ERR_INVALID;
  }
  for (const char *p = s; *p != '\0'; p++) {
    char c = *p;
    int ok = (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
             (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-';
    if (!ok) {
      return TD_ERR_INVALID;
    }
  }
  char clean[TD_DBUS_NAME_MAX];
  size_t si = 0;
  for (const char *p = s; *p != '\0'; p++) {
    if (si + 1 >= sizeof(clean)) {
      return TD_ERR_INVALID;
    }
    clean[si++] = (*p == '.' || *p == '-') ? '_' : *p;
  }
  clean[si] = '\0';

  int n = snprintf(out, cap, "/org/freedesktop/portal/desktop/request/%s/%s",
                   clean, token);
  if (n < 0) {
    return TD_ERR_IO;
  }
  if ((size_t)n >= cap) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_portal_options_handle_token(const td_portal_options *o, char *out,
                                   size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  const td_portal_option *it = find_option(o, "handle_token");
  const char *token = TD_PORTAL_DEFAULT_HANDLE_TOKEN;
  if (it != NULL) {
    if (it->kind != TD_PORTAL_OPT_STRING || !td_portal_token_valid(it->str)) {
      return TD_ERR_INVALID;
    }
    token = it->str;
  }
  int n = snprintf(out, cap, "%s", token);
  if (n < 0) {
    return TD_ERR_IO;
  }
  if ((size_t)n >= cap) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* --- Settings backend --- */

static char *portal_dup(const char *str) {
  size_t n = strlen(str);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, str, n + 1);
  }
  return copy;
}

struct td_portal_setting {
  char *ns;
  char *key;
  char *value;
};

struct td_portal_settings {
  struct td_portal_setting items[TD_PORTAL_MAX_SETTINGS];
  uint32_t count;
};

td_portal_settings *td_portal_settings_create(void) {
  return calloc(1, sizeof(td_portal_settings));
}

void td_portal_settings_destroy(td_portal_settings *s) {
  if (s == NULL) {
    return;
  }
  for (uint32_t i = 0; i < s->count; i++) {
    free(s->items[i].ns);
    free(s->items[i].key);
    free(s->items[i].value);
  }
  free(s);
}

int td_portal_settings_set(td_portal_settings *s, const char *ns,
                           const char *key, const char *value) {
  if (s == NULL || ns == NULL || ns[0] == '\0' || key == NULL ||
      key[0] == '\0' || value == NULL) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < s->count; i++) {
    if (strcmp(s->items[i].ns, ns) == 0 &&
        strcmp(s->items[i].key, key) == 0) {
      char *copy = portal_dup(value);
      if (copy == NULL) {
        return TD_ERR_NOMEM;
      }
      free(s->items[i].value);
      s->items[i].value = copy;
      return TD_OK;
    }
  }
  if (s->count == TD_PORTAL_MAX_SETTINGS) {
    return TD_ERR_BUSY;
  }
  char *ns_copy = portal_dup(ns);
  char *key_copy = portal_dup(key);
  char *val_copy = portal_dup(value);
  if (ns_copy == NULL || key_copy == NULL || val_copy == NULL) {
    free(ns_copy);
    free(key_copy);
    free(val_copy);
    return TD_ERR_NOMEM;
  }
  struct td_portal_setting *it = &s->items[s->count];
  it->ns = ns_copy;
  it->key = key_copy;
  it->value = val_copy;
  s->count++;
  return TD_OK;
}

static const struct td_portal_setting *setting_find(const td_portal_settings *s,
                                                    const char *ns,
                                                    const char *key) {
  if (s == NULL || ns == NULL || key == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < s->count; i++) {
    if (strcmp(s->items[i].ns, ns) == 0 &&
        strcmp(s->items[i].key, key) == 0) {
      return &s->items[i];
    }
  }
  return NULL;
}

int td_portal_settings_get(const td_portal_settings *s, const char *ns,
                           const char *key, char *out, size_t cap) {
  if (s == NULL || ns == NULL || key == NULL) {
    return TD_ERR_INVALID;
  }
  const struct td_portal_setting *it = setting_find(s, ns, key);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (out != NULL && cap > 0) {
    snprintf(out, cap, "%s", it->value);
  }
  return TD_OK;
}

uint32_t td_portal_settings_count(const td_portal_settings *s) {
  return s != NULL ? s->count : 0;
}

int td_portal_parse_settings_read_all(const void *body, size_t body_len,
                                      char *ns, size_t cap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char tmp[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, tmp, sizeof(tmp)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (ns != NULL && cap > 0) {
    snprintf(ns, cap, "%s", tmp);
  }
  return TD_OK;
}

int td_portal_parse_settings_read(const void *body, size_t body_len, char *ns,
                                  size_t ncap, char *key, size_t kcap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char ns_tmp[TD_DBUS_NAME_MAX];
  char key_tmp[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, ns_tmp, sizeof(ns_tmp)) != TD_OK ||
      td_dbus_r_string(&r, key_tmp, sizeof(key_tmp)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (ns != NULL && ncap > 0) {
    snprintf(ns, ncap, "%s", ns_tmp);
  }
  if (key != NULL && kcap > 0) {
    snprintf(key, kcap, "%s", key_tmp);
  }
  return TD_OK;
}

int td_portal_build_settings_read_response(const char *value, void *out,
                                           size_t cap, size_t *out_len) {
  if (value == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_variant_header(&w, "s");
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, value);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_portal_parse_settings_read_response(const void *body, size_t body_len,
                                           char *value, size_t cap) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  char sig[8];
  if (td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (sig[0] != 's') {
    return TD_ERR_IO; /* only string settings are understood */
  }
  char tmp[TD_PORTAL_SETTINGS_VALUE_MAX];
  if (td_dbus_r_string(&r, tmp, sizeof(tmp)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (value != NULL && cap > 0) {
    snprintf(value, cap, "%s", tmp);
  }
  return TD_OK;
}

int td_portal_build_settings_read_all_response(const td_portal_settings *s,
                                               const char *ns, void *out,
                                               size_t cap, size_t *out_len) {
  if (s == NULL || ns == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_array_open(&w, '{', &mark);
  if (rc != TD_OK) {
    return rc;
  }
  for (uint32_t i = 0; i < s->count; i++) {
    const struct td_portal_setting *it = &s->items[i];
    if (strcmp(it->ns, ns) != 0) {
      continue;
    }
    if ((rc = td_dbus_w_dict_entry_begin(&w)) != TD_OK ||
        (rc = td_dbus_w_string(&w, it->key)) != TD_OK ||
        (rc = td_dbus_w_variant_header(&w, "s")) != TD_OK ||
        (rc = td_dbus_w_string(&w, it->value)) != TD_OK) {
      return rc;
    }
  }
  rc = td_dbus_w_array_close(&w, &mark);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_portal_parse_settings_read_all_response(
    const void *body, size_t body_len,
    char keys[][TD_DBUS_NAME_MAX], char values[][TD_PORTAL_SETTINGS_VALUE_MAX],
    size_t cap, size_t *count) {
  if (body == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    char key[TD_DBUS_NAME_MAX];
    char sig[64];
    char value[TD_PORTAL_SETTINGS_VALUE_MAX];
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK ||
        td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (sig[0] != 's') {
      return TD_ERR_IO;
    }
    if (td_dbus_r_string(&r, value, sizeof(value)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (keys != NULL && values != NULL && *count < cap) {
      snprintf(keys[*count], TD_DBUS_NAME_MAX, "%s", key);
      snprintf(values[*count], TD_PORTAL_SETTINGS_VALUE_MAX, "%s", value);
      (*count)++;
    }
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_portal_build_setting_changed(const char *ns, const char *key,
                                    const char *value, void *out, size_t cap,
                                    size_t *out_len) {
  if (ns == NULL || key == NULL || value == NULL || out == NULL ||
      out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, ns);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, key);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "s");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, value);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

/* --- Screenshot backend --- */

int td_portal_parse_screenshot(const void *body, size_t body_len,
                               char *parent_window, size_t pcap,
                               td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  char pw[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, pw, sizeof(pw)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parse_options(&r, opts) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parent_window != NULL && pcap > 0) {
    snprintf(parent_window, pcap, "%s", pw);
  }
  return TD_OK;
}

int td_portal_parse_screenshot_backend(const void *body, size_t body_len,
                                       char *handle, size_t hcap,
                                       char *parent_window, size_t pcap,
                                       td_portal_options *opts) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  if (opts != NULL) {
    opts->count = 0;
    opts->filters[0] = '\0';
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  char h[TD_DBUS_NAME_MAX];
  char pw[TD_DBUS_NAME_MAX];
  if (td_dbus_r_string(&r, h, sizeof(h)) != TD_OK ||
      td_dbus_r_string(&r, pw, sizeof(pw)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (parse_options(&r, opts) != TD_OK) {
    return TD_ERR_IO;
  }
  if (handle != NULL) {
    snprintf(handle, hcap, "%s", h);
  }
  if (parent_window != NULL && pcap > 0) {
    snprintf(parent_window, pcap, "%s", pw);
  }
  return TD_OK;
}

int td_portal_build_screenshot_response(int code, const char *uri, void *out,
                                        size_t cap, size_t *out_len) {  if (out == NULL || out_len == NULL || td_portal_response_name(code) == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  td_dbus_array_mark mark;
  int rc = td_dbus_w_struct_begin(&w);
  if (rc == TD_OK) {
    rc = td_dbus_w_u32(&w, (uint32_t)code);
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_array_open(&w, '{', &mark);
  }
  if (rc != TD_OK) {
    return rc;
  }
  if (uri != NULL) {
    if ((rc = td_dbus_w_dict_entry_begin(&w)) != TD_OK ||
        (rc = td_dbus_w_string(&w, "uri")) != TD_OK ||
        (rc = td_dbus_w_variant_header(&w, "s")) != TD_OK ||
        (rc = td_dbus_w_string(&w, uri)) != TD_OK) {
      return rc;
    }
  }
  rc = td_dbus_w_array_close(&w, &mark);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_portal_parse_screenshot_response(const void *body, size_t body_len,
                                        int *code, char *uri, size_t cap) {
  if (body == NULL || code == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  uint32_t u = 0;
  if (td_dbus_r_struct_begin(&r) != TD_OK || td_dbus_r_u32(&r, &u) != TD_OK) {
    return TD_ERR_IO;
  }
  *code = (int)u;

  int found = 0;
  size_t data_end = 0;
  if (td_dbus_r_array_open(&r, '{', &data_end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r.pos < data_end) {
    if (td_dbus_r_dict_entry_begin(&r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_DBUS_NAME_MAX];
    char sig[64];
    if (td_dbus_r_string(&r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(&r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "uri") != 0 || sig[0] != 's') {
      return TD_ERR_IO; /* only results["uri"] is understood */
    }
    char tmp[TD_PORTAL_STR_MAX];
    if (td_dbus_r_string(&r, tmp, sizeof(tmp)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (uri != NULL && cap > 0) {
      snprintf(uri, cap, "%s", tmp);
    }
    found = 1;
  }
  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  if (!found && uri != NULL && cap > 0) {
    uri[0] = '\0';
  }
  return TD_OK;
}

const char *td_portal_options_filters(const td_portal_options *o) {
  return o != NULL ? o->filters : "";
}
