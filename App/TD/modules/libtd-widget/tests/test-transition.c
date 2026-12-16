/* test-transition.c — libtd-widget workspace-switch transitions (phase M3).
 *
 * Pure animation clock driven from an injected time base: progress 0..1000 over
 * a fixed duration, plus the pure slide-offset and cross-fade helpers.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  const uint64_t D = 200 * 1000 * 1000ull; /* 200 ms */

  td_transition *t = td_transition_create();
  CHECK(t != NULL);

  /* Idle by default. */
  CHECK_EQ_INT(td_transition_kind_of(t), TD_TRANSITION_NONE);
  CHECK_EQ_INT(td_transition_active(t), 0);
  uint32_t p = 55;
  CHECK_EQ_INT(td_transition_progress(t, 1000, &p), 0);
  CHECK_EQ_INT(p, 0);

  /* Start a slide. */
  CHECK_EQ_INT(td_transition_start(t, TD_TRANSITION_SLIDE_LEFT, 1000, D), TD_OK);
  CHECK_EQ_INT(td_transition_kind_of(t), TD_TRANSITION_SLIDE_LEFT);
  CHECK_EQ_INT(td_transition_active(t), 1);

  /* Progress: 0 at start, ~half at half, caps at 1000 and self-clears. */
  CHECK_EQ_INT(td_transition_progress(t, 0, &p), 1);
  CHECK_EQ_INT(p, 0); /* before start clamps to 0 */
  CHECK_EQ_INT(td_transition_progress(t, 1000, &p), 1);
  CHECK_EQ_INT(p, 0);
  CHECK_EQ_INT(td_transition_progress(t, 1000 + D / 2, &p), 1);
  CHECK_EQ_INT(p, 500);
  CHECK_EQ_INT(td_transition_progress(t, 1000 + D - 1, &p), 1);
  CHECK_EQ_INT(p, 999);
  /* At the end it reports 1000 once and finishes. */
  CHECK_EQ_INT(td_transition_progress(t, 1000 + D, &p), 0);
  CHECK_EQ_INT(p, 1000);
  CHECK_EQ_INT(td_transition_active(t), 0);
  CHECK_EQ_INT(td_transition_kind_of(t), TD_TRANSITION_NONE);
  CHECK_EQ_INT(td_transition_progress(t, 1000 + D + 1, &p), 0);
  CHECK_EQ_INT(p, 0); /* idle again */

  /* Stop mid-flight. */
  CHECK_EQ_INT(td_transition_start(t, TD_TRANSITION_FADE, 0, D), TD_OK);
  CHECK_EQ_INT(td_transition_active(t), 1);
  CHECK_EQ_INT(td_transition_stop(t), TD_OK);
  CHECK_EQ_INT(td_transition_active(t), 0);
  CHECK_EQ_INT(td_transition_kind_of(t), TD_TRANSITION_NONE);

  /* Zero duration = instant: stays idle. */
  CHECK_EQ_INT(td_transition_start(t, TD_TRANSITION_FADE, 0, 0), TD_OK);
  CHECK_EQ_INT(td_transition_active(t), 0);

  /* Pure slide offsets (width 1000 for easy math). */
  int32_t ox = 0, ix = 0;
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_LEFT, 0, 1000, &ox, &ix);
  CHECK_EQ_INT(ix, 1000); /* fully off to the right */
  CHECK_EQ_INT(ox, 0);
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_LEFT, 250, 1000, &ox, &ix);
  CHECK_EQ_INT(ix, 750);
  CHECK_EQ_INT(ox, -250);
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_LEFT, 1000, 1000, &ox, &ix);
  CHECK_EQ_INT(ix, 0);
  CHECK_EQ_INT(ox, -1000);
  /* Rightward is mirrored. */
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_RIGHT, 250, 1000, &ox, &ix);
  CHECK_EQ_INT(ix, -750);
  CHECK_EQ_INT(ox, 250);
  /* FADE/NONE produce no slide. */
  td_transition_slide_offsets(TD_TRANSITION_FADE, 250, 1000, &ox, &ix);
  CHECK_EQ_INT(ix, 0);
  CHECK_EQ_INT(ox, 0);
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_LEFT, 2000, 100, &ox, &ix);
  CHECK_EQ_INT(ix, 0); /* permille clamps */
  CHECK_EQ_INT(ox, -100);
  /* NULL out-pointers are allowed. */
  td_transition_slide_offsets(TD_TRANSITION_SLIDE_LEFT, 500, 100, NULL, &ix);
  CHECK_EQ_INT(ix, 50);

  /* Pure fade alphas. */
  uint8_t oa = 0, ia = 0;
  td_transition_fade_alphas(0, &oa, &ia);
  CHECK_EQ_INT(oa, 255);
  CHECK_EQ_INT(ia, 0);
  td_transition_fade_alphas(1000, &oa, &ia);
  CHECK_EQ_INT(oa, 0);
  CHECK_EQ_INT(ia, 255);
  td_transition_fade_alphas(500, &oa, &ia);
  CHECK_EQ_INT(oa, 127); /* 500*255/1000 */
  CHECK_EQ_INT(ia, 127);
  td_transition_fade_alphas(4000, &oa, &ia); /* clamps */
  CHECK_EQ_INT(ia, 255);

  /* Validation. */
  CHECK_EQ_INT(td_transition_start(NULL, TD_TRANSITION_FADE, 0, D),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_start(t, TD_TRANSITION_NONE, 0, D),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_start(t, (td_transition_kind)99, 0, D),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_stop(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_progress(NULL, 0, &p), TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_progress(t, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_transition_kind_of(NULL), TD_TRANSITION_NONE);
  CHECK_EQ_INT(td_transition_active(NULL), 0);
  td_transition_destroy(NULL); /* NULL-safe */

  td_transition_destroy(t);

  if (g_failures != 0) {
    fprintf(stderr, "test-transition: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-transition: ok\n");
  return 0;
}
