/* td-scene.c — libtd-widget scene graph + damage tracking (phase M3).
 *
 * A scene is an ordered list of nodes kept in render order (bottom-most first).
 * Nodes are grouped into six layers; insertion, raise/lower and layer changes
 * keep the list ordered so `td_scene_render_node()` is a direct index.
 *
 * Every mutation marks the affected rectangle(s) damaged.  `take_damage()`
 * returns the bounding box of everything touched since the last take and clears
 * it, so the compositor can skip a frame entirely when nothing changed.
 */
#include "td-widget.h"

#include <stdlib.h>
#include <string.h>

#include "td-error.h"

struct td_scene_node {
  td_scene *scene;
  uint64_t id;
  td_widget_layer layer;
  int32_t x;
  int32_t y;
  int32_t w;
  int32_t h;
  int visible;
  int opaque;
  const td_texture *texture;
  int has_color;
  uint8_t color[4];
};

struct td_scene {
  td_scene_node **nodes; /* render order: [0] bottom .. [len-1] top */
  size_t len;
  size_t cap;
  uint64_t next_id;
  int have_damage;
  int64_t d_x0, d_y0, d_x1, d_y1; /* damage bounding box (x1/y1 exclusive) */
};

/* ---------------------------------------------------------- damage box */

static void damage_add(td_scene *s, int64_t x, int64_t y, int64_t w, int64_t h) {
  if (s == NULL || w <= 0 || h <= 0) {
    return;
  }
  int64_t x1 = x + w;
  int64_t y1 = y + h;
  if (!s->have_damage) {
    s->have_damage = 1;
    s->d_x0 = x;
    s->d_y0 = y;
    s->d_x1 = x1;
    s->d_y1 = y1;
    return;
  }
  if (x < s->d_x0) {
    s->d_x0 = x;
  }
  if (y < s->d_y0) {
    s->d_y0 = y;
  }
  if (x1 > s->d_x1) {
    s->d_x1 = x1;
  }
  if (y1 > s->d_y1) {
    s->d_y1 = y1;
  }
}

static void damage_node(td_scene *s, const td_scene_node *n) {
  if (s == NULL || n == NULL) {
    return;
  }
  damage_add(s, n->x, n->y, n->w, n->h);
}

static int damage_out(const td_scene *s, td_rect *out) {
  if (s == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (!s->have_damage) {
    return TD_ERR_NOTFOUND;
  }
  out->x = (int32_t)s->d_x0;
  out->y = (int32_t)s->d_y0;
  out->w = (int32_t)(s->d_x1 - s->d_x0);
  out->h = (int32_t)(s->d_y1 - s->d_y0);
  return TD_OK;
}

/* ---------------------------------------------------------- node array */

static int scene_reserve(td_scene *s, size_t need) {
  if (need <= s->cap) {
    return TD_OK;
  }
  size_t cap = s->cap ? s->cap : 8;
  while (cap < need) {
    cap *= 2;
  }
  td_scene_node **p = realloc(s->nodes, cap * sizeof(*p));
  if (p == NULL) {
    return TD_ERR_NOMEM;
  }
  s->nodes = p;
  s->cap = cap;
  return TD_OK;
}

static void scene_insert_at(td_scene *s, size_t idx, td_scene_node *n) {
  for (size_t i = s->len; i > idx; i--) {
    s->nodes[i] = s->nodes[i - 1];
  }
  s->nodes[idx] = n;
  s->len++;
}

static size_t scene_index_of(const td_scene *s, const td_scene_node *n) {
  for (size_t i = 0; i < s->len; i++) {
    if (s->nodes[i] == n) {
      return i;
    }
  }
  return (size_t)-1;
}

static void scene_remove_at(td_scene *s, size_t idx) {
  for (size_t i = idx; i + 1 < s->len; i++) {
    s->nodes[i] = s->nodes[i + 1];
  }
  s->len--;
}

/* Index just past every node on `layer` and below (top of that layer). */
static size_t layer_top_index(const td_scene *s, td_widget_layer layer) {
  size_t i = 0;
  while (i < s->len && s->nodes[i]->layer <= layer) {
    i++;
  }
  return i;
}

/* Index of the first node on `layer` (bottom of that layer). */
static size_t layer_bottom_index(const td_scene *s, td_widget_layer layer) {
  size_t i = 0;
  while (i < s->len && s->nodes[i]->layer < layer) {
    i++;
  }
  return i;
}

/* ------------------------------------------------------------- lifetime */

td_scene *td_scene_create(void) {
  td_scene *s = calloc(1, sizeof(*s));
  if (s == NULL) {
    return NULL;
  }
  s->next_id = 1;
  return s;
}

void td_scene_destroy(td_scene *s) {
  if (s == NULL) {
    return;
  }
  for (size_t i = 0; i < s->len; i++) {
    free(s->nodes[i]);
  }
  free(s->nodes);
  free(s);
}

uint64_t td_scene_node_count(const td_scene *s) {
  return s != NULL ? (uint64_t)s->len : 0;
}

td_scene_node *td_scene_add(td_scene *s, td_widget_layer layer) {
  if (s == NULL || (int)layer < 0 || (int)layer >= (int)TD_LAYER_COUNT) {
    return NULL;
  }
  if (scene_reserve(s, s->len + 1) != TD_OK) {
    return NULL;
  }
  td_scene_node *n = calloc(1, sizeof(*n));
  if (n == NULL) {
    return NULL;
  }
  n->scene = s;
  n->id = s->next_id++;
  n->layer = layer;
  n->visible = 1;
  scene_insert_at(s, layer_top_index(s, layer), n);
  damage_node(s, n);
  return n;
}

void td_scene_remove(td_scene *s, td_scene_node *n) {
  if (s == NULL || n == NULL) {
    return;
  }
  size_t idx = scene_index_of(s, n);
  if (idx == (size_t)-1) {
    return;
  }
  damage_node(s, n);
  scene_remove_at(s, idx);
  free(n);
}

/* ------------------------------------------------------------- mutators */

int td_scene_node_set_geometry(td_scene_node *n, int32_t x, int32_t y, int32_t w,
                               int32_t h) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  damage_node(n->scene, n);
  n->x = x;
  n->y = y;
  n->w = w;
  n->h = h;
  damage_node(n->scene, n);
  return TD_OK;
}

