/* td-config.c — key/value config store with parse/serialize and notify. */
#include "td-config.h"

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-core.h"
#include "td-error.h"

struct td_kv {
  char *key;
  char *value;
};

struct td_watch {
  int handle;
  char *key; /* NULL = any */
  td_config_changed_cb cb;
  void *user;
};

struct td_config {
  char *namespace;
  struct td_kv *items;
  size_t count;
  size_t cap;
  struct td_watch *watches;
  size_t wcount;
  size_t wcap;
  int next_handle;
};

static int core_abi_ok(void) {
  return td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                         TD_CORE_ABI_VERSION) == TD_MODULE_OK;
}

int td_config_core_abi_ok(void) { return core_abi_ok(); }

td_config *td_config_new(const char *namespace) {
  if (!core_abi_ok()) {
    return NULL; /* refuse to run against an incompatible libtd-core */
  }
  td_config *cfg = calloc(1, sizeof(*cfg));
  if (cfg == NULL) {
    return NULL;
  }
  cfg->namespace = td_strdup(namespace ? namespace : "td");
  cfg->next_handle = 1;
  return cfg;
}

void td_config_free(td_config *cfg) {
  if (cfg == NULL) {
    return;
  }
  for (size_t i = 0; i < cfg->count; i++) {
    free(cfg->items[i].key);
    free(cfg->items[i].value);
  }
  free(cfg->items);
  for (size_t i = 0; i < cfg->wcount; i++) {
    free(cfg->watches[i].key);
  }
  free(cfg->watches);
  free(cfg->namespace);
  free(cfg);
}

const char *td_config_namespace(const td_config *cfg) {
  return cfg ? cfg->namespace : NULL;
}
size_t td_config_count(const td_config *cfg) { return cfg ? cfg->count : 0; }

static struct td_kv *kv_find(const td_config *cfg, const char *key) {
  for (size_t i = 0; i < cfg->count; i++) {
    if (strcmp(cfg->items[i].key, key) == 0) {
      return &cfg->items[i];
    }
  }
  return NULL;
}

const char *td_config_get(const td_config *cfg, const char *key) {
  if (cfg == NULL || key == NULL) {
    return NULL;
  }
  struct td_kv *kv = kv_find(cfg, key);
  return kv ? kv->value : NULL;
}

int td_config_get_str(const td_config *cfg, const char *key, const char *fallback,
                      const char **out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  const char *v = td_config_get(cfg, key);
  *out = v ? v : fallback;
  return TD_OK;
}

static void notify(td_config *cfg, const char *key, const char *value) {
  for (size_t i = 0; i < cfg->wcount; i++) {
    struct td_watch *w = &cfg->watches[i];
    if (w->key == NULL || strcmp(w->key, key) == 0) {
      w->cb(key, value, w->user);
    }
  }
}

