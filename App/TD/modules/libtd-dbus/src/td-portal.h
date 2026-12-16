/* td-portal.h — minimal xdg-desktop-portal backend codec (no libdbus).
 *
 * Decodes the two `org.freedesktop.impl.portal.*` backend calls the frontend
 * makes (OpenURI, FileChooser.OpenFile) and encodes/decodes their responses, all
 * over the same wire marshaller as the rest of libtd-dbus.  The codec is pure
 * (no I/O) so it is fixture-testable; the D-Bus service binding is a later slice.
 */
#ifndef TD_PORTAL_H
#define TD_PORTAL_H

#include <stddef.h>
#include <stdint.h>

#include "td-msg.h"

/* Frontend + backend names. */
#define TD_PORTAL_SERVICE "org.freedesktop.portal.Desktop"
#define TD_PORTAL_PATH "/org/freedesktop/portal/desktop"
#define TD_PORTAL_FRONTEND_OPENURI "org.freedesktop.portal.OpenURI"
#define TD_PORTAL_FRONTEND_FILECHOOSER "org.freedesktop.portal.FileChooser"
#define TD_PORTAL_FRONTEND_SCREENSHOT "org.freedesktop.portal.Screenshot"
#define TD_PORTAL_FRONTEND_SETTINGS "org.freedesktop.portal.Settings"
#define TD_PORTAL_REQUEST_IFACE "org.freedesktop.portal.Request"
#define TD_PORTAL_IMPL_FILECHOOSER "org.freedesktop.impl.portal.FileChooser"
#define TD_PORTAL_IMPL_OPENURI "org.freedesktop.impl.portal.OpenURI"
#define TD_PORTAL_IMPL_SETTINGS "org.freedesktop.impl.portal.Settings"
#define TD_PORTAL_IMPL_SCREENSHOT "org.freedesktop.impl.portal.Screenshot"

/* Fallback handle token when a request carries no "handle_token" option (the
 * xdg-desktop-portal frontend uses "t"). */
#define TD_PORTAL_DEFAULT_HANDLE_TOKEN "t"

/* xdg-desktop-portal response codes. */
typedef enum {
  TD_PORTAL_SUCCESS = 0,
  TD_PORTAL_CANCELLED = 1,
  TD_PORTAL_OTHER = 2,
} td_portal_response;

/* "success"/"cancelled"/"other"; NULL for a bad value. */
const char *td_portal_response_name(int code);
/* Parse the canonical name (case-insensitive); TD_OK / TD_ERR_INVALID. */
int td_portal_response_parse(const char *code, int *out);

#define TD_PORTAL_MAX_OPTIONS 8
#define TD_PORTAL_STR_MAX TD_DBUS_NAME_MAX

typedef enum {
  TD_PORTAL_OPT_STRING = 0,
  TD_PORTAL_OPT_UINT,
  TD_PORTAL_OPT_BOOL,
} td_portal_opt_kind;

typedef struct {
  char key[TD_DBUS_NAME_MAX];
  int kind;
  char str[TD_PORTAL_STR_MAX];
  uint32_t u;
  int b;
} td_portal_option;

typedef struct {
  td_portal_option items[TD_PORTAL_MAX_OPTIONS];
  size_t count;
  /* Space/pipe-joined `glob` values from the standard FileChooser `filters`
   * option (a(sa{sv})), used by the shell dialog. */
  char filters[TD_PORTAL_STR_MAX];
} td_portal_options;

/* Typed option lookups.  Return TD_OK when present with the right kind, else
 * TD_ERR_NOTFOUND / TD_ERR_INVALID. */
int td_portal_options_get_str(const td_portal_options *o, const char *key,
                              char *out, size_t cap);
int td_portal_options_get_uint(const td_portal_options *o, const char *key,
                               uint32_t *out);
int td_portal_options_get_bool(const td_portal_options *o, const char *key,
                               int *out);
/* The parsed filter globs ("*.txt|*.md"), or "" when none were given. */
const char *td_portal_options_filters(const td_portal_options *o);

/* OpenURI(s parent_window, s uri, a{sv} options).  Each output may be NULL.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_portal_parse_open_uri(const void *body, size_t body_len,
                             char *parent_window, size_t pcap, char *uri,
                             size_t ucap, td_portal_options *opts);

/* FileChooser.OpenFile(s parent_window, s title, a{sv} options). */
int td_portal_parse_file_chooser(const void *body, size_t body_len,
                                 char *parent_window, size_t pcap, char *title,
                                 size_t tcap, td_portal_options *opts);

/* Backend request bodies carry the request handle object path first:
 * OpenURI(o handle, s parent_window, s uri, a{sv} options) and
 * OpenFile(o handle, s parent_window, s title, a{sv} options).  These decode
 * exactly the bodies `org.freedesktop.impl.portal.*` receives from the
 * frontend; each output may be NULL. */
