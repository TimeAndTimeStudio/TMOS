/* td-transition.c — workspace-switch transition model (phase M3).
 *
 * A pure animation clock over an injected monotonic time base: a switch between
 * workspaces runs for a fixed duration and reports a 0..1000 progress, from
 * which the compositor derives slide offsets or cross-fade alphas.  No display
 * needed, so it is unit-testable offline.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

struct td_transition {
  int kind;
  int active;
  uint64_t start_ns;
  uint64_t duration_ns;
};

td_transition *td_transition_create(void) {
  return calloc(1, sizeof(td_transition));
}

void td_transition_destroy(td_transition *t) { free(t); }

int td_transition_start(td_transition *t, td_transition_kind kind,
                        uint64_t now_ns, uint64_t duration_ns) {
  if (t == NULL || kind <= TD_TRANSITION_NONE ||
      kind > TD_TRANSITION_SLIDE_RIGHT) {
    return TD_ERR_INVALID;
  }
  if (duration_ns == 0) {
    /* No duration = instant; leave the model idle. */
    t->kind = TD_TRANSITION_NONE;
    t->active = 0;
    return TD_OK;
  }
  t->kind = kind;
  t->start_ns = now_ns;
  t->duration_ns = duration_ns;
  t->active = 1;
  return TD_OK;
}

int td_transition_stop(td_transition *t) {
  if (t == NULL) {
    return TD_ERR_INVALID;
  }
  t->kind = TD_TRANSITION_NONE;
  t->active = 0;
  return TD_OK;
}

int td_transition_kind_of(const td_transition *t) {
  return t != NULL ? t->kind : TD_TRANSITION_NONE;
}

int td_transition_active(const td_transition *t) {
  return t != NULL && t->active;
}

int td_transition_progress(td_transition *t, uint64_t now_ns,
                           uint32_t *permille) {
  if (t == NULL || permille == NULL) {
    return TD_ERR_INVALID;
  }
  if (!t->active || t->kind == TD_TRANSITION_NONE) {
    *permille = 0;
    return 0;
  }
  if (now_ns <= t->start_ns) {
    *permille = 0;
    return 1;
  }
  uint64_t elapsed = now_ns - t->start_ns;
  if (elapsed >= t->duration_ns) {
    *permille = 1000;
    t->active = 0;
    t->kind = TD_TRANSITION_NONE; /* finished */
    return 0;
  }
  *permille = (uint32_t)(elapsed * 1000u / t->duration_ns);
  return 1;
}

void td_transition_slide_offsets(td_transition_kind kind, uint32_t permille,
                                 int32_t width, int32_t *outgoing_x,
                                 int32_t *incoming_x) {
  if (permille > 1000) {
    permille = 1000;
  }
  switch (kind) {
  case TD_TRANSITION_SLIDE_LEFT:
    /* Incoming enters from the right, outgoing exits to the left. */
    if (incoming_x != NULL) {
      *incoming_x = (int32_t)((int64_t)width * (1000 - permille) / 1000);
    }
    if (outgoing_x != NULL) {
      *outgoing_x = -(int32_t)((int64_t)width * permille / 1000);
    }
    return;
  case TD_TRANSITION_SLIDE_RIGHT:
    /* Incoming enters from the left, outgoing exits to the right. */
    if (incoming_x != NULL) {
      *incoming_x = -(int32_t)((int64_t)width * (1000 - permille) / 1000);
    }
    if (outgoing_x != NULL) {
      *outgoing_x = (int32_t)((int64_t)width * permille / 1000);
    }
    return;
  default:
    if (outgoing_x != NULL) {
      *outgoing_x = 0;
    }
    if (incoming_x != NULL) {
      *incoming_x = 0;
    }
    return;
  }
}

void td_transition_fade_alphas(uint32_t permille, uint8_t *outgoing_a,
                               uint8_t *incoming_a) {
  if (permille > 1000) {
    permille = 1000;
  }
  if (incoming_a != NULL) {
    *incoming_a = (uint8_t)(permille * 255u / 1000u);
  }
  if (outgoing_a != NULL) {
    *outgoing_a = (uint8_t)((1000 - permille) * 255u / 1000u);
  }
}
