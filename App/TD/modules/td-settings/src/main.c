/* main.c — td-settings entry point (phase M5: panel registry + config CLI).
 *
 * Modes:
 *   --version                       print the module version
 *   --list [--config P]             build the visible Settings panel registry
 *                                   (plan 4.6.6) and print the visible ids
 *   --get KEY [--config P]          print the stored value of KEY (exit 1 when
 *                                   the key is unset)
 *   --set KEY VALUE [--config P]    store KEY = VALUE and write the file (needs
 *                                   --config)
 *   --shortcuts [--config P]        print the effective shell shortcuts
 *                                   (`shortcut-<action>` overrides) and prove
 *                                   they drive the libtd-widget keymap
 *   (default)                       stub, prints a line (no display required)
 */
#include <stdio.h>
#include <string.h>

#include "td-config.h"
#include "td-core.h"
#include "td-dbus.h"
#include "td-widget.h"

int td_settings_run_ui(const char *config_path);

static td_config *open_store(const char *path) {
  td_config *cfg = td_config_new("td-settings");
  if (cfg == NULL) {
    fprintf(stderr, "td-settings: cannot create config store\n");
    return NULL;
  }
  if (path != NULL && td_config_load_or_empty(cfg, path) != TD_OK) {
    fprintf(stderr, "td-settings: cannot read %s\n", path);
    td_config_free(cfg);
    return NULL;
  }
  return cfg;
}

static int list_panels(const char *path) {
  td_config *cfg = open_store(path);
  if (cfg == NULL) {
    return 1;
  }

  td_panels *ps = td_panels_create();
  if (ps == NULL) {
    fprintf(stderr, "td-settings: cannot create panel registry\n");
    td_config_free(cfg);
    return 1;
  }
  td_panels_from_config(ps, cfg);

  printf("td-settings: panels\n");
  for (int i = 0; i < TD_PANEL_COUNT; i++) {
    if (td_panels_visible(ps, (td_panel)i) == 1) {
      printf("panel = %s\n", td_panel_id((td_panel)i));
    }
  }

  td_panels_destroy(ps);
  td_config_free(cfg);
  return 0;
}

static int list_shortcuts(const char *path) {
  td_config *cfg = open_store(path);
  if (cfg == NULL) {
    return 1;
  }
  td_shortcuts *sc = td_shortcuts_create();
  if (sc == NULL) {
    fprintf(stderr, "td-settings: cannot create shortcut table\n");
    td_config_free(cfg);
    return 1;
  }
  td_shortcuts_from_config(sc, cfg);

  char text[512];
  size_t len = 0;
  if (td_shortcuts_to_text(sc, text, sizeof(text), &len) != TD_OK) {
    fprintf(stderr, "td-settings: shortcut text overflow\n");
    td_shortcuts_destroy(sc);
    td_config_free(cfg);
    return 1;
  }

  printf("td-settings: shortcuts\n");
  for (int i = 0; i < TD_SHORTCUT_COUNT; i++) {
    printf("shortcut-%s = %s\n", td_shortcut_action((td_shortcut)i),
           td_shortcuts_chord(sc, (td_shortcut)i));
  }

  /* Prove the text drives the real libtd-widget keymap. */
  td_keymap *km = td_keymap_default();
  int ok = km != NULL && td_keymap_parse(km, text, len) == TD_OK;
  printf("keymap-valid = %s\n", ok ? "true" : "false");
  if (km != NULL) {
    printf("keymap-count = %llu\n",
           (unsigned long long)td_keymap_count(km));
  }
  td_keymap_destroy(km);

  td_shortcuts_destroy(sc);
  td_config_free(cfg);
  return ok ? 0 : 1;
}

static int get_value(const char *key, const char *path) {
  td_config *cfg = open_store(path);
  if (cfg == NULL) {
    return 1;
  }
  const char *v = td_config_get(cfg, key);
  int rc;
  if (v == NULL) {
    fprintf(stderr, "td-settings: no value for %s\n", key);
    rc = 1;
  } else {
    printf("%s = %s\n", key, v);
    rc = 0;
  }
  td_config_free(cfg);
  return rc;
}

static int set_value(const char *key, const char *value, const char *path) {
  if (path == NULL) {
    fprintf(stderr, "td-settings: --set needs --config PATH\n");
    return 1;
  }
  td_config *cfg = open_store(path);
  if (cfg == NULL) {
    return 1;
  }
  int rc = 0;
  if (td_config_set(cfg, key, value) != TD_OK) {
    fprintf(stderr, "td-settings: cannot set %s\n", key);
    rc = 1;
  } else if (td_config_save(cfg, path) != TD_OK) {
    fprintf(stderr, "td-settings: cannot write %s\n", path);
    rc = 1;
  } else {
    printf("%s = %s\n", key, value);
  }
  td_config_free(cfg);
  return rc;
}

int main(int argc, char **argv) {
  const char *config = NULL;
  const char *key = NULL;
  const char *value = NULL;
  int want_list = 0;
  int want_get = 0;
  int want_set = 0;
  int want_shortcuts = 0;
  int want_ui = 0;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--ui") == 0) {
      want_ui = 1;
    }
    if (strcmp(argv[i], "--list") == 0) {
      want_list = 1;
    } else if (strcmp(argv[i], "--shortcuts") == 0) {
      want_shortcuts = 1;
    } else if (strcmp(argv[i], "--get") == 0 && i + 1 < argc) {
      want_get = 1;
      key = argv[++i];
    } else if (strcmp(argv[i], "--set") == 0 && i + 2 < argc) {
      want_set = 1;
      key = argv[++i];
      value = argv[++i];
    } else if (strcmp(argv[i], "--config") == 0 && i + 1 < argc) {
      config = argv[++i];
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_widget_module_info();
  (void)td_config_module_info();
  (void)td_dbus_module_info();

  if (want_ui) {
    return td_settings_run_ui(config);
  }
  if (want_shortcuts) {
    return list_shortcuts(config);
  }
  if (want_set) {
    return set_value(key, value, config);
  }
  if (want_get) {
    return get_value(key, config);
  }
  if (want_list) {
    return list_panels(config);
  }
  printf("%s: stub (phase M5)\n", TD_MODULE_NAME);
  return 0;
}
