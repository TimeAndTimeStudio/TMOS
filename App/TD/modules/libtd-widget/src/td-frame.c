/* td-frame.c — libtd-widget frame scheduling / vsync pacing (phase M3).
 *
 * A frame clock decides *when* the compositor should draw.  It is a pure model
 * over an injected monotonic time base (the caller passes in `now`), so it is
 * deterministic and unit-testable without a real display or vblank:
 *
 *   - `td_frame_clock_should_draw()` is 0 until the next deadline, 1 once the
 *     deadline has passed *and* something is damaged, and (with no damage)
 *     counts the idle frames it skipped and advances the deadline past now so a
 *     caller never busy-waits on a static screen.
 *   - `td_frame_clock_present()` records a frame and schedules the next deadline
 *     one interval later.  A long stall does not trigger a catch-up burst: the
 *     deadline is re-based from `now`, not from the missed deadline.
 *
 * The interval is a refresh period in nanoseconds (e.g. 16666666 for 60 Hz).
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

struct td_frame_clock {
  uint64_t interval_ns;
  int started;
  uint64_t deadline_ns;
  uint64_t presented;
  uint64_t skipped;
};

uint64_t td_frame_clock_interval_from_hz(uint32_t hz) {
  if (hz == 0) {
    return 0;
  }
  return 1000000000ull / hz;
}

td_frame_clock *td_frame_clock_create(uint64_t interval_ns) {
  if (interval_ns == 0) {
    return NULL;
  }
  td_frame_clock *fc = calloc(1, sizeof(*fc));
  if (fc == NULL) {
    return NULL;
  }
  fc->interval_ns = interval_ns;
  return fc;
}

void td_frame_clock_destroy(td_frame_clock *fc) { free(fc); }

int td_frame_clock_set_interval(td_frame_clock *fc, uint64_t interval_ns) {
  if (fc == NULL || interval_ns == 0) {
    return TD_ERR_INVALID;
  }
  fc->interval_ns = interval_ns;
  return TD_OK;
}

uint64_t td_frame_clock_interval(const td_frame_clock *fc) {
  return fc != NULL ? fc->interval_ns : 0;
}

int td_frame_clock_start(td_frame_clock *fc, uint64_t now_ns) {
  if (fc == NULL) {
    return TD_ERR_INVALID;
  }
  fc->started = 1;
  fc->deadline_ns = now_ns + fc->interval_ns;
  fc->presented = 0;
  fc->skipped = 0;
  return TD_OK;
}

uint64_t td_frame_clock_deadline(const td_frame_clock *fc) {
  return fc != NULL && fc->started ? fc->deadline_ns : 0;
}

int td_frame_clock_should_draw(td_frame_clock *fc, uint64_t now_ns,
                               int has_damage) {
  if (fc == NULL || !fc->started) {
    return TD_ERR_INVALID;
  }
  if (now_ns < fc->deadline_ns) {
    return 0; /* too early */
  }
  if (has_damage) {
    return 1; /* due; the caller draws then calls present() */
  }
  /* Nothing to draw: skip the idle deadlines that have already passed and move
   * the next deadline past `now` (no catch-up burst). */
  uint64_t behind = now_ns - fc->deadline_ns;
  uint64_t count = behind / fc->interval_ns + 1;
  fc->skipped += count;
  fc->deadline_ns += count * fc->interval_ns;
  return 0;
}

int td_frame_clock_present(td_frame_clock *fc, uint64_t now_ns) {
  if (fc == NULL || !fc->started) {
    return TD_ERR_INVALID;
  }
  fc->presented++;
  fc->deadline_ns = now_ns + fc->interval_ns;
  return TD_OK;
}

uint64_t td_frame_clock_presented(const td_frame_clock *fc) {
  return fc != NULL ? fc->presented : 0;
}

uint64_t td_frame_clock_skipped(const td_frame_clock *fc) {
  return fc != NULL ? fc->skipped : 0;
}
