/* td-polkit.c — polkit authentication agent + prompt model (plan 4.6.6).
 *
 * The prompt is square-cornered in the "apps" tone: radius 0, a 20em password
 * field with centred square dots and no caret (and no solid scrim behind the
 * dialog).  The agent queues authentication requests and answers them one at a
 * time (front of the queue).  This is the pure model: no D-Bus, no PAM, no UI.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

td_polkit_style td_polkit_prompt_style(void) {
  td_polkit_style s;
  s.radius = 0; /* square */
  s.field_em = TD_POLKIT_FIELD_EM;
  s.caret = 0;  /* no caret */
  s.scrim = 0;  /* no solid scrim */
  return s;
}

int32_t td_polkit_field_width(int32_t em_px) {
  if (em_px < 1) {
    return 0;
  }
  return (int32_t)TD_POLKIT_FIELD_EM * em_px;
}

int td_polkit_dots(int32_t field_w, int32_t dot_px, int32_t gap_px, uint32_t len,
                   uint32_t *count, int32_t *offset_x) {
  if (count == NULL || offset_x == NULL || dot_px < 1 || gap_px < 0 ||
      field_w < 0) {
    return TD_ERR_INVALID;
  }
  uint32_t capacity =
      field_w >= dot_px ? (uint32_t)((field_w + gap_px) / (dot_px + gap_px)) : 0;
  uint32_t n = len < capacity ? len : capacity;
  *count = n;
  if (n == 0) {
    *offset_x = 0;
    return TD_OK;
  }
  int32_t span = (int32_t)n * dot_px + (int32_t)(n - 1) * gap_px;
  *offset_x = (field_w - span) / 2;
  return TD_OK;
}

struct td_polkit_request {
  uint32_t id;
  char *action_id;
  char *message;
  char *cookie;
};

struct td_polkit_agent {
  struct td_polkit_request *items;
  uint32_t count;
  uint32_t cap;
};

td_polkit_agent *td_polkit_agent_create(void) {
  return calloc(1, sizeof(td_polkit_agent));
}

void td_polkit_agent_destroy(td_polkit_agent *a) {
  if (a == NULL) {
    return;
  }
  for (uint32_t i = 0; i < a->count; i++) {
    free(a->items[i].action_id);
    free(a->items[i].message);
    free(a->items[i].cookie);
  }
  free(a->items);
  free(a);
}

static char *dup_or_empty(const char *s) {
  if (s == NULL) {
    s = "";
  }
  size_t n = strlen(s);
  char *copy = malloc(n + 1);
  if (copy != NULL) {
    memcpy(copy, s, n + 1);
  }
  return copy;
}

int td_polkit_agent_request(td_polkit_agent *a, uint32_t id,
                            const char *action_id, const char *message,
                            const char *cookie) {
  if (a == NULL || action_id == NULL || action_id[0] == '\0' || message == NULL ||
      message[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char *na = dup_or_empty(action_id);
  char *nm = dup_or_empty(message);
  char *nc = dup_or_empty(cookie);
  if (na == NULL || nm == NULL || nc == NULL) {
    free(na);
    free(nm);
    free(nc);
    return TD_ERR_NOMEM;
  }

  for (uint32_t i = 0; i < a->count; i++) {
    if (a->items[i].id == id) {
      free(a->items[i].action_id);
      free(a->items[i].message);
      free(a->items[i].cookie);
      a->items[i].action_id = na;
      a->items[i].message = nm;
      a->items[i].cookie = nc;
      return TD_OK;
    }
  }

  if (a->count == a->cap) {
    uint32_t ncap = a->cap == 0 ? 4 : a->cap * 2;
    struct td_polkit_request *ni = realloc(a->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      free(na);
      free(nm);
      free(nc);
      return TD_ERR_NOMEM;
    }
    a->items = ni;
    a->cap = ncap;
  }
  a->items[a->count].id = id;
  a->items[a->count].action_id = na;
  a->items[a->count].message = nm;
  a->items[a->count].cookie = nc;
  a->count++;
  return TD_OK;
}

uint32_t td_polkit_agent_pending(const td_polkit_agent *a) {
  return a != NULL ? a->count : 0;
}

int td_polkit_agent_active(const td_polkit_agent *a) {
  if (a == NULL || a->count == 0) {
    return -1;
  }
  return (int)a->items[0].id;
}

static const struct td_polkit_request *find(const td_polkit_agent *a,
                                            uint32_t id) {
  if (a == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < a->count; i++) {
    if (a->items[i].id == id) {
      return &a->items[i];
    }
  }
  return NULL;
}

const char *td_polkit_agent_action(const td_polkit_agent *a, uint32_t id) {
  const struct td_polkit_request *r = find(a, id);
  return r != NULL ? r->action_id : NULL;
}
const char *td_polkit_agent_message(const td_polkit_agent *a, uint32_t id) {
  const struct td_polkit_request *r = find(a, id);
  return r != NULL ? r->message : NULL;
}
const char *td_polkit_agent_cookie(const td_polkit_agent *a, uint32_t id) {
  const struct td_polkit_request *r = find(a, id);
  return r != NULL ? r->cookie : NULL;
}

int td_polkit_agent_answer(td_polkit_agent *a, int result) {
  if (a == NULL || result < TD_POLKIT_AUTHENTICATE || result > TD_POLKIT_CANCEL) {
    return -1;
  }
  if (a->count == 0) {
    return -1;
  }
  int id = (int)a->items[0].id;
  free(a->items[0].action_id);
  free(a->items[0].message);
  free(a->items[0].cookie);
  for (uint32_t i = 0; i + 1 < a->count; i++) {
    a->items[i] = a->items[i + 1];
  }
  a->count--;
  return id;
}
