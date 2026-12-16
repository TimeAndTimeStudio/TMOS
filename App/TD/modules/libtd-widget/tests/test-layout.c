/* test-layout.c — screen-anchored overlays (phase M4, plan 4.6.2 / 4.6.3).
 *
 * Pure: the Control Center popup anchors top-right under the panel, the OSD
 * bottom-centre, and the power modal is a centred 380px card.  Plus clamping and
 * validation.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_rect r;

  /* Control Center popup: below the panel, margin from the right edge. */
  CHECK_EQ_INT(td_layout_top_right(1920, 32, 8, 360, 400, &r), TD_OK);
  CHECK_EQ_INT(r.x, 1920 - 8 - 360); /* 1552 */
  CHECK_EQ_INT(r.y, 32 + 8);         /* 40 */
  CHECK_EQ_INT(r.w, 360);
  CHECK_EQ_INT(r.h, 400);

  /* A panel that is hidden (height 0) sits at the top. */
  CHECK_EQ_INT(td_layout_top_right(1920, 0, 8, 360, 400, &r), TD_OK);
  CHECK_EQ_INT(r.y, 8);

  /* Too wide: x is clamped to the left edge, never negative. */
  CHECK_EQ_INT(td_layout_top_right(100, 0, 8, 200, 50, &r), TD_OK);
  CHECK_EQ_INT(r.x, 0);
  CHECK_EQ_INT(r.y, 8);

  /* OSD: bottom-centre. */
  CHECK_EQ_INT(td_layout_bottom_center(1920, 1080, 48, 400, 80, &r), TD_OK);
  CHECK_EQ_INT(r.x, (1920 - 400) / 2); /* 760 */
  CHECK_EQ_INT(r.y, 1080 - 48 - 80);   /* 952 */
  CHECK_EQ_INT(r.w, 400);
  CHECK_EQ_INT(r.h, 80);

  /* Clamped when the box would leave the screen. */
  CHECK_EQ_INT(td_layout_bottom_center(100, 100, 48, 200, 80, &r), TD_OK);
  CHECK_EQ_INT(r.x, 0);
  CHECK_EQ_INT(r.y, 0);

  /* Power modal: 380px wide, rows*56 + 24 tall, centred. */
  CHECK_EQ_INT(td_layout_power_modal(1920, 1080, 3, &r), TD_OK);
  CHECK_EQ_INT(r.w, TD_CC_POWER_MODAL_W); /* 380 */
  CHECK_EQ_INT(r.w, 380);
  CHECK_EQ_INT(r.h, 3 * TD_CC_POWER_ROW_H + 2 * TD_CC_POWER_PAD); /* 192 */
  CHECK_EQ_INT(r.x, (1920 - 380) / 2); /* 770 */
  CHECK_EQ_INT(r.y, (1080 - 192) / 2); /* 444 */

  /* Zero rows: just the padding. */
  CHECK_EQ_INT(td_layout_power_modal(1920, 1080, 0, &r), TD_OK);
  CHECK_EQ_INT(r.h, 2 * TD_CC_POWER_PAD); /* 24 */
  CHECK_EQ_INT(r.y, (1080 - 24) / 2);     /* 528 */

  /* Validation. */
  CHECK_EQ_INT(td_layout_top_right(1920, 32, 8, 360, 400, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_top_right(0, 32, 8, 360, 400, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_top_right(1920, -1, 8, 360, 400, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_top_right(1920, 32, -1, 360, 400, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_top_right(1920, 32, 8, 0, 400, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_top_right(1920, 32, 8, 360, 0, &r), TD_ERR_INVALID);

  CHECK_EQ_INT(td_layout_bottom_center(1920, 1080, 48, 400, 80, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_bottom_center(0, 1080, 48, 400, 80, &r),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_bottom_center(1920, 0, 48, 400, 80, &r),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_bottom_center(1920, 1080, -1, 400, 80, &r),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_bottom_center(1920, 1080, 48, 0, 80, &r),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_bottom_center(1920, 1080, 48, 400, 0, &r),
               TD_ERR_INVALID);

  CHECK_EQ_INT(td_layout_power_modal(1920, 1080, 3, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_power_modal(0, 1080, 3, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_power_modal(1920, 0, 3, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_layout_power_modal(1920, 1080, -1, &r), TD_ERR_INVALID);

  if (g_failures != 0) {
    fprintf(stderr, "test-layout: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
