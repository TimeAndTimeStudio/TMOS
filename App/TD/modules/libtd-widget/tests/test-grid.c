/* test-grid.c — app-grid layout + search (phase M4, plan 4.6).
 *
 * Pure: ASCII case-insensitive search, the cell grid (columns/rows, centred cell
 * rects, hit-testing with gaps + trailing empties), and validation.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

static void test_search(void) {
  CHECK_EQ_INT(td_str_icontains("Firefox", "fire"), 1);
  CHECK_EQ_INT(td_str_icontains("firefox", "FIRE"), 1);
  CHECK_EQ_INT(td_str_icontains("org.gnome.Files", "files"), 1);
  CHECK_EQ_INT(td_str_icontains("org.gnome.Files", "gnome"), 1);
  CHECK_EQ_INT(td_str_icontains("org.gnome.Files", ".gno"), 1);
  CHECK_EQ_INT(td_str_icontains("Firefox", "chrome"), 0);
  CHECK_EQ_INT(td_str_icontains("Firefox", "firefoxes"), 0);  /* longer */
  CHECK_EQ_INT(td_str_icontains("", ""), 1);
  CHECK_EQ_INT(td_str_icontains("anything", ""), 1);          /* empty needle */
  CHECK_EQ_INT(td_str_icontains("", "x"), 0);
  CHECK_EQ_INT(td_str_icontains(NULL, ""), 1);
  CHECK_EQ_INT(td_str_icontains(NULL, "x"), 0);
  CHECK_EQ_INT(td_str_icontains("x", NULL), 0);
  /* Partial-prefix underscore: a near miss must not match. */
  CHECK_EQ_INT(td_str_icontains("abc", "abd"), 0);
}

static void test_grid(void) {
  td_grid *g = td_grid_create();
  CHECK(g != NULL);
  CHECK_EQ_INT(td_grid_columns(g), 0); /* not configured */
  CHECK_EQ_INT(td_grid_rows(g), 0);
  CHECK_EQ_INT(td_grid_count(g), 0);

  CHECK_EQ_INT(td_grid_set_area(g, 0, 0, 1000, 600), TD_OK);
  CHECK_EQ_INT(td_grid_set_cell(g, 120, 120, 20), TD_OK);
  CHECK_EQ_INT(td_grid_set_count(g, 20), TD_OK);
  CHECK_EQ_INT(td_grid_count(g), 20);

  /* columns = (1000+20)/(120+20) = 7; rows = ceil(20/7) = 3. */
  CHECK_EQ_INT(td_grid_columns(g), 7);
  CHECK_EQ_INT(td_grid_rows(g), 3);

  /* total 7*120 + 6*20 = 960 -> ox = (1000-960)/2 = 20;
   * total 3*120 + 2*20 = 400 -> oy = (600-400)/2 = 100. */
  td_rect r;
  CHECK_EQ_INT(td_grid_cell_rect(g, 0, &r), TD_OK);
  CHECK_EQ_INT(r.x, 20);
  CHECK_EQ_INT(r.y, 100);
  CHECK_EQ_INT(r.w, 120);
  CHECK_EQ_INT(r.h, 120);
  CHECK_EQ_INT(td_grid_cell_rect(g, 6, &r), TD_OK); /* row 0, col 6 */
  CHECK_EQ_INT(r.x, 20 + 6 * 140);
  CHECK_EQ_INT(r.y, 100);
  CHECK_EQ_INT(td_grid_cell_rect(g, 7, &r), TD_OK); /* row 1, col 0 */
  CHECK_EQ_INT(r.x, 20);
  CHECK_EQ_INT(r.y, 100 + 140);
  CHECK_EQ_INT(td_grid_cell_rect(g, 19, &r), TD_OK); /* last (row 2, col 5) */
  CHECK_EQ_INT(r.x, 20 + 5 * 140);
  CHECK_EQ_INT(r.y, 100 + 2 * 140);
  CHECK_EQ_INT(td_grid_cell_rect(g, 20, &r), TD_ERR_NOTFOUND);

  /* Hit-testing: inside cells, gaps, margins, trailing empties. */
  CHECK_EQ_INT(td_grid_hit(g, 20, 100), 0);          /* top-left of cell 0 */
  CHECK_EQ_INT(td_grid_hit(g, 139, 219), 0);         /* bottom-right - 1 */
  CHECK_EQ_INT(td_grid_hit(g, 140, 100), -1);        /* gap (col 1) */
  CHECK_EQ_INT(td_grid_hit(g, 20, 220), -1);         /* gap (row 1) */
  CHECK_EQ_INT(td_grid_hit(g, 860, 100), 6);
  CHECK_EQ_INT(td_grid_hit(g, 980, 100), -1);        /* right margin gap */
  CHECK_EQ_INT(td_grid_hit(g, 19, 100), -1);         /* left margin */
  CHECK_EQ_INT(td_grid_hit(g, 20, 99), -1);          /* above */
  CHECK_EQ_INT(td_grid_hit(g, 860, 380), -1);        /* trailing empty cell */
  CHECK_EQ_INT(td_grid_hit(g, 20, 520), -1);         /* below the grid */

  /* A single column when a cell is wider than the area. */
  td_grid *n = td_grid_create();
  CHECK(n != NULL);
  CHECK_EQ_INT(td_grid_set_area(n, 0, 0, 100, 400), TD_OK);
  CHECK_EQ_INT(td_grid_set_cell(n, 120, 120, 0), TD_OK);
  CHECK_EQ_INT(td_grid_set_count(n, 3), TD_OK);
  CHECK_EQ_INT(td_grid_columns(n), 1);
  CHECK_EQ_INT(td_grid_rows(n), 3);
  CHECK_EQ_INT(td_grid_cell_rect(n, 1, &r), TD_OK);
  CHECK_EQ_INT(r.y, 140); /* grid centred: oy = (400-360)/2 = 20, +120 */
  CHECK_EQ_INT(td_grid_hit(n, 60, 150), 1); /* second cell (row 1) */
  td_grid_destroy(n);

  /* Empty grid. */
  CHECK_EQ_INT(td_grid_set_count(g, 0), TD_OK);
  CHECK_EQ_INT(td_grid_rows(g), 0);
  CHECK_EQ_INT(td_grid_cell_rect(g, 0, &r), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_grid_hit(g, 20, 100), -1);

  /* Validation. */
  CHECK_EQ_INT(td_grid_set_area(NULL, 0, 0, 1, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_area(g, 0, 0, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_area(g, 0, 0, 1, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_cell(NULL, 1, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_cell(g, 0, 1, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_cell(g, 1, 0, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_cell(g, 1, 1, -1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_set_count(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_cell_rect(g, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_cell_rect(NULL, 0, &r), TD_ERR_INVALID);
  CHECK_EQ_INT(td_grid_hit(NULL, 0, 0), -1);
  CHECK_EQ_INT(td_grid_columns(NULL), 0);
  CHECK_EQ_INT(td_grid_rows(NULL), 0);
  CHECK_EQ_INT(td_grid_count(NULL), 0);
  td_grid_destroy(NULL); /* NULL-safe */

  td_grid_destroy(g);
}

int main(void) {
  test_search();
  test_grid();
  if (g_failures != 0) {
    fprintf(stderr, "test-grid: %d failure(s)\n", g_failures);
    return 1;
  }
  return 0;
}
