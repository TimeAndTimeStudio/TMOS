/* td-logind.c — org.freedesktop.login1 read-only Manager queries. */
#include "td-logind.h"

#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"
#include "td-msg.h"

static td_logind_can parse_can(const char *s) {
  if (strcmp(s, "yes") == 0) {
    return TD_LOGIND_YES;
  }
  if (strcmp(s, "na") == 0) {
    return TD_LOGIND_NA;
  }
  if (strcmp(s, "challenge") == 0) {
    return TD_LOGIND_CHALLENGE;
  }
  return TD_LOGIND_NO;
}

int td_logind_parse_sessions(const void *body, size_t body_len,
                             td_logind_session *out, size_t cap, size_t *count) {
  if (body == NULL || out == NULL || count == NULL) {
    return TD_ERR_INVALID;
  }
  *count = 0;

  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  size_t data_end = 0;
  int rc = td_dbus_r_array_open(&r, '(', &data_end);
  if (rc != TD_OK) {
    return TD_ERR_IO;
  }

  size_t n = 0;
  while (r.pos < data_end) {
    if (n >= cap) {
      return TD_ERR_IO; /* more sessions than the caller can hold */
    }
    td_logind_session *s = &out[n];
    memset(s, 0, sizeof(*s));

    if (td_dbus_r_struct_begin(&r) != TD_OK ||
        td_dbus_r_string(&r, s->id, sizeof(s->id)) != TD_OK ||
        td_dbus_r_u32(&r, &s->uid) != TD_OK ||
        td_dbus_r_string(&r, s->user, sizeof(s->user)) != TD_OK ||
        td_dbus_r_string(&r, s->seat, sizeof(s->seat)) != TD_OK ||
        td_dbus_r_string(&r, s->path, sizeof(s->path)) != TD_OK) {
      return TD_ERR_IO;
    }
    n++;
  }

  if (r.pos != data_end) {
    return TD_ERR_IO;
  }
  *count = n;
  return TD_OK;
}

int td_logind_capability(td_dbus_conn *conn, const char *member,
                         td_logind_can *out) {
  if (member == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned char reply[512];
  size_t rn = 0;
  int rc = td_dbus_call(conn, TD_LOGIND_SERVICE, TD_LOGIND_PATH,
                        TD_LOGIND_MANAGER, member, NULL, NULL, 0, reply,
                        sizeof(reply), &rn, TD_DBUS_AUTH_TIMEOUT_MS);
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
  char val[32];
  if (td_dbus_r_string(&br, val, sizeof(val)) != TD_OK) {
    return TD_ERR_IO;
  }
  *out = parse_can(val);
  return TD_OK;
}

int td_logind_can_suspend(td_dbus_conn *conn, td_logind_can *out) {
  return td_logind_capability(conn, "CanSuspend", out);
}

int td_logind_can_poweroff(td_dbus_conn *conn, td_logind_can *out) {
  return td_logind_capability(conn, "CanPowerOff", out);
}

int td_logind_list_sessions(td_dbus_conn *conn, td_logind_session *out,
                            size_t cap, size_t *count) {
  unsigned char reply[8192];
  size_t rn = 0;
  int rc = td_dbus_call(conn, TD_LOGIND_SERVICE, TD_LOGIND_PATH,
                        TD_LOGIND_MANAGER, "ListSessions", NULL, NULL, 0, reply,
                        sizeof(reply), &rn, TD_DBUS_AUTH_TIMEOUT_MS);
  if (rc != TD_OK) {
    return rc;
  }
  td_dbus_message m;
  rc = td_dbus_parse_message(reply, rn, &m);
  if (rc != TD_OK) {
    return rc;
  }
  if (m.type != TD_DBUS_METHOD_RETURN) {
    return TD_ERR_IO;
  }
  return td_logind_parse_sessions(reply + m.body_offset, m.body_len, out, cap,
                                  count);
}

/* Parse a reply whose body is a single 'h' (a UINT32 fd index) and hand back
 * the first received fd.  The reply must carry exactly one fd. */
static int reply_take_fd(const void *reply, size_t reply_len, int *fds,
                         size_t nfds, int *out_fd) {
  td_dbus_message m;
  int rc = td_dbus_parse_message(reply, reply_len, &m);
  if (rc != TD_OK) {
    return rc;
  }
  if (m.type != TD_DBUS_METHOD_RETURN) {
    return TD_ERR_IO; /* logind error reply */
  }
  if (m.signature[0] != 'h' && m.signature[0] != 'u') {
    return TD_ERR_IO;
  }
  td_dbus_reader br;
  td_dbus_reader_init(&br, (const unsigned char *)reply + m.body_offset,
                      m.body_len);
  uint32_t idx = 0;
  if (td_dbus_r_u32(&br, &idx) != TD_OK) {
    return TD_ERR_IO;
  }
  if (nfds == 0) {
    return TD_ERR_IO; /* no fd was passed with the reply */
  }
  if ((size_t)idx >= nfds) {
    return TD_ERR_IO;
  }
  /* Move the chosen fd to slot 0 and close any extras. */
  int fd = fds[idx];
  for (size_t i = 0; i < nfds; i++) {
    if (i != (size_t)idx) {
      close(fds[i]);
    }
  }
  *out_fd = fd;
  return TD_OK;
}

int td_logind_take_control(td_dbus_conn *conn, const char *seat, int force,
                           int *out_fd) {
  if (seat == NULL || out_fd == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned char body[128];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, seat) != TD_OK ||
      td_dbus_w_bool(&bw, force != 0) != TD_OK) {
    return TD_ERR_IO;
  }

  unsigned char reply[1024];
  size_t rn = 0;
  int fds[4];
  size_t nfds = 0;
  int rc = td_dbus_call_fds(conn, TD_LOGIND_SERVICE, TD_LOGIND_PATH,
                            TD_LOGIND_MANAGER, "TakeControl", "sb", body,
                            bw.len, reply, sizeof(reply), &rn, fds, 4, &nfds,
                            TD_DBUS_AUTH_TIMEOUT_MS);
  if (rc != TD_OK) {
    return rc;
  }
  return reply_take_fd(reply, rn, fds, nfds, out_fd);
}

