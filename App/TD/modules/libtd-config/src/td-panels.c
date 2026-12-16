/* td-panels.c — settings panels (phase M5, plan 4.6.6).
 *
 * The TD Settings app shows only Wi-Fi/Network and Mouse; every other panel is
 * hidden.  This is the pure registry: the panel ids, their built-in visibility,
 * and per-panel overrides loaded from config.  Pure and testable.
 */
#include "td-config.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

static const char *const k_ids[TD_PANEL_COUNT] = {
    [TD_PANEL_WIFI_NETWORK] = "wifi-network",
    [TD_PANEL_MOUSE] = "mouse",
    [TD_PANEL_APPLICATIONS] = "applications",
    [TD_PANEL_APPEARANCE] = "appearance",
    [TD_PANEL_NOTIFICATIONS] = "notifications",
    [TD_PANEL_SOUND] = "sound",
    [TD_PANEL_PRIVACY] = "privacy",
    [TD_PANEL_PRINTERS] = "printers",
    [TD_PANEL_ONLINE_ACCOUNTS] = "online-accounts",
    [TD_PANEL_ACCESSIBILITY] = "accessibility",
    [TD_PANEL_SEARCH] = "search",
    [TD_PANEL_DATETIME] = "datetime",
    [TD_PANEL_REGION_LANGUAGE] = "region-language",
    [TD_PANEL_WELLBEING] = "wellbeing",
};

const char *td_panel_id(td_panel p) {
  if (p < 0 || p >= TD_PANEL_COUNT) {
    return NULL;
  }
  return k_ids[p];
}

int td_panel_default_visible(td_panel p) {
  return p == TD_PANEL_WIFI_NETWORK || p == TD_PANEL_MOUSE;
}

struct td_panels {
  unsigned char visible[TD_PANEL_COUNT];
};

td_panels *td_panels_create(void) {
  td_panels *ps = calloc(1, sizeof(*ps));
  if (ps == NULL) {
    return NULL;
  }
  for (int i = 0; i < TD_PANEL_COUNT; i++) {
    ps->visible[i] = (unsigned char)td_panel_default_visible((td_panel)i);
  }
  return ps;
}

void td_panels_destroy(td_panels *ps) { free(ps); }

int td_panels_set(td_panels *ps, td_panel p, int visible) {
  if (ps == NULL || p < 0 || p >= TD_PANEL_COUNT) {
    return TD_ERR_INVALID;
  }
  ps->visible[p] = visible ? 1u : 0u;
  return TD_OK;
}

int td_panels_visible(const td_panels *ps, td_panel p) {
  if (ps == NULL || p < 0 || p >= TD_PANEL_COUNT) {
    return -1;
  }
  return ps->visible[p] ? 1 : 0;
}

int td_panels_list(const td_panels *ps, int *out, size_t max,
                   size_t *out_count) {
  if (ps == NULL || out_count == NULL || (out == NULL && max != 0)) {
    return TD_ERR_INVALID;
  }
  size_t n = 0;
  for (int i = 0; i < TD_PANEL_COUNT; i++) {
    if (!ps->visible[i]) {
      continue;
    }
    if (out != NULL && n < max) {
      out[n] = i;
    }
    n++;
  }
  *out_count = n;
  return TD_OK;
}

int td_panels_from_config(td_panels *ps, const td_config *cfg) {
  if (ps == NULL) {
    return TD_ERR_INVALID;
  }
  if (cfg == NULL) {
    return TD_OK;
  }
  for (int i = 0; i < TD_PANEL_COUNT; i++) {
    char key[64];
    int written = snprintf(key, sizeof(key), "panel-%s", k_ids[i]);
    if (written < 0 || (size_t)written >= sizeof(key)) {
      continue;
    }
    const char *v = td_config_get(cfg, key);
    if (v == NULL) {
      continue;
    }
    int visible = 0;
    if (td_config_parse_bool(v, &visible) == TD_OK) {
      ps->visible[i] = (unsigned char)(visible ? 1 : 0);
    }
  }
  return TD_OK;
}
