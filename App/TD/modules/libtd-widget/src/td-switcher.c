/* td-switcher.c — alt-tab switcher model (phase M3).
 *
 * The switcher snapshots the WM's most-recently-used stack when a session
 * begins, lets the caller step through it, and focuses the chosen window on
 * commit.  It is pure state over the WM: no scene mutation until commit, so it
 * is unit-testable offline.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

#define TD_SWITCHER_MAX 32

struct td_switcher {
  td_wm *wm; /* not owned */
  td_scene_node *items[TD_SWITCHER_MAX];
  int count;
  int selection;
  int active;
};

td_switcher *td_switcher_create(td_wm *wm) {
  if (wm == NULL) {
    return NULL;
  }
  td_switcher *s = calloc(1, sizeof(*s));
  if (s != NULL) {
    s->wm = wm;
  }
  return s;
}

void td_switcher_destroy(td_switcher *s) { free(s); }

int td_switcher_begin(td_switcher *s) {
  if (s == NULL || s->wm == NULL) {
    return TD_ERR_INVALID;
  }
  uint64_t total = td_wm_stack_count(s->wm);
  s->count = 0;
  for (uint64_t i = 0; i < total && s->count < TD_SWITCHER_MAX; i++) {
    td_scene_node *n = td_wm_stack_at(s->wm, i);
    if (n != NULL) {
      s->items[s->count++] = n;
    }
  }
  if (s->count == 0) {
    s->active = 0;
    return TD_ERR_NOTFOUND;
  }
  /* Start on the previously-focused window so one step toggles back. */
  s->selection = s->count >= 2 ? 1 : 0;
  s->active = 1;
  return TD_OK;
}

int td_switcher_next(td_switcher *s) {
  if (s == NULL || !s->active) {
    return TD_ERR_INVALID;
  }
  s->selection = (s->selection + 1) % s->count;
  return TD_OK;
}

int td_switcher_prev(td_switcher *s) {
  if (s == NULL || !s->active) {
    return TD_ERR_INVALID;
  }
  s->selection = (s->selection - 1 + s->count) % s->count;
  return TD_OK;
}

int td_switcher_count(const td_switcher *s) {
  return (s != NULL && s->active) ? s->count : 0;
}

td_scene_node *td_switcher_at(const td_switcher *s, int index) {
  if (s == NULL || !s->active || index < 0 || index >= s->count) {
    return NULL;
  }
  return s->items[index];
}

int td_switcher_selection(const td_switcher *s) {
  return (s != NULL && s->active) ? s->selection : -1;
}

td_scene_node *td_switcher_selected(const td_switcher *s) {
  return td_switcher_at(s, td_switcher_selection(s));
}

int td_switcher_is_active(const td_switcher *s) {
  return s != NULL && s->active;
}

td_scene_node *td_switcher_commit(td_switcher *s) {
  if (s == NULL || !s->active) {
    return NULL;
  }
  td_scene_node *n = td_switcher_selected(s);
  s->active = 0;
  s->count = 0;
  if (n != NULL) {
    td_wm_focus(s->wm, n);
  }
  return n;
}

void td_switcher_cancel(td_switcher *s) {
  if (s == NULL) {
    return;
  }
  s->active = 0;
  s->count = 0;
}
