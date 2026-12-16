/* main.c — td-portal entry point (phase M7: portal bring-up).
 *
 * Modes:
 *   --version   print the module version
 *   --dump      exercise the portal codec on synthetic requests: build/parse an
 *               OpenURI(ssa{sv}) body, OpenURI/FileChooser responses, Settings
 *               Read/ReadAll, and a Screenshot request/response.  This is the
 *               wire path the real D-Bus service will use.
 *   --serve --bus-fd N [--max-calls N]
 *               run as the portal backend on an inherited, already-connected bus
 *               socket: authenticate, Hello, RequestName
 *               (org.freedesktop.portal.Desktop), then answer
 *               org.freedesktop.impl.portal.Settings Read/ReadAll plus
 *               org.freedesktop.impl.portal.OpenURI.OpenURI and
 *               FileChooser.OpenFile.  It also serves the app-facing
 *               org.freedesktop.portal.OpenURI/FileChooser calls: build the
 *               request handle path, reply with it, then emit
 *               org.freedesktop.portal.Request.Response.  Exits after N calls
 *               (default 1).  Used by the mock-bus integration test.
 *               With --emit-setting-changed KEY, also broadcast
 *               org.freedesktop.portal.Settings.SettingChanged for that key
 *               (value read from the built-in store) after RequestName.
 *   (default)   stub, prints a line (no D-Bus needed)
 */
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-config.h"
#include "td-core.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-transport.h"

static void put_option_str(td_dbus_writer *w, const char *key,
                           const char *value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "s");
  td_dbus_w_string(w, value);
}

static void put_option_bool(td_dbus_writer *w, const char *key, int value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "b");
  td_dbus_w_bool(w, value);
}

