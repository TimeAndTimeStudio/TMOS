/* test-switcher-render.c — libtd-widget alt-tab switcher popup rendering (M3).
 *
 * Pure layout checks (panel rect, layer kinds/count) and, when a Vulkan
 * compositor ICD is available, a real GPU composite of the popup: panel
 * background, thumbnail from a window texture, flat fill for a window with no
 * texture, and the selection highlight frame around the chosen item.
 */
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-vkcomp.h"
#include "td-widget-render.h"
#include "td-widget.h"

#define RED 0xFFFF0000u /* ARGB8888 */

static void fill_argb(void *p, int w, int h, int stride, uint32_t argb) {
  for (int y = 0; y < h; y++) {
    uint32_t *row = (uint32_t *)((uint8_t *)p + (size_t)y * (size_t)stride);
    for (int x = 0; x < w; x++) {
      row[x] = argb;
    }
  }
}

static td_texture *make_texture(uint32_t argb, int w, int h) {
  uint8_t *buf = malloc((size_t)w * 4 * (size_t)h);
  if (buf == NULL) {
    return NULL;
  }
  fill_argb(buf, w, h, w * 4, argb);
  td_texture *t = td_texture_create_shm(w, h, buf, w * 4, 0);
  free(buf);
  return t;
}

static td_switcher_style test_style(void) {
  td_switcher_style st;
  st.item_w = 160;
  st.item_h = 100;
  st.spacing = 12;
  st.padding = 12;
  st.border = 2;
  const uint8_t panel[4] = {10, 10, 10, 255};
  const uint8_t highlight[4] = {200, 100, 50, 255};
  const uint8_t item[4] = {5, 200, 5, 255};
  memcpy(st.panel, panel, 4);
  memcpy(st.highlight, highlight, 4);
  memcpy(st.item, item, 4);
  return st;
}

int main(void) {
  /* --- pure layout --- */
  td_switcher_style st = td_switcher_default_style();
  CHECK_EQ_INT(td_switcher_style_valid(&st), TD_OK);
  CHECK_EQ_INT(td_switcher_style_valid(NULL), TD_ERR_INVALID);
  td_switcher_style bad = st;
  bad.item_w = 0;
  CHECK_EQ_INT(td_switcher_style_valid(&bad), TD_ERR_INVALID);
  bad = st;
  bad.spacing = -1;
  CHECK_EQ_INT(td_switcher_style_valid(&bad), TD_ERR_INVALID);

  td_rect panel;
  CHECK_EQ_INT(td_switcher_panel_rect(&st, 2, 400, 200, &panel), TD_OK);
  CHECK_EQ_INT(panel.w, 2 * 160 + 12 + 24); /* items + spacing + padding */
  CHECK_EQ_INT(panel.h, 100 + 24);
  CHECK_EQ_INT(panel.x, (400 - panel.w) / 2);
  CHECK_EQ_INT(panel.y, (200 - panel.h) / 2);
  CHECK_EQ_INT(td_switcher_panel_rect(&st, 0, 400, 200, &panel),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_panel_rect(NULL, 2, 400, 200, &panel),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_panel_rect(&st, 2, 400, 200, NULL),
               TD_ERR_INVALID);

  /* An inactive switcher draws nothing. */
  td_vkcomp_layer pl[40];
  CHECK_EQ_INT(td_switcher_build_layers(NULL, &st, 400, 200, pl, 40), 0);

  /* --- GPU render (needs an ICD) --- */
  td_vkcomp *vk = NULL;
  int rc = td_vkcomp_create(&vk);
  if (rc != TD_OK || vk == NULL) {
    printf("test-switcher-render: SKIP render (no Vulkan compositor ICD: %d)\n",
           rc);
    if (g_failures != 0) {
      fprintf(stderr, "test-switcher-render: %d failure(s)\n", g_failures);
      return 1;
    }
    printf("test-switcher-render: ok\n");
    return 0;
  }
  printf("test-switcher-render: device '%s' software=%d\n",
         td_vkcomp_device_name(vk), td_vkcomp_is_software(vk));

  td_texture *red = make_texture(RED, 160, 100);
  CHECK(red != NULL);
  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_wm *wm = td_wm_create();
  CHECK(wm != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL); /* has a texture */
  td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL); /* empty -> fill */
  CHECK(a && b);
  td_scene_node_set_geometry(a, 0, 0, 640, 480);
  td_scene_node_set_texture(a, red);
  td_scene_node_set_geometry(b, 0, 0, 320, 240);
  CHECK_EQ_INT(td_wm_manage(wm, a), TD_OK);
  CHECK_EQ_INT(td_wm_manage(wm, b), TD_OK);
  CHECK_EQ_INT(td_wm_focus(wm, b), TD_OK);
  CHECK_EQ_INT(td_wm_focus(wm, a), TD_OK); /* MRU: a, b */

  td_switcher *sw = td_switcher_create(wm);
  CHECK(sw != NULL);
  CHECK_EQ_INT(td_switcher_begin(sw), TD_OK);
  CHECK_EQ_INT(td_switcher_count(sw), 2);
  CHECK_EQ_INT(td_switcher_selection(sw), 1); /* starts on the previous (b) */

  td_switcher_style ts = test_style();
  uint32_t ln = td_switcher_build_layers(sw, &ts, 400, 200, pl, 40);
  /* panel + 2 item boxes + a 4-strip highlight = 7. */
  CHECK_EQ_INT(ln, 7);
  CHECK_EQ_INT(pl[0].kind, TD_VKCOMP_LAYER_SOLID); /* panel */
  CHECK_EQ_INT(pl[1].kind, TD_VKCOMP_LAYER_SHM);   /* item a: texture */
  CHECK_EQ_INT(pl[2].kind, TD_VKCOMP_LAYER_SOLID); /* item b: fill */

  td_vkcomp_frame *pf = NULL;
  CHECK_EQ_INT(td_switcher_render(sw, &ts, vk, 400, 200, &pf), TD_OK);
  if (pf != NULL) {
    /* Panel background at its top-left (inside the padding). */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 25, 40), 0x0A0A0AFF);
    /* Item 0 (window a) shows the red thumbnail. */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 100, 100), 0xFF0000FF);
    /* Item 1 (window b, selected) shows the flat fill... */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 250, 100), 0x05C805FF);
    /* ...with the highlight frame on its top edge. */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 250, 50), 0xC86432FF);
    /* Item 0's top edge is not highlighted. */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 100, 50), 0xFF0000FF);
    /* Outside the panel stays transparent. */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 2, 2), 0x000000FF);
    td_vkcomp_frame_free(pf);
  }

  /* Invalid render args. */
  td_vkcomp_frame *ef = NULL;
  CHECK_EQ_INT(td_switcher_render(sw, &ts, NULL, 400, 200, &ef),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_render(sw, &ts, vk, 0, 200, &ef), TD_ERR_INVALID);
  CHECK_EQ_INT(td_switcher_render(sw, &ts, vk, 400, 200, NULL),
               TD_ERR_INVALID);
  /* Cancelled switcher -> NOTFOUND. */
  td_switcher_cancel(sw);
  CHECK_EQ_INT(td_switcher_render(sw, &ts, vk, 400, 200, &ef), TD_ERR_NOTFOUND);
  CHECK(ef == NULL);

  td_switcher_destroy(sw);
  td_wm_destroy(wm);
  td_scene_destroy(sc);
  td_texture_destroy(red);
  td_vkcomp_destroy(vk);

  if (g_failures != 0) {
    fprintf(stderr, "test-switcher-render: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-switcher-render: ok\n");
  return 0;
}