int td_scene_node_set_layer(td_scene_node *n, td_widget_layer layer) {
  if (n == NULL || (int)layer < 0 || (int)layer >= (int)TD_LAYER_COUNT) {
    return TD_ERR_INVALID;
  }
  td_scene *s = n->scene;
  if (n->layer == layer) {
    return TD_OK;
  }
  damage_node(s, n);
  size_t idx = scene_index_of(s, n);
  if (idx != (size_t)-1) {
    scene_remove_at(s, idx);
  }
  n->layer = layer;
  scene_insert_at(s, layer_top_index(s, layer), n);
  damage_node(s, n);
  return TD_OK;
}

int td_scene_node_set_visible(td_scene_node *n, int visible) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  damage_node(n->scene, n);
  n->visible = visible ? 1 : 0;
  return TD_OK;
}

int td_scene_node_set_opaque(td_scene_node *n, int opaque) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  n->opaque = opaque ? 1 : 0;
  return TD_OK;
}

int td_scene_node_set_texture(td_scene_node *n, const td_texture *texture) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  damage_node(n->scene, n);
  n->texture = texture;
  return TD_OK;
}

int td_scene_node_set_color(td_scene_node *n, uint8_t r, uint8_t g, uint8_t b,
                            uint8_t a) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  damage_node(n->scene, n);
  n->has_color = 1;
  n->color[0] = r;
  n->color[1] = g;
  n->color[2] = b;
  n->color[3] = a;
  return TD_OK;
}

static int node_raise_or_lower(td_scene_node *n, int raise) {
  if (n == NULL) {
    return TD_ERR_INVALID;
  }
  td_scene *s = n->scene;
  damage_node(s, n);
  if (raise) {
    size_t idx = scene_index_of(s, n);
    scene_remove_at(s, idx);
    scene_insert_at(s, layer_top_index(s, n->layer), n);
  } else {
    size_t idx = scene_index_of(s, n);
    scene_remove_at(s, idx);
    scene_insert_at(s, layer_bottom_index(s, n->layer), n);
  }
  return TD_OK;
}

int td_scene_node_raise(td_scene_node *n) {
  return node_raise_or_lower(n, 1);
}

int td_scene_node_lower(td_scene_node *n) {
  return node_raise_or_lower(n, 0);
}

int td_scene_node_get_info(const td_scene_node *n, td_scene_node_info *out) {
  if (n == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  out->id = n->id;
  out->layer = n->layer;
  out->x = n->x;
  out->y = n->y;
  out->w = n->w;
  out->h = n->h;
  out->visible = n->visible;
  out->opaque = n->opaque;
  out->texture = n->texture;
  out->has_color = n->has_color;
  out->color[0] = n->color[0];
  out->color[1] = n->color[1];
  out->color[2] = n->color[2];
  out->color[3] = n->color[3];
  return TD_OK;
}

const td_scene_node *td_scene_render_node(const td_scene *s, uint64_t index) {
  if (s == NULL || index >= s->len) {
    return NULL;
  }
  return s->nodes[index];
}

const td_scene_node *td_scene_node_at(const td_scene *s, int32_t x, int32_t y) {
  if (s == NULL) {
    return NULL;
  }
  for (size_t i = s->len; i > 0; i--) {
    const td_scene_node *n = s->nodes[i - 1];
    if (!n->visible) {
      continue;
    }
    if (x >= n->x && x < n->x + n->w && y >= n->y && y < n->y + n->h) {
      return n;
    }
  }
  return NULL;
}

/* ------------------------------------------------------------- damage API */

void td_scene_damage_node(td_scene_node *n) {
  if (n != NULL) {
    damage_node(n->scene, n);
  }
}

void td_scene_invalidate_all(td_scene *s) {
  if (s == NULL || s->len == 0) {
    return;
  }
  for (size_t i = 0; i < s->len; i++) {
    damage_node(s, s->nodes[i]);
  }
}

int td_scene_damage(const td_scene *s, td_rect *out) {
  return damage_out(s, out);
}

int td_scene_take_damage(td_scene *s, td_rect *out) {
  int rc = damage_out(s, out);
  if (rc == TD_OK && s != NULL) {
    s->have_damage = 0;
  }
  return rc;
}
