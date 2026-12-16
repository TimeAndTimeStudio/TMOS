/* td-tray.c — status notifier (tray) model (phase M7).
 *
 * The tray hosts StatusNotifierItem/AppIndicator icons (no XEmbed).  This is the
 * pure registry + menu model the D-Bus watcher will feed: items with a title,
 * icon name and status, a per-item menu, left-click activate and a right-click
 * context menu that ends with the TMOS "Close app" entry (a graceful client
 * request, never SIGKILL).  No I/O here so it is fixture-testable.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

/* --- status --- */

const char *td_tray_status_name(int status) {
  switch (status) {
  case TD_TRAY_PASSIVE:
    return "passive";
  case TD_TRAY_ACTIVE:
    return "active";
  case TD_TRAY_NEEDS_ATTENTION:
    return "needs-attention";
  default:
    return NULL;
  }
}

static int ci_eq(const char *a, const char *b) {
  while (*a != '\0' && *b != '\0') {
    char ca = *a;
    char cb = *b;
    if (ca >= 'A' && ca <= 'Z') {
      ca = (char)(ca - 'A' + 'a');
    }
    if (cb >= 'A' && cb <= 'Z') {
      cb = (char)(cb - 'A' + 'a');
    }
    if (ca != cb) {
      return 0;
    }
    a++;
    b++;
  }
  return *a == '\0' && *b == '\0';
}

