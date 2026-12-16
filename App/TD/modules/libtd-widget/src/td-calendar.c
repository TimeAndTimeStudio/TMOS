/* td-calendar.c — top-bar month calendar (phase M4, plan 4.6.2).
 *
 * A pure month grid for the shell's calendar popover: the day-of-month for each
 * cell of a 6x7 grid, with blanks for leading/trailing padding.  Dates are
 * computed with Hinnant's civil-day algorithm; Bangkok's month comes from the
 * clock model.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

static const int k_days[12] = {31, 28, 31, 30, 31, 30,
                               31, 31, 30, 31, 30, 31};

static int is_leap(int y) {
  return (y % 4 == 0 && y % 100 != 0) || y % 400 == 0;
}

/* Days since 1970-01-01 for a civil date (Howard Hinnant). */
static int64_t days_from_civil(int y, int m, int d) {
  y -= (m <= 2) ? 1 : 0;
  int64_t era = (y >= 0 ? y : y - 399) / 400;
  int64_t yoe = y - era * 400;                                  /* [0,399] */
  int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1; /* [0,365] */
  int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;          /* [0,146096] */
  return era * 146097 + doe - 719468;
}

struct td_calendar {
  int year;
  int month; /* 1..12 */
};

td_calendar *td_calendar_create(void) {
  td_calendar *c = calloc(1, sizeof(*c));
  if (c == NULL) {
    return NULL;
  }
  c->year = 1970;
  c->month = 1;
  return c;
}

void td_calendar_destroy(td_calendar *c) { free(c); }

int td_calendar_set_month(td_calendar *c, int year, int month) {
  if (c == NULL || month < 1 || month > 12 || year < 1) {
    return TD_ERR_INVALID;
  }
  c->year = year;
  c->month = month;
  return TD_OK;
}

int td_calendar_set_from_unix(td_calendar *c, uint64_t unix_sec) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  int y = 0;
  int mo = 0;
  int d = 0;
  int wd = 0;
  if (td_clock_date_bangkok(unix_sec, &y, &mo, &d, &wd) != TD_OK) {
    return TD_ERR_INVALID;
  }
  c->year = y;
  c->month = mo;
  return TD_OK;
}

int td_calendar_year(const td_calendar *c) { return c != NULL ? c->year : 0; }
int td_calendar_month(const td_calendar *c) { return c != NULL ? c->month : 0; }

int td_calendar_next_month(td_calendar *c) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  if (++c->month > 12) {
    c->month = 1;
    c->year++;
  }
  return TD_OK;
}

int td_calendar_prev_month(td_calendar *c) {
  if (c == NULL) {
    return TD_ERR_INVALID;
  }
  if (--c->month < 1) {
    c->month = 12;
    c->year--;
  }
  return TD_OK;
}

int td_calendar_days_in_month(int year, int month) {
  if (month < 1 || month > 12) {
    return -1;
  }
  if (month == 2 && is_leap(year)) {
    return 29;
  }
  return k_days[month - 1];
}

int td_calendar_first_weekday(int year, int month) {
  if (month < 1 || month > 12 || year < 1) {
    return -1;
  }
  int64_t wd = (days_from_civil(year, month, 1) + 4) % 7; /* 1970-01-01 = Thu */
  if (wd < 0) {
    wd += 7;
  }
  return (int)wd;
}

int td_calendar_rows(const td_calendar *c) {
  if (c == NULL) {
    return 0;
  }
  int first = td_calendar_first_weekday(c->year, c->month);
  int days = td_calendar_days_in_month(c->year, c->month);
  return (first + days + 6) / 7;
}

int td_calendar_cell(const td_calendar *c, int row, int col) {
  if (c == NULL || row < 0 || row > 5 || col < 0 || col > 6) {
    return 0;
  }
  int first = td_calendar_first_weekday(c->year, c->month);
  int days = td_calendar_days_in_month(c->year, c->month);
  int day = row * 7 + col - first + 1;
  if (day < 1 || day > days) {
    return 0;
  }
  return day;
}
