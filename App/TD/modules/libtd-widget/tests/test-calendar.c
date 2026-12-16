/* test-calendar.c — top-bar month calendar (phase M4, plan 4.6.2).
 *
 * Pure: days-in-month/leap years, first-weekday, the 6x7 day grid (padding
 * blanks), month navigation with wraps, set-from-unix (Bangkok), and validation.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_calendar *c = td_calendar_create();
  CHECK(c != NULL);
  CHECK_EQ_INT(td_calendar_year(c), 1970);
  CHECK_EQ_INT(td_calendar_month(c), 1);

  /* Days in month + leap years. */
  CHECK_EQ_INT(td_calendar_days_in_month(2024, 2), 29); /* div by 4 */
  CHECK_EQ_INT(td_calendar_days_in_month(2023, 2), 28);
  CHECK_EQ_INT(td_calendar_days_in_month(2000, 2), 29); /* div by 400 */
  CHECK_EQ_INT(td_calendar_days_in_month(1900, 2), 28); /* div by 100 */
  CHECK_EQ_INT(td_calendar_days_in_month(2026, 1), 31);
  CHECK_EQ_INT(td_calendar_days_in_month(2026, 4), 30);
  CHECK_EQ_INT(td_calendar_days_in_month(2026, 12), 31);
  CHECK_EQ_INT(td_calendar_days_in_month(2026, 0), -1);
  CHECK_EQ_INT(td_calendar_days_in_month(2026, 13), -1);

  /* First weekday (0=Sun..6=Sat). */
  CHECK_EQ_INT(td_calendar_first_weekday(1970, 1), 4); /* Thu */
  CHECK_EQ_INT(td_calendar_first_weekday(2024, 1), 1); /* Mon */
  CHECK_EQ_INT(td_calendar_first_weekday(2026, 1), 4); /* Thu */
  CHECK_EQ_INT(td_calendar_first_weekday(2022, 1), 6); /* Sat */
  CHECK_EQ_INT(td_calendar_first_weekday(2026, 0), -1);

  /* January 2026: starts Thu, 31 days -> 5 rows; day 1 sits in row 0, col 4. */
  CHECK_EQ_INT(td_calendar_set_month(c, 2026, 1), TD_OK);
  CHECK_EQ_INT(td_calendar_year(c), 2026);
  CHECK_EQ_INT(td_calendar_month(c), 1);
  CHECK_EQ_INT(td_calendar_rows(c), 5);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 4), 1);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 0), 0); /* padding before day 1 */
  CHECK_EQ_INT(td_calendar_cell(c, 0, 3), 0);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 5), 2);
  CHECK_EQ_INT(td_calendar_cell(c, 4, 0), 25);
  CHECK_EQ_INT(td_calendar_cell(c, 4, 6), 31); /* last day: row4 col6 */

  /* January 2022: starts Sat, 31 days -> 6 rows; day 1 sits in row 0, col 6. */
  CHECK_EQ_INT(td_calendar_set_month(c, 2022, 1), TD_OK);
  CHECK_EQ_INT(td_calendar_rows(c), 6);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 6), 1);
  CHECK_EQ_INT(td_calendar_cell(c, 1, 0), 2);
  CHECK_EQ_INT(td_calendar_cell(c, 5, 0), 30); /* day 30: row5 col0 */
  CHECK_EQ_INT(td_calendar_cell(c, 5, 1), 31);
  CHECK_EQ_INT(td_calendar_cell(c, 5, 2), 0);

  /* February 2024 (leap): starts Thu, 29 days -> day 29 in row 4. */
  CHECK_EQ_INT(td_calendar_set_month(c, 2024, 2), TD_OK);
  CHECK_EQ_INT(td_calendar_rows(c), 5);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 4), 1);
  CHECK_EQ_INT(td_calendar_cell(c, 4, 4), 29);

  /* Month navigation + December/January wrap. */
  CHECK_EQ_INT(td_calendar_set_month(c, 2026, 12), TD_OK);
  CHECK_EQ_INT(td_calendar_next_month(c), TD_OK);
  CHECK_EQ_INT(td_calendar_year(c), 2027);
  CHECK_EQ_INT(td_calendar_month(c), 1);
  CHECK_EQ_INT(td_calendar_prev_month(c), TD_OK);
  CHECK_EQ_INT(td_calendar_year(c), 2026);
  CHECK_EQ_INT(td_calendar_month(c), 12);
  CHECK_EQ_INT(td_calendar_prev_month(c), TD_OK);
  CHECK_EQ_INT(td_calendar_year(c), 2026);
  CHECK_EQ_INT(td_calendar_month(c), 11);

  /* Set from Unix: 1796947200 = 2026-12-11 00:00 UTC = 07:00 Bangkok. */
  CHECK_EQ_INT(td_calendar_set_from_unix(c, 1796947200ull), TD_OK);
  CHECK_EQ_INT(td_calendar_year(c), 2026);
  CHECK_EQ_INT(td_calendar_month(c), 12);

  /* Validation. */
  CHECK_EQ_INT(td_calendar_set_month(NULL, 2026, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_set_month(c, 2026, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_set_month(c, 2026, 13), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_set_month(c, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_set_from_unix(NULL, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_next_month(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_prev_month(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_calendar_year(NULL), 0);
  CHECK_EQ_INT(td_calendar_month(NULL), 0);
  CHECK_EQ_INT(td_calendar_rows(NULL), 0);
  CHECK_EQ_INT(td_calendar_cell(NULL, 0, 0), 0);
  CHECK_EQ_INT(td_calendar_cell(c, -1, 0), 0);
  CHECK_EQ_INT(td_calendar_cell(c, 6, 0), 0);
  CHECK_EQ_INT(td_calendar_cell(c, 0, 7), 0);
  td_calendar_destroy(NULL); /* NULL-safe */

  td_calendar_destroy(c);
  if (g_failures != 0) {
    fprintf(stderr, "test-calendar: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