int td_tray_status_parse(const char *code, int *out) {
  if (code == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (ci_eq(code, "passive")) {
    *out = TD_TRAY_PASSIVE;
    return TD_OK;
  }
  if (ci_eq(code, "active")) {
    *out = TD_TRAY_ACTIVE;
    return TD_OK;
  }
  if (ci_eq(code, "needs-attention")) {
    *out = TD_TRAY_NEEDS_ATTENTION;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

/* --- menu --- */

struct td_tray_entry {
  char *label; /* NULL for a separator */
  int kind;
  int32_t menu_id; /* com.canonical.dbusmenu id, or -1 when none */
  int toggle_type; /* 0 none, 1 checkmark, 2 radio */
  int toggle_state; /* -1 unknown, else 0/1 */
};

struct td_tray_menu {
  struct td_tray_entry *items;
  uint32_t count;
  uint32_t cap;
};

td_tray_menu *td_tray_menu_create(void) {
  return calloc(1, sizeof(td_tray_menu));
}

void td_tray_menu_destroy(td_tray_menu *m) {
  if (m == NULL) {
    return;
  }
  for (uint32_t i = 0; i < m->count; i++) {
    free(m->items[i].label);
  }
  free(m->items);
  free(m);
}

static char *dup_str(const char *s) {
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, s, n + 1);
  }
  return copy;
}

int td_tray_menu_append(td_tray_menu *m, const char *label, int kind) {
  return td_tray_menu_append_full(m, label, kind, -1, 0, -1);
}

int td_tray_menu_append_id(td_tray_menu *m, const char *label, int kind,
                           int32_t menu_id) {
  return td_tray_menu_append_full(m, label, kind, menu_id, 0, -1);
}

int td_tray_menu_append_full(td_tray_menu *m, const char *label, int kind,
                             int32_t menu_id, int toggle_type,
                             int toggle_state) {
  if (m == NULL || (kind != TD_TRAY_ENTRY_NORMAL && kind != TD_TRAY_ENTRY_SEPARATOR)) {
    return TD_ERR_INVALID;
  }
  if (kind == TD_TRAY_ENTRY_NORMAL && (label == NULL || label[0] == '\0')) {
    return TD_ERR_INVALID;
  }
  if (toggle_type < 0 || toggle_type > 2 || toggle_state < -1 ||
      toggle_state > 1) {
    return TD_ERR_INVALID;
  }
  char *copy = NULL;
  if (kind == TD_TRAY_ENTRY_NORMAL) {
    copy = dup_str(label);
    if (copy == NULL) {
      return TD_ERR_NOMEM;
    }
  }
  if (m->count == m->cap) {
    uint32_t ncap = m->cap == 0 ? 8 : m->cap * 2;
    struct td_tray_entry *ni = realloc(m->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      free(copy);
      return TD_ERR_NOMEM;
    }
    m->items = ni;
    m->cap = ncap;
  }
  m->items[m->count].label = copy;
  m->items[m->count].kind = kind;
  m->items[m->count].menu_id = menu_id;
  /* A separator carries no toggle state. */
  if (kind == TD_TRAY_ENTRY_SEPARATOR) {
    m->items[m->count].toggle_type = 0;
    m->items[m->count].toggle_state = -1;
  } else {
    m->items[m->count].toggle_type = toggle_type;
    m->items[m->count].toggle_state = toggle_state;
  }
  m->count++;
  return TD_OK;
}

uint32_t td_tray_menu_count(const td_tray_menu *m) {
  return m != NULL ? m->count : 0;
}

const char *td_tray_menu_label_at(const td_tray_menu *m, uint32_t i) {
  if (m == NULL || i >= m->count) {
    return NULL;
  }
  return m->items[i].label;
}

int td_tray_menu_kind_at(const td_tray_menu *m, uint32_t i) {
  if (m == NULL || i >= m->count) {
    return -1;
  }
  return m->items[i].kind;
}

int32_t td_tray_menu_id_at(const td_tray_menu *m, uint32_t i) {
  if (m == NULL || i >= m->count) {
    return -1;
  }
  return m->items[i].menu_id;
}

int td_tray_menu_toggle_type_at(const td_tray_menu *m, uint32_t i) {
  if (m == NULL || i >= m->count) {
    return -1;
  }
  return m->items[i].toggle_type;
}

int td_tray_menu_toggle_state_at(const td_tray_menu *m, uint32_t i) {
  if (m == NULL || i >= m->count) {
    return -1;
  }
  return m->items[i].toggle_state;
}

int td_tray_menu_find_label(const td_tray_menu *m, const char *label) {
  if (m == NULL || label == NULL || label[0] == '\0') {
    return -1;
  }
  for (uint32_t i = 0; i < m->count; i++) {
    if (m->items[i].kind == TD_TRAY_ENTRY_NORMAL && m->items[i].label != NULL &&
        ci_eq(m->items[i].label, label)) {
      return (int)i;
    }
  }
  return -1;
}

/* --- tray --- */

struct td_tray_item {
  char *id;
  char *title;
  char *icon_name;
  int status;
  td_tray_menu *menu; /* own entries, lazily created; may be NULL */
};

struct td_tray {
  struct td_tray_item *items;
  uint32_t count;
  uint32_t cap;
};

td_tray *td_tray_create(void) {
  return calloc(1, sizeof(td_tray));
}

void td_tray_destroy(td_tray *t) {
  if (t == NULL) {
    return;
  }
  for (uint32_t i = 0; i < t->count; i++) {
    free(t->items[i].id);
    free(t->items[i].title);
    free(t->items[i].icon_name);
    td_tray_menu_destroy(t->items[i].menu);
  }
  free(t->items);
  free(t);
}

static int valid_status(int status) {
  return status == TD_TRAY_PASSIVE || status == TD_TRAY_ACTIVE ||
         status == TD_TRAY_NEEDS_ATTENTION;
}

int td_tray_register(td_tray *t, const char *id, const char *title,
                     const char *icon_name, int status) {
  if (t == NULL || id == NULL || id[0] == '\0' || icon_name == NULL ||
      icon_name[0] == '\0' || !valid_status(status)) {
    return TD_ERR_INVALID;
  }
  const char *use_title = title != NULL ? title : "";
  char *ni = dup_str(id);
  char *nt = dup_str(use_title);
  char *nc = dup_str(icon_name);
  if (ni == NULL || nt == NULL || nc == NULL) {
    free(ni);
    free(nt);
    free(nc);
    return TD_ERR_NOMEM;
  }

  for (uint32_t i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].id, id) == 0) {
      free(t->items[i].title);
      free(t->items[i].icon_name);
      t->items[i].title = nt;
      t->items[i].icon_name = nc;
      t->items[i].status = status;
      free(ni);
      return TD_OK; /* keep the existing own menu */
    }
  }

  if (t->count == t->cap) {
    uint32_t ncap = t->cap == 0 ? 8 : t->cap * 2;
    struct td_tray_item *nit = realloc(t->items, ncap * sizeof(*nit));
    if (nit == NULL) {
      free(ni);
      free(nt);
      free(nc);
      return TD_ERR_NOMEM;
    }
    t->items = nit;
    t->cap = ncap;
  }
  t->items[t->count].id = ni;
  t->items[t->count].title = nt;
  t->items[t->count].icon_name = nc;
  t->items[t->count].status = status;
  t->items[t->count].menu = NULL;
  t->count++;
  return TD_OK;
}

static struct td_tray_item *find_item(td_tray *t, const char *id) {
  if (t == NULL || id == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].id, id) == 0) {
      return &t->items[i];
    }
  }
  return NULL;
}

