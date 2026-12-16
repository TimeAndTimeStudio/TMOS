/* test-frame.c — libtd-widget frame scheduling / vsync pacing (phase M3).
 *
 * Drives the frame clock from an injected time base: a frame is only due once
 * the deadline passes and something is damaged; idle frames are skipped (no
 * busy-wait) and a late present re-bases the deadline (no catch-up burst).
 * Pure software, no display.
 */
#include "test.h"
#include "td-error.h"
#include "td-scanout.h"
#include "td-widget.h"

int main(void) {
  const uint64_t I = 16666666; /* 60 Hz in ns */

  /* Refresh helper. */
  CHECK_EQ_INT(td_frame_clock_interval_from_hz(60), 16666666);
  CHECK_EQ_INT(td_frame_clock_interval_from_hz(0), 0);
  CHECK(td_frame_clock_create(0) == NULL);

  td_frame_clock *fc = td_frame_clock_create(I);
  CHECK(fc != NULL);
  CHECK_EQ_INT(td_frame_clock_interval(fc), I);

  /* Start: first deadline is now + interval. */
  CHECK_EQ_INT(td_frame_clock_start(fc, 1000), TD_OK);
  uint64_t d = td_frame_clock_deadline(fc);
  CHECK_EQ_INT(d, 1000 + I);
  CHECK_EQ_INT(td_frame_clock_presented(fc), 0);
  CHECK_EQ_INT(td_frame_clock_skipped(fc), 0);

  /* Too early -> 0 even with damage. */
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, 999, 1), 0);
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, d - 1, 1), 0);
  /* Deadline reached + damage -> 1 (a peek; does not advance). */
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, d, 1), 1);
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, d, 1), 1);
  CHECK_EQ_INT(td_frame_clock_presented(fc), 0);

  /* Present reschedules one interval out. */
  CHECK_EQ_INT(td_frame_clock_present(fc, d), TD_OK);
  CHECK_EQ_INT(td_frame_clock_presented(fc), 1);
  CHECK_EQ_INT(td_frame_clock_deadline(fc), d + I);
  CHECK_EQ_INT(td_frame_clock_skipped(fc), 0);

  /* No damage at the deadline: skip it and move the deadline past now. */
  d = td_frame_clock_deadline(fc);
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, d, 0), 0);
  CHECK_EQ_INT(td_frame_clock_skipped(fc), 1);
  CHECK_EQ_INT(td_frame_clock_deadline(fc), d + I);

  /* Long idle: several deadlines skipped at once, still no busy-wait. */
  uint64_t far = d + 3 * I; /* behind = far - (d+I) = 2I -> 3 skipped */
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, far, 0), 0);
  CHECK_EQ_INT(td_frame_clock_skipped(fc), 1 + 3);
  CHECK(td_frame_clock_deadline(fc) > far);

  /* Damage after the idle gap draws again at the new deadline. */
  uint64_t nd = td_frame_clock_deadline(fc);
  CHECK_EQ_INT(td_frame_clock_should_draw(fc, nd, 1), 1);
  CHECK_EQ_INT(td_frame_clock_present(fc, nd), TD_OK);
  CHECK_EQ_INT(td_frame_clock_presented(fc), 2);

  /* A late present re-bases from now (no catch-up burst). */
  uint64_t late = td_frame_clock_deadline(fc) + 10 * I;
  CHECK_EQ_INT(td_frame_clock_present(fc, late), TD_OK);
  CHECK_EQ_INT(td_frame_clock_deadline(fc), late + I);

  /* Interval is mutable. */
  CHECK_EQ_INT(td_frame_clock_set_interval(fc, 2 * I), TD_OK);
  CHECK_EQ_INT(td_frame_clock_interval(fc), 2 * I);

  /* Validation. */
  CHECK_EQ_INT(td_frame_clock_set_interval(fc, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_set_interval(NULL, 100), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_should_draw(NULL, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_present(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_start(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_interval(NULL), 0);
  CHECK_EQ_INT(td_frame_clock_deadline(NULL), 0);
  CHECK_EQ_INT(td_frame_clock_presented(NULL), 0);
  CHECK_EQ_INT(td_frame_clock_skipped(NULL), 0);
  td_frame_clock_destroy(NULL); /* NULL-safe */

  /* Before start(), a clock is inert. */
  td_frame_clock *fc2 = td_frame_clock_create(I);
  CHECK(fc2 != NULL);
  CHECK_EQ_INT(td_frame_clock_should_draw(fc2, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_present(fc2, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_frame_clock_deadline(fc2), 0);
  /* Start resets counters and deadline. */
  CHECK_EQ_INT(td_frame_clock_start(fc2, 5000), TD_OK);
  CHECK_EQ_INT(td_frame_clock_deadline(fc2), 5000 + I);

  /* Real scanout clock: the 75 Hz KMS refresh and drm vblank timestamps drive
   * the same scheduling rules (used by td-compositor --serve --scanout). */
  const uint64_t HZ75 = td_scanout_refresh_ns(75);
  CHECK_EQ_INT(HZ75, 13333333);
  td_frame_clock *fc3 = td_frame_clock_create(HZ75);
  const uint64_t v0 = 1000000000ull; /* first kernel vblank timestamp */
  CHECK_EQ_INT(td_frame_clock_start(fc3, v0), TD_OK);
  /* The next vblank arrives; damage makes the frame due. */
  CHECK_EQ_INT(td_frame_clock_should_draw(fc3, v0 + HZ75, 1), 1);
  /* Present at that vblank timestamp: next deadline is one refresh later. */
  CHECK_EQ_INT(td_frame_clock_present(fc3, v0 + HZ75), TD_OK);
  CHECK_EQ_INT(td_frame_clock_deadline(fc3), v0 + 2 * HZ75);
  /* A later vblank with no damage is skipped, not drawn. */
  CHECK_EQ_INT(td_frame_clock_should_draw(fc3, v0 + 2 * HZ75, 0), 0);
  CHECK_EQ_INT(td_frame_clock_skipped(fc3), 1);
  CHECK_EQ_INT(td_frame_clock_presented(fc3), 1);
  td_frame_clock_destroy(fc3);

  td_frame_clock_destroy(fc);
  td_frame_clock_destroy(fc2);

  if (g_failures != 0) {
    fprintf(stderr, "test-frame: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-frame: ok\n");
  return 0;
}
