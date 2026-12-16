/* td-apps.c — app registry + filtered view + launch (phase M4, plan 4.6).
 *
 * The shell's app grid needs a list of installed apps (usually read from
 * `.desktop` files by the caller), filtered by the allowlist and by the search
 * text, and, on activation, an exec command to launch.  This file is the pure
 * model: register, look up, filter and resolve the launch command.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct app {
  char *id;
  char *name;
  char *exec;
};

struct td_apps {
  struct app *items;
  size_t count;
  size_t cap;
};

td_apps *td_apps_create(void) { return calloc(1, sizeof(td_apps)); }

static void free_app(struct app *a) {
  free(a->id);
  free(a->name);
  free(a->exec);
}

int td_apps_clear(td_apps *a) {
  if (a == NULL) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < a->count; i++) {
    free_app(&a->items[i]);
  }
  free(a->items);
  a->items = NULL;
  a->count = 0;
  a->cap = 0;
  return TD_OK;
}

void td_apps_destroy(td_apps *a) {
  if (a == NULL) {
    return;
  }
  td_apps_clear(a);
  free(a);
}

static char *dup_or_empty(const char *s) {
  const char *src = s != NULL ? s : "";
  size_t n = strlen(src);
  char *out = malloc(n + 1);
  if (out == NULL) {
    return NULL;
  }
  memcpy(out, src, n + 1);
  return out;
}

int td_apps_add(td_apps *a, const char *id, const char *name, const char *exec) {
  if (a == NULL || id == NULL || id[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char *cid = dup_or_empty(id);
  char *cname = dup_or_empty(name);
  char *cexec = dup_or_empty(exec);
  if (cid == NULL || cname == NULL || cexec == NULL) {
    free(cid);
    free(cname);
    free(cexec);
    return TD_ERR_NOMEM;
  }
  /* Replace an existing entry with the same id. */
  for (size_t i = 0; i < a->count; i++) {
    if (strcmp(a->items[i].id, id) == 0) {
      free_app(&a->items[i]);
      a->items[i].id = cid;
      a->items[i].name = cname;
      a->items[i].exec = cexec;
      return TD_OK;
    }
  }
  if (a->count == a->cap) {
    size_t ncap = a->cap == 0 ? 8 : a->cap * 2;
    struct app *ni = realloc(a->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      free(cid);
      free(cname);
      free(cexec);
      return TD_ERR_NOMEM;
    }
    a->items = ni;
    a->cap = ncap;
  }
  a->items[a->count].id = cid;
  a->items[a->count].name = cname;
  a->items[a->count].exec = cexec;
  a->count++;
  return TD_OK;
}

uint32_t td_apps_count(const td_apps *a) {
  return a != NULL ? (uint32_t)a->count : 0;
}

const char *td_apps_id_at(const td_apps *a, uint32_t i) {
  return (a != NULL && i < a->count) ? a->items[i].id : NULL;
}

const char *td_apps_name_at(const td_apps *a, uint32_t i) {
  return (a != NULL && i < a->count) ? a->items[i].name : NULL;
}

const char *td_apps_exec_at(const td_apps *a, uint32_t i) {
  return (a != NULL && i < a->count) ? a->items[i].exec : NULL;
}

int td_apps_find(const td_apps *a, const char *id) {
  if (a == NULL || id == NULL) {
    return -1;
  }
  for (size_t i = 0; i < a->count; i++) {
    if (strcmp(a->items[i].id, id) == 0) {
      return (int)i;
    }
  }
  return -1;
}

const char *td_apps_name(const td_apps *a, const char *id) {
  int i = td_apps_find(a, id);
  if (i < 0) {
    return NULL;
  }
  const char *n = a->items[i].name;
  return n[0] != '\0' ? n : a->items[i].id;
}

int td_apps_filter(const td_apps *a, const td_appgrid *allow, const char *query,
                   uint32_t *out_indices, uint32_t max, uint32_t *out_count) {
  if (a == NULL || out_count == NULL || (out_indices == NULL && max != 0)) {
    return TD_ERR_INVALID;
  }
  uint32_t written = 0;
  for (size_t i = 0; i < a->count; i++) {
    const struct app *ap = &a->items[i];
    if (allow != NULL && !td_appgrid_allows(allow, ap->id)) {
      continue;
    }
    if (query != NULL && query[0] != '\0' && !td_str_icontains(ap->id, query) &&
        !td_str_icontains(ap->name, query)) {
      continue;
    }
    if (out_indices != NULL && written < max) {
      out_indices[written] = (uint32_t)i;
    }
    written++;
  }
  *out_count = written;
  return TD_OK;
}

const char *td_apps_launch(const td_apps *a, uint32_t i) {
  if (a == NULL || i >= a->count) {
    return NULL;
  }
  const char *e = a->items[i].exec;
  return e[0] != '\0' ? e : NULL;
}