static int dump(void) {
  int ok = 1;

  /* Build a synthetic OpenURI(ssa{sv}) call body. */
  unsigned char body[1024];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_array_mark mark;
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_string(&w, "https://example.test/");
  td_dbus_w_array_open(&w, '{', &mark);
  put_option_str(&w, "handle_token", "tok1");
  put_option_bool(&w, "writable", 1);
  td_dbus_w_array_close(&w, &mark);
  if (w.failed) {
    fprintf(stderr, "td-portal: cannot build OpenURI body\n");
    return 1;
  }

  char parent[TD_PORTAL_STR_MAX];
  char uri[TD_PORTAL_STR_MAX];
  td_portal_options opts;
  if (td_portal_parse_open_uri(body, w.len, parent, sizeof(parent), uri,
                               sizeof(uri), &opts) != TD_OK) {
    fprintf(stderr, "td-portal: cannot parse OpenURI body\n");
    return 1;
  }
  printf("td-portal: openuri parent=%s uri=%s opts=%zu\n", parent, uri,
         opts.count);
  for (size_t i = 0; i < opts.count; i++) {
    printf("td-portal: opt[%zu] %s kind=%d\n", i, opts.items[i].key,
           opts.items[i].kind);
  }

  /* OpenURI response: a bare u. */
  unsigned char rbody[64];
  size_t rn = 0;
  int code = -1;
  if (td_portal_build_response_u(TD_PORTAL_SUCCESS, rbody, sizeof(rbody),
                                 &rn) != TD_OK ||
      td_portal_parse_response_u(rbody, rn, &code) != TD_OK) {
    fprintf(stderr, "td-portal: cannot round-trip response\n");
    ok = 0;
  } else {
    printf("td-portal: response-u %s\n", td_portal_response_name(code));
  }

  /* FileChooser response: (ua{sv}) with results["uris"]. */
  const char *uris_in[2] = {"/home/u/a.txt", "/home/u/b.txt"};
  unsigned char fbody[1024];
  size_t fn = 0;
  char uris_out[4][TD_PORTAL_STR_MAX];
  size_t count = 0;
  if (td_portal_build_file_chooser_response(TD_PORTAL_SUCCESS, uris_in, 2,
                                            fbody, sizeof(fbody),
                                            &fn) != TD_OK ||
      td_portal_parse_file_chooser_response(fbody, fn, &code, uris_out, 4,
                                            &count) != TD_OK) {
    fprintf(stderr, "td-portal: cannot round-trip file chooser response\n");
    return 1;
  }
  printf("td-portal: filechooser urls=%zu code=%s\n", count,
         td_portal_response_name(code));
  for (size_t i = 0; i < count; i++) {
    printf("td-portal: uri[%zu] %s\n", i, uris_out[i]);
  }

  /* Settings: ReadAll + Read round-trip against a small store. */
  td_portal_settings *st = td_portal_settings_create();
  if (st == NULL ||
      td_portal_settings_set(st, "org.freedesktop.appearance", "color-scheme",
                             "prefer-dark") != TD_OK ||
      td_portal_settings_set(st, "org.freedesktop.appearance", "accent-color",
                             "#ff7900") != TD_OK) {
    fprintf(stderr, "td-portal: cannot build settings store\n");
    td_portal_settings_destroy(st);
    return 1;
  }

  char ns[TD_DBUS_NAME_MAX];
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "org.freedesktop.appearance");
  char keys[8][TD_DBUS_NAME_MAX];
  char values[8][TD_PORTAL_SETTINGS_VALUE_MAX];
  size_t scount = 0;
  if (td_portal_parse_settings_read_all(body, w.len, ns, sizeof(ns)) != TD_OK ||
      td_portal_build_settings_read_all_response(st, ns, fbody, sizeof(fbody),
                                                 &fn) != TD_OK ||
      td_portal_parse_settings_read_all_response(fbody, fn, keys, values, 8,
                                                 &scount) != TD_OK) {
    fprintf(stderr, "td-portal: cannot round-trip settings ReadAll\n");
    td_portal_settings_destroy(st);
    return 1;
  }
  printf("td-portal: settings ns=%s count=%zu\n", ns, scount);
  for (size_t i = 0; i < scount; i++) {
    printf("td-portal: setting %s=%s\n", keys[i], values[i]);
  }

  char key[TD_DBUS_NAME_MAX];
  char sval[TD_PORTAL_SETTINGS_VALUE_MAX];
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "org.freedesktop.appearance");
  td_dbus_w_string(&w, "color-scheme");
  if (td_portal_parse_settings_read(body, w.len, ns, sizeof(ns), key,
                                    sizeof(key)) != TD_OK ||
      td_portal_settings_get(st, ns, key, sval, sizeof(sval)) != TD_OK ||
      td_portal_build_settings_read_response(sval, fbody, sizeof(fbody), &fn) !=
          TD_OK ||
      td_portal_parse_settings_read_response(fbody, fn, sval, sizeof(sval)) !=
          TD_OK) {
    fprintf(stderr, "td-portal: cannot round-trip settings Read\n");
    td_portal_settings_destroy(st);
    return 1;
  }
  printf("td-portal: settings-read %s=%s\n", key, sval);
  td_portal_settings_destroy(st);

  /* Screenshot: request + (ua{sv}) response round-trip. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "wayland:9");
  td_dbus_array_mark opt_mark;
  td_dbus_w_array_open(&w, '{', &opt_mark);
  put_option_str(&w, "handle_token", "shot1");
  td_dbus_w_array_close(&w, &opt_mark);
  if (w.failed) {
    fprintf(stderr, "td-portal: cannot build Screenshot body\n");
    return 1;
  }
  char shot_parent[TD_PORTAL_STR_MAX];
  td_portal_options sopt;
  if (td_portal_parse_screenshot(body, w.len, shot_parent, sizeof(shot_parent),
                                 &sopt) != TD_OK) {
    fprintf(stderr, "td-portal: cannot parse Screenshot body\n");
    return 1;
  }
  char shot_uri[TD_PORTAL_STR_MAX];
  if (td_portal_build_screenshot_response(TD_PORTAL_SUCCESS,
                                          "file:///tmp/td-shot.png", fbody,
                                          sizeof(fbody), &fn) != TD_OK ||
      td_portal_parse_screenshot_response(fbody, fn, &code, shot_uri,
                                          sizeof(shot_uri)) != TD_OK) {
    fprintf(stderr, "td-portal: cannot round-trip Screenshot response\n");
    return 1;
  }
  printf("td-portal: screenshot parent=%s opts=%zu uri=%s\n", shot_parent,
         sopt.count, shot_uri);

  /* Portal D-Bus surface: version properties (Properties.Get/GetAll) and the
   * Request.Close error path. */
  {
    unsigned char b2[256];
    td_dbus_writer w2;
    td_dbus_writer_init(&w2, b2, sizeof(b2));
    char iface[TD_DBUS_NAME_MAX];
    char prop[TD_DBUS_NAME_MAX];
    uint32_t ver = 0;
    int parsed = td_dbus_w_string(&w2, TD_PORTAL_FRONTEND_SETTINGS) == TD_OK &&
                 td_dbus_w_string(&w2, "version") == TD_OK &&
                 td_portal_parse_property_get(b2, w2.len, iface,
                                              sizeof(iface), prop,
                                              sizeof(prop)) == TD_OK;
    if (parsed) {
      ver = td_portal_interface_version(iface);
    }
    unsigned char vb[64];
    size_t vn = 0;
    if (parsed && ver > 0 &&
        td_portal_build_version_variant(ver, vb, sizeof(vb), &vn) == TD_OK) {
      printf("surface: Properties.Get %s.%s -> version=%u\n", iface, prop,
             ver);
    } else {
      ok = 0;
    }
    printf("surface: %s version=%u, request-path=%d\n",
           TD_PORTAL_FRONTEND_SCREENSHOT,
           td_portal_interface_version(TD_PORTAL_FRONTEND_SCREENSHOT),
           td_portal_path_is_request(
               "/org/freedesktop/portal/desktop/request/1_42/tok"));
    /* Deferred request lifecycle: queue, then Request.Close removes it. */
    td_portal_queue *q = td_portal_queue_create();
    td_portal_request_entry qe;
    memset(&qe, 0, sizeof(qe));
    snprintf(qe.path, sizeof(qe.path),
             "/org/freedesktop/portal/desktop/request/1_42/q1");
    int pushed = q != NULL && td_portal_queue_push(q, &qe) == TD_OK;
    int closed = q != NULL &&
                 td_portal_queue_remove(q, qe.path, &qe) == TD_OK;
    printf("surface: queue push=%d close-cancelled=%d count=%u\n", pushed,
           closed, td_portal_queue_count(q));
    td_portal_queue_destroy(q);
  }

  return ok ? 0 : 1;
}

