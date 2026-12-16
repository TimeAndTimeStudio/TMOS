/* td-logind.h — minimal org.freedesktop.login1 client (no libdbus, no libsystemd).
 *
 * Only the read-only Manager queries needed by the seat/session bring-up are
 * implemented: capability probes (CanSuspend/CanPowerOff/...) and
 * ListSessions.  TakeControl/Inhibit and signal subscriptions are a later
 * slice.  All calls go through the synchronous transport in td-transport.h, so
 * a connection must have completed Hello first.
 */
#ifndef TD_LOGIND_H
#define TD_LOGIND_H

#include <stddef.h>
#include <stdint.h>

#include "td-transport.h"
#include "td-msg.h"

#define TD_LOGIND_SERVICE "org.freedesktop.login1"
#define TD_LOGIND_PATH "/org/freedesktop/login1"
#define TD_LOGIND_MANAGER "org.freedesktop.login1.Manager"

/* logind "Can*" answers.  The wire value is a single character. */
typedef enum {
  TD_LOGIND_NO = 0,
  TD_LOGIND_YES = 1,
  TD_LOGIND_NA = 2,     /* "na" — not available */
  TD_LOGIND_CHALLENGE = 3, /* "challenge" — needs polkit authentication */
} td_logind_can;

typedef struct {
  char id[64];
  uint32_t uid;
  char user[64];
  char seat[64];
  char path[TD_DBUS_NAME_MAX]; /* object path of the session */
} td_logind_session;

/* Read one of the Manager capability strings.  `member` is e.g. "CanSuspend".
 * Returns TD_OK and sets *out, or a negative TD error. */
int td_logind_capability(td_dbus_conn *conn, const char *member,
                         td_logind_can *out);

/* Convenience wrappers. */
int td_logind_can_suspend(td_dbus_conn *conn, td_logind_can *out);
int td_logind_can_poweroff(td_dbus_conn *conn, td_logind_can *out);

/* Parse the a(susso) body of a ListSessions reply.  This is pure (no I/O) so it
 * can be fixture-tested directly.
 * Returns TD_OK and sets *count (clamped to cap); TD_ERR_IO if the body is
 * malformed or there are more sessions than `cap`. */
int td_logind_parse_sessions(const void *body, size_t body_len,
                             td_logind_session *out, size_t cap, size_t *count);

/* Call Manager.ListSessions and parse the result. */
int td_logind_list_sessions(td_dbus_conn *conn, td_logind_session *out,
                            size_t cap, size_t *count);

/* TakeControl(seat, force) -> fd.  Acquires DRM-master/session control for
 * `seat`; on success *out_fd holds the file descriptor to keep open until
 * ReleaseControl (or EOF).  Returns TD_OK or a negative TD error. */
int td_logind_take_control(td_dbus_conn *conn, const char *seat, int force,
                           int *out_fd);

/* Inhibit(what, who, why, mode) -> fd.  `what` is e.g. "sleep"/"shutdown",
 * `mode` is "block" or "delay".  On success *out_fd holds the inhibitor fd.
 * Returns TD_OK or a negative TD error. */
int td_logind_inhibit(td_dbus_conn *conn, const char *what, const char *who,
                      const char *why, const char *mode, int *out_fd);

/* Signals we subscribe to and dispatch. */
typedef enum {
  TD_LOGIND_SIG_NONE = 0,
  TD_LOGIND_SIG_PREPARE_FOR_SLEEP, /* Manager.PrepareForSleep(b) */
  TD_LOGIND_SIG_SESSION_LOCK,      /* Session.Lock */
  TD_LOGIND_SIG_SESSION_UNLOCK,    /* Session.Unlock */
} td_logind_signal_kind;

typedef struct {
  td_logind_signal_kind kind;
  int boolean; /* PrepareForSleep argument: 1 = about to sleep */
  char member[TD_DBUS_NAME_MAX];
} td_logind_signal;

/* AddMatch for PrepareForSleep and Session.Lock/Unlock.  The connection must
 * already have completed Hello.  Returns TD_OK or a negative TD error. */
int td_logind_subscribe(td_dbus_conn *conn);

/* Wait for one logind signal and classify it.  Unknown signals yield
 * TD_LOGIND_SIG_NONE (still TD_OK). */
int td_logind_next_signal(td_dbus_conn *conn, td_logind_signal *out,
                          int timeout_ms);

#endif /* TD_LOGIND_H */
