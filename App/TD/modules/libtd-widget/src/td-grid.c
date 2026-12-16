/* td-grid.c — app-grid layout + search (phase M4, plan 4.6: app grid + dash).
 *
 * The app grid (and the Overview's window cards) place a run of equal cells in
 * a rectangular area.  This file is the pure layout model: given the area, the
 * cell size and gap, and the number of cells, it computes the columns/rows and
 * the rect of each cell, centred in the area, with hit-testing.  The search
 * helper is an ASCII case-insensitive substring match.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

/* ------------------------------------------------------------------- search */

static unsigned char lc(unsigned char c) {
  if (c >= 'A' && c <= 'Z') {
    return (unsigned char)(c - 'A' + 'a');
  }
  return c;
}

int td_str_icontains(const char *haystack, const char *needle) {
  if (needle == NULL) {
    return 0;
  }
  if (needle[0] == '\0') {
    return 1; /* empty needle matches everything */
  }
  if (haystack == NULL) {
    return 0;
  }
  for (const char *h = haystack; *h != '\0'; h++) {
    const char *a = h;
    const char *b = needle;
    while (*a != '\0' && *b != '\0' && lc((unsigned char)*a) == lc((unsigned char)*b)) {
      a++;
      b++;
    }
    if (*b == '\0') {
      return 1;
    }
  }
  return 0;
}

/* --------------------------------------------------------------------- grid */

struct td_grid {
  td_rect area;
  int has_area;
  int32_t cell_w;
  int32_t cell_h;
  int32_t gap;
  int has_cell;
  uint32_t count;
};

td_grid *td_grid_create(void) { return calloc(1, sizeof(td_grid)); }
void td_grid_destroy(td_grid *g) { free(g); }

int td_grid_set_area(td_grid *g, int32_t x, int32_t y, int32_t w, int32_t h) {
  if (g == NULL || w <= 0 || h <= 0) {
    return TD_ERR_INVALID;
  }
  g->area.x = x;
  g->area.y = y;
  g->area.w = w;
  g->area.h = h;
  g->has_area = 1;
  return TD_OK;
}

int td_grid_set_cell(td_grid *g, int32_t cell_w, int32_t cell_h, int32_t gap) {
  if (g == NULL || cell_w <= 0 || cell_h <= 0 || gap < 0) {
    return TD_ERR_INVALID;
  }
  g->cell_w = cell_w;
  g->cell_h = cell_h;
  g->gap = gap;
  g->has_cell = 1;
  return TD_OK;
}

int td_grid_set_count(td_grid *g, uint32_t count) {
  if (g == NULL) {
    return TD_ERR_INVALID;
  }
  g->count = count;
  return TD_OK;
}

int32_t td_grid_count(const td_grid *g) {
  return g != NULL ? (int32_t)g->count : 0;
}

int32_t td_grid_columns(const td_grid *g) {
  if (g == NULL || !g->has_area || !g->has_cell) {
    return 0;
  }
  /* Largest c with c*cell_w + (c-1)*gap <= area.w. */
  int32_t step = g->cell_w + g->gap;
  int32_t c = (g->area.w + g->gap) / step;
  if (c < 1) {
    c = 1; /* a cell wider than the area still yields one column */
  }
  return c;
}

int32_t td_grid_rows(const td_grid *g) {
  int32_t cols = td_grid_columns(g);
  if (cols <= 0 || g->count == 0) {
    return 0;
  }
  return (int32_t)((g->count + (uint32_t)cols - 1) / (uint32_t)cols);
}

/* Grid origin (top-left), centring the whole grid in the area. */
static void grid_origin(const td_grid *g, int32_t *ox, int32_t *oy) {
  int32_t cols = td_grid_columns(g);
  int32_t rows = td_grid_rows(g);
  int32_t total_w = cols * g->cell_w + (cols - 1) * g->gap;
  int32_t total_h = rows * g->cell_h + (rows - 1) * g->gap;
  *ox = g->area.x + (g->area.w - total_w) / 2;
  *oy = g->area.y + (g->area.h - total_h) / 2;
}

int td_grid_cell_rect(const td_grid *g, uint32_t i, td_rect *out) {
  if (g == NULL || out == NULL || !g->has_area || !g->has_cell) {
    return TD_ERR_INVALID;
  }
  if (i >= g->count) {
    return TD_ERR_NOTFOUND;
  }
  int32_t cols = td_grid_columns(g);
  int32_t ox = 0;
  int32_t oy = 0;
  grid_origin(g, &ox, &oy);
  int32_t col = (int32_t)(i % (uint32_t)cols);
  int32_t row = (int32_t)(i / (uint32_t)cols);
  out->x = ox + col * (g->cell_w + g->gap);
  out->y = oy + row * (g->cell_h + g->gap);
  out->w = g->cell_w;
  out->h = g->cell_h;
  return TD_OK;
}

int td_grid_hit(const td_grid *g, int32_t x, int32_t y) {
  if (g == NULL || !g->has_area || !g->has_cell || g->count == 0) {
    return -1;
  }
  int32_t cols = td_grid_columns(g);
  int32_t rows = td_grid_rows(g);
  int32_t ox = 0;
  int32_t oy = 0;
  grid_origin(g, &ox, &oy);
  int32_t rx = x - ox;
  int32_t ry = y - oy;
  if (rx < 0 || ry < 0) {
    return -1;
  }
  int32_t step_x = g->cell_w + g->gap;
  int32_t step_y = g->cell_h + g->gap;
  int32_t col = rx / step_x;
  int32_t row = ry / step_y;
  if (col >= cols || row >= rows) {
    return -1;
  }
  if (rx % step_x >= g->cell_w || ry % step_y >= g->cell_h) {
    return -1; /* in the gap between cells */
  }
  int32_t idx = row * cols + col;
  if (idx < 0 || (uint32_t)idx >= g->count) {
    return -1; /* trailing empty cell */
  }
  return idx;
}
