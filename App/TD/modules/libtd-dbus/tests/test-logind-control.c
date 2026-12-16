/* test-logind-control.c — TakeControl/Inhibit over a socketpair mock bus,
 * including real SCM_RIGHTS file-descriptor passing on the reply.
 */
#include <stdio.h>
#include <string.h>
#include <fcntl.h>
#include <sys/socket.h>
#include <sys/stat.h>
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

/* Build a METHOD_RETURN whose body is `h` = UINT32 index 0. */
static size_t build_fd_reply(unsigned char *buf, size_t cap,
                             uint32_t reply_serial) {
  unsigned char body[8];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  (void)td_dbus_w_u32(&bw, 0u); /* fd index into the SCM_RIGHTS array */
  size_t mn = 0;
  (void)td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, reply_serial,
                            NULL, NULL, "h", body, bw.len, buf, cap, &mn);
  return mn;
}

static int send_with_fd(int sock, const void *msg, size_t len, int fd) {
  struct iovec iov;
  iov.iov_base = (void *)msg;
  iov.iov_len = len;
  union {
    struct cmsghdr align;
    unsigned char bytes[CMSG_SPACE(sizeof(int))];
  } cbuf;
  struct msghdr m;
  memset(&m, 0, sizeof(m));
  m.msg_iov = &iov;
  m.msg_iovlen = 1;
  m.msg_control = cbuf.bytes;
  m.msg_controllen = sizeof(cbuf.bytes);
  struct cmsghdr *c = CMSG_FIRSTHDR(&m);
  c->cmsg_level = SOL_SOCKET;
  c->cmsg_type = SCM_RIGHTS;
  c->cmsg_len = CMSG_LEN(sizeof(int));
  memcpy(CMSG_DATA(c), &fd, sizeof(int));
  m.msg_controllen = c->cmsg_len;
  return sendmsg(sock, &m, 0) == (ssize_t)len ? 0 : -1;
}

/* Read one message from the peer and verify the member/signature. */
static int read_call(int fd, const char *want_member, const char *want_sig) {
  td_dbus_conn srv;
  td_dbus_conn_init(&srv, fd);
  unsigned char msg[1024];
  size_t n = 0;
  int rc = td_dbus_recv(&srv, msg, sizeof(msg), &n, 1000);
  if (rc != TD_OK) {
    return rc;
  }
  td_dbus_message m;
  rc = td_dbus_parse_message(msg, n, &m);
  if (rc != TD_OK) {
    return rc;
  }
  if (strcmp(m.member, want_member) != 0 || strcmp(m.signature, want_sig) != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* Decode a TakeControl "sb" body and check the seat/force values. */
static int check_take_control_body(int fd, const char *want_seat, int want_force) {
  td_dbus_conn srv;
  td_dbus_conn_init(&srv, fd);
  unsigned char msg[1024];
  size_t n = 0;
  if (td_dbus_recv(&srv, msg, sizeof(msg), &n, 1000) != TD_OK) {
    return TD_ERR_IO;
  }
  td_dbus_message m;
  if (td_dbus_parse_message(msg, n, &m) != TD_OK) {
    return TD_ERR_IO;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, msg + m.body_offset, m.body_len);
  char seat[32];
  int force = -1;
  if (td_dbus_r_string(&r, seat, sizeof(seat)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (td_dbus_r_bool(&r, &force) != TD_OK) {
    return TD_ERR_IO;
  }
  if (strcmp(seat, want_seat) != 0 || force != want_force) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int main(void) {
  int sv[2];
  CHECK_EQ_INT(socketpair(AF_UNIX, SOCK_STREAM, 0, sv), 0);
  const char *ok = "OK 0011223344556677\r\n";
  CHECK(write(sv[1], ok, strlen(ok)) == (ssize_t)strlen(ok));

  td_dbus_conn conn;
  td_dbus_conn_init(&conn, sv[0]);
  CHECK_EQ_INT(td_dbus_authenticate(&conn), TD_OK);
  drain_until(sv[1], "BEGIN\r\n");

  int realfd = open("/dev/null", O_RDONLY | O_CLOEXEC);
  CHECK(realfd >= 0);
  struct stat want;
  CHECK_EQ_INT(fstat(realfd, &want), 0);

  /* --- TakeControl (serial 1) --- */
  {
    unsigned char reply[512];
    size_t rl = build_fd_reply(reply, sizeof(reply), 1);
    CHECK_EQ_INT(send_with_fd(sv[1], reply, rl, realfd), 0);

    int got = -1;
    CHECK_EQ_INT(td_logind_take_control(&conn, "seat0", 1, &got), TD_OK);
    CHECK(got >= 0);
    struct stat st;
    CHECK_EQ_INT(fstat(got, &st), 0);
    CHECK_EQ_INT(st.st_ino, want.st_ino);
    CHECK_EQ_INT(st.st_dev, want.st_dev);
    close(got);

    /* The client must have sent TakeControl("sb") with seat0 / force=1. */
    CHECK_EQ_INT(check_take_control_body(sv[1], "seat0", 1), TD_OK);
  }

  /* --- Inhibit (serial 2) --- */
  {
    unsigned char reply[512];
    size_t rl = build_fd_reply(reply, sizeof(reply), 2);
    CHECK_EQ_INT(send_with_fd(sv[1], reply, rl, realfd), 0);

    int got = -1;
    CHECK_EQ_INT(td_logind_inhibit(&conn, "sleep", "tmos", "unit-test", "block",
                                   &got),
                 TD_OK);
    CHECK(got >= 0);
    close(got);

    CHECK_EQ_INT(read_call(sv[1], "Inhibit", "ssss"), TD_OK);
  }

  /* --- reply without an fd is rejected, not returned as fd -1 --- */
  {
    unsigned char reply[512];
    size_t rl = build_fd_reply(reply, sizeof(reply), 3);
    CHECK(write(sv[1], reply, rl) == (ssize_t)rl);

    int got = -1;
    CHECK_EQ_INT(td_logind_take_control(&conn, "seat0", 0, &got), TD_ERR_IO);
    CHECK_EQ_INT(got, -1);
    CHECK_EQ_INT(read_call(sv[1], "TakeControl", "sb"), TD_OK);
  }

  /* --- error reply (METHOD_RETURN with no fd is covered above; also test
   *     a malformed EMPTY signature reply is rejected) --- */
  {
    unsigned char reply[512];
    size_t rl = 0;
    (void)td_dbus_build_reply(TD_DBUS_METHOD_RETURN, 0, 0xFFFFu, 4, NULL, NULL,
                              "", NULL, 0, reply, sizeof(reply), &rl);
    CHECK(write(sv[1], reply, rl) == (ssize_t)rl);
    int got = -1;
    CHECK_EQ_INT(td_logind_take_control(&conn, "seat0", 0, &got), TD_ERR_IO);
    CHECK_EQ_INT(read_call(sv[1], "TakeControl", "sb"), TD_OK);
  }

  close(realfd);
  td_dbus_disconnect(&conn);
  close(sv[1]);

  if (g_failures != 0) {
    fprintf(stderr, "test-logind-control: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-logind-control: ok\n");
  return 0;
}