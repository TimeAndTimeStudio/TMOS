/* td-seat-logind.c — drive logind Manager calls from the seat state machine. */
#include "td-seat-logind.h"

#include <unistd.h>

#include "td-error.h"
#include "td-logind.h"

int td_seat_logind_acquire(td_seat *seat, td_dbus_conn *conn, int force) {
  if (seat == NULL || conn == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->state == TD_SEAT_ACTIVE) {
    return TD_ERR_BUSY;
  }

  int fd = -1;
  int rc = td_logind_take_control(conn, seat->seat, force, &fd);
  if (rc != TD_OK) {
    return rc;
  }

  /* Replace any stale control fd from a previous acquire. */
  if (seat->control_fd >= 0) {
    close(seat->control_fd);
  }
  seat->control_fd = fd;

  rc = td_seat_acquire(seat);
  if (rc != TD_OK) {
    close(fd);
    seat->control_fd = -1;
  }
  return rc;
}

int td_seat_logind_release(td_seat *seat) {
  if (seat == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->control_fd >= 0) {
    close(seat->control_fd);
    seat->control_fd = -1;
  }
  return td_seat_release(seat);
}

int td_seat_logind_inhibit(td_dbus_conn *conn, const char *what, const char *why,
                           int *out_fd) {
  return td_logind_inhibit(conn, what, "tmos", why, "block", out_fd);
}

/* Apply a pause/resume request, ignoring seats already in that state. */
static void seat_apply(td_seat *seat, int pause) {
  if (pause) {
    if (seat->state == TD_SEAT_ACTIVE) {
      (void)td_seat_pause(seat);
    }
  } else {
    if (seat->state == TD_SEAT_PAUSED) {
      (void)td_seat_resume(seat);
    }
  }
}

int td_seat_logind_pump(td_seat *seat, td_dbus_conn *conn, int timeout_ms,
                        int *handled) {
  if (seat == NULL || conn == NULL || handled == NULL) {
    return TD_ERR_INVALID;
  }
  *handled = 0;

  td_logind_signal sig;
  int rc = td_logind_next_signal(conn, &sig, timeout_ms);
  if (rc != TD_OK) {
    return rc;
  }

  switch (sig.kind) {
    case TD_LOGIND_SIG_PREPARE_FOR_SLEEP:
      seat_apply(seat, sig.boolean != 0);
      *handled = 1;
      break;
    case TD_LOGIND_SIG_SESSION_LOCK:
      seat_apply(seat, 1);
      *handled = 1;
      break;
    case TD_LOGIND_SIG_SESSION_UNLOCK:
      seat_apply(seat, 0);
      *handled = 1;
      break;
    case TD_LOGIND_SIG_NONE:
      break;
  }
  return TD_OK;
}