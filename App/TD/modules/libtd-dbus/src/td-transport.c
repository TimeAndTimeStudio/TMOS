/* td-transport.c — D-Bus Unix-socket connect + EXTERNAL auth + framing. */
#include "td-transport.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/uio.h>
#include <sys/un.h>
#include <unistd.h>

#include "td-error.h"
#include "td-msg.h"

/* --- address parsing ------------------------------------------------------ */

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

/* Decode percent-escapes (%XX) from [in, in+len) into out (NUL-terminated). */
static int unescape(const char *in, size_t len, char *out, size_t cap) {
  size_t o = 0;
  for (size_t i = 0; i < len; i++) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= len) {
        return TD_ERR_INVALID;
      }
      int hi = hex_nibble(in[i + 1]);
      int lo = hex_nibble(in[i + 2]);
      if (hi < 0 || lo < 0) {
        return TD_ERR_INVALID;
      }
      c = (char)((hi << 4) | lo);
      i += 2;
    }
    if (o + 1 >= cap) {
      return TD_ERR_IO;
    }
    out[o++] = c;
  }
  out[o] = '\0';
  return TD_OK;
}

/* Find key=value inside [seg, end), where the value runs to ',' or end. */
static int extract_value(const char *seg, const char *end, const char *key,
                         int *found, char *out, size_t cap) {
  size_t klen = strlen(key);
  for (const char *q = seg; (size_t)(end - q) >= klen; q++) {
    if (strncmp(q, key, klen) != 0) {
      continue;
    }
    const char *v = q + klen;
    const char *ve = v;
    while (ve < end && *ve != ',') {
      ve++;
    }
    *found = 1;
    return unescape(v, (size_t)(ve - v), out, cap);
  }
  return TD_ERR_NOTFOUND;
}

