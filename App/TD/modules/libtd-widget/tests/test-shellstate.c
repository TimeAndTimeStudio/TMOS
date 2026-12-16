/* test-shellstate.c — shell chrome state + top-bar clock (phase M4, 4.6.2).
 *
 * Pure: Overview/top-bar visibility, blur radius, hidden thumbnails, the
 * 12-hour Asia/Bangkok clock (format, conversion, civil date), and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void test_shellstate(void) {
  td_shellstate *s = td_shellstate_create();
  CHECK(s != NULL);

  /* Default: Overview closed, top bar hidden, no blur, thumbnails hidden. */
  CHECK_EQ_INT(td_shellstate_overview_open(s), 0);
  CHECK_EQ_INT(td_shellstate_topbar_visible(s), 0);
  CHECK_EQ_INT(td_shellstate_blur_radius(s), 0);
  CHECK_EQ_INT(td_shellstate_thumbnails_visible(s), 0);

  /* Super toggles Overview; the top bar follows and blur turns on (60). */
  CHECK_EQ_INT(td_shellstate_toggle_overview(s), TD_OK);
  CHECK_EQ_INT(td_shellstate_overview_open(s), 1);
  CHECK_EQ_INT(td_shellstate_topbar_visible(s), 1);
  CHECK_EQ_INT(td_shellstate_blur_radius(s), 60);
  CHECK_EQ_INT(td_shellstate_thumbnails_visible(s), 0); /* still hidden */
  CHECK_EQ_INT(td_shellstate_toggle_overview(s), TD_OK);
  CHECK_EQ_INT(td_shellstate_overview_open(s), 0);
  CHECK_EQ_INT(td_shellstate_topbar_visible(s), 0);
  CHECK_EQ_INT(td_shellstate_blur_radius(s), 0);

  /* set_overview normalises and is idempotent. */
  CHECK_EQ_INT(td_shellstate_set_overview(s, 7), TD_OK);
  CHECK_EQ_INT(td_shellstate_overview_open(s), 1);
  CHECK_EQ_INT(td_shellstate_topbar_visible(s), 1);
  CHECK_EQ_INT(td_shellstate_set_overview(s, 0), TD_OK);
  CHECK_EQ_INT(td_shellstate_overview_open(s), 0);

  /* Validation. */
  CHECK_EQ_INT(td_shellstate_toggle_overview(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shellstate_set_overview(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_shellstate_overview_open(NULL), 0);
  CHECK_EQ_INT(td_shellstate_topbar_visible(NULL), 0);
  CHECK_EQ_INT(td_shellstate_blur_radius(NULL), 0);
  CHECK_EQ_INT(td_shellstate_thumbnails_visible(NULL), 0);
  td_shellstate_destroy(NULL); /* NULL-safe */

  td_shellstate_destroy(s);
}

static void check_hm(int h24, int m, const char *want) {
  char buf[32];
  int n = td_clock_hm12(h24, m, buf, sizeof(buf));
  CHECK_EQ_INT(n, (int)strlen(want));
  CHECK(strcmp(buf, want) == 0);
}

static void test_clock_format(void) {
  check_hm(0, 0, "12:00 AM");  /* midnight */
  check_hm(0, 5, "12:05 AM");
  check_hm(9, 30, "9:30 AM");
  check_hm(11, 59, "11:59 AM");
  check_hm(12, 0, "12:00 PM"); /* noon */
  check_hm(13, 5, "1:05 PM");
  check_hm(15, 7, "3:07 PM");
  check_hm(23, 59, "11:59 PM");

  /* Invalid time / args. */
  char buf[32];
  CHECK_EQ_INT(td_clock_hm12(-1, 0, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_hm12(24, 0, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_hm12(0, 60, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_hm12(0, -1, buf, sizeof(buf)), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_hm12(0, 0, NULL, sizeof(buf)), TD_ERR_INVALID);

  /* Too-small buffer: "1:05 PM" is 7 chars, needs 8 bytes incl. NUL. */
  char small[7];
  CHECK_EQ_INT(td_clock_hm12(13, 5, small, sizeof(small)), TD_ERR_INVALID);
  char exact[8];
  CHECK_EQ_INT(td_clock_hm12(13, 5, exact, sizeof(exact)), 7);
  CHECK(strcmp(exact, "1:05 PM") == 0);
}

static void test_clock_bangkok(void) {
  int h = 0;
  int m = 0;

  /* Unix epoch (00:00 UTC) is 07:00 in Bangkok. */
  CHECK_EQ_INT(td_clock_bangkok_hm(0, &h, &m), TD_OK);
  CHECK_EQ_INT(h, 7);
  CHECK_EQ_INT(m, 0);

  /* 17:00 UTC = 00:00 next day in Bangkok. */
  CHECK_EQ_INT(td_clock_bangkok_hm(17u * 3600u, &h, &m), TD_OK);
  CHECK_EQ_INT(h, 0);
  CHECK_EQ_INT(m, 0);

  /* 2026-12-11 00:00 UTC -> 07:00 Bangkok; formatted 12h. */
  uint64_t noon_utc = (uint64_t)20798 * 86400u; /* 2026-12-11 00:00 UTC */
  char buf[32];
  int n = td_clock_format_bangkok(noon_utc, buf, sizeof(buf));
  CHECK_EQ_INT(n, (int)strlen("7:00 AM"));
  CHECK(strcmp(buf, "7:00 AM") == 0);

  /* Validation. */
  CHECK_EQ_INT(td_clock_bangkok_hm(0, NULL, &m), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_bangkok_hm(0, &h, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_format_bangkok(0, NULL, 8), TD_ERR_INVALID);
}

static void test_clock_date(void) {
  int y = 0;
  int mo = 0;
  int d = 0;
  int wd = -1;

  /* Epoch: 1970-01-01, a Thursday (0=Sunday). */
  CHECK_EQ_INT(td_clock_date_bangkok(0, &y, &mo, &d, &wd), TD_OK);
  CHECK_EQ_INT(y, 1970);
  CHECK_EQ_INT(mo, 1);
  CHECK_EQ_INT(d, 1);
  CHECK_EQ_INT(wd, 4);

  /* 2026-12-11 00:00 UTC -> still 2026-12-11 in Bangkok, a Friday. */
  uint64_t t = (uint64_t)20798 * 86400u;
  CHECK_EQ_INT(td_clock_date_bangkok(t, &y, &mo, &d, &wd), TD_OK);
  CHECK_EQ_INT(y, 2026);
  CHECK_EQ_INT(mo, 12);
  CHECK_EQ_INT(d, 11);
  CHECK_EQ_INT(wd, 5);

  /* 2026-12-31 17:00 UTC -> 2027-01-01 in Bangkok, a Friday (year rollover). */
  uint64_t t2 = (uint64_t)20818 * 86400u + 17u * 3600u;
  CHECK_EQ_INT(td_clock_date_bangkok(t2, &y, &mo, &d, &wd), TD_OK);
  CHECK_EQ_INT(y, 2027);
  CHECK_EQ_INT(mo, 1);
  CHECK_EQ_INT(d, 1);
  CHECK_EQ_INT(wd, 5);

  /* Leap day: 2024-02-29 (day 19782), a Thursday. */
  uint64_t t3 = (uint64_t)19782 * 86400u;
  CHECK_EQ_INT(td_clock_date_bangkok(t3, &y, &mo, &d, &wd), TD_OK);
  CHECK_EQ_INT(y, 2024);
  CHECK_EQ_INT(mo, 2);
  CHECK_EQ_INT(d, 29);
  CHECK_EQ_INT(wd, 4);

  /* Validation. */
  CHECK_EQ_INT(td_clock_date_bangkok(0, NULL, &mo, &d, &wd), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_date_bangkok(0, &y, NULL, &d, &wd), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_date_bangkok(0, &y, &mo, NULL, &wd), TD_ERR_INVALID);
  CHECK_EQ_INT(td_clock_date_bangkok(0, &y, &mo, &d, NULL), TD_ERR_INVALID);

  /* Month names. */
  CHECK(strcmp(td_clock_month_name(1), "January") == 0);
  CHECK(strcmp(td_clock_month_name(12), "December") == 0);
  CHECK(td_clock_month_name(0) == NULL);
  CHECK(td_clock_month_name(13) == NULL);
}

int main(void) {
  test_shellstate();
  test_clock_format();
  test_clock_bangkok();
  test_clock_date();
  if (g_failures != 0) {
    fprintf(stderr, "test-shellstate: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
