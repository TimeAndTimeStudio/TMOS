/* test-panels.c — settings panels (phase M5, plan 4.6.6). */
#include <stdio.h>
#include <string.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

int main(void) {
  /* Ids + built-in visibility. */
  CHECK(strcmp(td_panel_id(TD_PANEL_WIFI_NETWORK), "wifi-network") == 0);
  CHECK(strcmp(td_panel_id(TD_PANEL_MOUSE), "mouse") == 0);
  CHECK(strcmp(td_panel_id(TD_PANEL_APPLICATIONS), "applications") == 0);
  CHECK(strcmp(td_panel_id(TD_PANEL_REGION_LANGUAGE), "region-language") == 0);
  CHECK(td_panel_id(TD_PANEL_COUNT) == NULL);
  CHECK(td_panel_id((td_panel)-1) == NULL);
  CHECK_EQ_INT(td_panel_default_visible(TD_PANEL_WIFI_NETWORK), 1);
  CHECK_EQ_INT(td_panel_default_visible(TD_PANEL_MOUSE), 1);
  CHECK_EQ_INT(td_panel_default_visible(TD_PANEL_APPLICATIONS), 0);
  CHECK_EQ_INT(td_panel_default_visible(TD_PANEL_SOUND), 0);
  CHECK_EQ_INT(td_panel_default_visible(TD_PANEL_WELLBEING), 0);

  /* Default registry: only Wi-Fi/Network and Mouse are visible. */
  td_panels *ps = td_panels_create();
  CHECK(ps != NULL);
  int list[TD_PANEL_COUNT];
  size_t n = 0;
  CHECK_EQ_INT(td_panels_list(ps, list, TD_PANEL_COUNT, &n), TD_OK);
  CHECK_EQ_INT(n, 2);
  CHECK_EQ_INT(list[0], TD_PANEL_WIFI_NETWORK);
  CHECK_EQ_INT(list[1], TD_PANEL_MOUSE);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_WIFI_NETWORK), 1);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_MOUSE), 1);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_SOUND), 0);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_APPLICATIONS), 0);

  /* Toggling visibility. */
  CHECK_EQ_INT(td_panels_set(ps, TD_PANEL_APPLICATIONS, 1), TD_OK);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_APPLICATIONS), 1);
  CHECK_EQ_INT(td_panels_set(ps, TD_PANEL_MOUSE, 0), TD_OK);
  CHECK_EQ_INT(td_panels_visible(ps, TD_PANEL_MOUSE), 0);
  /* Display order follows the enum, not the order of toggling. */
  CHECK_EQ_INT(td_panels_list(ps, list, TD_PANEL_COUNT, &n), TD_OK);
  CHECK_EQ_INT(n, 2);
  CHECK_EQ_INT(list[0], TD_PANEL_WIFI_NETWORK);
  CHECK_EQ_INT(list[1], TD_PANEL_APPLICATIONS);

  /* A small output buffer: indices truncated, count is still the total. */
  CHECK_EQ_INT(td_panels_list(ps, list, 1, &n), TD_OK);
  CHECK_EQ_INT(n, 2);
  CHECK_EQ_INT(list[0], TD_PANEL_WIFI_NETWORK);
  CHECK_EQ_INT(td_panels_list(ps, NULL, 0, &n), TD_OK);
  CHECK_EQ_INT(n, 2);

  /* Validation. */
  CHECK_EQ_INT(td_panels_set(NULL, TD_PANEL_SOUND, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_panels_set(ps, TD_PANEL_COUNT, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_panels_visible(NULL, TD_PANEL_SOUND), -1);
  CHECK_EQ_INT(td_panels_visible(ps, (td_panel)-1), -1);
  CHECK_EQ_INT(td_panels_list(NULL, list, 1, &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_panels_list(ps, NULL, 1, &n), TD_ERR_INVALID);
  CHECK_EQ_INT(td_panels_list(ps, list, 1, NULL), TD_ERR_INVALID);
  td_panels_destroy(NULL); /* NULL-safe */

  /* Config overrides: panel-<id> = true/false. */
  td_config *cfg = td_config_new("td-settings");
  CHECK(cfg != NULL);
  CHECK_EQ_INT(td_config_set(cfg, "panel-sound", "true"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "panel-mouse", "false"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "panel-privacy", "nonsense"), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "panel-nope", "true"), TD_OK); /* unknown key */
  td_panels *ps2 = td_panels_create();
  CHECK(ps2 != NULL);
  CHECK_EQ_INT(td_panels_from_config(ps2, cfg), TD_OK);
  CHECK_EQ_INT(td_panels_visible(ps2, TD_PANEL_SOUND), 1);
  CHECK_EQ_INT(td_panels_visible(ps2, TD_PANEL_MOUSE), 0);
  CHECK_EQ_INT(td_panels_visible(ps2, TD_PANEL_PRIVACY), 0); /* unparsable kept */
  CHECK_EQ_INT(td_panels_visible(ps2, TD_PANEL_WIFI_NETWORK), 1); /* untouched */
  /* NULL config is a no-op. */
  CHECK_EQ_INT(td_panels_from_config(ps2, NULL), TD_OK);
  CHECK_EQ_INT(td_panels_from_config(NULL, cfg), TD_ERR_INVALID);

  td_panels_destroy(ps2);
  td_panels_destroy(ps);
  td_config_free(cfg);
  if (g_failures != 0) {
    fprintf(stderr, "test-panels: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
