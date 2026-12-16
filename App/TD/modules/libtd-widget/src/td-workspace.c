/* td-workspace.c — libtd-widget workspace model (phase M3).
 *
 * A workspace set is a fixed array of workspaces, each an ordered list of scene
 * nodes.  Exactly one workspace is active; assigning a node to a workspace and
 * switching workspaces drive node visibility (and therefore damage) so the
 * compositor only redraws the nodes that actually changed.
 *
 * The set does not own the nodes: unassign before removing a node from its
 * scene so the set never holds a dangling pointer.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

#define TD_WS_MAX 64

struct td_ws {
  td_scene_node **nodes;
  size_t len;
  size_t cap;
};

struct td_workspace_set {
  struct td_ws *ws;
  int count;
  int active;
};

static int ws_valid(const td_workspace_set *s, int index) {
  return s != NULL && index >= 0 && index < s->count;
}

static int ws_reserve(struct td_ws *w, size_t need) {
  if (need <= w->cap) {
    return TD_OK;
  }
  size_t cap = w->cap ? w->cap : 4;
  while (cap < need) {
    cap *= 2;
  }
  td_scene_node **p = realloc(w->nodes, cap * sizeof(*p));
  if (p == NULL) {
    return TD_ERR_NOMEM;
  }
  w->nodes = p;
  w->cap = cap;
  return TD_OK;
}

/* Remove n from w (if present), preserving order.  Returns 1 if removed. */
static int ws_remove(struct td_ws *w, const td_scene_node *n) {
  for (size_t i = 0; i < w->len; i++) {
    if (w->nodes[i] == n) {
      for (size_t j = i; j + 1 < w->len; j++) {
        w->nodes[j] = w->nodes[j + 1];
      }
      w->len--;
      return 1;
    }
  }
  return 0;
}

static int find_ws(const td_workspace_set *s, const td_scene_node *n) {
  for (int i = 0; i < s->count; i++) {
    for (size_t j = 0; j < s->ws[i].len; j++) {
      if (s->ws[i].nodes[j] == n) {
        return i;
      }
    }
  }
  return -1;
}

/* Apply a visibility without redundant damage. */
static void ws_apply_visible(td_scene_node *n, int visible) {
  td_scene_node_info info;
  if (td_scene_node_get_info(n, &info) != TD_OK) {
    return;
  }
  if (info.visible != (visible ? 1 : 0)) {
    td_scene_node_set_visible(n, visible);
  }
}

td_workspace_set *td_workspace_set_create(int count) {
  if (count < 1 || count > TD_WS_MAX) {
    return NULL;
  }
  td_workspace_set *s = calloc(1, sizeof(*s));
  if (s == NULL) {
    return NULL;
  }
  s->ws = calloc((size_t)count, sizeof(*s->ws));
  if (s->ws == NULL) {
    free(s);
    return NULL;
  }
  s->count = count;
  s->active = 0;
  return s;
}

void td_workspace_set_destroy(td_workspace_set *s) {
  if (s == NULL) {
    return;
  }
  for (int i = 0; i < s->count; i++) {
    free(s->ws[i].nodes);
  }
  free(s->ws);
  free(s);
}

int td_workspace_count(const td_workspace_set *s) {
  return s != NULL ? s->count : 0;
}

int td_workspace_active(const td_workspace_set *s) {
  return s != NULL ? s->active : -1;
}

int td_workspace_switch(td_workspace_set *s, int index) {
  if (!ws_valid(s, index)) {
    return TD_ERR_INVALID;
  }
  if (index == s->active) {
    return TD_OK;
  }
  for (int i = 0; i < s->count; i++) {
    struct td_ws *w = &s->ws[i];
    for (size_t j = 0; j < w->len; j++) {
      ws_apply_visible(w->nodes[j], i == index);
    }
  }
  s->active = index;
  return TD_OK;
}

int td_workspace_assign(td_workspace_set *s, int index, td_scene_node *n) {
  if (!ws_valid(s, index) || n == NULL) {
    return TD_ERR_INVALID;
  }
  int old = find_ws(s, n);
  if (old >= 0) {
    ws_remove(&s->ws[old], n);
  }
  if (ws_reserve(&s->ws[index], s->ws[index].len + 1) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  s->ws[index].nodes[s->ws[index].len++] = n;
  ws_apply_visible(n, index == s->active);
  return TD_OK;
}

int td_workspace_unassign(td_workspace_set *s, td_scene_node *n) {
  if (s == NULL || n == NULL) {
    return TD_ERR_INVALID;
  }
  int idx = find_ws(s, n);
  if (idx < 0) {
    return TD_ERR_NOTFOUND;
  }
  ws_remove(&s->ws[idx], n);
  return TD_OK;
}

int td_workspace_of(const td_workspace_set *s, const td_scene_node *n) {
  if (s == NULL || n == NULL) {
    return -1;
  }
  return find_ws(s, n);
}

uint64_t td_workspace_node_count(const td_workspace_set *s, int index) {
  if (!ws_valid(s, index)) {
    return 0;
  }
  return (uint64_t)s->ws[index].len;
}
