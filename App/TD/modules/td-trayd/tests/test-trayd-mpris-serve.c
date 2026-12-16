/* test-trayd-mpris-serve.c — end-to-end: td-trayd --serve follows an MPRIS
 * player on an inherited bus socket (phase M7).
 *
 * The test stands in for the bus: it answers the EXTERNAL handshake, Hello,
 * RequestName and the two AddMatch calls, then answers the player
 * Properties.GetAll and pushes a PropertiesChanged signal.  The program's
 * panel model lines are checked from stdout.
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
#include "td-mpris-dbus.h"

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

static int send_call(td_dbus_conn *conn, uint32_t serial, const char *iface,
                     const char *member, const char *sig, const void *body,
                     size_t body_len) {
  unsigned char out[2048];
  size_t n = 0;
  int rc = td_dbus_build_message(
      TD_DBUS_METHOD_CALL, 0, serial, "/StatusNotifierWatcher", iface, member,
      "org.kde.StatusNotifierWatcher", sig, body, body_len, out, sizeof(out),
      &n);
  if (rc != TD_OK) {
    return rc;
  }
  return td_dbus_send(conn, out, n);
}

static void put_s(td_dbus_writer *w, const char *key, const char *value) {
  td_dbus_w_dict_entry_begin(w);
  td_dbus_w_string(w, key);
  td_dbus_w_variant_header(w, "s");
  td_dbus_w_string(w, value);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-trayd-mpris-serve: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-trayd", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-trayd-mpris-serve: SKIP (%s not built)\n", bin);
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
    char *argv[] = {(char *)"td-trayd",
                    (char *)"--serve",
                    (char *)"--bus-fd",
                    (char *)"3",
                    (char *)"--max-calls",
                    (char *)"1",
                    (char *)"--mpris-name",
                    (char *)"org.mpris.MediaPlayer2.foo",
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

  /* AddMatch(NameOwnerChanged) -> empty reply. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "AddMatch") == 0);
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* AddMatch(PropertiesChanged) -> empty reply; the rule mentions the member. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK(strcmp(m.member, "AddMatch") == 0);
  {
    td_dbus_reader rd;
    td_dbus_reader_init(&rd, msg + m.body_offset, m.body_len);
    char rule[512];
    CHECK_EQ_INT(td_dbus_r_string(&rd, rule, sizeof(rule)), TD_OK);
    CHECK(strstr(rule, "PropertiesChanged") != NULL);
  }
  CHECK_EQ_INT(queue_reply(sv[0], m.serial, NULL, NULL, 0), TD_OK);

  /* Properties.GetAll on the player -> a{sv} player properties. */
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_CALL);
  CHECK(strcmp(m.member, "GetAll") == 0);
  CHECK(strcmp(m.interface, TD_MPRIS_DBUS_PROPS_IFACE) == 0);
  CHECK(strcmp(m.destination, "org.mpris.MediaPlayer2.foo") == 0);
  CHECK(strcmp(m.path, TD_MPRIS_DBUS_PATH) == 0);
  {
    unsigned char gbody[2048];
    td_dbus_writer gw;
    td_dbus_writer_init(&gw, gbody, sizeof(gbody));
    td_dbus_array_mark mark;
    td_dbus_array_mark md;
    td_dbus_array_mark artists;
    CHECK_EQ_INT(td_dbus_w_array_open(&gw, '{', &mark), TD_OK);
    put_s(&gw, "PlaybackStatus", "Playing");
    put_s(&gw, "LoopStatus", "Track");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Shuffle");
    td_dbus_w_variant_header(&gw, "b");
    td_dbus_w_bool(&gw, 1);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Volume");
    td_dbus_w_variant_header(&gw, "d");
    td_dbus_w_double(&gw, 0.4);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "CanPlay");
    td_dbus_w_variant_header(&gw, "b");
    td_dbus_w_bool(&gw, 1);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "CanPause");
    td_dbus_w_variant_header(&gw, "b");
    td_dbus_w_bool(&gw, 1);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "CanSeek");
    td_dbus_w_variant_header(&gw, "b");
    td_dbus_w_bool(&gw, 1);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "Metadata");
    td_dbus_w_variant_header(&gw, "a{sv}");
    CHECK_EQ_INT(td_dbus_w_array_open(&gw, '{', &md), TD_OK);
    put_s(&gw, "xesam:title", "Song One");
    put_s(&gw, "xesam:album", "Album");
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "xesam:artist");
    td_dbus_w_variant_header(&gw, "as");
    CHECK_EQ_INT(td_dbus_w_array_open(&gw, 's', &artists), TD_OK);
    td_dbus_w_string(&gw, "Artist A");
    td_dbus_w_string(&gw, "Artist B");
    CHECK_EQ_INT(td_dbus_w_array_close(&gw, &artists), TD_OK);
    td_dbus_w_dict_entry_begin(&gw);
    td_dbus_w_string(&gw, "mpris:length");
    td_dbus_w_variant_header(&gw, "x");
    td_dbus_w_u64(&gw, 180000000);
    CHECK_EQ_INT(td_dbus_w_array_close(&gw, &md), TD_OK);
    CHECK_EQ_INT(td_dbus_w_array_close(&gw, &mark), TD_OK);
    CHECK_EQ_INT(queue_reply(sv[0], m.serial, "a{sv}", gbody, gw.len), TD_OK);
  }

  /* The player changes state: PropertiesChanged(s, a{sv}, as). */
  {
    unsigned char pbody[1024];
    td_dbus_writer pw;
    td_dbus_writer_init(&pw, pbody, sizeof(pbody));
    td_dbus_array_mark mark;
    td_dbus_array_mark md;
    td_dbus_array_mark inv;
    td_dbus_w_string(&pw, TD_MPRIS_DBUS_PLAYER_IFACE);
    td_dbus_w_array_open(&pw, '{', &mark);
    put_s(&pw, "PlaybackStatus", "Paused");
    td_dbus_w_dict_entry_begin(&pw);
    td_dbus_w_string(&pw, "Metadata");
    td_dbus_w_variant_header(&pw, "a{sv}");
    td_dbus_w_array_open(&pw, '{', &md);
    put_s(&pw, "xesam:title", "Song Two");
    td_dbus_w_array_close(&pw, &md);
    td_dbus_w_array_close(&pw, &mark);
    td_dbus_w_array_open(&pw, 's', &inv);
    td_dbus_w_string(&pw, "Metadata");
    td_dbus_w_array_close(&pw, &inv);

    unsigned char sig[2048];
    size_t sn = 0;
    CHECK_EQ_INT(td_dbus_build_message(
                     TD_DBUS_SIGNAL, 0, 95, TD_MPRIS_DBUS_PATH,
                     TD_MPRIS_DBUS_PROPS_IFACE, "PropertiesChanged",
                     "org.mpris.MediaPlayer2.foo", "sa{sv}as", pbody, pw.len,
                     sig, sizeof(sig), &sn),
                 TD_OK);
    CHECK_EQ_INT(td_dbus_send(&conn, sig, sn), TD_OK);
  }

  /* One incoming call ends the serve loop. */
  unsigned char body[64];
  td_dbus_writer w;
  td_dbus_writer_init(&w, body, sizeof(body));
  CHECK_EQ_INT(td_dbus_w_string(&w, ":1.78"), TD_OK);
  CHECK_EQ_INT(send_call(&conn, 91, "org.kde.StatusNotifierWatcher",
                         "RegisterStatusNotifierHost", "s", body, w.len),
               TD_OK);
  CHECK_EQ_INT(recv_msg(&conn, msg, sizeof(msg), &mn, &m), TD_OK);
  CHECK_EQ_INT(m.type, TD_DBUS_METHOD_RETURN);
  CHECK_EQ_INT((int)m.reply_serial, 91);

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
  printf("--- td-trayd --serve --mpris-name ---\n%s"
         "-------------------------------------\n",
         out);
  CHECK(strstr(out, "td-trayd: serve name=:1.42 "
                    "service=org.kde.StatusNotifierWatcher") != NULL);
  CHECK(strstr(out, "td-trayd: mpris name org.mpris.MediaPlayer2.foo "
                    "status=playing title=Song One") != NULL);
  CHECK(strstr(out, "len=180000000") != NULL);
  CHECK(strstr(out, "td-trayd: mpris update org.mpris.MediaPlayer2.foo "
                    "status=paused title=Song Two") != NULL);
  CHECK(strstr(out, "td-trayd: call RegisterStatusNotifierHost "
                    "service=:1.78") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-trayd-mpris-serve: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-trayd-mpris-serve: ok\n");
  return 0;
}