int td_tray_remove(td_tray *t, const char *id) {
  if (t == NULL || id == NULL) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].id, id) == 0) {
      free(t->items[i].id);
      free(t->items[i].title);
      free(t->items[i].icon_name);
      td_tray_menu_destroy(t->items[i].menu);
      for (uint32_t j = i + 1; j < t->count; j++) {
        t->items[j - 1] = t->items[j];
      }
      t->count--;
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

uint32_t td_tray_count(const td_tray *t) { return t != NULL ? t->count : 0; }

static const struct td_tray_item *item_at(const td_tray *t, uint32_t i) {
  if (t == NULL || i >= t->count) {
    return NULL;
  }
  return &t->items[i];
}

const char *td_tray_id_at(const td_tray *t, uint32_t i) {
  const struct td_tray_item *it = item_at(t, i);
  return it != NULL ? it->id : NULL;
}
const char *td_tray_title_at(const td_tray *t, uint32_t i) {
  const struct td_tray_item *it = item_at(t, i);
  return it != NULL ? it->title : NULL;
}
const char *td_tray_icon_at(const td_tray *t, uint32_t i) {
  const struct td_tray_item *it = item_at(t, i);
  return it != NULL ? it->icon_name : NULL;
}
int td_tray_status_at(const td_tray *t, uint32_t i) {
  const struct td_tray_item *it = item_at(t, i);
  return it != NULL ? it->status : -1;
}

int td_tray_index(const td_tray *t, const char *id) {
  if (t == NULL || id == NULL) {
    return -1;
  }
  for (uint32_t i = 0; i < t->count; i++) {
    if (strcmp(t->items[i].id, id) == 0) {
      return (int)i;
    }
  }
  return -1;
}

int td_tray_set_status(td_tray *t, const char *id, int status) {
  if (!valid_status(status)) {
    return TD_ERR_INVALID;
  }
  struct td_tray_item *it = find_item(t, id);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  it->status = status;
  return TD_OK;
}

uint32_t td_tray_count_status(const td_tray *t, int status) {
  if (t == NULL || !valid_status(status)) {
    return 0;
  }
  uint32_t n = 0;
  for (uint32_t i = 0; i < t->count; i++) {
    if (t->items[i].status == status) {
      n++;
    }
  }
  return n;
}

td_tray_menu *td_tray_item_menu(td_tray *t, const char *id) {
  struct td_tray_item *it = find_item(t, id);
  return it != NULL ? it->menu : NULL;
}

int td_tray_menu_add(td_tray *t, const char *id, const char *label, int kind) {
  return td_tray_menu_add_full(t, id, label, kind, -1, 0, -1);
}

int td_tray_menu_add_id(td_tray *t, const char *id, const char *label, int kind,
                        int32_t menu_id) {
  return td_tray_menu_add_full(t, id, label, kind, menu_id, 0, -1);
}

int td_tray_menu_add_full(td_tray *t, const char *id, const char *label,
                          int kind, int32_t menu_id, int toggle_type,
                          int toggle_state) {
  struct td_tray_item *it = find_item(t, id);
  if (it == NULL) {
    return TD_ERR_NOTFOUND;
  }
  if (it->menu == NULL) {
    it->menu = td_tray_menu_create();
    if (it->menu == NULL) {
      return TD_ERR_NOMEM;
    }
  }
  return td_tray_menu_append_full(it->menu, label, kind, menu_id, toggle_type,
                                  toggle_state);
}

const char *td_tray_activate(const td_tray *t, uint32_t i) {
  const struct td_tray_item *it = item_at(t, i);
  return it != NULL ? it->id : NULL;
}

int td_tray_context_menu(const td_tray *t, uint32_t i, td_tray_menu *menu) {
  if (t == NULL || menu == NULL) {
    return TD_ERR_INVALID;
  }
  if (i >= t->count) {
    return TD_ERR_NOTFOUND;
  }
  /* Clear the output menu. */
  for (uint32_t k = 0; k < menu->count; k++) {
    free(menu->items[k].label);
  }
  menu->count = 0;

  const struct td_tray_item *it = &t->items[i];
  if (it->menu != NULL) {
    for (uint32_t k = 0; k < it->menu->count; k++) {
      int rc = td_tray_menu_append_full(menu, it->menu->items[k].label,
                                        it->menu->items[k].kind,
                                        it->menu->items[k].menu_id,
                                        it->menu->items[k].toggle_type,
                                        it->menu->items[k].toggle_state);
      if (rc != TD_OK) {
        return rc;
      }
    }
  }
  return td_tray_menu_append(menu, TD_TRAY_CLOSE_LABEL, TD_TRAY_ENTRY_NORMAL);
}
