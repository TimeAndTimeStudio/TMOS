/* td-greeter.c — greeter user list (phase M6, plan 4.6.4).
 *
 * The login screen shows a list of users (100px rows, 110px chips, 38px names),
 * one selected.  This is the pure user-list model + selection: no auth, no UI.
 * Pure and testable.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_user {
  char *username;
  char *display_name;
  char *avatar;
};

struct td_greeter {
  struct td_user *items;
  uint32_t count;
  uint32_t cap;
  int selected; /* -1 = none */
};

td_greeter *td_greeter_create(void) {
  td_greeter *g = calloc(1, sizeof(*g));
  if (g == NULL) {
    return NULL;
  }
  g->selected = -1;
  return g;
}

static void user_free(struct td_user *u) {
  free(u->username);
  free(u->display_name);
  free(u->avatar);
}

void td_greeter_destroy(td_greeter *g) {
  if (g == NULL) {
    return;
  }
  for (uint32_t i = 0; i < g->count; i++) {
    user_free(&g->items[i]);
  }
  free(g->items);
  free(g);
}

static char *dup_or_empty(const char *s) {
  const char *use = (s != NULL) ? s : "";
  size_t n = strlen(use);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, use, n + 1);
  }
  return copy;
}

int td_greeter_add_user(td_greeter *g, const char *username,
                        const char *display_name, const char *avatar) {
  if (g == NULL || username == NULL || username[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char *nu = dup_or_empty(username);
  char *nd = dup_or_empty(display_name);
  char *na = dup_or_empty(avatar);
  if (nu == NULL || nd == NULL || na == NULL) {
    free(nu);
    free(nd);
    free(na);
    return TD_ERR_NOMEM;
  }

  /* Replace an existing user with the same name (keeping its position). */
  for (uint32_t i = 0; i < g->count; i++) {
    if (strcmp(g->items[i].username, username) == 0) {
      user_free(&g->items[i]);
      g->items[i].username = nu;
      g->items[i].display_name = nd;
      g->items[i].avatar = na;
      return TD_OK;
    }
  }

  if (g->count == g->cap) {
    uint32_t ncap = g->cap == 0 ? 8 : g->cap * 2;
    struct td_user *ni = realloc(g->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      free(nu);
      free(nd);
      free(na);
      return TD_ERR_NOMEM;
    }
    g->items = ni;
    g->cap = ncap;
  }
  g->items[g->count].username = nu;
  g->items[g->count].display_name = nd;
  g->items[g->count].avatar = na;
  g->count++;
  return TD_OK;
}

uint32_t td_greeter_count(const td_greeter *g) { return g != NULL ? g->count : 0; }

static const char *field_at(const td_greeter *g, uint32_t i, int which) {
  if (g == NULL || i >= g->count) {
    return NULL;
  }
  switch (which) {
  case 0:
    return g->items[i].username;
  case 1:
    return g->items[i].display_name;
  default:
    return g->items[i].avatar;
  }
}

const char *td_greeter_username_at(const td_greeter *g, uint32_t i) {
  return field_at(g, i, 0);
}
const char *td_greeter_display_at(const td_greeter *g, uint32_t i) {
  return field_at(g, i, 1);
}
const char *td_greeter_avatar_at(const td_greeter *g, uint32_t i) {
  return field_at(g, i, 2);
}

const char *td_greeter_label_at(const td_greeter *g, uint32_t i) {
  if (g == NULL || i >= g->count) {
    return NULL;
  }
  const char *d = g->items[i].display_name;
  return (d != NULL && d[0] != '\0') ? d : g->items[i].username;
}

int td_greeter_selected(const td_greeter *g) {
  return g != NULL ? g->selected : -1;
}

int td_greeter_select(td_greeter *g, uint32_t i) {
  if (g == NULL) {
    return TD_ERR_INVALID;
  }
  if (i >= g->count) {
    return TD_ERR_NOTFOUND;
  }
  g->selected = (int)i;
  return TD_OK;
}
