/* test-appgrid.c — app-grid allowlist model (phase M4, plan 4.6).
 *
 * Pure: default mode, parsing (/etc/tmos/app-grid.conf shape), allowlist
 * filtering, comments/blank lines/CRLF, malformed input, and replace-on-reparse.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_appgrid *g = td_appgrid_create();
  CHECK(g != NULL);

  /* Defaults with no config: mode ALL, nothing listed, everything allowed. */
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALL);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 0);
  CHECK_EQ_INT(td_appgrid_allows(g, "org.gnome.Terminal"), 1);
  CHECK_EQ_INT(td_appgrid_allows(g, ""), 1);

  /* mode = all (explicit). */
  const char *t_all = "# comment\n\nmode = all\n";
  CHECK_EQ_INT(td_appgrid_parse(g, t_all, strlen(t_all)), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALL);
  CHECK_EQ_INT(td_appgrid_allows(g, "anything"), 1);

  /* mode = allowlist with entries; blanks/comments ignored; unknown keys too. */
  const char *t1 =
      "# tmos app grid\n"
      "\n"
      "mode = allowlist\n"
      "allow = org.tmos.files\n"
      "   allow = org.tmos.settings   \n"
      "allow=org.tmos.terminal\n"
      "unknown = ignored\n"
      "\t# indented comment\n";
  CHECK_EQ_INT(td_appgrid_parse(g, t1, strlen(t1)), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALLOWLIST);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 3);
  CHECK(strcmp(td_appgrid_allow_at(g, 0), "org.tmos.files") == 0);
  CHECK(strcmp(td_appgrid_allow_at(g, 1), "org.tmos.settings") == 0);
  CHECK(strcmp(td_appgrid_allow_at(g, 2), "org.tmos.terminal") == 0);
  CHECK(td_appgrid_allow_at(g, 3) == NULL);
  CHECK_EQ_INT(td_appgrid_allows(g, "org.tmos.files"), 1);
  CHECK_EQ_INT(td_appgrid_allows(g, "org.tmos.terminal"), 1);
  CHECK_EQ_INT(td_appgrid_allows(g, "org.gnome.Terminal"), 0);
  CHECK_EQ_INT(td_appgrid_allows(g, "org.tmos.file"), 0); /* case-sensitive */
  CHECK_EQ_INT(td_appgrid_allows(g, NULL), 0);

  /* Reparse replaces state: back to ALL clears the list. */
  const char *t2 = "mode = all\n";
  CHECK_EQ_INT(td_appgrid_parse(g, t2, strlen(t2)), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALL);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 0);

  /* CRLF file. */
  const char *t3 = "mode = allowlist\r\nallow = a\r\nallow = b\r\n";
  CHECK_EQ_INT(td_appgrid_parse(g, t3, strlen(t3)), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALLOWLIST);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 2);
  CHECK(strcmp(td_appgrid_allow_at(g, 0), "a") == 0);
  CHECK(strcmp(td_appgrid_allow_at(g, 1), "b") == 0);

  /* No trailing newline on the last line. */
  const char *t4 = "mode=allowlist\nallow=x";
  CHECK_EQ_INT(td_appgrid_parse(g, t4, strlen(t4)), TD_OK);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 1);
  CHECK(strcmp(td_appgrid_allow_at(g, 0), "x") == 0);

  /* Empty text = ALL, no entries. */
  CHECK_EQ_INT(td_appgrid_parse(g, "", 0), TD_OK);
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALL);
  CHECK_EQ_INT(td_appgrid_allow_count(g), 0);

  /* Malformed: a line with no '='. */
  const char *bad1 = "mode = allowlist\ngarbage line\n";
  CHECK_EQ_INT(td_appgrid_parse(g, bad1, strlen(bad1)), TD_ERR_INVALID);

  /* Malformed: unknown mode. */
  const char *bad2 = "mode = sometimes\n";
  CHECK_EQ_INT(td_appgrid_parse(g, bad2, strlen(bad2)), TD_ERR_INVALID);

  /* Malformed: empty allow value. */
  const char *bad3 = "mode = allowlist\nallow =\n";
  CHECK_EQ_INT(td_appgrid_parse(g, bad3, strlen(bad3)), TD_ERR_INVALID);

  /* A failed parse resets to the default (no half-applied state). */
  CHECK_EQ_INT(td_appgrid_mode_of(g), TD_APPGRID_MODE_ALL);

  /* Validation. */
  CHECK_EQ_INT(td_appgrid_parse(NULL, "mode = all\n", 11), TD_ERR_INVALID);
  CHECK_EQ_INT(td_appgrid_parse(g, NULL, 3), TD_ERR_INVALID);
  CHECK(td_appgrid_allow_at(NULL, 0) == NULL);
  CHECK_EQ_INT(td_appgrid_allow_count(NULL), 0);
  CHECK_EQ_INT(td_appgrid_mode_of(NULL), TD_APPGRID_MODE_ALL);
  CHECK_EQ_INT(td_appgrid_allows(NULL, "x"), 0);
  td_appgrid_destroy(NULL); /* NULL-safe */

  td_appgrid_destroy(g);
  if (g_failures != 0) {
    fprintf(stderr, "test-appgrid: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