int td_portal_parse_open_uri_backend(const void *body, size_t body_len,
                                     char *handle, size_t hcap,
                                     char *parent_window, size_t pcap,
                                     char *uri, size_t ucap,
                                     td_portal_options *opts);
int td_portal_parse_file_chooser_backend(
    const void *body, size_t body_len, char *handle, size_t hcap,
    char *parent_window, size_t pcap, char *title, size_t tcap,
    td_portal_options *opts);

/* OpenURI response: a bare u (the response code). */
int td_portal_build_response_u(int code, void *out, size_t cap, size_t *out_len);
int td_portal_parse_response_u(const void *body, size_t body_len, int *code);

/* FileChooser.OpenFile response: (u a{sv}) with results["uris"] = as.  The
 * builder takes an array of `n` NUL-terminated uri strings; the parser fills
 * `uris` (each up to TD_PORTAL_STR_MAX bytes, `cap` slots) and writes *count. */
int td_portal_build_file_chooser_response(int code, const char *const *uris,
                                          size_t n, void *out, size_t cap,
                                          size_t *out_len);
int td_portal_parse_file_chooser_response(const void *body, size_t body_len,
                                          int *code, char uris[][TD_PORTAL_STR_MAX],
                                          size_t cap, size_t *count);

/* --- pending request queue (M7: deferred portal requests) --- */

typedef struct {
  char path[TD_DBUS_NAME_MAX];
  char sender[TD_DBUS_NAME_MAX];
  char token[TD_DBUS_NAME_MAX];
  uint32_t kind; /* td_portal_method of the originating call */
} td_portal_request_entry;

typedef struct td_portal_queue td_portal_queue;

td_portal_queue *td_portal_queue_create(void);
void td_portal_queue_destroy(td_portal_queue *q);

/* FIFO push (capacity 16).  TD_OK / TD_ERR_INVALID (empty path / duplicate) /
 * TD_ERR_BUSY (full). */
int td_portal_queue_push(td_portal_queue *q, const td_portal_request_entry *e);
/* Oldest entry, or TD_ERR_NOTFOUND. */
int td_portal_queue_pop(td_portal_queue *q, td_portal_request_entry *out);
/* Remove by request path (Request.Close); TD_OK / TD_ERR_NOTFOUND. */
int td_portal_queue_remove(td_portal_queue *q, const char *path,
                           td_portal_request_entry *out);
int td_portal_queue_find(const td_portal_queue *q, const char *path,
                         td_portal_request_entry *out);
uint32_t td_portal_queue_count(const td_portal_queue *q);

/* Response body `u code` + an empty results dict (Request.Close -> code 2). */
int td_portal_build_cancelled(uint32_t code, void *out, size_t cap,
                              size_t *out_len);

/* --- portal D-Bus surface: version properties + Request object (M7) --- */

/* The `version` property every portal interface exposes (currently 1), and 0
 * for an interface the portal does not implement. */
uint32_t td_portal_interface_version(const char *iface);

/* Parse Properties.Get(ss) -> interface + property name. */
int td_portal_parse_property_get(const void *body, size_t body_len, char *iface,
                                 size_t icap, char *prop, size_t pcap);

/* Body for a `v` holding `u version` (Properties.Get reply). */
int td_portal_build_version_variant(uint32_t version, void *out, size_t cap,
                                    size_t *out_len);
/* Body for `a{sv}` with the single entry "version" (Properties.GetAll). */
int td_portal_build_version_dict(uint32_t version, void *out, size_t cap,
                                 size_t *out_len);

/* True when `path` is one of our /org/freedesktop/portal/desktop/request/...
 * object paths (the Request API target). */
int td_portal_path_is_request(const char *path);

/* --- request handles + method dispatch (plan M7: service binding) --- */

/* The backend methods this codec understands. */
typedef enum {
  TD_PORTAL_METHOD_UNKNOWN = 0,
  TD_PORTAL_METHOD_OPEN_URI,
  TD_PORTAL_METHOD_FILE_CHOOSER,
  TD_PORTAL_METHOD_SETTINGS_READ_ALL,
  TD_PORTAL_METHOD_SETTINGS_READ,
  TD_PORTAL_METHOD_SCREENSHOT,
} td_portal_method;

/* Member name ("OpenURI", "OpenFile", "ReadAll", "Read", "Screenshot"; NULL for
 * unknown).  from_member matches case-sensitively, as D-Bus members are. */
const char *td_portal_method_name(td_portal_method m);
td_portal_method td_portal_method_from_member(const char *member);

/* The `org.freedesktop.impl.portal.*` interface that owns the method (NULL for
 * unknown). */
const char *td_portal_method_interface(td_portal_method m);

/* A request token must be a non-empty D-Bus path element ([A-Za-z0-9_]).
 * Returns 1 when valid, 0 otherwise. */
