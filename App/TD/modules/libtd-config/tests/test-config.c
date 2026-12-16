/* test-config.c — libtd-config parse/serialize, get/set, notify, ABI guard. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "test.h"
#include "td-config.h"

static int g_hits = 0;
static char g_last_key[64];
static char g_last_val[64];

static void on_change(const char *key, const char *value, void *user) {
  (void)user;
  g_hits++;
  snprintf(g_last_key, sizeof(g_last_key), "%s", key);
  snprintf(g_last_val, sizeof(g_last_val), "%s", value ? value : "(null)");
}

int main(void) {
  /* module identity + cross-module ABI guard */
  {
    const td_module_info *info = td_config_module_info();
    CHECK(info != NULL);
    CHECK_EQ_INT(
        td_module_guard(info, TD_MODULE_ABI_MAGIC, TD_CONFIG_ABI_VERSION), 0);
    td_module_info bad = *info;
    bad.abi_version = TD_CONFIG_ABI_VERSION + 1u;
    CHECK(td_module_guard(&bad, TD_MODULE_ABI_MAGIC, TD_CONFIG_ABI_VERSION) != 0);
    CHECK_EQ_INT(td_config_core_abi_ok(), 1);
  }

  td_config *cfg = td_config_new("td-shell");
  CHECK(cfg != NULL);
  CHECK(strcmp(td_config_namespace(cfg), "td-shell") == 0);

  /* set/get */
  CHECK_EQ_INT(td_config_set(cfg, "theme", "apps"), 0);
  CHECK_EQ_INT(td_config_set(cfg, "animations", "false"), 0);
  CHECK(strcmp(td_config_get(cfg, "theme"), "apps") == 0);
  CHECK(td_config_get(cfg, "missing") == NULL);
  CHECK_EQ_INT(td_config_count(cfg), 2);

  /* overwrite notifies */
  g_hits = 0;
  int h = td_config_watch(cfg, "theme", on_change, NULL);
  CHECK(h > 0);
  CHECK_EQ_INT(td_config_set(cfg, "theme", "dark"), 0);
  CHECK_EQ_INT(g_hits, 1);
  CHECK(strcmp(g_last_val, "dark") == 0);

  /* wildcard watch also fires for unrelated keys */
  td_config_watch(cfg, NULL, on_change, NULL);
  g_hits = 0;
  CHECK_EQ_INT(td_config_set(cfg, "scale", "1"), 0);
  CHECK_EQ_INT(g_hits, 1);
  g_hits = 0;
  CHECK_EQ_INT(td_config_set(cfg, "theme", "apps"), 0);
  CHECK_EQ_INT(g_hits, 2); /* both the keyed and wildcard watchers */
  CHECK_EQ_INT(td_config_unwatch(cfg, h), 0);
  CHECK(td_config_unwatch(cfg, h) != 0);

  /* get_str fallback */
  const char *v = NULL;
  td_config_get_str(cfg, "nope", "fallback", &v);
  CHECK(strcmp(v, "fallback") == 0);

  /* round trip: save -> load into a fresh store, same keys/values */
  char path[] = "/tmp/td-config-test-XXXXXX";
  int fd = mkstemp(path);
  CHECK(fd >= 0);
  close(fd);
  CHECK_EQ_INT(td_config_save(cfg, path), 0);

  td_config *cfg2 = td_config_new("td-shell");
  CHECK_EQ_INT(td_config_load(cfg2, path), 0);
  CHECK_EQ_INT(td_config_count(cfg2), td_config_count(cfg));
  CHECK(strcmp(td_config_get(cfg2, "theme"), "apps") == 0);
  CHECK(strcmp(td_config_get(cfg2, "animations"), "false") == 0);
  CHECK(strcmp(td_config_get(cfg2, "scale"), "1") == 0);

  /* unset */
  CHECK_EQ_INT(td_config_unset(cfg2, "scale"), 0);
  CHECK(td_config_get(cfg2, "scale") == NULL);
  CHECK(td_config_unset(cfg2, "scale") != 0);

  /* missing file: strict vs or_empty */
  CHECK(td_config_load(cfg2, "/nonexistent/td.conf") != 0);
  CHECK_EQ_INT(td_config_load_or_empty(cfg2, "/nonexistent/td.conf"), 0);

  unlink(path);
  td_config_free(cfg);
  td_config_free(cfg2);

  if (g_failures != 0) {
    fprintf(stderr, "test-config: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-config: ok\n");
  return 0;
}
