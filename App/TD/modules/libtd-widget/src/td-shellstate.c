/* td-shellstate.c — shell chrome state + top-bar clock (phase M4, plan 4.6.2).
 *
 * Two small pure models the shell draws from:
 *   - the Overview / top-bar state: the top bar is hidden normally and shown
 *     only while Overview is open, with no Activities button;
 *   - the 12-hour Asia/Bangkok clock (top bar), computed without locale or
 *     strftime so it is deterministic and testable with no display.
 */
#include "td-widget.h"

#include <stdio.h>
#include <stdlib.h>

#include "td-error.h"

#define OVERVIEW_BLUR_RADIUS 60   /* plan 4.6.2 */
#define BANGKOK_UTC_OFFSET 25200  /* +7h, no DST */

struct td_shellstate {
  int overview_open;
};

td_shellstate *td_shellstate_create(void) {
  return calloc(1, sizeof(td_shellstate)); /* overview closed */
}

void td_shellstate_destroy(td_shellstate *s) { free(s); }

int td_shellstate_toggle_overview(td_shellstate *s) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  s->overview_open = !s->overview_open;
  return TD_OK;
}

int td_shellstate_set_overview(td_shellstate *s, int open) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  s->overview_open = open != 0;
  return TD_OK;
}

int td_shellstate_overview_open(const td_shellstate *s) {
  return s != NULL && s->overview_open;
}

int td_shellstate_topbar_visible(const td_shellstate *s) {
  return s != NULL && s->overview_open;
}

int td_shellstate_blur_radius(const td_shellstate *s) {
  return (s != NULL && s->overview_open) ? OVERVIEW_BLUR_RADIUS : 0;
}

int td_shellstate_thumbnails_visible(const td_shellstate *s) {
  (void)s;
  return 0; /* spec hides Overview workspace thumbnails */
}

/* ------------------------------------------------------------------- clock */

static int clock_is_valid_hm(int hour24, int minute) {
  return hour24 >= 0 && hour24 <= 23 && minute >= 0 && minute <= 59;
}

int td_clock_hm12(int hour24, int minute, char *buf, size_t n) {
  if (buf == NULL || !clock_is_valid_hm(hour24, minute)) {
    return TD_ERR_INVALID;
  }
  int h12 = hour24 % 12;
  if (h12 == 0) {
    h12 = 12;
  }
  const char *suffix = hour24 < 12 ? "AM" : "PM";
  char tmp[16];
  int want = snprintf(tmp, sizeof(tmp), "%d:%02d %s", h12, minute, suffix);
  if (want < 0) {
    return TD_ERR_INVALID;
  }
  if ((size_t)want + 1 > n) {
    return TD_ERR_INVALID; /* buffer too small (writes nothing usable) */
  }
  for (int i = 0; i < want; i++) {
    buf[i] = tmp[i];
  }
  buf[want] = '\0';
  return want;
}

int td_clock_bangkok_hm(uint64_t unix_sec, int *hour24, int *minute) {
  if (hour24 == NULL || minute == NULL) {
    return TD_ERR_INVALID;
  }
  uint64_t local = unix_sec + BANGKOK_UTC_OFFSET;
  uint64_t sec_in_day = local % 86400u;
  *hour24 = (int)(sec_in_day / 3600u);
  *minute = (int)((sec_in_day % 3600u) / 60u);
  return TD_OK;
}

int td_clock_format_bangkok(uint64_t unix_sec, char *buf, size_t n) {
  int h = 0;
  int m = 0;
  if (td_clock_bangkok_hm(unix_sec, &h, &m) != TD_OK) {
    return TD_ERR_INVALID;
  }
  return td_clock_hm12(h, m, buf, n);
}

/* Days since 1970-01-01 -> civil date (Howard Hinnant's algorithm). */
static void civil_from_days(int64_t z, int *year, int *month, int *day) {
  z += 719468;
  int64_t era = (z >= 0 ? z : z - 146096) / 146097;
  int64_t doe = z - era * 146097;                                  /* [0,146096] */
  int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365; /* [0,399] */
  int64_t y = yoe + era * 400;
  int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);           /* [0,365] */
  int64_t mp = (5 * doy + 2) / 153;                                /* [0,11] */
  int64_t d = doy - (153 * mp + 2) / 5 + 1;                        /* [1,31] */
  int64_t m = mp + (mp < 10 ? 3 : -9);                             /* [1,12] */
  *year = (int)(y + (m <= 2));
  *month = (int)m;
  *day = (int)d;
}

int td_clock_date_bangkok(uint64_t unix_sec, int *year, int *month, int *day,
                          int *weekday) {
  if (year == NULL || month == NULL || day == NULL || weekday == NULL) {
    return TD_ERR_INVALID;
  }
  int64_t local = (int64_t)unix_sec + BANGKOK_UTC_OFFSET;
  int64_t days = local / 86400;
  civil_from_days(days, year, month, day);
  /* 1970-01-01 was a Thursday (4 with 0=Sunday). */
  int64_t wd = (days + 4) % 7;
  if (wd < 0) {
    wd += 7;
  }
  *weekday = (int)wd;
  return TD_OK;
}

static const char *const k_month_names[12] = {
    "January", "February", "March",     "April",   "May",      "June",
    "July",    "August",   "September", "October", "November", "December",
};

const char *td_clock_month_name(int month) {
  if (month < 1 || month > 12) {
    return NULL;
  }
  return k_month_names[month - 1];
}