int td_dbus_parse_address(const char *address, int *abstract_socket, char *out,
                          size_t cap) {
  if (address == NULL || abstract_socket == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  out[0] = '\0';
  *abstract_socket = 0;
  if (strncmp(address, "unix:", 5) != 0) {
    return TD_ERR_NOTFOUND;
  }
  const char *p = address + 5;
  const char *end = strchr(p, ';');
  if (end == NULL) {
    end = p + strlen(p);
  }

  int found = 0;
  if (extract_value(p, end, "path=", &found, out, cap) == TD_OK && found) {
    *abstract_socket = 0;
    return TD_OK;
  }
  found = 0;
  if (extract_value(p, end, "abstract=", &found, out, cap) == TD_OK &&
      found) {
    *abstract_socket = 1;
    return TD_OK;
  }
  return TD_ERR_NOTFOUND;
}

/* --- connection ----------------------------------------------------------- */

static void copy_bounded(char *dst, size_t cap, const char *src) {
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1u;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static void set_nonblocking(int fd) {
  int fl = fcntl(fd, F_GETFL, 0);
  if (fl >= 0) {
    (void)fcntl(fd, F_SETFL, fl | O_NONBLOCK);
  }
}

void td_dbus_conn_init(td_dbus_conn *conn, int fd) {
  if (conn == NULL) {
    return;
  }
  memset(conn, 0, sizeof(*conn));
  conn->fd = fd;
  conn->next_serial = 1;
  conn->guid[0] = '\0';
  conn->address[0] = '\0';
  if (fd >= 0) {
    set_nonblocking(fd);
  }
}

int td_dbus_connect(const char *address, td_dbus_conn *conn) {
  if (address == NULL || conn == NULL) {
    return TD_ERR_INVALID;
  }
  memset(conn, 0, sizeof(*conn));
  conn->fd = -1;

  int abstract_socket = 0;
  char name[TD_DBUS_ADDR_MAX];
  int rc = td_dbus_parse_address(address, &abstract_socket, name, sizeof(name));
  if (rc != TD_OK) {
    return rc;
  }

  int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
  if (fd < 0) {
    return TD_ERR_IO;
  }

  struct sockaddr_un sa;
  memset(&sa, 0, sizeof(sa));
  sa.sun_family = AF_UNIX;
  size_t n = strlen(name);
  socklen_t slen;
  if (abstract_socket) {
    if (n + 1 > sizeof(sa.sun_path)) {
      close(fd);
      return TD_ERR_INVALID;
    }
    sa.sun_path[0] = '\0'; /* abstract namespace */
    memcpy(sa.sun_path + 1, name, n);
    slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + 1 + n);
  } else {
    if (n + 1 > sizeof(sa.sun_path)) {
      close(fd);
      return TD_ERR_INVALID;
    }
    memcpy(sa.sun_path, name, n + 1);
    slen = (socklen_t)(offsetof(struct sockaddr_un, sun_path) + n + 1);
  }

  if (connect(fd, (struct sockaddr *)&sa, slen) != 0) {
    close(fd);
    return TD_ERR_IO;
  }

  td_dbus_conn_init(conn, fd);
  copy_bounded(conn->address, sizeof(conn->address), address);
  rc = td_dbus_authenticate(conn);
  if (rc != TD_OK) {
    td_dbus_disconnect(conn);
  }
  return rc;
}

void td_dbus_disconnect(td_dbus_conn *conn) {
  if (conn == NULL) {
    return;
  }
  if (conn->fd >= 0) {
    close(conn->fd);
  }
  conn->fd = -1;
  conn->authenticated = 0;
}

uint32_t td_dbus_next_serial(td_dbus_conn *conn) {
  if (conn == NULL) {
    return 1;
  }
  uint32_t s = conn->next_serial;
  if (s == 0) {
    s = 1;
  }
  conn->next_serial = s + 1;
  if (conn->next_serial == 0) {
    conn->next_serial = 1;
  }
  return s;
}

/* --- byte-stream I/O ------------------------------------------------------ */

static int write_all(td_dbus_conn *conn, const void *buf, size_t len,
                     int timeout_ms) {
  const unsigned char *p = (const unsigned char *)buf;
  size_t off = 0;
  while (off < len) {
    ssize_t w = send(conn->fd, p + off, len - off, MSG_NOSIGNAL);
    if (w > 0) {
      off += (size_t)w;
      continue;
    }
    if (w < 0 && errno == EINTR) {
      continue;
    }
    if (w < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) {
      struct pollfd pfd;
      pfd.fd = conn->fd;
      pfd.events = POLLOUT;
      pfd.revents = 0;
      int pr = poll(&pfd, 1, timeout_ms < 0 ? -1 : timeout_ms);
      if (pr <= 0) {
        return TD_ERR_IO;
      }
      continue;
    }
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int read_exact(td_dbus_conn *conn, void *buf, size_t len,
                      int timeout_ms) {
  unsigned char *p = (unsigned char *)buf;
  size_t off = 0;
  while (off < len) {
    ssize_t r = read(conn->fd, p + off, len - off);
    if (r > 0) {
      off += (size_t)r;
      continue;
    }
    if (r == 0) {
      return TD_ERR_IO; /* peer closed */
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      struct pollfd pfd;
      pfd.fd = conn->fd;
      pfd.events = POLLIN;
      pfd.revents = 0;
      int pr = poll(&pfd, 1, timeout_ms < 0 ? -1 : timeout_ms);
      if (pr <= 0) {
        return TD_ERR_IO;
      }
      continue;
    }
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* Read `len` bytes, collecting any SCM_RIGHTS fds into fds[0..max_fds).  Any
 * fds beyond max_fds (or all of them when out_nfds is NULL) are closed. */
static int read_exact_fds(td_dbus_conn *conn, void *buf, size_t len, int *fds,
                          size_t max_fds, size_t *out_nfds, int timeout_ms) {
  unsigned char *p = (unsigned char *)buf;
  size_t off = 0;
  while (off < len) {
    struct iovec iov;
    iov.iov_base = p + off;
    iov.iov_len = len - off;
    union {
      struct cmsghdr align;
      unsigned char bytes[CMSG_SPACE(sizeof(int) * 16)];
    } cbuf;
    struct msghdr msg;
    memset(&msg, 0, sizeof(msg));
    msg.msg_iov = &iov;
    msg.msg_iovlen = 1;
    msg.msg_control = cbuf.bytes;
    msg.msg_controllen = sizeof(cbuf.bytes);
    ssize_t r = recvmsg(conn->fd, &msg, MSG_CMSG_CLOEXEC);
    if (r > 0) {
      for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c != NULL;
           c = CMSG_NXTHDR(&msg, c)) {
        if (c->cmsg_level == SOL_SOCKET && c->cmsg_type == SCM_RIGHTS) {
          size_t n = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
          const int *got = (const int *)CMSG_DATA(c);
          for (size_t i = 0; i < n; i++) {
            if (out_nfds != NULL && *out_nfds < max_fds) {
              fds[(*out_nfds)++] = got[i];
            } else {
              close(got[i]);
            }
          }
        }
      }
      off += (size_t)r;
      continue;
    }
    if (r == 0) {
      return TD_ERR_IO; /* peer closed */
    }
    if (errno == EINTR) {
      continue;
    }
    if (errno == EAGAIN || errno == EWOULDBLOCK) {
      struct pollfd pfd;
      pfd.fd = conn->fd;
      pfd.events = POLLIN;
      pfd.revents = 0;
      int pr = poll(&pfd, 1, timeout_ms < 0 ? -1 : timeout_ms);
      if (pr <= 0) {
        return TD_ERR_IO;
      }
      continue;
    }
    return TD_ERR_IO;
  }
  return TD_OK;
}
static int read_line(td_dbus_conn *conn, char *out, size_t cap,
                     int timeout_ms) {
  size_t o = 0;
  int last = -1;
  for (;;) {
    unsigned char c = 0;
    int rc = read_exact(conn, &c, 1, timeout_ms);
    if (rc != TD_OK) {
      return rc;
    }
    if (last == '\r' && c == '\n') {
      if (o > 0) {
        o--; /* drop the CR */
      }
      out[o] = '\0';
      return TD_OK;
    }
    if (o + 1 >= cap) {
      return TD_ERR_IO;
    }
    out[o++] = (char)c;
    last = c;
  }
}

/* --- authentication ------------------------------------------------------- */

static int auth_handshake(td_dbus_conn *conn, int timeout_ms) {
  if (conn == NULL || conn->fd < 0) {
    return TD_ERR_INVALID;
  }

  /* 1. The client must send a single NUL byte immediately after connecting. */
  unsigned char nul = 0;
  int rc = write_all(conn, &nul, 1, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }

  /* 2. AUTH EXTERNAL <hex of the decimal uid>. */
  char uid[32];
  snprintf(uid, sizeof(uid), "%lu", (unsigned long)getuid());
  char hex[2 * sizeof(uid) + 1];
  size_t h = 0;
  for (const char *p = uid; *p != '\0'; p++) {
    int n = snprintf(hex + h, sizeof(hex) - h, "%02x", (unsigned char)*p);
    if (n < 0) {
      return TD_ERR_IO;
    }
    h += (size_t)n;
  }
  char cmd[128];
  int cn = snprintf(cmd, sizeof(cmd), "AUTH EXTERNAL %s\r\n", hex);
  if (cn < 0 || (size_t)cn >= sizeof(cmd)) {
    return TD_ERR_IO;
  }
  rc = write_all(conn, cmd, (size_t)cn, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }

  /* 3. Expect OK <guid>. */
  char resp[TD_DBUS_GUID_MAX + 16];
  rc = read_line(conn, resp, sizeof(resp), timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }
  if (strncmp(resp, "OK", 2) != 0) {
    return TD_ERR_IO; /* REJECTED / ERROR / unexpected */
  }
  const char *guid = resp + 2;
  while (*guid == ' ') {
    guid++;
  }
  copy_bounded(conn->guid, sizeof(conn->guid), guid);

  /* 4. BEGIN switches the stream to the binary message protocol (no reply). */
  rc = write_all(conn, "BEGIN\r\n", 7, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }
  conn->authenticated = 1;
  return TD_OK;
}

int td_dbus_authenticate(td_dbus_conn *conn) {
  return auth_handshake(conn, TD_DBUS_AUTH_TIMEOUT_MS);
}

/* --- message framing ------------------------------------------------------ */

int td_dbus_send(td_dbus_conn *conn, const void *buf, size_t len) {
  if (conn == NULL || conn->fd < 0 || (buf == NULL && len != 0)) {
    return TD_ERR_INVALID;
  }
  return write_all(conn, buf, len, TD_DBUS_AUTH_TIMEOUT_MS);
}

static uint32_t rd32(const unsigned char *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) |
         ((uint32_t)p[3] << 24);
}

int td_dbus_recv_fds(td_dbus_conn *conn, void *buf, size_t cap, size_t *out_len,
                     int *fds, size_t max_fds, size_t *out_nfds,
                     int timeout_ms) {
  if (conn == NULL || conn->fd < 0 || buf == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  if (cap < 16) {
    return TD_ERR_INVALID;
  }
  if (out_nfds != NULL) {
    *out_nfds = 0;
  }
  unsigned char *p = (unsigned char *)buf;

  /* Fixed header: endianness, type, flags, version, body_len, serial,
   * fields_len.  SCM_RIGHTS fds arrive with the first bytes of the message. */
  int rc = read_exact_fds(conn, p, 16, fds, max_fds, out_nfds, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }
  if (p[0] != 'l') {
    return TD_ERR_NOTFOUND; /* only little-endian framing supported */
  }
  uint32_t body_len = rd32(p + 4);
  uint32_t fields_len = rd32(p + 12);
  size_t body_off = 16u + (((size_t)fields_len + 7u) & ~(size_t)7u);
  size_t total = body_off + body_len;
  if (total > 128u * 1024u * 1024u) {
    return TD_ERR_IO; /* beyond the D-Bus maximum */
  }
  if (total > cap) {
    return TD_ERR_INVALID;
  }
  if (total > 16 &&
      read_exact_fds(conn, p + 16, total - 16, fds, max_fds, out_nfds,
                     timeout_ms) != TD_OK) {
    return TD_ERR_IO;
  }
  *out_len = total;
  return TD_OK;
}

int td_dbus_recv(td_dbus_conn *conn, void *buf, size_t cap, size_t *out_len,
                 int timeout_ms) {
  return td_dbus_recv_fds(conn, buf, cap, out_len, NULL, 0, NULL, timeout_ms);
}

/* --- default addresses ---------------------------------------------------- */

const char *td_dbus_default_system_address(void) {
  const char *env = getenv("DBUS_SYSTEM_BUS_ADDRESS");
  if (env != NULL && env[0] != '\0') {
    return env;
  }
  return "unix:path=/run/dbus/system_bus_socket";
}

const char *td_dbus_default_session_address(void) {
  const char *env = getenv("DBUS_SESSION_BUS_ADDRESS");
  if (env != NULL && env[0] != '\0') {
    return env;
  }
  return "unix:path=/run/user/1000/bus";
}

/* --- synchronous calls ---------------------------------------------------- */

int td_dbus_hello(td_dbus_conn *conn, char *out, size_t cap) {
  if (conn == NULL || conn->fd < 0 || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  unsigned char call[256];
  size_t cn = 0;
  uint32_t serial = td_dbus_next_serial(conn);
  int rc = td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, serial,
                                 "/org/freedesktop/DBus", "org.freedesktop.DBus",
                                 "Hello", "org.freedesktop.DBus", NULL, NULL, 0,
                                 call, sizeof(call), &cn);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_send(conn, call, cn);
  if (rc != TD_OK) {
    return rc;
  }

  unsigned char reply[1024];
  size_t rn = 0;
  rc = td_dbus_recv(conn, reply, sizeof(reply), &rn, TD_DBUS_AUTH_TIMEOUT_MS);
  if (rc != TD_OK) {
    return rc;
  }
  td_dbus_message m;
  rc = td_dbus_parse_message(reply, rn, &m);
  if (rc != TD_OK) {
    return rc;
  }
  if (m.type != TD_DBUS_METHOD_RETURN || m.signature[0] != 's') {
    return TD_ERR_IO;
  }
  td_dbus_reader br;
  td_dbus_reader_init(&br, reply + m.body_offset, m.body_len);
  return td_dbus_r_string(&br, out, cap);
}

int td_dbus_call(td_dbus_conn *conn, const char *destination, const char *path,
                 const char *interface, const char *member,
                 const char *signature, const void *body, size_t body_len,
                 void *reply_buf, size_t reply_cap, size_t *reply_len,
                 int timeout_ms) {
  return td_dbus_call_fds(conn, destination, path, interface, member,
                          signature, body, body_len, reply_buf, reply_cap,
                          reply_len, NULL, 0, NULL, timeout_ms);
}

int td_dbus_call_fds(td_dbus_conn *conn, const char *destination,
                     const char *path, const char *interface,
                     const char *member, const char *signature,
                     const void *body, size_t body_len, void *reply_buf,
                     size_t reply_cap, size_t *reply_len, int *fds,
                     size_t max_fds, size_t *out_nfds, int timeout_ms) {
  if (conn == NULL || conn->fd < 0 || path == NULL || interface == NULL ||
      member == NULL || reply_buf == NULL || reply_len == NULL) {
    return TD_ERR_INVALID;
  }
  if (out_nfds != NULL) {
    *out_nfds = 0;
  }
  unsigned char call[512];
  size_t cn = 0;
  uint32_t serial = td_dbus_next_serial(conn);
  int rc = td_dbus_build_message(TD_DBUS_METHOD_CALL, 0, serial, path,
                                 interface, member, destination, signature, body,
                                 body_len, call, sizeof(call), &cn);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_dbus_send(conn, call, cn);
  if (rc != TD_OK) {
    return rc;
  }

  for (;;) {
    size_t rn = 0;
    size_t nfds = 0;
    rc = td_dbus_recv_fds(conn, reply_buf, reply_cap, &rn, fds, max_fds,
                          out_nfds != NULL ? &nfds : NULL, timeout_ms);
    if (rc != TD_OK) {
      return rc;
    }
    td_dbus_message m;
    rc = td_dbus_parse_message(reply_buf, rn, &m);
    if (rc != TD_OK) {
      return rc;
    }
    int match = !(m.type == TD_DBUS_METHOD_CALL || m.type == TD_DBUS_SIGNAL) &&
                m.has_reply_serial && m.reply_serial == serial;
    if (!match) {
      /* Discard fds from messages we are not returning to the caller. */
      for (size_t i = 0; i < nfds; i++) {
        close(fds[i]);
      }
      if (out_nfds != NULL) {
        *out_nfds = 0;
      }
      continue;
    }
    *reply_len = rn;
    if (out_nfds != NULL) {
      *out_nfds = nfds;
    }
    return TD_OK;
  }
}

int td_dbus_add_match(td_dbus_conn *conn, const char *rule, int timeout_ms) {
  if (rule == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned char body[512];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, rule) != TD_OK) {
    return TD_ERR_IO;
  }
  unsigned char reply[256];
  size_t rn = 0;
  int rc = td_dbus_call(conn, "org.freedesktop.DBus", "/org/freedesktop/DBus",
                        "org.freedesktop.DBus", "AddMatch", "s", body, bw.len,
                        reply, sizeof(reply), &rn, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }
  td_dbus_message m;
  rc = td_dbus_parse_message(reply, rn, &m);
  if (rc != TD_OK) {
    return rc;
  }
  return m.type == TD_DBUS_METHOD_RETURN ? TD_OK : TD_ERR_IO;
}

int td_dbus_next_signal(td_dbus_conn *conn, void *buf, size_t cap,
                        td_dbus_message *out, size_t *out_len, int timeout_ms) {
  if (conn == NULL || buf == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  for (;;) {
    size_t n = 0;
    int rc = td_dbus_recv(conn, buf, cap, &n, timeout_ms);
    if (rc != TD_OK) {
      return rc;
    }
    td_dbus_message m;
    rc = td_dbus_parse_message(buf, n, &m);
    if (rc != TD_OK) {
      return rc;
    }
    if (m.type != TD_DBUS_SIGNAL) {
      continue; /* not a signal; keep waiting */
    }
    *out = m;
    *out_len = n;
    return TD_OK;
  }
}