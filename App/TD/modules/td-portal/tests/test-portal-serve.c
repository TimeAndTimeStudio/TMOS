/* test-portal-serve.c — end-to-end: the real td-portal binary runs as the
 * Settings portal backend on an inherited bus socket (phase M7).
 *
 * The test stands in for the message bus: it answers the EXTERNAL handshake,
 * Hello and RequestName, then sends Settings.Read/ReadAll plus
 * OpenURI/OpenFile backend calls and checks the replies.  This exercises the
 * whole wire path (auth, framing, dispatch, response) without a real daemon.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"

static void drain_until(int fd, const char *needle) {
  char buf[512];
  size_t o = 0;
  size_t nl = strlen(needle);
  while (o < sizeof(buf)) {
    ssize_t r = read(fd, buf + o, 1);
    if (r <= 0) {
      return;
    }
    o++;
    if (o >= nl && memcmp(buf + o - nl, needle, nl) == 0) {
      return;
    }
  }
}

static int queue_reply(int fd, uint32_t reply_serial, const char *sig,
                       const void *body, size_t body_len) {
  unsigned char msg[1024];
  size_t mn = 0;
  int rc = td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, reply_serial,
                               NULL, NULL, sig, body, body_len, msg,
                               sizeof(msg), &mn);
  if (rc != TD_OK) {
    return rc;
  }
  return write(fd, msg, mn) == (ssize_t)mn ? TD_OK : TD_ERR_IO;
}

static int queue_string_reply(int fd, uint32_t reply_serial, const char *val) {
  unsigned char body[64];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, val) != TD_OK) {
    return TD_ERR_IO;
  }
  return queue_reply(fd, reply_serial, "s", body, bw.len);
}

static int queue_u32_reply(int fd, uint32_t reply_serial, uint32_t val) {
  unsigned char body[16];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_u32(&bw, val) != TD_OK) {
    return TD_ERR_IO;
  }
  return queue_reply(fd, reply_serial, "u", body, bw.len);
}

static int recv_msg(td_dbus_conn *conn, unsigned char *buf, size_t cap,
                    size_t *len, td_dbus_message *m) {
  int rc = td_dbus_recv(conn, buf, cap, len, 2000);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_parse_message(buf, *len, m);
}

static int send_call_from(td_dbus_conn *conn, const char *sender,
                          uint32_t serial, const char *iface,
                          const char *member, const char *sig,
                          const void *body, size_t body_len) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message_from(
      TD_DBUS_METHOD_CALL, 0, serial, sender, TD_PORTAL_PATH, iface, member,
      TD_PORTAL_SERVICE, sig, body, body_len, out, sizeof(out), &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

static int send_call_path_from(td_dbus_conn *conn, const char *sender,
                               uint32_t serial, const char *path,
                               const char *iface, const char *member,
                               const char *sig, const void *body,
                               size_t body_len) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message_from(
      TD_DBUS_METHOD_CALL, 0, serial, sender, path, iface, member,
      TD_PORTAL_SERVICE, sig, body, body_len, out, sizeof(out), &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

static int send_call(td_dbus_conn *conn, uint32_t serial, const char *iface,
                     const char *member, const char *sig, const void *body,
                     size_t body_len) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, serial, TD_PORTAL_PATH,
                                 iface, member, TD_PORTAL_SERVICE, sig, body,
                                 body_len, out, sizeof(out), &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-portal-serve: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-portal", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-portal-serve: SKIP (%s not built)\n", bin);
    return 0;
  }

  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
  int outpipe[2];
  CHECK_EQ_INT(pipe(outpipe), 0);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(sv[0]);
    dup2(sv[1], 3);
    if (sv[1] != 3) {
      close(sv[1]);
    }
    dup2(outpipe[1], STDOUT_FILENO);
    dup2(outpipe[1], STDERR_FILENO);
    close(outpipe[0]);
    close(outpipe[1]);
    char *argv[] = {(char *)"td-portal", (char *)"--serve", (char *)"--bus-fd",
                    (char *)"3", (char *)"--max-calls", (char *)"13", NULL};
    execv(bin, argv);
    _exit(127);
  }
  close(sv[1]);
  close(outpipe[1]);

  /* Bus handshake: announce the GUID, then read until BEGIN. */
  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[0], ok, strlen(ok)) == (ssize_t)strlen(ok));
  drain_until(sv[0], "BEGIN\r\n");

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);

  unsigned char msg[4096];
  size_t mn = 0;
  td_dbus_message m;

  /* Hello -> unique name. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "Hello") == 0);
  CHECK_EQ_INT(queue_string_reply(sv[0], m.serial, ":1.42"), TD_OK);

  /* RequestName -> primary owner. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "RequestName") == 0);
  CHECK_EQ_INT(queue_u32_reply(sv[0], m.serial, 1), TD_OK);

  /* Settings.Read. */
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.freedesktop.appearance"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "color-scheme"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 77, TD_PORTAL_IMPL_SETTINGS, "Read", "ss",
                         body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 77);
  char value[TD_PORTAL_SETTINGS_VALUE_MAX];
  CHECK_EQ_INT(td_portal_parse_settings_read_response(msg + m.body_offset,
                                                      m.body_len, value,
                                                      sizeof(value)),
               TD_OK);
  CHECK(strcmp(value, "prefer-dark") == 0);

  /* Settings.ReadAll. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.freedesktop.appearance"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 78, TD_PORTAL_IMPL_SETTINGS, "ReadAll", "s",
                         body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 78);
  char keys[8][TD_DBUS_NAME_MAX];
  char values[8][TD_PORTAL_SETTINGS_VALUE_MAX];
  size_t count = 0;
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(
                   msg + m.body_offset, m.body_len, keys, values, 8, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 2);

  /* App-facing Settings.Read on the frontend interface -> v. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.freedesktop.appearance"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "color-scheme"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 85, TD_PORTAL_FRONTEND_SETTINGS, "Read", "ss",
                         body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 85);
  CHECK_EQ_INT(td_portal_parse_settings_read_response(msg + m.body_offset,
                                                      m.body_len, value,
                                                      sizeof(value)),
               TD_OK);
  CHECK(strcmp(value, "prefer-dark") == 0);

  /* App-facing Settings.ReadAll on the frontend interface -> a{sv}. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.freedesktop.appearance"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 86, TD_PORTAL_FRONTEND_SETTINGS, "ReadAll", "s",
                         body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 86);
  count = 0;
  CHECK_EQ_INT(td_portal_parse_settings_read_all_response(
                   msg + m.body_offset, m.body_len, keys, values, 8, &count),
               TD_OK);
  CHECK_EQ_INT((int)count, 2);

  /* OpenURI backend call: (o handle, s parent, s uri, a{sv}). */
  td_dbus_array_mark mark;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(
                   &w, "/org/freedesktop/portal/desktop/request/1_42/tok"),
               TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "https://example.test/open"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "handle_token"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "tok"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 79, TD_PORTAL_IMPL_OPENURI, "OpenURI",
                         "ossa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 79);
  int uri_code = -1;
  CHECK_EQ_INT(td_portal_parse_response_u(msg + m.body_offset, m.body_len,
                                          &uri_code),
               TD_OK);
  CHECK_EQ_INT(uri_code, TD_PORTAL_SUCCESS);

  /* OpenFile backend call: (o handle, s parent, s title, a{sv}). */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(
                   &w, "/org/freedesktop/portal/desktop/request/1_42/tok2"),
               TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "Open a file"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 80, TD_PORTAL_IMPL_FILECHOOSER, "OpenFile",
                         "ossa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 80);
  int file_code = -1;
  char uris[2][TD_PORTAL_STR_MAX];
  size_t uri_count = 0;
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(
                   msg + m.body_offset, m.body_len, &file_code, uris, 2,
                   &uri_count),
               TD_OK);
  CHECK_EQ_INT(file_code, TD_PORTAL_SUCCESS);
  CHECK_EQ_INT((int)uri_count, 0);

  /* App-facing OpenURI: the reply is the request handle path, then a Response
   * signal fires on that path. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "https://example.test/app"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "handle_token"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "app1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call_from(&conn, ":1.42", 81, TD_PORTAL_FRONTEND_OPENURI,
                              "OpenURI", "ssa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 81);
  char request[TD_DBUS_NAME_MAX];
  td_dbus_reader rd;
  td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
  CHECK_EQ_INT(td_dbus_r_string(&rd, request, sizeof(request)), TD_OK);
  CHECK(strcmp(request, "/org/freedesktop/portal/desktop/request/1_42/app1") ==
        0);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_PORTAL_REQUEST_IFACE) == 0);
  CHECK(strcmp(m.member, "Response") == 0);
  CHECK(strcmp(m.path, request) == 0);
  int app_code = -1;
  char app_uri[TD_PORTAL_STR_MAX];
  CHECK_EQ_INT(td_portal_parse_screenshot_response(
                   msg + m.body_offset, m.body_len, &app_code, app_uri,
                   sizeof(app_uri)),
               TD_OK);
  CHECK_EQ_INT(app_code, TD_PORTAL_SUCCESS);
  CHECK(strcmp(app_uri, "") == 0);

  /* App-facing FileChooser.OpenFile: same request flow, empty uris for now. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "Pick a file"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "handle_token"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "app2"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call_from(&conn, ":1.42", 82,
                              TD_PORTAL_FRONTEND_FILECHOOSER, "OpenFile",
                              "ssa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 82);
  td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
  CHECK_EQ_INT(td_dbus_r_string(&rd, request, sizeof(request)), TD_OK);
  CHECK(strcmp(request, "/org/freedesktop/portal/desktop/request/1_42/app2") ==
        0);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_PORTAL_REQUEST_IFACE) == 0);
  CHECK(strcmp(m.member, "Response") == 0);
  CHECK(strcmp(m.path, request) == 0);
  int app_file_code = -1;
  size_t app_uri_count = 0;
  CHECK_EQ_INT(td_portal_parse_file_chooser_response(
                   msg + m.body_offset, m.body_len, &app_file_code, uris, 2,
                   &app_uri_count),
               TD_OK);
  CHECK_EQ_INT(app_file_code, TD_PORTAL_SUCCESS);
  CHECK_EQ_INT((int)app_uri_count, 0);

  /* App-facing Screenshot: request handle reply, then a Response signal that
   * carries a results["uri"]. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "handle_token"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "shot1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call_from(&conn, ":1.42", 83,
                              TD_PORTAL_FRONTEND_SCREENSHOT, "Screenshot",
                              "sa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 83);
  td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
  CHECK_EQ_INT(td_dbus_r_string(&rd, request, sizeof(request)), TD_OK);
  CHECK(strcmp(request,
               "/org/freedesktop/portal/desktop/request/1_42/shot1") == 0);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_PORTAL_REQUEST_IFACE) == 0);
  CHECK(strcmp(m.member, "Response") == 0);
  CHECK(strcmp(m.path, request) == 0);
  {
    int shot_code = -1;
    char shot_uri[TD_PORTAL_STR_MAX];
    CHECK_EQ_INT(td_portal_parse_screenshot_response(
                     msg + m.body_offset, m.body_len, &shot_code, shot_uri,
                     sizeof(shot_uri)),
                 TD_OK);
    CHECK_EQ_INT(shot_code, TD_PORTAL_SUCCESS);
    CHECK(strcmp(shot_uri, "file:///run/user/1000/td-screenshot.png") == 0);
  }

  /* Backend Screenshot: (o handle, s parent, a{sv}) -> (u a{sv}) with uri. */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(
                   &w, "/org/freedesktop/portal/desktop/request/1_42/tok3"),
               TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "wayland:1"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_open(&w, '{', &mark), TD_OK);
  CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&w), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "handle_token"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_variant_header(&w, "s"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "tok3"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_array_close(&w, &mark), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 84, TD_PORTAL_IMPL_SCREENSHOT, "Screenshot",
                         "osa{sv}", body, w.len),
               TD_OK);

  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 84);
  {
    int back_code = -1;
    char back_uri[TD_PORTAL_STR_MAX];
    CHECK_EQ_INT(td_portal_parse_screenshot_response(
                     msg + m.body_offset, m.body_len, &back_code, back_uri,
                     sizeof(back_uri)),
                 TD_OK);
    CHECK_EQ_INT(back_code, TD_PORTAL_SUCCESS);
    CHECK(strcmp(back_uri, "file:///run/user/1000/td-screenshot.png") == 0);
  }

  /* Properties.Get(Settings.version) -> v(u 1). */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, TD_PORTAL_FRONTEND_SETTINGS), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "version"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 87, "org.freedesktop.DBus.Properties", "Get",
                         "ss", body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 87);
  CHECK(strcmp(m.signature, "v") == 0);
  {
    char vsig[8] = "";
    uint32_t v = 0;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, vsig, sizeof(vsig)), TD_OK);
    CHECK(strcmp(vsig, "u") == 0);
    CHECK_EQ_INT(td_dbus_r_u32(&rd, &v), TD_OK);
    CHECK_EQ_INT(v, 1);
  }

  /* Properties.GetAll(Screenshot) -> a{sv} containing "version". */
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, TD_PORTAL_FRONTEND_SCREENSHOT), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 88, "org.freedesktop.DBus.Properties",
                         "GetAll", "s", body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 88);
  CHECK(strcmp(m.signature, "a{sv}") == 0);
  CHECK(memmem(msg + m.body_offset, m.body_len, "version", 7) != NULL);

  /* Request.Close on an answered request -> portal NotFound, not a hang. */
  CHECK_EQ_INT(send_call_path_from(
                   &conn, ":1.42", 89,
                   "/org/freedesktop/portal/desktop/request/1_42/app1",
                   TD_PORTAL_REQUEST_IFACE, "Close", NULL, NULL, 0),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_ERROR);
  CHECK_EQ_INT((int)m.reply_serial, 89);
  CHECK(strcmp(m.error_name, "org.freedesktop.portal.Error.NotFound") == 0);

  td_dbus_disconnect(&conn);

  /* Child output: the serve banner plus the two handled calls. */
  char out[4096];
  size_t used = 0;
  for (;;) {
    ssize_t r = read(outpipe[0], out + used, sizeof(out) - 1 - used);
    if (r <= 0) {
      break;
    }
    used += (size_t)r;
    if (used >= sizeof(out) - 1) {
      break;
    }
  }
  out[used] = '\0';
  close(outpipe[0]);

  int status = 0;
  CHECK_EQ_INT(waitpid(pid, &status, 0), pid);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);
  printf("--- td-portal --serve ---\n%s--------------------------\n", out);
  CHECK(strstr(out, "td-portal: serve name=:1.42 "
                    "service=org.freedesktop.portal.Desktop") != NULL);
  CHECK(strstr(out, "td-portal: call Read ns=org.freedesktop.appearance "
                    "key=color-scheme value=prefer-dark") != NULL);
  CHECK(strstr(out, "td-portal: call ReadAll "
                    "ns=org.freedesktop.appearance") != NULL);
  CHECK(strstr(out, "td-portal: call Settings.Read "
                    "ns=org.freedesktop.appearance key=color-scheme "
                    "value=prefer-dark") != NULL);
  CHECK(strstr(out, "td-portal: call Settings.ReadAll "
                    "ns=org.freedesktop.appearance") != NULL);
  CHECK(strstr(out, "td-portal: Properties.Get "
                    "org.freedesktop.portal.Settings.version -> 1") != NULL);
  CHECK(strstr(out, "td-portal: Request.Close path=") != NULL);
  CHECK(strstr(out, "td-portal: call OpenURI "
                    "handle=/org/freedesktop/portal/desktop/request/1_42/tok "
                    "parent=wayland:1 uri=https://example.test/open opts=1") !=
        NULL);
  CHECK(strstr(out, "td-portal: call OpenFile "
                    "handle=/org/freedesktop/portal/desktop/request/1_42/tok2 "
                    "parent=wayland:1 title=Open a file opts=0 uris=0") !=
        NULL);
  CHECK(strstr(out, "td-portal: call OpenURI sender=:1.42 "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "app1 parent=wayland:1 uri=https://example.test/app "
                    "opts=1") != NULL);
  CHECK(strstr(out, "td-portal: signal Response "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "app1 code=success") != NULL);
  CHECK(strstr(out, "td-portal: call OpenFile sender=:1.42 "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "app2 parent=wayland:1 title=Pick a file opts=1") != NULL);
  CHECK(strstr(out, "td-portal: signal Response "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "app2 code=success uris=0") != NULL);
  CHECK(strstr(out, "td-portal: call Screenshot sender=:1.42 "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "shot1 parent=wayland:1 opts=1") != NULL);
  CHECK(strstr(out, "td-portal: signal Response "
                    "request=/org/freedesktop/portal/desktop/request/1_42/"
                    "shot1 code=success "
                    "uri=file:///run/user/1000/td-screenshot.png") != NULL);
  CHECK(strstr(out, "td-portal: call Screenshot "
                    "handle=/org/freedesktop/portal/desktop/request/1_42/tok3 "
                    "parent=wayland:1 opts=1 "
                    "uri=file:///run/user/1000/td-screenshot.png") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-serve: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-serve: ok\n");
  return 0;
}