int td_portal_token_valid(const char *token);

/* Build the frontend request object path
 * "/org/freedesktop/portal/desktop/request/<sender>/<token>" where the sender's
 * leading ':' is dropped and '.' becomes '_' (":1.42" -> "1_42").  TD_OK /
 * TD_ERR_INVALID / TD_ERR_IO (buffer too small). */
int td_portal_request_path(const char *sender, const char *token, char *out,
                           size_t cap);

/* The request's handle token: the "handle_token" option when present (it must
 * be a valid token), else TD_PORTAL_DEFAULT_HANDLE_TOKEN.  TD_OK /
 * TD_ERR_INVALID (bad token / bad argument) / TD_ERR_IO (buffer too small). */
int td_portal_options_handle_token(const td_portal_options *o, char *out,
                                   size_t cap);

/* --- Settings backend (plan M7: portal Settings) --- */

#define TD_PORTAL_MAX_SETTINGS 32
#define TD_PORTAL_SETTINGS_VALUE_MAX 256

/* Namespace -> key -> string store backing `org.freedesktop.impl.portal.
 * Settings`.  Insertion-ordered; a repeated (namespace, key) replaces in
 * place; the store is bounded by TD_PORTAL_MAX_SETTINGS entries. */
typedef struct td_portal_settings td_portal_settings;

td_portal_settings *td_portal_settings_create(void);
void td_portal_settings_destroy(td_portal_settings *s);

/* `ns`/`key` must be non-empty, `value` non-NULL ("" is allowed).  TD_OK /
 * TD_ERR_INVALID / TD_ERR_BUSY (store full) / TD_ERR_NOMEM. */
int td_portal_settings_set(td_portal_settings *s, const char *ns,
                           const char *key, const char *value);

/* Look up a value.  `out` may be NULL for an existence check; otherwise it is
 * filled (truncated to `cap`).  TD_OK / TD_ERR_NOTFOUND / TD_ERR_INVALID. */
int td_portal_settings_get(const td_portal_settings *s, const char *ns,
                           const char *key, char *out, size_t cap);

uint32_t td_portal_settings_count(const td_portal_settings *s);

/* ReadAll(s namespace): body is a bare s.  Read(s namespace, s key): body is
 * (ss).  Outputs may be NULL.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_portal_parse_settings_read_all(const void *body, size_t body_len,
                                      char *ns, size_t cap);
int td_portal_parse_settings_read(const void *body, size_t body_len, char *ns,
                                  size_t ncap, char *key, size_t kcap);

/* Read response: a variant `v` holding the string value.  TD_OK /
 * TD_ERR_INVALID / TD_ERR_IO (including a non-string variant). */
int td_portal_build_settings_read_response(const char *value, void *out,
                                           size_t cap, size_t *out_len);
int td_portal_parse_settings_read_response(const void *body, size_t body_len,
                                           char *value, size_t cap);

/* ReadAll response: a{sv} with string values for `ns` (possibly empty).
 * The parser fills up to `cap` key/value slots and writes the stored count. */
int td_portal_build_settings_read_all_response(const td_portal_settings *s,
                                               const char *ns, void *out,
                                               size_t cap, size_t *out_len);
int td_portal_parse_settings_read_all_response(
    const void *body, size_t body_len,
    char keys[][TD_DBUS_NAME_MAX], char values[][TD_PORTAL_SETTINGS_VALUE_MAX],
    size_t cap, size_t *count);

/* SettingChanged(s namespace, s key, v value) body for the app-facing
 * `org.freedesktop.portal.Settings.SettingChanged` signal (string value).
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_portal_build_setting_changed(const char *ns, const char *key,
                                    const char *value, void *out, size_t cap,
                                    size_t *out_len);

/* --- Screenshot backend (plan M7: portal Screenshot) --- */

/* Screenshot(s parent_window, a{sv} options).  Each output may be NULL.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_portal_parse_screenshot(const void *body, size_t body_len,
                               char *parent_window, size_t pcap,
                               td_portal_options *opts);

/* Backend form: Screenshot(o handle, s parent_window, a{sv} options).  Each
 * output may be NULL.  TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_portal_parse_screenshot_backend(const void *body, size_t body_len,
                                       char *handle, size_t hcap,
                                       char *parent_window, size_t pcap,
                                       td_portal_options *opts);

/* Screenshot response: (u a{sv}) with results["uri"] = s.  A NULL `uri` (or a
 * non-success code) produces an empty results dictionary (cancelled/other). */
int td_portal_build_screenshot_response(int code, const char *uri, void *out,
                                        size_t cap, size_t *out_len);
int td_portal_parse_screenshot_response(const void *body, size_t body_len,
                                        int *code, char *uri, size_t cap);

#endif /* TD_PORTAL_H */
