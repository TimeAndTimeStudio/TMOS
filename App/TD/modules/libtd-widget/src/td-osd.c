/* td-osd.c — volume/brightness OSD state (phase M4, plan 4.6).
 *
 * A small pure model for the on-screen display shown briefly after a volume or
 * brightness change and auto-hidden after a delay.  The shell draws it with the
 * "apps" theme; this file only tracks kind/level/visibility and the timeout.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

#define OSD_DEFAULT_DELAY_NS 2000000000ULL /* 2 s */
#define OSD_DEFAULT_VOLUME 50
#define OSD_DEFAULT_BRIGHTNESS 70

struct td_osd {
  int visible;
  td_osd_kind kind;   /* last shown */
  int level[TD_OSD_KIND_COUNT];
  uint64_t shown_at;  /* ns when last shown */
  uint64_t delay_ns;
};

static int osd_kind_valid(td_osd_kind kind) {
  return kind >= 0 && kind < TD_OSD_KIND_COUNT;
}

static int clamp_level(int v) {
  if (v < 0) {
    return 0;
  }
  if (v > 100) {
    return 100;
  }
  return v;
}

td_osd *td_osd_create(void) {
  td_osd *o = calloc(1, sizeof(*o));
  if (o == NULL) {
    return NULL;
  }
  o->visible = 0;
  o->kind = TD_OSD_VOLUME;
  o->level[TD_OSD_VOLUME] = OSD_DEFAULT_VOLUME;
  o->level[TD_OSD_BRIGHTNESS] = OSD_DEFAULT_BRIGHTNESS;
  o->shown_at = 0;
  o->delay_ns = OSD_DEFAULT_DELAY_NS;
  return o;
}

void td_osd_destroy(td_osd *o) { free(o); }

int td_osd_show(td_osd *o, td_osd_kind kind, int level, uint64_t now_ns) {
  if (o == NULL || !osd_kind_valid(kind)) {
    return TD_ERR_INVALID;
  }
  o->level[kind] = clamp_level(level);
  o->kind = kind;
  o->visible = 1;
  o->shown_at = now_ns;
  return TD_OK;
}

int td_osd_step(td_osd *o, td_osd_kind kind, int delta, uint64_t now_ns) {
  if (o == NULL || !osd_kind_valid(kind)) {
    return TD_ERR_INVALID;
  }
  int next = clamp_level(o->level[kind] + delta);
  o->level[kind] = next;
  o->kind = kind;
  o->visible = 1;
  o->shown_at = now_ns;
  return next;
}

int td_osd_hide(td_osd *o) {
  if (o == NULL) {
    return TD_ERR_INVALID;
  }
  o->visible = 0;
  return TD_OK;
}

int td_osd_visible(const td_osd *o) { return o != NULL && o->visible; }

td_osd_kind td_osd_kind_of(const td_osd *o) {
  return o != NULL ? o->kind : TD_OSD_VOLUME;
}

int td_osd_level(const td_osd *o) {
  return o != NULL ? o->level[o->kind] : -1;
}

int td_osd_level_of(const td_osd *o, td_osd_kind kind) {
  if (o == NULL || !osd_kind_valid(kind)) {
    return -1;
  }
  return o->level[kind];
}

int td_osd_set_delay(td_osd *o, uint64_t delay_ns) {
  if (o == NULL) {
    return TD_ERR_INVALID;
  }
  o->delay_ns = delay_ns;
  return TD_OK;
}

uint64_t td_osd_delay(const td_osd *o) {
  return o != NULL ? o->delay_ns : 0;
}

int td_osd_tick(td_osd *o, uint64_t now_ns) {
  if (o == NULL) {
    return TD_ERR_INVALID;
  }
  if (o->visible && now_ns >= o->shown_at &&
      (now_ns - o->shown_at) >= o->delay_ns) {
    o->visible = 0;
  }
  return TD_OK;
}

static const char *const k_osd_names[TD_OSD_KIND_COUNT] = {
    "volume",
    "brightness",
};

const char *td_osd_kind_name(td_osd_kind kind) {
  if (!osd_kind_valid(kind)) {
    return NULL;
  }
  return k_osd_names[kind];
}
