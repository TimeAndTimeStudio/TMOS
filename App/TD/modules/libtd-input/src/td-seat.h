/* td-seat.h — session/seat state machine (backend for logind later).
 *
 * Pure state transitions for an input/DRM seat: acquire on login, pause when the
 * session is deactivated, resume on activation, release at logout.  The D-Bus
 * logind transport is wired in when libtd-dbus lands; this keeps the policy
 * testable now.
 */
#ifndef TD_SEAT_H
#define TD_SEAT_H

#include <stdint.h>

typedef enum {
  TD_SEAT_RELEASED = 0,
  TD_SEAT_ACTIVE = 1,
  TD_SEAT_PAUSED = 2,
} td_seat_state;

typedef struct {
  td_seat_state state;
  uint32_t session_id;
  char seat[32];
  int control_fd; /* logind TakeControl fd, or -1 */
  uint64_t acquires;
  uint64_t releases;
  uint64_t pauses;
  uint64_t resumes;
} td_seat;

void td_seat_init(td_seat *seat, uint32_t session_id, const char *seat_name);

/* RELEASED|PAUSED -> ACTIVE */
int td_seat_acquire(td_seat *seat);
/* ACTIVE|PAUSED -> RELEASED */
int td_seat_release(td_seat *seat);
/* ACTIVE -> PAUSED */
int td_seat_pause(td_seat *seat);
/* PAUSED -> ACTIVE */
int td_seat_resume(td_seat *seat);

const char *td_seat_state_name(td_seat_state state);

#endif /* TD_SEAT_H */