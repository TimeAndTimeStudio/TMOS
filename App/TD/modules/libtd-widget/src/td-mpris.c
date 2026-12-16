/* td-mpris.c — MPRIS media-player model (phase M7).
 *
 * The panel shows the active media player's track and controls it (play/pause/
 * next/prev).  This is the pure model the MPRIS D-Bus client (org.mpris.
 * MediaPlayer2.Player) will feed: metadata, playback status, loop/shuffle,
 * position/volume and capability-gated controls.  No I/O here so it is
 * fixture-testable.
 */
#include "td-widget.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-error.h"

/* --- status / loop names --- */

const char *td_mpris_status_name(int status) {
  switch (status) {
  case TD_MPRIS_STOPPED:
    return "stopped";
  case TD_MPRIS_PAUSED:
    return "paused";
  case TD_MPRIS_PLAYING:
    return "playing";
  default:
    return NULL;
  }
}

const char *td_mpris_loop_name(int loop) {
  switch (loop) {
  case TD_MPRIS_LOOP_NONE:
    return "none";
  case TD_MPRIS_LOOP_TRACK:
    return "track";
  case TD_MPRIS_LOOP_PLAYLIST:
    return "playlist";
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

int td_mpris_status_parse(const char *code, int *out) {
  if (code == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (ci_eq(code, "stopped")) {
    *out = TD_MPRIS_STOPPED;
    return TD_OK;
  }
  if (ci_eq(code, "paused")) {
    *out = TD_MPRIS_PAUSED;
    return TD_OK;
  }
  if (ci_eq(code, "playing")) {
    *out = TD_MPRIS_PLAYING;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

int td_mpris_loop_parse(const char *code, int *out) {
  if (code == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (ci_eq(code, "none")) {
    *out = TD_MPRIS_LOOP_NONE;
    return TD_OK;
  }
  if (ci_eq(code, "track")) {
    *out = TD_MPRIS_LOOP_TRACK;
    return TD_OK;
  }
  if (ci_eq(code, "playlist")) {
    *out = TD_MPRIS_LOOP_PLAYLIST;
    return TD_OK;
  }
  return TD_ERR_INVALID;
}

/* --- player --- */

struct td_mpris_player {
  char *name;
  char *title;
  char *album;
  char *artists[TD_MPRIS_MAX_ARTISTS];
  uint32_t artist_count;

  int status;
  int loop;
  int shuffle;

  int64_t position_us;
  int64_t length_us; /* -1 unknown */
  int volume_pct;

  int caps[TD_MPRIS_CAP_COUNT];
};

td_mpris_player *td_mpris_player_create(void) {
  td_mpris_player *p = calloc(1, sizeof(*p));
  if (p == NULL) {
    return NULL;
  }
  p->status = TD_MPRIS_STOPPED;
  p->loop = TD_MPRIS_LOOP_NONE;
  p->volume_pct = TD_MPRIS_VOLUME_MAX;
  p->length_us = -1;
  for (int i = 0; i < TD_MPRIS_CAP_COUNT; i++) {
    p->caps[i] = 1;
  }
  return p;
}

static void free_str(char **slot) {
  free(*slot);
  *slot = NULL;
}

void td_mpris_player_destroy(td_mpris_player *p) {
  if (p == NULL) {
    return;
  }
  free(p->name);
  free(p->title);
  free(p->album);
  for (uint32_t i = 0; i < p->artist_count; i++) {
    free(p->artists[i]);
  }
  free(p);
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

int td_mpris_player_set_name(td_mpris_player *p, const char *name) {
  if (p == NULL || name == NULL || name[0] == '\0') {
    return TD_ERR_INVALID;
  }
  char *copy = dup_or_empty(name);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  free(p->name);
  p->name = copy;
  return TD_OK;
}

const char *td_mpris_player_name(const td_mpris_player *p) {
  if (p == NULL) {
    return NULL;
  }
  return p->name != NULL ? p->name : "";
}

int td_mpris_player_set_title(td_mpris_player *p, const char *title) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  char *copy = dup_or_empty(title);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  free_str(&p->title);
  p->title = copy;
  return TD_OK;
}

int td_mpris_player_set_album(td_mpris_player *p, const char *album) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  char *copy = dup_or_empty(album);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  free_str(&p->album);
  p->album = copy;
  return TD_OK;
}

const char *td_mpris_player_title(const td_mpris_player *p) {
  if (p == NULL) {
    return NULL;
  }
  return p->title != NULL ? p->title : "";
}

const char *td_mpris_player_album(const td_mpris_player *p) {
  if (p == NULL) {
    return NULL;
  }
  return p->album != NULL ? p->album : "";
}

int td_mpris_player_add_artist(td_mpris_player *p, const char *artist) {
  if (p == NULL || artist == NULL || artist[0] == '\0') {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < p->artist_count; i++) {
    if (strcmp(p->artists[i], artist) == 0) {
      return TD_OK; /* duplicate ignored */
    }
  }
  if (p->artist_count >= TD_MPRIS_MAX_ARTISTS) {
    return TD_ERR_BUSY;
  }
  char *copy = dup_or_empty(artist);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  p->artists[p->artist_count++] = copy;
  return TD_OK;
}

uint32_t td_mpris_player_artist_count(const td_mpris_player *p) {
  return p != NULL ? p->artist_count : 0;
}

const char *td_mpris_player_artist(const td_mpris_player *p, uint32_t i) {
  if (p == NULL || i >= p->artist_count) {
    return NULL;
  }
  return p->artists[i];
}

int td_mpris_player_set_status(td_mpris_player *p, int status) {
  if (p == NULL || td_mpris_status_name(status) == NULL) {
    return TD_ERR_INVALID;
  }
  p->status = status;
  return TD_OK;
}

int td_mpris_player_status(const td_mpris_player *p) {
  return p != NULL ? p->status : -1;
}

int td_mpris_player_set_loop(td_mpris_player *p, int loop) {
  if (p == NULL || td_mpris_loop_name(loop) == NULL) {
    return TD_ERR_INVALID;
  }
  p->loop = loop;
  return TD_OK;
}

int td_mpris_player_loop(const td_mpris_player *p) {
  return p != NULL ? p->loop : -1;
}

int td_mpris_player_set_shuffle(td_mpris_player *p, int on) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  p->shuffle = on != 0 ? 1 : 0;
  return TD_OK;
}

int td_mpris_player_shuffle(const td_mpris_player *p) {
  return p != NULL ? p->shuffle : -1;
}

int td_mpris_player_set_position(td_mpris_player *p, int64_t us) {
  if (p == NULL || us < 0) {
    return TD_ERR_INVALID;
  }
  p->position_us = us;
  return TD_OK;
}

int64_t td_mpris_player_position(const td_mpris_player *p) {
  return p != NULL ? p->position_us : -1;
}

int td_mpris_player_set_length(td_mpris_player *p, int64_t us) {
  if (p == NULL || us < -1) {
    return TD_ERR_INVALID;
  }
  p->length_us = us;
  return TD_OK;
}

int64_t td_mpris_player_length(const td_mpris_player *p) {
  return p != NULL ? p->length_us : -1;
}

int td_mpris_player_tick(td_mpris_player *p, int64_t delta_us) {
  if (p == NULL || delta_us < 0) {
    return TD_ERR_INVALID;
  }
  if (p->status != TD_MPRIS_PLAYING) {
    return TD_OK; /* paused/stopped: the position does not advance */
  }
  int64_t pos = p->position_us + delta_us;
  if (p->length_us > 0 && pos >= p->length_us) {
    p->position_us = p->length_us;
    p->status = TD_MPRIS_STOPPED; /* end of track */
    return TD_OK;
  }
  p->position_us = pos;
  return TD_OK;
}

int td_mpris_player_set_volume(td_mpris_player *p, int pct) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (pct < 0) {
    pct = 0;
  }
  if (pct > TD_MPRIS_VOLUME_MAX) {
    pct = TD_MPRIS_VOLUME_MAX;
  }
  p->volume_pct = pct;
  return TD_OK;
}

int td_mpris_player_volume(const td_mpris_player *p) {
  return p != NULL ? p->volume_pct : -1;
}

int td_mpris_player_set_cap(td_mpris_player *p, int cap, int on) {
  if (p == NULL || cap < 0 || cap >= TD_MPRIS_CAP_COUNT) {
    return TD_ERR_INVALID;
  }
  p->caps[cap] = on != 0 ? 1 : 0;
  return TD_OK;
}

int td_mpris_player_cap(const td_mpris_player *p, int cap) {
  if (p == NULL || cap < 0 || cap >= TD_MPRIS_CAP_COUNT) {
    return -1;
  }
  return p->caps[cap];
}

/* A control is allowed only when the player is named, control is enabled, and
 * the specific capability is on. */
static int can_control(const td_mpris_player *p, int cap) {
  if (p->name == NULL || p->name[0] == '\0') {
    return 0;
  }
  return p->caps[TD_MPRIS_CAP_CONTROL] && p->caps[cap];
}

int td_mpris_player_play(td_mpris_player *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (!can_control(p, TD_MPRIS_CAP_PLAY)) {
    return TD_ERR_NOTFOUND;
  }
  p->status = TD_MPRIS_PLAYING;
  return TD_OK;
}

int td_mpris_player_pause(td_mpris_player *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (!can_control(p, TD_MPRIS_CAP_PAUSE)) {
    return TD_ERR_NOTFOUND;
  }
  p->status = TD_MPRIS_PAUSED;
  return TD_OK;
}

int td_mpris_player_play_pause(td_mpris_player *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (p->status == TD_MPRIS_PLAYING) {
    return td_mpris_player_pause(p);
  }
  return td_mpris_player_play(p);
}

int td_mpris_player_stop(td_mpris_player *p) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (!can_control(p, TD_MPRIS_CAP_CONTROL)) {
    return TD_ERR_NOTFOUND;
  }
  p->status = TD_MPRIS_STOPPED;
  p->position_us = 0;
  return TD_OK;
}

int td_mpris_player_seek(td_mpris_player *p, int64_t delta_us) {
  if (p == NULL) {
    return TD_ERR_INVALID;
  }
  if (!can_control(p, TD_MPRIS_CAP_SEEK)) {
    return TD_ERR_NOTFOUND;
  }
  int64_t pos = p->position_us + delta_us;
  if (pos < 0) {
    pos = 0;
  }
  p->position_us = pos;
  return TD_OK;
}

int td_mpris_player_label(const td_mpris_player *p, char *buf, size_t n) {
  if (p == NULL || buf == NULL || n == 0) {
    return -1;
  }
  /* Build "Artist1, Artist2 - Title" (drop the " - Title" part when artists or
   * title are empty, and the artists part when there are none). */
  char artists[512];
  artists[0] = '\0';
  size_t used = 0;
  for (uint32_t i = 0; i < p->artist_count; i++) {
    const char *sep = i == 0 ? "" : ", ";
    int w = snprintf(artists + used, sizeof(artists) - used, "%s%s", sep,
                     p->artists[i]);
    if (w < 0 || (size_t)w >= sizeof(artists) - used) {
      break;
    }
    used += (size_t)w;
  }

  const char *title = p->title != NULL ? p->title : "";
  int written;
  if (artists[0] != '\0' && title[0] != '\0') {
    written = snprintf(buf, n, "%s - %s", artists, title);
  } else if (artists[0] != '\0') {
    written = snprintf(buf, n, "%s", artists);
  } else {
    written = snprintf(buf, n, "%s", title);
  }
  return written;
}

/* --- registry --- */

struct td_mpris_registry {
  td_mpris_player **items;
  uint32_t count;
  uint32_t cap;
  char *active_name; /* NULL = fall back to the first player */
};

td_mpris_registry *td_mpris_registry_create(void) {
  return calloc(1, sizeof(td_mpris_registry));
}

void td_mpris_registry_destroy(td_mpris_registry *r) {
  if (r == NULL) {
    return;
  }
  for (uint32_t i = 0; i < r->count; i++) {
    td_mpris_player_destroy(r->items[i]);
  }
  free(r->items);
  free(r->active_name);
  free(r);
}

td_mpris_player *td_mpris_registry_find(td_mpris_registry *r,
                                       const char *name) {
  if (r == NULL || name == NULL) {
    return NULL;
  }
  for (uint32_t i = 0; i < r->count; i++) {
    const char *pn = td_mpris_player_name(r->items[i]);
    if (pn != NULL && strcmp(pn, name) == 0) {
      return r->items[i];
    }
  }
  return NULL;
}

td_mpris_player *td_mpris_registry_add(td_mpris_registry *r,
                                       const char *name) {
  if (r == NULL || name == NULL || name[0] == '\0') {
    return NULL;
  }
  td_mpris_player *existing = td_mpris_registry_find(r, name);
  if (existing != NULL) {
    return existing;
  }
  if (r->count == r->cap) {
    uint32_t ncap = r->cap == 0 ? 4 : r->cap * 2;
    td_mpris_player **ni = realloc(r->items, ncap * sizeof(*ni));
    if (ni == NULL) {
      return NULL;
    }
    r->items = ni;
    r->cap = ncap;
  }
  td_mpris_player *p = td_mpris_player_create();
  if (p == NULL) {
    return NULL;
  }
  if (td_mpris_player_set_name(p, name) != TD_OK) {
    td_mpris_player_destroy(p);
    return NULL;
  }
  r->items[r->count++] = p;
  return p;
}

int td_mpris_registry_remove(td_mpris_registry *r, const char *name) {
  if (r == NULL || name == NULL) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < r->count; i++) {
    const char *pn = td_mpris_player_name(r->items[i]);
    if (pn != NULL && strcmp(pn, name) == 0) {
      td_mpris_player_destroy(r->items[i]);
      for (uint32_t j = i + 1; j < r->count; j++) {
        r->items[j - 1] = r->items[j];
      }
      r->count--;
      if (r->active_name != NULL && strcmp(r->active_name, name) == 0) {
        free(r->active_name);
        r->active_name = NULL;
      }
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

uint32_t td_mpris_registry_count(const td_mpris_registry *r) {
  return r != NULL ? r->count : 0;
}

td_mpris_player *td_mpris_registry_player(td_mpris_registry *r, uint32_t i) {
  if (r == NULL || i >= r->count) {
    return NULL;
  }
  return r->items[i];
}

int td_mpris_registry_set_active(td_mpris_registry *r, const char *name) {
  if (r == NULL || name == NULL || name[0] == '\0') {
    return TD_ERR_INVALID;
  }
  if (td_mpris_registry_find(r, name) == NULL) {
    return TD_ERR_NOTFOUND;
  }
  size_t n = strlen(name);
  char *copy = malloc(n + 1);
  if (copy == NULL) {
    return TD_ERR_NOMEM;
  }
  memcpy(copy, name, n + 1);
  free(r->active_name);
  r->active_name = copy;
  return TD_OK;
}

td_mpris_player *td_mpris_registry_active(td_mpris_registry *r) {
  if (r == NULL || r->count == 0) {
    return NULL;
  }
  if (r->active_name != NULL) {
    td_mpris_player *p = td_mpris_registry_find(r, r->active_name);
    if (p != NULL) {
      return p;
    }
  }
  return r->items[0];
}

