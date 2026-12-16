/* td-monitor.c — monitor layout model (phase M3, multi-monitor + hotplug).
 *
 * A pure model of the connected monitors: each has an id, a rectangle in the
 * global coordinate space, and an integer scale.  The compositor feeds hotplug
 * events into this set and uses it to route a node or pointer to the right
 * output.  No DRM/rendering dependency, so it is unit-testable offline.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

#define TD_MONITOR_MAX 8

struct td_monitor_set {
  int count;
  td_monitor_info monitors[TD_MONITOR_MAX];
};

static int style_ok(const td_monitor_info *m) {
  return m != NULL && m->scale >= 1 && m->geometry.w > 0 && m->geometry.h > 0;
}

td_monitor_set *td_monitor_set_create(void) {
  td_monitor_set *s = calloc(1, sizeof(*s));
  return s;
}

void td_monitor_set_destroy(td_monitor_set *s) { free(s); }

int td_monitor_count(const td_monitor_set *s) { return s != NULL ? s->count : 0; }

int td_monitor_get(const td_monitor_set *s, int index, td_monitor_info *out) {
  if (s == NULL || out == NULL || index < 0 || index >= s->count) {
    return TD_ERR_INVALID;
  }
  *out = s->monitors[index];
  return TD_OK;
}

int td_monitor_find(const td_monitor_set *s, uint32_t id, td_monitor_info *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < s->count; i++) {
    if (s->monitors[i].id == id) {
      *out = s->monitors[i];
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_monitor_add(td_monitor_set *s, uint32_t id, int32_t x, int32_t y,
                   int32_t w, int32_t h, uint32_t scale) {
  if (s == NULL || scale == 0 || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  td_monitor_info m;
  m.id = id;
  m.geometry.x = x;
  m.geometry.y = y;
  m.geometry.w = w;
  m.geometry.h = h;
  m.scale = scale;
  /* A re-add of a known id updates it in place (hotplug re-enumeration). */
  for (int i = 0; i < s->count; i++) {
    if (s->monitors[i].id == id) {
      s->monitors[i] = m;
      return TD_OK;
    }
  }
  if (s->count >= TD_MONITOR_MAX) {
    return TD_ERR_NOMEM;
  }
  s->monitors[s->count++] = m;
  return TD_OK;
}

int td_monitor_remove(td_monitor_set *s, uint32_t id) {
  if (s == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < s->count; i++) {
    if (s->monitors[i].id == id) {
      /* Preserve order; shift the tail down. */
      for (int j = i; j + 1 < s->count; j++) {
        s->monitors[j] = s->monitors[j + 1];
      }
      s->count--;
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_monitor_at(const td_monitor_set *s, int32_t x, int32_t y,
                  td_monitor_info *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (int i = 0; i < s->count; i++) {
    const td_rect *g = &s->monitors[i].geometry;
    if (x >= g->x && y >= g->y && x < g->x + g->w && y < g->y + g->h) {
      *out = s->monitors[i];
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

int td_monitor_to_local(const td_monitor_info *m, int32_t x, int32_t y,
                        int32_t *lx, int32_t *ly) {
  if (m == NULL || lx == NULL || ly == NULL || !style_ok(m)) {
    return TD_ERR_INVALID;
  }
  *lx = x - m->geometry.x;
  *ly = y - m->geometry.y;
  return TD_OK;
}
