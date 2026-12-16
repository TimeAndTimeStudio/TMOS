/* td-log.c — leveled logger; default sink writes to stderr. */
#include "td-log.h"

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

static td_log_level g_level = TD_LOG_INFO;
static td_log_sink g_sink = NULL;
static void *g_sink_user = NULL;
static const char *g_prefix = "td";
static char g_buf[2048];

static const char *level_name(td_log_level level) {
  switch (level) {
    case TD_LOG_ERROR:
      return "ERROR";
    case TD_LOG_WARN:
      return "WARN";
    case TD_LOG_INFO:
      return "INFO";
    case TD_LOG_DEBUG:
      return "DEBUG";
    default:
      return "?";
  }
}

void td_log_set_level(td_log_level level) { g_level = level; }
td_log_level td_log_get_level(void) { return g_level; }

void td_log_set_sink(td_log_sink sink, void *user) {
  g_sink = sink;
  g_sink_user = user;
}

void td_log_set_prefix(const char *prefix) {
  g_prefix = prefix ? prefix : "td";
}

void td_log(td_log_level level, const char *fmt, ...) {
  if (level > g_level) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(g_buf, sizeof(g_buf), fmt, ap);
  va_end(ap);

  if (g_sink != NULL) {
    g_sink(level, g_buf, g_sink_user);
    return;
  }
  fprintf(stderr, "%s: %s: %s\n", g_prefix, level_name(level), g_buf);
}
