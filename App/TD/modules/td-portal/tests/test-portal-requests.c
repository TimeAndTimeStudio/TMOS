/* test-portal-requests.c — deferred portal requests + Request.Close (M7).
 *
 * Part 1 exercises the pending-request queue model (FIFO, duplicate/full,
 * remove-by-path, cancel body).  Part 2 runs the real `td-portal --serve
 * --defer-requests` against a mock bus: an app Screenshot is queued (handle
 * reply, no Response), Request.Close cancels it (Response code 2 + method
 * return), and a backend OpenURI resolves the next queued request.
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-core.h"
#include "td-dbus.h"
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

static int send_close(td_dbus_conn *conn, const char *sender, uint32_t serial,
                      const char *path) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message_from(TD_DBUS_METHOD_CALL, 0, serial, sender,
                                      path, TD_PORTAL_REQUEST_IFACE, "Close",
                                      TD_PORTAL_SERVICE, NULL, NULL, 0, out,
                                      sizeof(out), &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

/* Serve child: mock bus handshake + a deferred request lifecycle. */
static int serve_child(int sv) {
  /* Handshake. */
  const char *ok = "OK 0011223344556677\r\n";
  if (write(sv, ok, strlen(ok)) != (ssize_t)strlen(ok)) {
    return 10;
  }
  drain_until(sv, "BEGIN\r\n");
  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv);
  unsigned char msg[4096];
  size_t mn = 0;
  td_dbus_message m;

  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      strcmp(m.member, "Hello") != 0) {
    return 11;
  }
  if (queue_string_reply(sv, m.serial, ":1.42") != TD_OK) {
    return 12;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      strcmp(m.member, "RequestName") != 0) {
    return 13;
  }
  if (queue_u32_reply(sv, m.serial, 1) != TD_OK) {
    return 14;
  }

  /* 1) App Screenshot -> handle reply only (deferred). */
  unsigned char body[256];
  td_dbus_writer w;
  td_dbus_array_mark mark;
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "handle_token");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "def1");
  td_dbus_w_array_close(&w, &mark);
  if (send_call_from(&conn, ":1.42", 90, TD_PORTAL_FRONTEND_SCREENSHOT,
                     "Screenshot", "sa{sv}", body, w.len) != TD_OK) {
    return 15;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_METHOD_RETURN || m.reply_serial != 90) {
    return 16;
  }
  char request1[TD_DBUS_NAME_MAX] = "";
  td_dbus_reader rd;
  td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
  if (td_dbus_r_string(&rd, request1, sizeof(request1)) != TD_OK) {
    return 17;
  }
  if (strcmp(request1,
             "/org/freedesktop/portal/desktop/request/1_42/def1") != 0) {
    return 18;
  }

  /* 2) Request.Close -> Response(cancelled) then the Close return. */
  if (send_close(&conn, ":1.42", 91, request1) != TD_OK) {
    return 19;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_SIGNAL || strcmp(m.member, "Response") != 0 ||
      strcmp(m.path, request1) != 0) {
    return 20;
  }
  int cancel_code = -1;
  if (td_portal_parse_response_u(msg + m.body_offset, m.body_len,
                                 &cancel_code) != TD_OK ||
      cancel_code != 2) {
    return 21;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_METHOD_RETURN || m.reply_serial != 91) {
    return 22;
  }

  /* 3) Another app request, resolved by the backend OpenURI call. */
  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_string(&w, "https://example.test/def2");
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_dict_entry_begin(&w);
  td_dbus_w_string(&w, "handle_token");
  td_dbus_w_variant_header(&w, "s");
  td_dbus_w_string(&w, "def2");
  td_dbus_w_array_close(&w, &mark);
  if (send_call_from(&conn, ":1.42", 92, TD_PORTAL_FRONTEND_OPENURI, "OpenURI",
                     "ssa{sv}", body, w.len) != TD_OK) {
    return 23;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_METHOD_RETURN || m.reply_serial != 92) {
    return 24;
  }
  char request2[TD_DBUS_NAME_MAX] = "";
  td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
  if (td_dbus_r_string(&rd, request2, sizeof(request2)) != TD_OK ||
      strcmp(request2,
             "/org/freedesktop/portal/desktop/request/1_42/def2") != 0) {
    return 25;
  }

  td_dbus_writer_init(&w, body, sizeof(body));
  td_dbus_w_string(&w, request2);
  td_dbus_w_string(&w, "wayland:1");
  td_dbus_w_string(&w, "https://example.test/def2");
  td_dbus_w_array_open(&w, '{', &mark);
  td_dbus_w_array_close(&w, &mark);
  if (send_call_from(&conn, ":1.42", 93, TD_PORTAL_IMPL_OPENURI, "OpenURI",
                     "ossa{sv}", body, w.len) != TD_OK) {
    return 26;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_METHOD_RETURN || m.reply_serial != 93) {
    return 27;
  }
  if (recv_msg(&conn, msg, sizeof(msg), &mn, &m) != TD_OK ||
      m.type != TD_DBUS_SIGNAL || strcmp(m.member, "Response") != 0 ||
      strcmp(m.path, request2) != 0) {
    return 28;
  }
  int ok_code = -1;
  if (td_portal_parse_response_u(msg + m.body_offset, m.body_len, &ok_code) !=
          TD_OK ||
      ok_code != TD_PORTAL_SUCCESS) {
    return 29;
  }
  return 0;
}

