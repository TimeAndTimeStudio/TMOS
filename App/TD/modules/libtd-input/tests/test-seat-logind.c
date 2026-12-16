/* test-seat-logind.c — the seat state machine driven by logind over a mock bus.
 *
 * Verifies that td_seat_logind_acquire sends TakeControl and folds the returned
 * (SCM_RIGHTS) fd into seat->control_fd, that acquire-on-active is BUSY without
 * a call, and that td_seat_logind_release closes the fd and releases the seat.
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
#include "td-seat-logind.h"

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

static size_t build_fd_reply(unsigned char *buf, size_t cap,
                             uint32_t reply_serial) {
  unsigned char body[8];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  (void)td_dbus_w_u32(&bw, 0u);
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

static int read_call_member(int fd, char *out, size_t cap) {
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
  snprintf(out, cap, "%s", m.member);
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

  td_seat seat;
  td_seat_init(&seat, 7, "seat0");
  CHECK_EQ_INT(seat.control_fd, -1);

  /* --- acquire: TakeControl(serial 1), fd stored in the seat --- */
  {
    unsigned char reply[512];
    size_t rl = build_fd_reply(reply, sizeof(reply), 1);
    CHECK_EQ_INT(send_with_fd(sv[1], reply, rl, realfd), 0);

    CHECK_EQ_INT(td_seat_logind_acquire(&seat, &conn, 1), TD_OK);
    CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);
    CHECK_EQ_INT(seat.acquires, 1);
    CHECK(seat.control_fd >= 0);
    struct stat st;
    CHECK_EQ_INT(fstat(seat.control_fd, &st), 0);
    CHECK_EQ_INT(st.st_ino, want.st_ino);
    CHECK_EQ_INT(st.st_dev, want.st_dev);

    char member[64];
    CHECK_EQ_INT(read_call_member(sv[1], member, sizeof(member)), TD_OK);
    CHECK(strcmp(member, "TakeControl") == 0);
  }

  /* --- acquiring again while ACTIVE is BUSY and sends no call --- */
  CHECK_EQ_INT(td_seat_logind_acquire(&seat, &conn, 1), TD_ERR_BUSY);
  CHECK_EQ_INT(seat.acquires, 1);

  /* --- release: closes the fd and marks the seat RELEASED --- */
  CHECK_EQ_INT(td_seat_logind_release(&seat), TD_OK);
  CHECK_EQ_INT(seat.state, TD_SEAT_RELEASED);
  CHECK_EQ_INT(seat.control_fd, -1);
  CHECK_EQ_INT(seat.releases, 1);
  /* The stored fd is really closed now. */
  CHECK_EQ_INT(fcntl(seat.control_fd, F_GETFD), -1);

  /* --- Inhibit through the seat glue (serial 2) --- */
  {
    unsigned char reply[512];
    size_t rl = build_fd_reply(reply, sizeof(reply), 2);
    CHECK_EQ_INT(send_with_fd(sv[1], reply, rl, realfd), 0);

    int fd = -1;
    CHECK_EQ_INT(td_seat_logind_inhibit(&conn, "sleep", "unit-test", &fd), TD_OK);
    CHECK(fd >= 0);
    close(fd);

    char member[64];
    CHECK_EQ_INT(read_call_member(sv[1], member, sizeof(member)), TD_OK);
    CHECK(strcmp(member, "Inhibit") == 0);
  }

  /* --- NULL guards --- */
  CHECK_EQ_INT(td_seat_logind_acquire(NULL, &conn, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_logind_acquire(&seat, NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_logind_release(NULL), TD_ERR_INVALID);

  close(realfd);
  td_dbus_disconnect(&conn);
  close(sv[1]);

  if (g_failures != 0) {
    fprintf(stderr, "test-seat-logind: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-seat-logind: ok\n");
  return 0;
}