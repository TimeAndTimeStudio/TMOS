/* test-screenshot.c — screenshot UI state (phase M4, plan 4.6.6).
 *
 * Pure: full/region lifecycle, drag normalisation + clamping, empty-selection
 * handling, the default filename (Bangkok time) and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void check_rect(const td_screenshot *s, int32_t x, int32_t y, int32_t w,
                       int32_t h) {
  td_rect r;
  CHECK_EQ_INT(td_screenshot_rect(s, &r), TD_OK);
  CHECK_EQ_INT(r.x, x);
  CHECK_EQ_INT(r.y, y);
  CHECK_EQ_INT(r.w, w);
  CHECK_EQ_INT(r.h, h);
}

int main(void) {
  td_screenshot *s = td_screenshot_create();
  CHECK(s != NULL);
  CHECK_EQ_INT(td_screenshot_active(s), 0);
  CHECK_EQ_INT(td_screenshot_mode(s), TD_SHOT_FULL);

  /* Full-screen capture: the whole screen, drag is ignored. */
  CHECK_EQ_INT(td_screenshot_begin(s, 1920, 1080, TD_SHOT_FULL), TD_OK);
  CHECK_EQ_INT(td_screenshot_active(s), 1);
  CHECK_EQ_INT(td_screenshot_mode(s), TD_SHOT_FULL);
  check_rect(s, 0, 0, 1920, 1080);
  CHECK_EQ_INT(td_screenshot_drag(s, 10, 10, 20, 20), TD_OK);
  check_rect(s, 0, 0, 1920, 1080); /* unchanged */
  CHECK_EQ_INT(td_screenshot_confirm(s), TD_OK);
  CHECK_EQ_INT(td_screenshot_active(s), 0);
  CHECK_EQ_INT(td_screenshot_confirm(s), TD_ERR_INVALID); /* not active */

  /* Region: starts as the whole screen, then follows the drag. */
  CHECK_EQ_INT(td_screenshot_begin(s, 1920, 1080, TD_SHOT_REGION), TD_OK);
  CHECK_EQ_INT(td_screenshot_mode(s), TD_SHOT_REGION);
  check_rect(s, 0, 0, 1920, 1080);
  CHECK_EQ_INT(td_screenshot_drag(s, 100, 50, 400, 300), TD_OK);
  check_rect(s, 100, 50, 300, 250);

  /* Reversed drag is normalised the same way. */
  CHECK_EQ_INT(td_screenshot_drag(s, 400, 300, 100, 50), TD_OK);
  check_rect(s, 100, 50, 300, 250);

  /* Out-of-bounds drag is clamped to the screen. */
  CHECK_EQ_INT(td_screenshot_drag(s, -50, -50, 3000, 2000), TD_OK);
  check_rect(s, 0, 0, 1920, 1080);

  /* Zero-area selection: confirm fails and stays active so it can be fixed. */
  CHECK_EQ_INT(td_screenshot_drag(s, 100, 100, 100, 200), TD_OK);
  check_rect(s, 100, 100, 0, 100);
  CHECK_EQ_INT(td_screenshot_confirm(s), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_active(s), 1);
  CHECK_EQ_INT(td_screenshot_drag(s, 100, 100, 260, 200), TD_OK);
  CHECK_EQ_INT(td_screenshot_confirm(s), TD_OK);
  CHECK_EQ_INT(td_screenshot_active(s), 0);

  /* Drag while inactive is a harmless no-op. */
  CHECK_EQ_INT(td_screenshot_drag(s, 0, 0, 5, 5), TD_OK);

  /* Cancel ends it. */
  CHECK_EQ_INT(td_screenshot_begin(s, 800, 600, TD_SHOT_REGION), TD_OK);
  CHECK_EQ_INT(td_screenshot_cancel(s), TD_OK);
  CHECK_EQ_INT(td_screenshot_active(s), 0);

  /* Validation. */
  CHECK_EQ_INT(td_screenshot_begin(NULL, 800, 600, TD_SHOT_REGION),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_begin(s, 0, 600, TD_SHOT_FULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_begin(s, 800, -1, TD_SHOT_FULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_begin(s, 800, 600, (td_shot_mode)7),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_drag(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_rect(s, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_rect(NULL, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_confirm(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_cancel(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_active(NULL), 0);
  CHECK_EQ_INT(td_screenshot_mode(NULL), TD_SHOT_FULL);
  td_screenshot_destroy(NULL); /* NULL-safe */

  /* Default filename: 2026-12-11 00:00 UTC is 07:00:00 in Bangkok. */
  char name[80];
  int n = td_screenshot_default_name(1796947200ull, name, sizeof(name));
  CHECK_EQ_INT(n, (int)strlen("Screenshot from 2026-12-11 07-00-00.png"));
  CHECK(strcmp(name, "Screenshot from 2026-12-11 07-00-00.png") == 0);

  /* 1h34m12s later -> 08:34:12. */
  uint64_t t = 1796947200ull + 3600u + 34u * 60u + 12u;
  n = td_screenshot_default_name(t, name, sizeof(name));
  CHECK(strcmp(name, "Screenshot from 2026-12-11 08-34-12.png") == 0);

  /* Too-small buffer / bad args. */
  char tiny[8];
  CHECK_EQ_INT(td_screenshot_default_name(1796947200ull, tiny, sizeof(tiny)),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_default_name(0, NULL, 8), TD_ERR_INVALID);
  CHECK_EQ_INT(td_screenshot_default_name(0, name, 0), TD_ERR_INVALID);

  td_screenshot_destroy(s);
  if (g_failures != 0) {
    fprintf(stderr, "test-screenshot: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