/* --- real service binding over an inherited bus socket --- */

static int send_reply(td_dbus_conn *conn, const td_dbus_message *req,
                      const char *sig, const void *body, size_t body_len) {
  unsigned char out[8192];
  size_t on = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0,
                               td_dbus_next_serial(conn), req->serial,
                               req->sender, NULL, sig, body, body_len, out,
                               sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

static int send_error(td_dbus_conn *conn, const td_dbus_message *req,
                      const char *name, const char *message) {
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  if (td_dbus_w_string(&w, message) != TD_OK) {
    return TD_ERR_IO;
  }
  unsigned char out[1024];
  size_t on = 0;
  int rc = td_dbus_build_reply(TD_DBUS_ERROR, 0, td_dbus_next_serial(conn),
                               req->serial, req->sender, name, "s", body,
                               w.len, out, sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

static int send_response_signal(td_dbus_conn *conn, const char *request_path,
                                const char *sig, const void *body,
                                size_t body_len) {
  unsigned char out[8192];
  size_t on = 0;
  int rc = td_dbus_build_message(TD_DBUS_SIGNAL, 0, td_dbus_next_serial(conn),
                                 request_path, TD_PORTAL_REQUEST_IFACE,
                                 "Response", NULL, sig, body, body_len, out,
                                 sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

/* Broadcast org.freedesktop.portal.Settings.SettingChanged(ssv) for one key. */
static int send_setting_changed(td_dbus_conn *conn, const char *ns,
                                const char *key, const char *value) {
  unsigned char body[512];
  size_t bn = 0;
  if (td_portal_build_setting_changed(ns, key, value, body, sizeof(body),
                                      &bn) != TD_OK) {
    return TD_ERR_IO;
  }
  unsigned char out[1024];
  size_t on = 0;
  int rc = td_dbus_build_message(TD_DBUS_SIGNAL, 0, td_dbus_next_serial(conn),
                                 TD_PORTAL_PATH, TD_PORTAL_FRONTEND_SETTINGS,
                                 "SettingChanged", NULL, "ssv", body, bn, out,
                                 sizeof(out), &on);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, on);
}

/* Serve the Settings backend on an already-connected bus fd.  Handles up to
 * `max_calls` method calls (Read/ReadAll) and then exits. */
#define TD_DLG_REQ "/run/tmos/portal/request"
#define TD_DLG_RESP "/run/tmos/portal/response"
#define TD_DLG_DIR "/run/tmos/portal/files"

static char g_dlg_req[TD_DBUS_NAME_MAX];
static int g_dlg_active;

static void dlg_write(const char *request, const char *sender,
                      const char *title, int multiple, const char *filters) {
  FILE *f = fopen(TD_DLG_REQ, "w");
  if (f == NULL) {
    fprintf(stderr, "td-portal: cannot write %s\n", TD_DLG_REQ);
    return;
  }
  fprintf(f,
          "request=%s\nsender=%s\ntitle=%s\ndir=%s\nmultiple=%d\n"
          "filters=%s\n",
          request, sender != NULL ? sender : "",
          title != NULL ? title : "Open File", TD_DLG_DIR, multiple,
          filters != NULL ? filters : "");
  fclose(f);
  snprintf(g_dlg_req, sizeof(g_dlg_req), "%s", request);
  g_dlg_active = 1;
  printf("td-portal: dialog request=%s\n", request);
  fflush(stdout);
}

/* Read the shell's selection/cancel and answer the portal Request. */
static void dlg_poll(td_dbus_conn *conn) {
  if (!g_dlg_active) {
    return;
  }
  FILE *f = fopen(TD_DLG_RESP, "r");
  if (f == NULL) {
    return;
  }
  char line[TD_PORTAL_STR_MAX + 64];
  char request[TD_DBUS_NAME_MAX] = "";
  char paths[8][TD_PORTAL_STR_MAX];
  size_t path_count = 0;
  int cancel = 0;
  while (fgets(line, sizeof(line), f) != NULL) {
    if (strncmp(line, "request=", 8) == 0) {
      size_t n = strcspn(line + 8, "\r\n");
      if (n >= sizeof(request)) {
        n = sizeof(request) - 1;
      }
      memcpy(request, line + 8, n);
      request[n] = '\0';
    } else if (strncmp(line, "path=", 5) == 0 && path_count < 8) {
      size_t n = strcspn(line + 5, "\r\n");
      if (n >= sizeof(paths[0])) {
        n = sizeof(paths[0]) - 1;
      }
      memcpy(paths[path_count], line + 5, n);
      paths[path_count][n] = '\0';
      path_count++;
    } else if (strncmp(line, "cancel=1", 8) == 0) {
      cancel = 1;
    }
  }
  fclose(f);
  unlink(TD_DLG_RESP);
  if (request[0] == '\0' || strcmp(request, g_dlg_req) != 0) {
    return; /* not for the active request */
  }
  unsigned char body[8192];
  size_t bn = 0;
  int rc;
  if (cancel || path_count == 0) {
    rc = td_portal_build_file_chooser_response(TD_PORTAL_CANCELLED, NULL, 0,
                                               body, sizeof(body), &bn);
    if (rc == TD_OK &&
        send_response_signal(conn, request, "ua{sv}", body, bn) == TD_OK) {
      printf("td-portal: dialog cancel request=%s\n", request);
    }
  } else {
    char uris[8][TD_PORTAL_STR_MAX + 16];
    const char *refs[8];
    for (size_t i = 0; i < path_count; i++) {
      snprintf(uris[i], sizeof(uris[i]), "file://%.*s",
               (int)(sizeof(uris[i]) - 8), paths[i]);
      refs[i] = uris[i];
    }
    rc = td_portal_build_file_chooser_response(TD_PORTAL_SUCCESS, refs,
                                               path_count, body, sizeof(body),
                                               &bn);
    if (rc == TD_OK &&
        send_response_signal(conn, request, "ua{sv}", body, bn) == TD_OK) {
      printf("td-portal: dialog select request=%s uris=%zu first=%s\n", request,
             path_count, path_count > 0 ? paths[0] : "");
    }
  }
  fflush(stdout);
  g_dlg_active = 0;
}

static int serve(int fd, const char *address, int max_calls,
                 const char *changed_key, int defer) {
  td_dbus_conn conn;
  if (address != NULL) {
    if (td_dbus_connect(address, &conn) != TD_OK) {
      fprintf(stderr, "td-portal: serve cannot connect to %s\n", address);
      return 1;
    }
  } else {
    td_dbus_conn_init(&conn, fd);
    if (td_dbus_authenticate(&conn) != TD_OK) {
      fprintf(stderr, "td-portal: serve auth failed\n");
      td_dbus_disconnect(&conn);
      return 1;
    }
  }
  char unique[TD_DBUS_NAME_MAX];
  if (td_dbus_hello(&conn, unique, sizeof(unique)) != TD_OK) {
    fprintf(stderr, "td-portal: serve hello failed\n");
    td_dbus_disconnect(&conn);
    return 1;
  }

  /* RequestName: a real bus replies with a result code; the mock bus does too.
   * Failure only means someone else owns the name, which we report. */
  unsigned char body[512];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  if (td_dbus_w_string(&w, TD_PORTAL_SERVICE) != TD_OK ||
      td_dbus_w_u32(&w, 0) != TD_OK) {
    td_dbus_disconnect(&conn);
    return 1;
  }
  unsigned char reply[4096];
  size_t rn = 0;
  (void)td_dbus_call(&conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                     "org.freedesktop.DBus", "RequestName", "su", body, w.len,
                     reply, sizeof(reply), &rn, 3000);
  uint32_t name_result = 99;
  td_dbus_message rm;
  if (td_dbus_parse_message(reply, rn, &rm) == TD_OK &&
      rm.type == TD_DBUS_METHOD_RETURN) {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, reply + rm.body_offset, rm.body_len);
    (void)td_dbus_r_u32(&rd, &name_result);
  }

  td_portal_queue *queue = defer ? td_portal_queue_create() : NULL;
  printf("td-portal: serve name=%s service=%s defer=%d name_result=%u\n",
         unique, TD_PORTAL_SERVICE, defer, name_result);
  fflush(stdout);

  td_portal_settings *st = td_portal_settings_create();
  if (st == NULL ||
      td_portal_settings_set(st, "org.freedesktop.appearance", "color-scheme",
                             "prefer-dark") != TD_OK ||
      td_portal_settings_set(st, "org.freedesktop.appearance", "accent-color",
                             "#ff7900") != TD_OK) {
    fprintf(stderr, "td-portal: serve cannot build settings store\n");
    td_portal_settings_destroy(st);
    td_dbus_disconnect(&conn);
    return 1;
  }

  if (changed_key != NULL) {
    const char *ns = "org.freedesktop.appearance";
    char value[TD_PORTAL_SETTINGS_VALUE_MAX];
    if (td_portal_settings_get(st, ns, changed_key, value, sizeof(value)) ==
        TD_OK) {
      if (send_setting_changed(&conn, ns, changed_key, value) != TD_OK) {
        fprintf(stderr, "td-portal: serve cannot emit SettingChanged\n");
      } else {
        printf("td-portal: signal SettingChanged ns=%s key=%s value=%s\n", ns,
               changed_key, value);
      }
    } else {
      fprintf(stderr, "td-portal: no setting %s for SettingChanged\n",
              changed_key);
    }
  }

  int ok = 1;
  int handled = 0;
  while (handled < max_calls) {
    /* Check the shell dialog every iteration: bus traffic must not starve the
     * file-based response (the idle-only call was a real bug). */
    dlg_poll(&conn);
    unsigned char msg[16384];
    size_t mn = 0;
    struct pollfd pfd = {.fd = conn.fd, .events = POLLIN};
    int pr = poll(&pfd, 1, 1000);
    if (pr == 0) {
      continue; /* idle: a session service waits for calls */
    }
    if (pr < 0 || (pfd.revents & (POLLHUP | POLLERR))) {
      fprintf(stderr, "td-portal: serve bus closed\n");
      ok = 0;
      break;
    }
    if (!(pfd.revents & POLLIN)) {
      continue;
    }
    int rc = td_dbus_recv(&conn, msg, sizeof(msg), &mn, 1000);
    if (rc != TD_OK) {
      fprintf(stderr, "td-portal: serve recv failed (%d)\n", rc);
      ok = 0;
      break;
    }
    td_dbus_message m;
    if (td_dbus_parse_message(msg, mn, &m) != TD_OK) {
      continue;
    }
    if (m.type != TD_DBUS_METHOD_CALL) {
      continue;
    }
    const unsigned char *mbody = msg + m.body_offset;
    unsigned char rbody[8192];
    size_t rn2 = 0;
    if (strcmp(m.interface, TD_PORTAL_FRONTEND_OPENURI) == 0 &&
        strcmp(m.member, "OpenURI") == 0) {
      char parent[TD_PORTAL_STR_MAX];
      char uri[TD_PORTAL_STR_MAX];
      char token[TD_DBUS_NAME_MAX];
      char request[TD_DBUS_NAME_MAX];
      td_portal_options opts;
      if (td_portal_parse_open_uri(mbody, m.body_len, parent, sizeof(parent),
                                   uri, sizeof(uri), &opts) != TD_OK ||
          td_portal_options_handle_token(&opts, token, sizeof(token)) !=
              TD_OK ||
          td_portal_request_path(m.sender, token, request,
                                 sizeof(request)) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad OpenURI request");
      } else {
        unsigned char hbody[TD_DBUS_NAME_MAX + 8];
        td_dbus_writer hw;
        td_dbus_writer_init(&hw, hbody, sizeof(hbody));
        if (td_dbus_w_string(&hw, request) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-portal: call OpenURI sender=%s request=%s parent=%s "
               "uri=%s opts=%zu\n",
               m.sender, request, parent, uri, opts.count);
        if (send_reply(&conn, &m, "o", hbody, hw.len) != TD_OK) {
          ok = 0;
          break;
        }
        if (queue != NULL) {
          td_portal_request_entry e;
          memset(&e, 0, sizeof(e));
          snprintf(e.path, sizeof(e.path), "%s", request);
          snprintf(e.sender, sizeof(e.sender), "%s", m.sender);
          snprintf(e.token, sizeof(e.token), "%s", token);
          e.kind = TD_PORTAL_METHOD_OPEN_URI;
          if (td_portal_queue_push(queue, &e) != TD_OK) {
            (void)send_error(&conn, &m, "org.freedesktop.portal.Error.Failed",
                             "request queue full");
          } else {
            printf("td-portal: deferred request=%s count=%u\n", request,
                   td_portal_queue_count(queue));
          }
        } else if (td_portal_build_screenshot_response(
                       TD_PORTAL_SUCCESS, NULL, rbody, sizeof(rbody), &rn2) !=
                       TD_OK ||
                   send_response_signal(&conn, request, "ua{sv}", rbody, rn2) !=
                       TD_OK) {
          ok = 0;
          break;
        } else {
          printf("td-portal: signal Response request=%s code=success\n",
                 request);
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_FRONTEND_FILECHOOSER) == 0 &&
               strcmp(m.member, "OpenFile") == 0) {
      char parent[TD_PORTAL_STR_MAX];
      char title[TD_PORTAL_STR_MAX];
      char token[TD_DBUS_NAME_MAX];
      char request[TD_DBUS_NAME_MAX];
      td_portal_options opts;
      if (td_portal_parse_file_chooser(mbody, m.body_len, parent,
                                       sizeof(parent), title, sizeof(title),
                                       &opts) != TD_OK ||
          td_portal_options_handle_token(&opts, token, sizeof(token)) !=
              TD_OK ||
          td_portal_request_path(m.sender, token, request,
                                 sizeof(request)) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad OpenFile request");
      } else {
        unsigned char hbody[TD_DBUS_NAME_MAX + 8];
        td_dbus_writer hw;
        td_dbus_writer_init(&hw, hbody, sizeof(hbody));
        if (td_dbus_w_string(&hw, request) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-portal: call OpenFile sender=%s request=%s parent=%s "
               "title=%s opts=%zu\n",
               m.sender, request, parent, title, opts.count);
        if (send_reply(&conn, &m, "o", hbody, hw.len) != TD_OK) {
          ok = 0;
          break;
        }
        if (getenv("TD_PORTAL_DIALOG") != NULL) {
          /* The shell draws the dialog; the Response is sent by dlg_poll(). */
          int multiple = 0;
          (void)td_portal_options_get_bool(&opts, "multiple", &multiple);
          dlg_write(request, m.sender, title, multiple,
                    td_portal_options_filters(&opts));
        } else if (queue != NULL) {
          td_portal_request_entry e;
          memset(&e, 0, sizeof(e));
          snprintf(e.path, sizeof(e.path), "%s", request);
          snprintf(e.sender, sizeof(e.sender), "%s", m.sender);
          snprintf(e.token, sizeof(e.token), "%s", token);
          e.kind = TD_PORTAL_METHOD_FILE_CHOOSER;
          if (td_portal_queue_push(queue, &e) != TD_OK) {
            (void)send_error(&conn, &m, "org.freedesktop.portal.Error.Failed",
                             "request queue full");
          } else {
            printf("td-portal: deferred request=%s count=%u\n", request,
                   td_portal_queue_count(queue));
          }
        } else if (td_portal_build_file_chooser_response(
                       TD_PORTAL_SUCCESS, NULL, 0, rbody, sizeof(rbody),
                       &rn2) != TD_OK ||
                   send_response_signal(&conn, request, "ua{sv}", rbody, rn2) !=
                       TD_OK) {
          ok = 0;
          break;
        } else {
          printf("td-portal: signal Response request=%s code=success uris=0\n",
                 request);
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_FRONTEND_SCREENSHOT) == 0 &&
               strcmp(m.member, "Screenshot") == 0) {
      char parent[TD_PORTAL_STR_MAX];
      char token[TD_DBUS_NAME_MAX];
      char request[TD_DBUS_NAME_MAX];
      td_portal_options opts;
      if (td_portal_parse_screenshot(mbody, m.body_len, parent, sizeof(parent),
                                     &opts) != TD_OK ||
          td_portal_options_handle_token(&opts, token, sizeof(token)) !=
              TD_OK ||
          td_portal_request_path(m.sender, token, request,
                                 sizeof(request)) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad Screenshot request");
      } else {
        unsigned char hbody[TD_DBUS_NAME_MAX + 8];
        td_dbus_writer hw;
        td_dbus_writer_init(&hw, hbody, sizeof(hbody));
        if (td_dbus_w_string(&hw, request) != TD_OK) {
          ok = 0;
          break;
        }
        printf("td-portal: call Screenshot sender=%s request=%s parent=%s "
               "opts=%zu\n",
               m.sender, request, parent, opts.count);
        if (send_reply(&conn, &m, "o", hbody, hw.len) != TD_OK) {
          ok = 0;
          break;
        }
        if (queue != NULL) {
          td_portal_request_entry e;
          memset(&e, 0, sizeof(e));
          snprintf(e.path, sizeof(e.path), "%s", request);
          snprintf(e.sender, sizeof(e.sender), "%s", m.sender);
          snprintf(e.token, sizeof(e.token), "%s", token);
          e.kind = TD_PORTAL_METHOD_SCREENSHOT;
          if (td_portal_queue_push(queue, &e) != TD_OK) {
            (void)send_error(&conn, &m, "org.freedesktop.portal.Error.Failed",
                             "request queue full");
          } else {
            printf("td-portal: deferred request=%s count=%u\n", request,
                   td_portal_queue_count(queue));
          }
        } else {
          const char *shot_uri = "file:///run/user/1000/td-screenshot.png";
          if (td_portal_build_screenshot_response(
                  TD_PORTAL_SUCCESS, shot_uri, rbody, sizeof(rbody), &rn2) !=
                  TD_OK ||
              send_response_signal(&conn, request, "ua{sv}", rbody, rn2) !=
                  TD_OK) {
            ok = 0;
            break;
          }
          printf("td-portal: signal Response request=%s code=success uri=%s\n",
                 request, shot_uri);
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_IMPL_SCREENSHOT) == 0 &&
               strcmp(m.member, "Screenshot") == 0) {
      char handle[TD_DBUS_NAME_MAX];
      char parent[TD_PORTAL_STR_MAX];
      td_portal_options opts;
      const char *shot_uri = "file:///run/user/1000/td-screenshot.png";
      if (td_portal_parse_screenshot_backend(
              mbody, m.body_len, handle, sizeof(handle), parent,
              sizeof(parent), &opts) != TD_OK ||
          td_portal_build_screenshot_response(TD_PORTAL_SUCCESS, shot_uri,
                                              rbody, sizeof(rbody),
                                              &rn2) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad Screenshot request");
      } else {
        printf("td-portal: call Screenshot handle=%s parent=%s opts=%zu "
               "uri=%s\n",
               handle, parent, opts.count, shot_uri);
        if (send_reply(&conn, &m, "(ua{sv})", rbody, rn2) != TD_OK) {
          ok = 0;
          break;
        }
        if (queue != NULL) {
          td_portal_request_entry e;
          if (td_portal_queue_pop(queue, &e) == TD_OK &&
              send_response_signal(&conn, e.path, "ua{sv}", rbody, rn2) ==
                  TD_OK) {
            printf("td-portal: deferred resolve request=%s code=success\n",
                   e.path);
          }
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_IMPL_OPENURI) == 0 &&
        strcmp(m.member, "OpenURI") == 0) {
      char handle[TD_DBUS_NAME_MAX];
      char parent[TD_PORTAL_STR_MAX];
      char uri[TD_PORTAL_STR_MAX];
      td_portal_options opts;
      if (td_portal_parse_open_uri_backend(mbody, m.body_len, handle,
                                           sizeof(handle), parent,
                                           sizeof(parent), uri, sizeof(uri),
                                           &opts) != TD_OK ||
          td_portal_build_response_u(TD_PORTAL_SUCCESS, rbody, sizeof(rbody),
                                     &rn2) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad OpenURI request");
      } else {
        printf("td-portal: call OpenURI handle=%s parent=%s uri=%s opts=%zu\n",
               handle, parent, uri, opts.count);
        if (send_reply(&conn, &m, "u", rbody, rn2) != TD_OK) {
          ok = 0;
          break;
        }
        if (queue != NULL) {
          td_portal_request_entry e;
          unsigned char cb[64];
          size_t cn = 0;
          if (td_portal_queue_pop(queue, &e) == TD_OK &&
              td_portal_build_cancelled(TD_PORTAL_SUCCESS, cb, sizeof(cb),
                                        &cn) == TD_OK &&
              send_response_signal(&conn, e.path, "ua{sv}", cb, cn) ==
                  TD_OK) {
            printf("td-portal: deferred resolve request=%s code=success\n",
                   e.path);
          }
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_IMPL_FILECHOOSER) == 0 &&
               strcmp(m.member, "OpenFile") == 0) {
      char handle[TD_DBUS_NAME_MAX];
      char parent[TD_PORTAL_STR_MAX];
      char title[TD_PORTAL_STR_MAX];
      td_portal_options opts;
      if (td_portal_parse_file_chooser_backend(
              mbody, m.body_len, handle, sizeof(handle), parent,
              sizeof(parent), title, sizeof(title), &opts) != TD_OK ||
          td_portal_build_file_chooser_response(TD_PORTAL_SUCCESS, NULL, 0,
                                                rbody, sizeof(rbody), &rn2) !=
              TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad OpenFile request");
      } else {
        printf("td-portal: call OpenFile handle=%s parent=%s title=%s "
               "opts=%zu uris=0\n",
               handle, parent, title, opts.count);
        if (send_reply(&conn, &m, "(ua{sv})", rbody, rn2) != TD_OK) {
          ok = 0;
          break;
        }
        if (queue != NULL) {
          td_portal_request_entry e;
          if (td_portal_queue_pop(queue, &e) == TD_OK &&
              send_response_signal(&conn, e.path, "ua{sv}", rbody, rn2) ==
                  TD_OK) {
            printf("td-portal: deferred resolve request=%s code=success\n",
                   e.path);
          }
        }
      }
    } else if (strcmp(m.interface, "org.freedesktop.DBus.Properties") == 0 &&
               strcmp(m.member, "Get") == 0) {
      char iface[TD_DBUS_NAME_MAX];
      char prop[TD_DBUS_NAME_MAX];
      uint32_t ver = 0;
      if (td_portal_parse_property_get(mbody, m.body_len, iface, sizeof(iface),
                                       prop, sizeof(prop)) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad Properties.Get");
      } else if (strcmp(prop, "version") != 0 ||
                 (ver = td_portal_interface_version(iface)) == 0) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "unknown property");
      } else if (td_portal_build_version_variant(ver, rbody, sizeof(rbody),
                                                 &rn2) != TD_OK ||
                 send_reply(&conn, &m, "v", rbody, rn2) != TD_OK) {
        ok = 0;
        break;
      } else {
        printf("td-portal: Properties.Get %s.version -> %u\n", iface, ver);
      }
    } else if (strcmp(m.interface, "org.freedesktop.DBus.Properties") == 0 &&
               strcmp(m.member, "GetAll") == 0) {
      char iface[TD_DBUS_NAME_MAX];
      td_dbus_reader pr;
      td_dbus_reader_init(&pr, mbody, m.body_len);
      uint32_t ver = 0;
      if (td_dbus_r_string(&pr, iface, sizeof(iface)) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad Properties.GetAll");
      } else if ((ver = td_portal_interface_version(iface)) == 0) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "unknown interface");
      } else if (td_portal_build_version_dict(ver, rbody, sizeof(rbody), &rn2) !=
                     TD_OK ||
                 send_reply(&conn, &m, "a{sv}", rbody, rn2) != TD_OK) {
        ok = 0;
        break;
      } else {
        printf("td-portal: Properties.GetAll %s -> version=%u\n", iface, ver);
      }
    } else if (td_portal_path_is_request(m.path) &&
               strcmp(m.interface, TD_PORTAL_REQUEST_IFACE) == 0 &&
               strcmp(m.member, "Close") == 0) {
      td_portal_request_entry closed;
      int found = queue != NULL &&
                  td_portal_queue_remove(queue, m.path, &closed) == TD_OK;
      if (found) {
        unsigned char cb[64];
        size_t cn = 0;
        printf("td-portal: Request.Close path=%s -> cancelled\n", m.path);
        if (td_portal_build_cancelled(2, cb, sizeof(cb), &cn) != TD_OK ||
            send_response_signal(&conn, closed.path, "ua{sv}", cb, cn) !=
                TD_OK ||
            send_reply(&conn, &m, NULL, NULL, 0) != TD_OK) {
          ok = 0;
          break;
        }
      } else {
        /* Nothing pending (already answered): documented NotFound. */
        printf("td-portal: Request.Close path=%s -> not found\n", m.path);
        (void)send_error(&conn, &m, "org.freedesktop.portal.Error.NotFound",
                         "no such request");
      }
    } else if ((strcmp(m.interface, TD_PORTAL_IMPL_SETTINGS) == 0 ||
                strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0) &&
               strcmp(m.member, "Read") == 0) {
      int app = strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0;
      char ns[TD_DBUS_NAME_MAX];
      char key[TD_DBUS_NAME_MAX];
      char value[TD_PORTAL_SETTINGS_VALUE_MAX];
      if (td_portal_parse_settings_read(mbody, m.body_len, ns, sizeof(ns), key,
                                        sizeof(key)) != TD_OK ||
          td_portal_settings_get(st, ns, key, value, sizeof(value)) != TD_OK ||
          td_portal_build_settings_read_response(value, rbody, sizeof(rbody),
                                                 &rn2) != TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.portal.Error.NotFound",
                         "no such setting");
      } else {
        printf("td-portal: call %s ns=%s key=%s value=%s\n",
               app ? "Settings.Read" : "Read", ns, key, value);
        if (send_reply(&conn, &m, "v", rbody, rn2) != TD_OK) {
          ok = 0;
          break;
        }
      }
    } else if ((strcmp(m.interface, TD_PORTAL_IMPL_SETTINGS) == 0 ||
                strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0) &&
               strcmp(m.member, "ReadAll") == 0) {
      int app = strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0;
      char ns[TD_DBUS_NAME_MAX];
      if (td_portal_parse_settings_read_all(mbody, m.body_len, ns,
                                            sizeof(ns)) != TD_OK ||
          td_portal_build_settings_read_all_response(st, ns, rbody,
                                                     sizeof(rbody), &rn2) !=
              TD_OK) {
        (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.InvalidArgs",
                         "bad ReadAll request");
      } else {
        printf("td-portal: call %s ns=%s count=%u\n",
               app ? "Settings.ReadAll" : "ReadAll", ns,
               td_portal_settings_count(st));
        if (send_reply(&conn, &m, "a{sv}", rbody, rn2) != TD_OK) {
          ok = 0;
          break;
        }
      }
    } else if (strcmp(m.interface, TD_PORTAL_IMPL_SETTINGS) == 0 ||
               strcmp(m.interface, TD_PORTAL_IMPL_OPENURI) == 0 ||
               strcmp(m.interface, TD_PORTAL_IMPL_FILECHOOSER) == 0 ||
               strcmp(m.interface, TD_PORTAL_IMPL_SCREENSHOT) == 0 ||
               strcmp(m.interface, TD_PORTAL_FRONTEND_OPENURI) == 0 ||
               strcmp(m.interface, TD_PORTAL_FRONTEND_FILECHOOSER) == 0 ||
               strcmp(m.interface, TD_PORTAL_FRONTEND_SCREENSHOT) == 0 ||
               strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0) {
      (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.UnknownMethod",
                       "unknown method");
    } else {
      (void)send_error(&conn, &m, "org.freedesktop.DBus.Error.UnknownMethod",
                       "unknown interface");
    }
    handled++;
  }

  td_portal_queue_destroy(queue);
  td_portal_settings_destroy(st);
  td_dbus_disconnect(&conn);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  int want_dump = 0;
  int want_serve = 0;
  int bus_fd = -1;
  const char *bus_address = NULL;
  int max_calls = 1;
  int defer = 0;
  const char *changed_key = NULL;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    }
    if (strcmp(argv[i], "--serve") == 0) {
      want_serve = 1;
    }
    if (strcmp(argv[i], "--defer-requests") == 0) {
      defer = 1;
    }
    if (strcmp(argv[i], "--bus") == 0 && i + 1 < argc) {
      bus_address = argv[++i];
    }
    if (strcmp(argv[i], "--bus-fd") == 0 && i + 1 < argc) {
      bus_fd = atoi(argv[++i]);
    }
    if (strcmp(argv[i], "--max-calls") == 0 && i + 1 < argc) {
      max_calls = atoi(argv[++i]);
      if (max_calls < 1) {
        max_calls = 1;
      }
    }
    if (strcmp(argv[i], "--emit-setting-changed") == 0 && i + 1 < argc) {
      changed_key = argv[++i];
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_dbus_module_info();
  (void)td_config_module_info();

  if (want_dump) {
    return dump();
  }
  if (want_serve) {
    if (bus_fd < 0 && bus_address == NULL) {
      fprintf(stderr, "td-portal: --serve needs --bus-fd N or --bus ADDRESS\n");
      return 1;
    }
    return serve(bus_fd, bus_address, max_calls, changed_key, defer);
  }
  printf("%s: stub (phase M7)\n", TD_MODULE_NAME);
  return 0;
}
