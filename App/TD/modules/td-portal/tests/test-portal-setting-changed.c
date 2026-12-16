/* test-portal-setting-changed.c — end-to-end: td-portal --serve broadcasts
 * org.freedesktop.portal.Settings.SettingChanged on an inherited bus socket
 * (phase M7).
 *
 * The test stands in for the bus: it answers the EXTERNAL handshake, Hello and
 * RequestName, then reads the SettingChanged signal the program emits for the
 * requested key and finishes with one Settings.Read call.
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-dbus.h"
#include "td-error.h"
#include "td-portal.h"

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
  unsigned char msg[4096];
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

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-portal-setting-changed: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-portal", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-portal-setting-changed: SKIP (%s not built)\n", bin);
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
    char *argv[] = {(char *)"td-portal",
                    (char *)"--serve",
                    (char *)"--bus-fd",
                    (char *)"3",
                    (char *)"--max-calls",
                    (char *)"1",
                    (char *)"--emit-setting-changed",
                    (char *)"color-scheme",
                    NULL};
    execv(bin, argv);
    _exit(127);
  }
  close(sv[1]);
  close(outpipe[1]);

  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[0], ok, strlen(ok)) == (ssize_t)strlen(ok));
  drain_until(sv[0], "BEGIN\r\n");

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);

  unsigned char msg[8192];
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

  /* SettingChanged(s, s, v): broadcast after RequestName. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_SIGNAL);
  CHECK(strcmp(m.interface, TD_PORTAL_FRONTEND_SETTINGS) == 0);
  CHECK(strcmp(m.member, "SettingChanged") == 0);
  CHECK(strcmp(m.path, TD_PORTAL_PATH) == 0);
  CHECK(strcmp(m.signature, "ssv") == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char ns[TD_DBUS_NAME_MAX];
    char key[TD_DBUS_NAME_MAX];
    char sig[8];
    char value[TD_PORTAL_SETTINGS_VALUE_MAX];
    CHECK_EQ_INT(td_dbus_r_string(&rd, ns, sizeof(ns)), TD_OK);
    CHECK(strcmp(ns, "org.freedesktop.appearance") == 0);
    CHECK_EQ_INT(td_dbus_r_string(&rd, key, sizeof(key)), TD_OK);
    CHECK(strcmp(key, "color-scheme") == 0);
    CHECK_EQ_INT(td_dbus_r_variant_header(&rd, sig, sizeof(sig)), TD_OK);
    CHECK(strcmp(sig, "s") == 0);
    CHECK_EQ_INT(td_dbus_r_string(&rd, value, sizeof(value)), TD_OK);
    CHECK(strcmp(value, "prefer-dark") == 0);
  }

  /* One Settings.Read call ends the serve loop. */
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, "org.freedesktop.appearance"), TD_OK);
  CHECK_EQ_INT(td_dbus_w_string(&w, "color-scheme"), TD_OK);
  unsigned char call[2048];
  size_t cn = 0;
  CHECK_EQ_INT(td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, 90, TD_PORTAL_PATH,
                                     TD_PORTAL_FRONTEND_SETTINGS, "Read", "ss",
                                     TD_PORTAL_SERVICE, body, w.len, call,
                                     sizeof(call), &cn),
               TD_OK);
  CHECK_EQ_INT(td_dbus_send(&conn, call, cn), TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 90);
  char value[TD_PORTAL_SETTINGS_VALUE_MAX];
  CHECK_EQ_INT(td_portal_parse_settings_read_response(msg + m.body_offset,
                                                      m.body_len, value,
                                                      sizeof(value)),
               TD_OK);
  CHECK(strcmp(value, "prefer-dark") == 0);

  td_dbus_disconnect(&conn);

  char out[8192];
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
  printf("--- td-portal --serve --emit-setting-changed ---\n%s"
         "------------------------------------------------\n",
         out);
  CHECK(strstr(out, "td-portal: signal SettingChanged "
                    "ns=org.freedesktop.appearance key=color-scheme "
                    "value=prefer-dark") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-setting-changed: %d failure(s)\n",
            g_failures);
    return 1;
  }
  printf("test-portal-setting-changed: ok\n");
  return 0;
}
