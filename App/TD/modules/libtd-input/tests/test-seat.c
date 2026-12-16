/* test-seat.c — pure seat/session state machine transitions. */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-seat.h"

int main(void) {
  td_seat seat;
  td_seat_init(&seat, 7, "seat0");
  CHECK_EQ_INT(seat.state, TD_SEAT_RELEASED);
  CHECK_EQ_INT(seat.session_id, 7);
  CHECK(strcmp(seat.seat, "seat0") == 0);
  CHECK_EQ_INT(seat.acquires, 0);

  /* init with no seat name defaults to seat0 */
  {
    td_seat d;
    td_seat_init(&d, 1, NULL);
    CHECK(strcmp(d.seat, "seat0") == 0);
  }

  /* acquire from released -> active */
  CHECK_EQ_INT(td_seat_acquire(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);
  CHECK_EQ_INT(seat.acquires, 1);

  /* acquiring an already-active seat is busy */
  CHECK_EQ_INT(td_seat_acquire(&seat), TD_ERR_BUSY);
  CHECK_EQ_INT(seat.acquires, 1);

  /* active -> paused -> active */
  CHECK_EQ_INT(td_seat_pause(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_PAUSED);
  CHECK_EQ_INT(seat.pauses, 1);
  /* pausing a paused seat fails */
  CHECK_EQ_INT(td_seat_pause(&seat), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_seat_resume(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);
  CHECK_EQ_INT(seat.resumes, 1);
  /* resuming an active seat fails */
  CHECK_EQ_INT(td_seat_resume(&seat), TD_ERR_NOTFOUND);

  /* active -> released */
  CHECK_EQ_INT(td_seat_release(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_RELEASED);
  CHECK_EQ_INT(seat.releases, 1);
  /* releasing a released seat fails */
  CHECK_EQ_INT(td_seat_release(&seat), TD_ERR_NOTFOUND);

  /* paused -> release is allowed (logout without resume) */
  CHECK_EQ_INT(td_seat_acquire(&seat), 0);
  CHECK_EQ_INT(td_seat_pause(&seat), 0);
  CHECK_EQ_INT(td_seat_release(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_RELEASED);

  /* paused -> acquire returns to active */
  CHECK_EQ_INT(td_seat_acquire(&seat), 0);
  CHECK_EQ_INT(td_seat_pause(&seat), 0);
  CHECK_EQ_INT(td_seat_acquire(&seat), 0);
  CHECK_EQ_INT(seat.state, TD_SEAT_ACTIVE);

  /* NULL guards */
  CHECK_EQ_INT(td_seat_acquire(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_release(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_pause(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_seat_resume(NULL), TD_ERR_INVALID);
  td_seat_init(NULL, 1, "seat0"); /* must not crash */

  /* state names */
  CHECK(strcmp(td_seat_state_name(TD_SEAT_RELEASED), "released") == 0);
  CHECK(strcmp(td_seat_state_name(TD_SEAT_ACTIVE), "active") == 0);
  CHECK(strcmp(td_seat_state_name(TD_SEAT_PAUSED), "paused") == 0);
  CHECK(strcmp(td_seat_state_name((td_seat_state)99), "unknown") == 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-seat: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-seat: ok\n");
  return 0;
}
