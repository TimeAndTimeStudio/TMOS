/* test-log.c — libtd-core logger level filtering + custom sink. */
#include <string.h>

#include "test.h"
#include "td-log.h"

static int g_count = 0;
static td_log_level g_last = TD_LOG_ERROR;
static char g_text[128];

static void sink(td_log_level level, const char *text, void *user) {
  (void)user;
  g_count++;
  g_last = level;
  strncpy(g_text, text, sizeof(g_text) - 1);
  g_text[sizeof(g_text) - 1] = '\0';
}

int main(void) {
  td_log_set_sink(sink, NULL);

  td_log_set_level(TD_LOG_INFO);
  CHECK_EQ_INT(td_log_get_level(), TD_LOG_INFO);

  td_log_error("boom %d", 7);
  CHECK_EQ_INT(g_count, 1);
  CHECK_EQ_INT(g_last, TD_LOG_ERROR);
  CHECK(strcmp(g_text, "boom 7") == 0);

  /* debug is below the threshold -> filtered */
  td_log_debug("hidden");
  CHECK_EQ_INT(g_count, 1);

  /* raise the level -> debug passes */
  td_log_set_level(TD_LOG_DEBUG);
  td_log_debug("shown");
  CHECK_EQ_INT(g_count, 2);
  CHECK_EQ_INT(g_last, TD_LOG_DEBUG);

  td_log_set_sink(NULL, NULL); /* restore default stderr sink */
  if (g_failures != 0) {
    fprintf(stderr, "test-log: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-log: ok\n");
  return 0;
}