int main(void) {
  /* --- queue model --- */
  td_portal_queue *q = td_portal_queue_create();
  CHECK(q != NULL);
  CHECK_EQ_INT((int)td_portal_queue_count(q), 0);
  td_portal_request_entry a, b, out;
  memset(&a, 0, sizeof(a));
  memset(&b, 0, sizeof(b));
  snprintf(a.path, sizeof(a.path), "/r/1");
  snprintf(b.path, sizeof(b.path), "/r/2");
  CHECK_EQ_INT(td_portal_queue_push(q, &a), TD_OK);
  CHECK_EQ_INT(td_portal_queue_push(q, &b), TD_OK);
  CHECK_EQ_INT((int)td_portal_queue_count(q), 2);
  CHECK_EQ_INT(td_portal_queue_push(q, &a), TD_ERR_INVALID); /* duplicate */
  CHECK_EQ_INT(td_portal_queue_find(q, "/r/2", &out), TD_OK);
  CHECK(strcmp(out.path, "/r/2") == 0);
  CHECK_EQ_INT(td_portal_queue_remove(q, "/r/1", &out), TD_OK);
  CHECK(strcmp(out.path, "/r/1") == 0);
  CHECK_EQ_INT((int)td_portal_queue_count(q), 1);
  CHECK_EQ_INT(td_portal_queue_pop(q, &out), TD_OK);
  CHECK(strcmp(out.path, "/r/2") == 0);
  CHECK_EQ_INT(td_portal_queue_pop(q, &out), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_portal_queue_remove(q, "/r/1", &out), TD_ERR_NOTFOUND);
  memset(&a, 0, sizeof(a));
  a.path[0] = '\0';
  CHECK_EQ_INT(td_portal_queue_push(q, &a), TD_ERR_INVALID);
  CHECK_EQ_INT(td_portal_queue_push(NULL, &b), TD_ERR_INVALID);
  td_portal_queue_destroy(q);

  /* Cancel body: code + empty results dict. */
  unsigned char cb[64];
  size_t cn = 0;
  CHECK_EQ_INT(td_portal_build_cancelled(2, cb, sizeof(cb), &cn), TD_OK);
  td_dbus_reader r;
  td_dbus_reader_init(&r, cb, cn);
  uint32_t code = 0;
  CHECK_EQ_INT(td_dbus_r_u32(&r, &code), TD_OK);
  CHECK_EQ_INT(code, 2);
  size_t arr_end = 0;
  CHECK_EQ_INT(td_dbus_r_array_open(&r, '{', &arr_end), TD_OK);
  CHECK_EQ_INT((int)arr_end, (int)r.pos + 0); /* empty: data ends immediately */
  CHECK(td_portal_build_cancelled(2, NULL, 16, &cn) != TD_OK);

  /* --- deferred serve over a mock bus --- */
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-portal-requests: SKIP serve (TD_TEST_MODULE_DIR unset)\n");
    return g_failures ? 1 : 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-portal", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-portal-requests: SKIP serve (%s not built)\n", bin);
    return g_failures ? 1 : 0;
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
                    (char *)"3",    (char *)"--max-calls", (char *)"4",
                    (char *)"--defer-requests", NULL};
    execv(bin, argv);
    _exit(127);
  }
  close(sv[1]);
  close(outpipe[1]);
  int child_rc = serve_child(sv[0]);
  CHECK_EQ_INT(child_rc, 0);
  close(sv[0]);
  int status = 0;
  CHECK_EQ_INT(waitpid(pid, &status, 0), pid);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);
  char slog[4096];
  size_t used = 0;
  for (;;) {
    ssize_t n = read(outpipe[0], slog + used, sizeof(slog) - 1 - used);
    if (n <= 0) {
      break;
    }
    used += (size_t)n;
    if (used >= sizeof(slog) - 1) {
      break;
    }
  }
  slog[used] = '\0';
  close(outpipe[0]);
  CHECK(strstr(slog, "defer=1") != NULL);
  CHECK(strstr(slog, "td-portal: deferred request=") != NULL);
  CHECK(strstr(slog, "Request.Close path=") != NULL &&
        strstr(slog, "-> cancelled") != NULL);
  CHECK(strstr(slog, "deferred resolve request=") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-portal-requests: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-portal-requests: ok\n");
  return 0;
}