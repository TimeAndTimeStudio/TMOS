/* test-shell-agent-serve.c — end-to-end: td-shell --serve registers as a polkit
 * authentication agent on an inherited bus socket and answers a
 * BeginAuthentication call (phase M7).
 *
 * The test stands in for the bus + Authority: it answers the EXTERNAL
 * handshake, Hello and RegisterAuthenticationAgent, then calls the agent's
 * BeginAuthentication and expects AuthenticationAgentResponse2 back on the
 * Authority.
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
#include "td-polkit.h"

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
    printf("test-shell-agent-serve: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-agent-serve: SKIP (%s not built)\n", bin);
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
    char *argv[] = {(char *)"td-shell", (char *)"--serve", (char *)"--bus-fd",
                    (char *)"3",       (char *)"--max-calls", (char *)"1",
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

  /* RegisterAuthenticationAgent((sa{sv})ss) on the Authority. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.member, "RegisterAuthenticationAgent") == 0);
  CHECK(strcmp(m.interface, TD_POLKIT_AUTHORITY) == 0);
  CHECK(strcmp(m.destination, TD_POLKIT_SERVICE) == 0);
  CHECK(strcmp(m.path, TD_POLKIT_PATH) == 0);
  {
    char kind[64];
    char sid[64];
    char loc[64];
    char path[128];
    CHECK_EQ_INT(td_polkit_parse_register(msg + m.body_offset, m.body_len, kind,
                                          sizeof(kind), sid, sizeof(sid), loc,
                                          sizeof(loc), path, sizeof(path)),
                 TD_OK);
    CHECK(strcmp(kind, "unix-session") == 0);
    CHECK(strcmp(sid, "tty1") == 0);
    CHECK(strcmp(loc, "C") == 0);
    CHECK(strcmp(path, TD_POLKIT_AGENT_PATH) == 0);
  }
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* The Authority calls the agent: BeginAuthentication(ssa{sv}s). */
  {
    unsigned char bbody[512];
    td_dbus_writer bw;
    td_dbus_writer_init(&bw, bbody, sizeof(bbody));
    td_dbus_array_mark mark;
    CHECK_EQ_INT(td_dbus_w_string(&bw, "org.tmos.settings.modify"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&bw, "Authentication is required"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&bw, "dialog-password"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_open(&bw, '{', &mark), TD_OK);
    CHECK_EQ_INT(td_dbus_w_dict_entry_begin(&bw), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&bw, "reason"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&bw, "change settings"), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&bw, &mark), TD_OK);
    CHECK_EQ_INT(td_dbus_w_string(&bw, "cookie-9"), TD_OK);

    unsigned char call[2048];
    size_t cn = 0;
    CHECK_EQ_INT(td_dbus_build_message(
                     TD_DBUS_METHOD_CALL, 0, 60, TD_POLKIT_AGENT_PATH,
                     TD_POLKIT_AGENT_IFACE, "BeginAuthentication", ":1.42",
                     "ssa{sv}s", bbody, bw.len, call, sizeof(call), &cn),
                 TD_OK);
    CHECK_EQ_INT(td_dbus_send(&conn, call, cn), TD_OK);
  }

  /* The agent answers on the Authority: AuthenticationAgentResponse2(ua{sv}s). */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.member, "AuthenticationAgentResponse2") == 0);
  CHECK(strcmp(m.interface, TD_POLKIT_AUTHORITY) == 0);
  CHECK(strcmp(m.destination, TD_POLKIT_SERVICE) == 0);
  CHECK(strcmp(m.path, TD_POLKIT_PATH) == 0);
  CHECK(strcmp(m.signature, "ua{sv}s") == 0);
  {
    uint32_t uid = 0;
    char cookie[TD_DBUS_NAME_MAX];
    CHECK_EQ_INT(td_polkit_parse_agent_response(msg + m.body_offset, m.body_len,
                                                &uid, cookie, sizeof(cookie)),
                 TD_OK);
    CHECK_EQ_INT((int)uid, (int)getuid());
    CHECK(strcmp(cookie, "cookie-9") == 0);
  }
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* The agent's reply to BeginAuthentication (empty). */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 60);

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
  printf("--- td-shell --serve (polkit agent) ---\n%s"
         "---------------------------------------\n",
         out);
  CHECK(strstr(out, "td-shell: serve name=:1.42") != NULL);
  CHECK(strstr(out, "td-shell: serve register session=tty1 "
                    "path=/org/tmos/PolicyKit1/AuthenticationAgent result=ok") !=
        NULL);
  CHECK(strstr(out, "td-shell: serve begin action=org.tmos.settings.modify "
                    "cookie=cookie-9 details=1") != NULL);
  CHECK(strstr(out, "td-shell: serve prompt pending=1 active=1") != NULL);
  CHECK(strstr(out, "td-shell: serve answer id=1") != NULL);
  CHECK(strstr(out, "td-shell: serve response cookie=cookie-9") != NULL);
  CHECK(strstr(out, "result=ok") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-agent-serve: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-agent-serve: ok\n");
  return 0;
}