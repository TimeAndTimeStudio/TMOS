/* test-monitor.c — libtd-widget monitor layout model (phase M3, multi-monitor).
 *
 * Pure model: add/update/remove monitors (hotplug), look them up by index/id,
 * find the monitor containing a global point, and map to monitor-local coords.
 */
#include "test.h"
#include "td-error.h"
#include "td-widget.h"

int main(void) {
  td_monitor_set *s = td_monitor_set_create();
  CHECK(s != NULL);
  CHECK_EQ_INT(td_monitor_count(s), 0);

  /* Two monitors side by side: A left 1920x1080@1, B right 2560x1440@2. */
  CHECK_EQ_INT(td_monitor_add(s, 1, 0, 0, 1920, 1080, 1), TD_OK);
  CHECK_EQ_INT(td_monitor_add(s, 2, 1920, 0, 2560, 1440, 2), TD_OK);
  CHECK_EQ_INT(td_monitor_count(s), 2);

  td_monitor_info m;
  CHECK_EQ_INT(td_monitor_get(s, 0, &m), TD_OK);
  CHECK_EQ_INT(m.id, 1);
  CHECK_EQ_INT(m.geometry.x, 0);
  CHECK_EQ_INT(m.geometry.w, 1920);
  CHECK_EQ_INT(m.scale, 1);
  CHECK_EQ_INT(td_monitor_get(s, 1, &m), TD_OK);
  CHECK_EQ_INT(m.id, 2);
  CHECK_EQ_INT(m.geometry.x, 1920);
  CHECK_EQ_INT(m.scale, 2);

  /* Lookup by id. */
  CHECK_EQ_INT(td_monitor_find(s, 2, &m), TD_OK);
  CHECK_EQ_INT(m.geometry.w, 2560);
  CHECK_EQ_INT(td_monitor_find(s, 99, &m), TD_ERR_NOTFOUND);

  /* Point routing: left point -> A, right point -> B, beyond B -> not found. */
  CHECK_EQ_INT(td_monitor_at(s, 100, 100, &m), TD_OK);
  CHECK_EQ_INT(m.id, 1);
  CHECK_EQ_INT(td_monitor_at(s, 1919, 1079, &m), TD_OK);
  CHECK_EQ_INT(m.id, 1);
  CHECK_EQ_INT(td_monitor_at(s, 1920, 0, &m), TD_OK);
  CHECK_EQ_INT(m.id, 2);
  CHECK_EQ_INT(td_monitor_at(s, 5000, 0, &m), TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_monitor_at(s, -1, 0, &m), TD_ERR_NOTFOUND);

  /* Global -> local. */
  int32_t lx = 0, ly = 0;
  CHECK_EQ_INT(td_monitor_find(s, 2, &m), TD_OK);
  CHECK_EQ_INT(td_monitor_to_local(&m, 1930, 5, &lx, &ly), TD_OK);
  CHECK_EQ_INT(lx, 10);
  CHECK_EQ_INT(ly, 5);

  /* Re-add of an existing id updates it in place (hotplug re-enumeration). */
  CHECK_EQ_INT(td_monitor_add(s, 1, 0, 0, 3840, 2160, 2), TD_OK);
  CHECK_EQ_INT(td_monitor_count(s), 2);
  CHECK_EQ_INT(td_monitor_find(s, 1, &m), TD_OK);
  CHECK_EQ_INT(m.geometry.w, 3840);
  CHECK_EQ_INT(m.scale, 2);

  /* Remove keeps the tail order. */
  CHECK_EQ_INT(td_monitor_remove(s, 1), TD_OK);
  CHECK_EQ_INT(td_monitor_count(s), 1);
  CHECK_EQ_INT(td_monitor_get(s, 0, &m), TD_OK);
  CHECK_EQ_INT(m.id, 2);
  CHECK_EQ_INT(td_monitor_remove(s, 1), TD_ERR_NOTFOUND);

  /* Capacity: fill to the max, then adding a new id fails with NOMEM. */
  td_monitor_set *full = td_monitor_set_create();
  CHECK(full != NULL);
  int added = 0;
  for (uint32_t i = 0; i < 64; i++) {
    if (td_monitor_add(full, 100 + i, (int32_t)i, 0, 100, 100, 1) != TD_OK) {
      break;
    }
    added++;
  }
  CHECK_EQ_INT(added, td_monitor_count(full));
  CHECK(td_monitor_count(full) >= 1);
  CHECK(td_monitor_count(full) <= 8);
  CHECK_EQ_INT(td_monitor_add(full, 999, 0, 0, 100, 100, 1), TD_ERR_NOMEM);
  /* Updating an existing id still works when full. */
  CHECK_EQ_INT(td_monitor_add(full, 100, 7, 0, 100, 100, 1), TD_OK);
  td_monitor_set_destroy(full);

  /* Validation. */
  CHECK_EQ_INT(td_monitor_add(NULL, 1, 0, 0, 10, 10, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_add(s, 1, 0, 0, 0, 10, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_add(s, 1, 0, 0, 10, 0, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_add(s, 1, 0, 0, 10, 10, 0), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_remove(NULL, 1), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_get(s, -1, &m), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_get(s, td_monitor_count(s), &m), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_get(s, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_find(s, 2, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_find(NULL, 2, &m), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_at(s, 0, 0, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_at(NULL, 0, 0, &m), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_count(NULL), 0);
  CHECK_EQ_INT(td_monitor_to_local(&m, 0, 0, NULL, &ly), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_to_local(&m, 0, 0, &lx, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_monitor_to_local(NULL, 0, 0, &lx, &ly), TD_ERR_INVALID);
  td_monitor_set_destroy(NULL); /* NULL-safe */

  td_monitor_set_destroy(s);

  if (g_failures != 0) {
    fprintf(stderr, "test-monitor: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-monitor: ok\n");
  return 0;
}