int td_config_set(td_config *cfg, const char *key, const char *value) {
  if (cfg == NULL || key == NULL || value == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_kv *kv = kv_find(cfg, key);
  if (kv != NULL) {
    char *dup = td_strdup(value);
    if (dup == NULL) {
      return TD_ERR_NOMEM;
    }
    free(kv->value);
    kv->value = dup;
  } else {
    if (cfg->count == cfg->cap) {
      size_t ncap = cfg->cap ? cfg->cap * 2 : 8;
      struct td_kv *grown = realloc(cfg->items, ncap * sizeof(*grown));
      if (grown == NULL) {
        return TD_ERR_NOMEM;
      }
      cfg->items = grown;
      cfg->cap = ncap;
    }
    char *k = td_strdup(key);
    char *v = td_strdup(value);
    if (k == NULL || v == NULL) {
      free(k);
      free(v);
      return TD_ERR_NOMEM;
    }
    cfg->items[cfg->count].key = k;
    cfg->items[cfg->count].value = v;
    cfg->count++;
  }
  notify(cfg, key, value);
  return TD_OK;
}

int td_config_unset(td_config *cfg, const char *key) {
  if (cfg == NULL || key == NULL) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < cfg->count; i++) {
    if (strcmp(cfg->items[i].key, key) == 0) {
      free(cfg->items[i].key);
      free(cfg->items[i].value);
      cfg->items[i] = cfg->items[--cfg->count];
      notify(cfg, key, NULL);
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_config_load(td_config *cfg, const char *path) {
  if (cfg == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  FILE *fp = fopen(path, "r");
  if (fp == NULL) {
    return TD_ERR_IO;
  }
  /* reset current contents */
  for (size_t i = 0; i < cfg->count; i++) {
    free(cfg->items[i].key);
    free(cfg->items[i].value);
  }
  cfg->count = 0;

  char *line = NULL;
  size_t n = 0;
  int rc = TD_OK;
  while (getline(&line, &n, fp) >= 0) {
    char *s = td_str_trim(line);
    if (*s == '\0' || *s == '#') {
      continue;
    }
    char *eq = strchr(s, '=');
    if (eq == NULL) {
      continue; /* tolerate malformed lines like the module parser does */
    }
    *eq = '\0';
    char *key = td_str_trim(s);
    char *value = td_str_trim(eq + 1);
    if (td_config_set(cfg, key, value) != TD_OK) {
      rc = TD_ERR_NOMEM;
      break;
    }
  }
  free(line);
  fclose(fp);
  return rc;
}

int td_config_load_or_empty(td_config *cfg, const char *path) {
  int rc = td_config_load(cfg, path);
  return (rc == TD_ERR_IO) ? TD_OK : rc;
}

int td_config_reload(td_config *cfg, const char *path, int *changed) {
  if (cfg == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  td_config *next = td_config_new(td_config_namespace(cfg));
  if (next == NULL) {
    return TD_ERR_NOMEM;
  }
  int rc = td_config_load(next, path);
  if (rc != TD_OK) {
    td_config_free(next);
    return rc;
  }
  int n = 0;
  /* Snapshot the current keys: set/unset below mutate the store. */
  size_t old_count = cfg->count;
  char **old_keys = calloc(old_count ? old_count : 1, sizeof(*old_keys));
  if (old_keys == NULL) {
    td_config_free(next);
    return TD_ERR_NOMEM;
  }
  for (size_t i = 0; i < old_count; i++) {
    old_keys[i] = strdup(cfg->items[i].key);
  }
  for (size_t i = 0; i < old_count; i++) {
    if (old_keys[i] == NULL) {
      continue;
    }
    if (td_config_get(next, old_keys[i]) == NULL) {
      (void)td_config_unset(cfg, old_keys[i]);
      n++;
    }
    free(old_keys[i]);
  }
  free(old_keys);
  /* Apply every key of the new store; unchanged values are filtered out so
   * watchers only fire for real changes.  (Same translation unit, so the
   * internal kv array is visible here.) */
  for (size_t i = 0; i < next->count; i++) {
    const char *key = next->items[i].key;
    const char *value = next->items[i].value;
    const char *old = td_config_get(cfg, key);
    if (old == NULL || strcmp(old, value) != 0) {
      (void)td_config_set(cfg, key, value);
      n++;
    }
  }
  td_config_free(next);
  if (changed != NULL) {
    *changed = n;
  }
  return TD_OK;
}

static int kv_cmp(const void *a, const void *b) {
  const struct td_kv *ka = a;
  const struct td_kv *kb = b;
  return strcmp(ka->key, kb->key);
}

int td_config_save(const td_config *cfg, const char *path) {
  if (cfg == NULL || path == NULL) {
    return TD_ERR_INVALID;
  }
  FILE *fp = fopen(path, "w");
  if (fp == NULL) {
    return TD_ERR_IO;
  }
  fprintf(fp, "# %s config (written by td-config)\n", cfg->namespace);

  /* deterministic output: sort a copy of the pointers */
  struct td_kv **sorted = malloc(cfg->count * sizeof(*sorted));
  if (sorted == NULL && cfg->count > 0) {
    fclose(fp);
    return TD_ERR_NOMEM;
  }
  for (size_t i = 0; i < cfg->count; i++) {
    sorted[i] = &cfg->items[i];
  }
  qsort(sorted, cfg->count, sizeof(*sorted), kv_cmp);
  for (size_t i = 0; i < cfg->count; i++) {
    fprintf(fp, "%s = %s\n", sorted[i]->key, sorted[i]->value);
  }
  free(sorted);
  fclose(fp);
  return TD_OK;
}

int td_config_watch(td_config *cfg, const char *key, td_config_changed_cb cb,
                    void *user) {
  if (cfg == NULL || cb == NULL) {
    return TD_ERR_INVALID;
  }
  if (cfg->wcount == cfg->wcap) {
    size_t ncap = cfg->wcap ? cfg->wcap * 2 : 4;
    struct td_watch *grown = realloc(cfg->watches, ncap * sizeof(*grown));
    if (grown == NULL) {
      return TD_ERR_NOMEM;
    }
    cfg->watches = grown;
    cfg->wcap = ncap;
  }
  struct td_watch *w = &cfg->watches[cfg->wcount++];
  w->handle = cfg->next_handle++;
  w->key = key ? td_strdup(key) : NULL;
  w->cb = cb;
  w->user = user;
  return w->handle;
}

int td_config_unwatch(td_config *cfg, int handle) {
  if (cfg == NULL) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < cfg->wcount; i++) {
    if (cfg->watches[i].handle == handle) {
      free(cfg->watches[i].key);
      cfg->watches[i] = cfg->watches[--cfg->wcount];
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

TD_MODULE_DEFINE(td_config_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_CONFIG_ABI_VERSION)
