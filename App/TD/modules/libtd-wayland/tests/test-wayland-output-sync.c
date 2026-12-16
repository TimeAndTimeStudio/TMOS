/* test-wayland-output-sync.c — connector-driven output reconciliation (M3).
 *
 * td_wl_server_sync_outputs() is what the compositor calls after polling DRM
 * connectors: entry 0 is the primary output it already advertised, the rest are
 * hot-added/hot-removed extra heads laid out left-to-right.  Idempotence keeps
 * a 1 Hz poll from churning globals.
 */
#include <string.h>

#include "test.h"
#include "td-core.h"
#include "td-wayland.h"

static void entry(td_wl_output_desc *d, const char *name, int32_t w, int32_t h,
                  uint32_t refresh_mhz) {
  memset(d, 0, sizeof(*d));
  snprintf(d->name, sizeof(d->name), "%s", name);
  d->width = w;
  d->height = h;
  d->refresh_mhz = refresh_mhz;
}

int main(void) {
  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 1);

  td_wl_output_desc e[3];
  entry(&e[0], "Virtual-1", 1280, 800, 75000);

  /* One connector: only the primary exists, nothing to do. */
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 1), 0);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 1);

  /* Second head appears -> one wl_output, laid out right of the primary. */
  entry(&e[1], "HDMI-1", 1920, 1080, 60000);
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 2), 1);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 2);
  td_wl_output_desc info;
  CHECK_EQ_INT(td_wl_server_output_info(srv, 1, &info), TD_OK);
  CHECK(strcmp(info.name, "HDMI-1") == 0);
  CHECK_EQ_INT(info.x, 1280);
  CHECK_EQ_INT(info.y, 0);
  CHECK_EQ_INT(info.width, 1920);
  CHECK_EQ_INT(info.height, 1080);
  CHECK_EQ_INT(info.refresh_mhz, 60000);
  uint32_t hdmi_id = info.id;
  CHECK(hdmi_id != 0);

  /* Polling again with the same snapshot must not churn the global. */
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 2), 0);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_output_info(srv, 1, &info), TD_OK);
  CHECK_EQ_INT(info.id, hdmi_id);

  /* Same connector, new mode -> old global removed and re-created. */
  e[1].width = 2560;
  e[1].height = 1440;
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 2), 2);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 2);
  CHECK_EQ_INT(td_wl_server_output_info(srv, 1, &info), TD_OK);
  CHECK_EQ_INT(info.width, 2560);
  CHECK_EQ_INT(info.id != hdmi_id, 1);

  /* Third head: positioned after the second one's width. */
  entry(&e[2], "DP-2", 2560, 1440, 75000);
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 3), 1);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 3);
  CHECK_EQ_INT(td_wl_server_output_info(srv, 2, &info), TD_OK);
  CHECK(strcmp(info.name, "DP-2") == 0);
  CHECK_EQ_INT(info.x, 1280 + 2560);

  /* Unplug both extra heads in one snapshot: both globals go away. */
  CHECK_EQ_INT(td_wl_server_sync_outputs(srv, e, 1), 2);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 1);

  /* Bad args are rejected without touching the scene. */
  CHECK(td_wl_server_sync_outputs(NULL, e, 1) != TD_OK);
  CHECK(td_wl_server_sync_outputs(srv, NULL, 2) != TD_OK);
  CHECK_EQ_INT((int)td_wl_server_output_count(srv), 1);

  td_wl_server_destroy(srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-output-sync: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-output-sync: ok\n");
  return 0;
}