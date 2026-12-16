/* test-config-watch.c — live-reload diffing for the config store (M5).
 *
 * td_config_reload() re-reads a file and routes only real differences through
 * td_config_set/unset so existing watchers fire once per changed key.  The shell
 * uses this to pick up edits from td-settings without a restart.
 */
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-config.h"
#include "td-error.h"

struct hits {
  int all;
  int specific;
  int unset;
  char last_key[64];
  char last_value[64];
};

static void on_all(const char *key, const char *value, void *user) {
  struct hits *h = user;
  h->all++;
  snprintf(h->last_key, sizeof(h->last_key), "%s", key);
  snprintf(h->last_value, sizeof(h->last_value), "%s",
           value != NULL ? value : "(null)");
}

static void on_specific(const char *key, const char *value, void *user) {
  struct hits *h = user;
  (void)key;
  if (value == NULL) {
    h->unset++;
  }
  h->specific++;
}

static void write_file(const char *path, const char *body) {
  FILE *f = fopen(path, "w");
  if (f != NULL) {
    fputs(body, f);
    fclose(f);
  }
}

int main(void) {
  char dir[] = "/tmp/td-cfgwatch-XXXXXX";
  CHECK(mkdtemp(dir) != NULL);
  char path[512];
  snprintf(path, sizeof(path), "%s/td-shell.conf", dir);

  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);

  struct hits h;
  memset(&h, 0, sizeof(h));
  int h_all = td_config_watch(cfg, NULL, on_all, &h);
  CHECK(h_all >= 0);
  int h_color = td_config_watch(cfg, "theme.panel-color", on_specific, &h);
  CHECK(h_color >= 0);
  CHECK_EQ_INT(td_config_watch(NULL, NULL, on_all, &h), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_watch(cfg, NULL, NULL, &h), TD_ERR_INVALID);

  /* In-process set/unset still notifies (existing behaviour). */
  CHECK_EQ_INT(td_config_set(cfg, "theme.panel-color", "#111111"), TD_OK);
  CHECK_EQ_INT(h.all, 1);
  CHECK_EQ_INT(h.specific, 1);
  CHECK(strcmp(h.last_key, "theme.panel-color") == 0);
  CHECK_EQ_INT(td_config_unset(cfg, "theme.panel-color"), TD_OK);
  CHECK_EQ_INT(h.all, 2);
  CHECK_EQ_INT(h.specific, 2);
  CHECK_EQ_INT(h.unset, 1);

  /* First load from a file: two keys are added. */
  write_file(path,
             "theme.panel-color = #102030\nclock.24h = true\n"
             "clock.utc-offset-min = 420\n");
  int changed = -1;
  CHECK_EQ_INT(td_config_reload(cfg, path, &changed), TD_OK);
  CHECK_EQ_INT(changed, 3);
  CHECK_EQ_INT(h.all, 5);
  CHECK_EQ_INT((int)td_config_count(cfg), 3);
  const char *v = td_config_get(cfg, "theme.panel-color");
  CHECK(v != NULL && strcmp(v, "#102030") == 0);

  /* Same file again: nothing changes, no watcher fires. */
  int before = h.all;
  changed = -1;
  CHECK_EQ_INT(td_config_reload(cfg, path, &changed), TD_OK);
  CHECK_EQ_INT(changed, 0);
  CHECK_EQ_INT(h.all, before);

  /* Colour changed, two keys removed, one added -> exactly four events. */
  write_file(path,
             "theme.panel-color = #304050\nanimations = true\n");
  before = h.all;
  int color_before = h.specific;
  changed = -1;
  CHECK_EQ_INT(td_config_reload(cfg, path, &changed), TD_OK);
  CHECK_EQ_INT(changed, 4);
  CHECK_EQ_INT(h.all, before + 4);
  CHECK_EQ_INT(h.specific, color_before + 1); /* only the colour changed */
  CHECK_EQ_INT((int)td_config_count(cfg), 2);
  CHECK(td_config_get(cfg, "clock.24h") == NULL);
  v = td_config_get(cfg, "animations");
  CHECK(v != NULL && strcmp(v, "true") == 0);
  v = td_config_get(cfg, "theme.panel-color");
  CHECK(v != NULL && strcmp(v, "#304050") == 0);

  /* A missing file is an error and must not disturb the store. */
  char missing[600];
  snprintf(missing, sizeof(missing), "%s/nope.conf", dir);
  before = h.all;
  changed = -1;
  CHECK(td_config_reload(cfg, missing, &changed) != TD_OK);
  CHECK_EQ_INT(h.all, before);
  CHECK_EQ_INT((int)td_config_count(cfg), 2);
  v = td_config_get(cfg, "theme.panel-color");
  CHECK(v != NULL && strcmp(v, "#304050") == 0);

  /* Reload without an out-param and with bad args. */
  write_file(path, "theme.panel-color = #506070\n");
  CHECK_EQ_INT(td_config_reload(cfg, path, NULL), TD_OK);
  v = td_config_get(cfg, "theme.panel-color");
  CHECK(v != NULL && strcmp(v, "#506070") == 0);
  CHECK_EQ_INT(td_config_reload(NULL, path, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_config_reload(cfg, NULL, NULL), TD_ERR_INVALID);

  /* Unwatch stops delivery. */
  before = h.all;
  CHECK_EQ_INT(td_config_unwatch(cfg, h_all), TD_OK);
  CHECK_EQ_INT(td_config_set(cfg, "clock.24h", "false"), TD_OK);
  CHECK_EQ_INT(h.all, before); /* only the colour watcher remains */
  CHECK_EQ_INT(td_config_unwatch(cfg, h_color), TD_OK);
  CHECK_EQ_INT(td_config_unwatch(cfg, h_color), TD_ERR_NOTFOUND);

  td_config_free(cfg);
  unlink(path);
  rmdir(dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-config-watch: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-config-watch: ok\n");
  return 0;
}