/* td-seat.c — pure session/seat state machine (logind policy, transport later). */
#include "td-seat.h"

#include <string.h>

#include "td-core.h"
#include "td-error.h"

void td_seat_init(td_seat *seat, uint32_t session_id, const char *seat_name) {
  if (seat == NULL) {
    return;
  }
  memset(seat, 0, sizeof(*seat));
  seat->state = TD_SEAT_RELEASED;
  seat->session_id = session_id;
  seat->control_fd = -1;
  td_strlcpy(seat->seat, seat_name ? seat_name : "seat0", sizeof(seat->seat));
}

int td_seat_acquire(td_seat *seat) {
  if (seat == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->state == TD_SEAT_ACTIVE) {
    return TD_ERR_BUSY; /* already held */
  }
  /* RELEASED or PAUSED -> ACTIVE (a paused session re-acquires on activation) */
  seat->state = TD_SEAT_ACTIVE;
  seat->acquires++;
  return TD_OK;
}

int td_seat_release(td_seat *seat) {
  if (seat == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->state == TD_SEAT_RELEASED) {
    return TD_ERR_NOTFOUND; /* nothing held */
  }
  seat->state = TD_SEAT_RELEASED;
  seat->releases++;
  return TD_OK;
}

int td_seat_pause(td_seat *seat) {
  if (seat == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->state != TD_SEAT_ACTIVE) {
    return TD_ERR_NOTFOUND; /* only an active session can be paused */
  }
  seat->state = TD_SEAT_PAUSED;
  seat->pauses++;
  return TD_OK;
}

int td_seat_resume(td_seat *seat) {
  if (seat == NULL) {
    return TD_ERR_INVALID;
  }
  if (seat->state != TD_SEAT_PAUSED) {
    return TD_ERR_NOTFOUND; /* only a paused session can be resumed */
  }
  seat->state = TD_SEAT_ACTIVE;
  seat->resumes++;
  return TD_OK;
}

const char *td_seat_state_name(td_seat_state state) {
  switch (state) {
    case TD_SEAT_RELEASED:
      return "released";
    case TD_SEAT_ACTIVE:
      return "active";
    case TD_SEAT_PAUSED:
      return "paused";
    default:
      return "unknown";
  }
}