int td_logind_inhibit(td_dbus_conn *conn, const char *what, const char *who,
                      const char *why, const char *mode, int *out_fd) {
  if (what == NULL || who == NULL || why == NULL || mode == NULL ||
      out_fd == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned char body[512];
  td_dbus_writer bw;
  td_dbus_writer_init(&bw, body, sizeof(body));
  if (td_dbus_w_string(&bw, what) != TD_OK ||
      td_dbus_w_string(&bw, who) != TD_OK ||
      td_dbus_w_string(&bw, why) != TD_OK ||
      td_dbus_w_string(&bw, mode) != TD_OK) {
    return TD_ERR_IO;
  }

  unsigned char reply[1024];
  size_t rn = 0;
  int fds[4];
  size_t nfds = 0;
  int rc = td_dbus_call_fds(conn, TD_LOGIND_SERVICE, TD_LOGIND_PATH,
                            TD_LOGIND_MANAGER, "Inhibit", "ssss", body, bw.len,
                            reply, sizeof(reply), &rn, fds, 4, &nfds,
                            TD_DBUS_AUTH_TIMEOUT_MS);
  if (rc != TD_OK) {
    return rc;
  }
  return reply_take_fd(reply, rn, fds, nfds, out_fd);
}

int td_logind_subscribe(td_dbus_conn *conn) {
  static const char *const rules[] = {
      "type='signal',interface='org.freedesktop.login1.Manager',"
      "member='PrepareForSleep'",
      "type='signal',interface='org.freedesktop.login1.Session',member='Lock'",
      "type='signal',interface='org.freedesktop.login1.Session',member='Unlock'",
  };
  for (size_t i = 0; i < sizeof(rules) / sizeof(rules[0]); i++) {
    int rc = td_dbus_add_match(conn, rules[i], TD_DBUS_AUTH_TIMEOUT_MS);
    if (rc != TD_OK) {
      return rc;
    }
  }
  return TD_OK;
}

int td_logind_next_signal(td_dbus_conn *conn, td_logind_signal *out,
                          int timeout_ms) {
  if (conn == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  unsigned char buf[4096];
  size_t n = 0;
  td_dbus_message m;
  int rc = td_dbus_next_signal(conn, buf, sizeof(buf), &m, &n, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }
  memset(out, 0, sizeof(*out));
  snprintf(out->member, sizeof(out->member), "%s", m.member);

  if (strcmp(m.interface, "org.freedesktop.login1.Manager") == 0 &&
      strcmp(m.member, "PrepareForSleep") == 0) {
    out->kind = TD_LOGIND_SIG_PREPARE_FOR_SLEEP;
    if (m.signature[0] == 'b') {
      td_dbus_reader r;
      td_dbus_reader_init(&r, buf + m.body_offset, m.body_len);
      int v = 0;
      if (td_dbus_r_bool(&r, &v) == TD_OK) {
        out->boolean = v;
      }
    }
    return TD_OK;
  }
  if (strcmp(m.interface, "org.freedesktop.login1.Session") == 0) {
    if (strcmp(m.member, "Lock") == 0) {
      out->kind = TD_LOGIND_SIG_SESSION_LOCK;
    } else if (strcmp(m.member, "Unlock") == 0) {
      out->kind = TD_LOGIND_SIG_SESSION_UNLOCK;
    }
  }
  return TD_OK; /* unknown signal -> TD_LOGIND_SIG_NONE */
}
