/* test-apps.c — app registry + filtered view + launch (phase M4, plan 4.6).
 *
 * Pure: register/lookup/replace, name fallback, allowlist + search filtering,
 * the launch command, and validation.
 */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_apps *a = td_apps_create();
  CHECK(a != NULL);
  CHECK_EQ_INT(td_apps_count(a), 0);
  CHECK(td_apps_id_at(a, 0) == NULL);

  /* Register three apps. */
  CHECK_EQ_INT(td_apps_add(a, "org.tmos.TMF", "Files", "tmf"), TD_OK);
  CHECK_EQ_INT(td_apps_add(a, "org.example.Gallery", "Gallery", "gallery"),
               TD_OK);
  CHECK_EQ_INT(td_apps_add(a, "org.gnome.Calculator", "Calculator",
                           "gnome-calculator"),
               TD_OK);
  CHECK_EQ_INT(td_apps_count(a), 3);
  CHECK(strcmp(td_apps_id_at(a, 0), "org.tmos.TMF") == 0);
  CHECK(strcmp(td_apps_name_at(a, 1), "Gallery") == 0);
  CHECK(strcmp(td_apps_exec_at(a, 2), "gnome-calculator") == 0);
  CHECK(td_apps_id_at(a, 3) == NULL);
  CHECK(td_apps_name_at(a, 3) == NULL);
  CHECK(td_apps_exec_at(a, 3) == NULL);

  /* Lookup + name fallback. */
  CHECK_EQ_INT(td_apps_find(a, "org.example.Gallery"), 1);
  CHECK_EQ_INT(td_apps_find(a, "nope"), -1);
  CHECK(strcmp(td_apps_name(a, "org.tmos.TMF"), "Files") == 0);
  CHECK(td_apps_name(a, "nope") == NULL);

  /* An app with no name falls back to its id. */
  CHECK_EQ_INT(td_apps_add(a, "org.tmos.TMV", NULL, "tmv"), TD_OK);
  CHECK_EQ_INT(td_apps_count(a), 4);
  CHECK(strcmp(td_apps_name(a, "org.tmos.TMV"), "org.tmos.TMV") == 0);

  /* Duplicate id replaces in place (count unchanged). */
  CHECK_EQ_INT(td_apps_add(a, "org.tmos.TMF", "File Manager", "tmf2"), TD_OK);
  CHECK_EQ_INT(td_apps_count(a), 4);
  CHECK(strcmp(td_apps_name_at(a, 0), "File Manager") == 0);
  CHECK(strcmp(td_apps_exec_at(a, 0), "tmf2") == 0);

  /* Filter: no allowlist, empty query = all, in insertion order. */
  uint32_t idx[8];
  uint32_t n = 0;
  CHECK_EQ_INT(td_apps_filter(a, NULL, "", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 4);
  CHECK_EQ_INT(idx[0], 0);
  CHECK_EQ_INT(idx[1], 1);
  CHECK_EQ_INT(idx[2], 2);
  CHECK_EQ_INT(idx[3], 3);
  CHECK_EQ_INT(td_apps_filter(a, NULL, NULL, idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 4);

  /* Search matches id or name, case-insensitive. */
  CHECK_EQ_INT(td_apps_filter(a, NULL, "manager", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 1);
  CHECK_EQ_INT(idx[0], 0);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "TM", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 2); /* TMF and TMV ids contain "tm" */
  CHECK_EQ_INT(td_apps_filter(a, NULL, "calc", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 1);
  CHECK_EQ_INT(idx[0], 2);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "zzz", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 0);

  /* max smaller than the matches: indices truncated, count is the total. */
  CHECK_EQ_INT(td_apps_filter(a, NULL, "tm", idx, 1, &n), TD_OK);
  CHECK_EQ_INT(n, 2);
  CHECK_EQ_INT(idx[0], 0);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "tm", NULL, 0, &n), TD_OK);
  CHECK_EQ_INT(n, 2);

  /* Allowlist filtering. */
  td_appgrid *allow = td_appgrid_create();
  CHECK(allow != NULL);
  const char *cfg = "mode = allowlist\nallow = org.tmos.TMF\n"
                    "allow = org.tmos.TMV\n";
  CHECK_EQ_INT(td_appgrid_parse(allow, cfg, strlen(cfg)), TD_OK);
  CHECK_EQ_INT(td_apps_filter(a, allow, "", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 2);
  CHECK_EQ_INT(idx[0], 0); /* TMF */
  CHECK_EQ_INT(idx[1], 3); /* TMV */
  CHECK_EQ_INT(td_apps_filter(a, allow, "manager", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 1);
  CHECK_EQ_INT(idx[0], 0);

  /* Launch command resolution. */
  CHECK(strcmp(td_apps_launch(a, 0), "tmf2") == 0);
  CHECK(strcmp(td_apps_launch(a, 2), "gnome-calculator") == 0);
  CHECK(td_apps_launch(a, 9) == NULL);
  /* No exec -> NULL. */
  CHECK_EQ_INT(td_apps_add(a, "org.tmos.TMX", "X", NULL), TD_OK);
  CHECK(td_apps_launch(a, (uint32_t)td_apps_find(a, "org.tmos.TMX")) == NULL);

  /* Validation. */
  CHECK_EQ_INT(td_apps_add(NULL, "id", "n", "e"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_add(a, NULL, "n", "e"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_add(a, "", "n", "e"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_filter(NULL, NULL, "", idx, 8, &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "", idx, 8, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "", NULL, 1, &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_apps_find(NULL, "x"), -1);
  CHECK(td_apps_name(NULL, "x") == NULL);
  CHECK(td_apps_launch(NULL, 0) == NULL);
  CHECK_EQ_INT(td_apps_count(NULL), 0);
  CHECK_EQ_INT(td_apps_clear(NULL), TD_ERR_INVALID);
  td_apps_destroy(NULL); /* NULL-safe */

  /* Clear. */
  CHECK_EQ_INT(td_apps_clear(a), TD_OK);
  CHECK_EQ_INT(td_apps_count(a), 0);
  CHECK_EQ_INT(td_apps_filter(a, NULL, "", idx, 8, &n), TD_OK);
  CHECK_EQ_INT(n, 0);

  td_appgrid_destroy(allow);
  td_apps_destroy(a);
  if (g_failures != 0) {
    fprintf(stderr, "test-apps: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
