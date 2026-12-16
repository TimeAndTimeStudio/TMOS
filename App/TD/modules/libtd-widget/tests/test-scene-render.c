/* test-scene-render.c — libtd-widget texture upload + scene rendering (M3).
 *
 * First checks the pure scene->layer mapping (kinds, order, geometry clamping,
 * skipping).  Then, when a Vulkan compositor ICD is available (Mesa lavapipe on
 * machines without a GPU), it renders a small scene and verifies the composed
 * pixels.  On a machine with no ICD the render half is skipped, exactly like
 * test-vkcomp in libtd-render.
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
#define BLUE 0xFF0000FFu
#define MAGENTA 0xFFFF00FFu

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

int main(void) {
  /* --- texture API --- */
  {
    uint32_t px[4] = {RED, RED, RED, RED};
    td_texture *t = td_texture_create_shm(2, 2, px, 0, 0);
    CHECK(t != NULL);
    int32_t w = 0, h = 0;
    CHECK_EQ_INT(td_texture_size(t, &w, &h), TD_OK);
    CHECK_EQ_INT(w, 2);
    CHECK_EQ_INT(h, 2);
    CHECK_EQ_INT(td_texture_stride(t), 8); /* packed when stride <= 0 */
    CHECK_EQ_INT(td_texture_shm_format(t), 0);
    CHECK(td_texture_pixels(t) != NULL);
    /* A copy: mutating the source does not change the texture. */
    px[0] = 0;
    CHECK_EQ_INT(((const uint32_t *)td_texture_pixels(t))[0], RED);

    CHECK(td_texture_create_shm(0, 2, px, 0, 0) == NULL);
    CHECK(td_texture_create_shm(2, 0, px, 0, 0) == NULL);
    CHECK(td_texture_create_shm(2, 2, NULL, 0, 0) == NULL);
    CHECK(td_texture_create_shm(2, 2, px, 4, 0) == NULL); /* stride too small */
    CHECK(td_texture_create_shm(2, 2, px, 0, 2) == NULL); /* bad format */
    CHECK_EQ_INT(td_texture_size(NULL, &w, &h), TD_ERR_INVALID);
    CHECK_EQ_INT(td_texture_size(t, NULL, &h), TD_ERR_INVALID);
    CHECK(td_texture_pixels(NULL) == NULL);
    td_texture_destroy(NULL); /* NULL-safe */
    td_texture_destroy(t);
  }

  td_texture *red = make_texture(RED, 16, 16);
  td_texture *blue = make_texture(BLUE, 16, 16);
  CHECK(red != NULL && blue != NULL);

  /* --- scene -> layers (pure) --- */
  {
    td_scene *sc = td_scene_create();
    CHECK(sc != NULL);
    td_scene_node *a = td_scene_add(sc, TD_LAYER_BACKGROUND);
    td_scene_node *b = td_scene_add(sc, TD_LAYER_NORMAL);
    td_scene_node *c = td_scene_add(sc, TD_LAYER_TOP);
    td_scene_node *d = td_scene_add(sc, TD_LAYER_NORMAL); /* drawable? no */
    td_scene_node *e = td_scene_add(sc, TD_LAYER_NORMAL); /* hidden */
    td_scene_node *f = td_scene_add(sc, TD_LAYER_NORMAL); /* clamped */
    CHECK(a && b && c && d && e && f);
    td_scene_node_set_geometry(a, 0, 0, 16, 16);
    td_scene_node_set_geometry(b, 8, 8, 16, 16);
    td_scene_node_set_geometry(c, 20, 0, 8, 8);
    td_scene_node_set_geometry(d, 0, 0, 4, 4);
    td_scene_node_set_geometry(e, 0, 0, 4, 4);
    td_scene_node_set_geometry(f, 0, 0, 32, 32);
    td_scene_node_set_texture(a, red);
    td_scene_node_set_texture(b, blue);
    td_scene_node_set_color(c, 0, 255, 0, 255);
    td_scene_node_set_texture(e, red);
    td_scene_node_set_visible(e, 0);
    td_scene_node_set_texture(f, red);

    /* Render order: a (BACKGROUND), b and f (NORMAL), then c (TOP). */
    td_vkcomp_layer layers[8];
    uint32_t n = td_scene_build_layers(sc, layers, 8);
    CHECK_EQ_INT(n, 4); /* a, b, f, c (d/e skipped) */
    CHECK_EQ_INT(layers[0].kind, TD_VKCOMP_LAYER_SHM);
    CHECK_EQ_INT(layers[0].dst.x, 0);
    CHECK_EQ_INT(layers[0].dst.width, 16);
    CHECK_EQ_INT(layers[0].src_width, 16);
    CHECK_EQ_INT(layers[0].stride, 64);
    CHECK(layers[0].pixels == td_texture_pixels(red));

    CHECK_EQ_INT(layers[1].kind, TD_VKCOMP_LAYER_SHM);
    CHECK_EQ_INT(layers[1].dst.x, 8);
    CHECK(layers[1].pixels == td_texture_pixels(blue));

    /* f: requested 32x32 but the texture is 16x16 -> clamped, no scaling. */
    CHECK_EQ_INT(layers[2].kind, TD_VKCOMP_LAYER_SHM);
    CHECK_EQ_INT(layers[2].dst.width, 16);
    CHECK_EQ_INT(layers[2].dst.height, 16);

    CHECK_EQ_INT(layers[3].kind, TD_VKCOMP_LAYER_SOLID);
    CHECK_EQ_INT(layers[3].dst.x, 20);
    CHECK_EQ_INT(layers[3].dst.width, 8);
    CHECK_EQ_INT(layers[3].rgba[1], 255);
    CHECK_EQ_INT(layers[3].rgba[3], 255);

    /* max caps the number written. */
    CHECK_EQ_INT(td_scene_build_layers(sc, layers, 2), 2);
    CHECK_EQ_INT(td_scene_build_layers(sc, layers, 0), 0);
    CHECK_EQ_INT(td_scene_build_layers(NULL, layers, 8), 0);
    CHECK_EQ_INT(td_scene_build_layers(sc, NULL, 8), 0);

    td_scene_destroy(sc);
  }

  /* --- render (needs an ICD) --- */
  td_vkcomp *vk = NULL;
  int rc = td_vkcomp_create(&vk);
  if (rc != TD_OK || vk == NULL) {
    printf("test-scene-render: SKIP render (no Vulkan compositor ICD: %d)\n",
           rc);
    td_texture_destroy(red);
    td_texture_destroy(blue);
    if (g_failures != 0) {
      fprintf(stderr, "test-scene-render: %d failure(s)\n", g_failures);
      return 1;
    }
    printf("test-scene-render: ok\n");
    return 0;
  }
  printf("test-scene-render: device '%s' software=%d\n",
         td_vkcomp_device_name(vk), td_vkcomp_is_software(vk));

  td_scene *sc = td_scene_create();
  CHECK(sc != NULL);
  td_scene_node *a = td_scene_add(sc, TD_LAYER_NORMAL);
  td_scene_node *b = td_scene_add(sc, TD_LAYER_TOP);
  td_scene_node *c = td_scene_add(sc, TD_LAYER_OVERLAY);
  CHECK(a && b && c);
  td_scene_node_set_geometry(a, 0, 0, 16, 16);
  td_scene_node_set_texture(a, red);
  td_scene_node_set_geometry(b, 8, 8, 16, 16);
  td_scene_node_set_texture(b, blue);
  td_scene_node_set_geometry(c, 20, 0, 8, 8);
  td_scene_node_set_color(c, 0, 255, 0, 255);

  td_vkcomp_frame *frame = NULL;
  CHECK_EQ_INT(td_scene_render(sc, vk, 64, 64, &frame), TD_OK);
  if (frame != NULL) {
    int32_t fw = 0, fh = 0;
    CHECK_EQ_INT(td_vkcomp_frame_size(frame, &fw, &fh), TD_OK);
    CHECK_EQ_INT(fw, 64);
    CHECK_EQ_INT(fh, 64);
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 2, 2), 0xFF0000FFu);   /* red */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 10, 10), 0x0000FFFFu); /* blue on top */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 24, 4), 0x00FF00FFu);  /* green solid */
    CHECK_EQ_INT(td_vkcomp_frame_pixel(frame, 63, 63), 0x000000FFu); /* bg */
    td_vkcomp_frame_free(frame);
  }

  /* Cursor composited on top: a cursor drawn over the scene wins at its rect. */
  {
    td_texture *cur = make_texture(0xFFFFFFFFu, 6, 6); /* white */
    CHECK(cur != NULL);
    td_cursor *pc = td_cursor_create();
    CHECK(pc != NULL);
    CHECK_EQ_INT(td_cursor_set_texture(pc, cur, 2, 2), TD_OK);
    CHECK_EQ_INT(td_cursor_set_position(pc, 24, 24), TD_OK); /* rect 22..27 */
    td_vkcomp_frame *cf = NULL;
    CHECK_EQ_INT(td_scene_render_with_cursor(sc, pc, vk, 64, 64, &cf), TD_OK);
    if (cf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(cf, 24, 24), 0xFFFFFFFFu); /* cursor */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(cf, 2, 2), 0xFF0000FFu);   /* red */
      td_vkcomp_frame_free(cf);
    }
    /* A hidden cursor leaves the frame as the plain scene. */
    CHECK_EQ_INT(td_cursor_set_visible(pc, 0), TD_OK);
    td_vkcomp_frame *hf = NULL;
    CHECK_EQ_INT(td_scene_render_with_cursor(sc, pc, vk, 64, 64, &hf), TD_OK);
    if (hf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(hf, 24, 24), 0x000000FFu); /* bg */
      td_vkcomp_frame_free(hf);
    }
    td_cursor_destroy(pc);
    td_texture_destroy(cur);
  }

  /* Window decoration rendered on the real GPU: border, title bar and a
   * title-bar button land on the expected pixels; the content rect stays
   * transparent. */
  {
    td_decor_style dst = td_decor_default_style();
    td_decor_colors dcol = td_decor_default_colors();
    td_rect dframe = {2, 2, 80, 30};
    td_vkcomp_frame *df = NULL;
    CHECK_EQ_INT(td_decor_render(&dst, dframe, &dcol, 1, vk, 96, 64, &df),
                 TD_OK);
    if (df != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 10, 2), 0x303030FFu);  /* top border */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 2, 20), 0x303030FFu);  /* left border */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 10, 10), 0x2D5A88FFu); /* active title */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 71, 16), 0xE04040FFu); /* close button */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 40, 30), 0x000000FFu); /* content/bg */
      td_vkcomp_frame_free(df);
    }
    /* Inactive windows use the inactive title colour. */
    td_vkcomp_frame *df2 = NULL;
    CHECK_EQ_INT(td_decor_render(&dst, dframe, &dcol, 0, vk, 96, 64, &df2),
                 TD_OK);
    if (df2 != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df2, 10, 10), 0x4A4A4AFFu);
      td_vkcomp_frame_free(df2);
    }
    /* An undecorated frame has nothing to draw. */
    td_decor_style bare = {0, 0, 0};
    td_vkcomp_frame *df3 = NULL;
    CHECK_EQ_INT(td_decor_render(&bare, dframe, &dcol, 1, vk, 96, 64, &df3),
                 TD_ERR_NOTFOUND);
    CHECK(df3 == NULL);
    /* Validation. */
    CHECK_EQ_INT(td_decor_render(&dst, dframe, &dcol, 1, NULL, 96, 64, &df3),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_decor_render(&dst, dframe, &dcol, 1, vk, 0, 64, &df3),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_decor_render(&dst, dframe, &dcol, 1, vk, 96, 64, NULL),
                 TD_ERR_INVALID);
  }

  /* Pure: window = decoration layers + one content layer. */
  {
    td_decor_style st = td_decor_default_style();
    td_decor_colors col = td_decor_default_colors();
    td_rect frame = {0, 0, 200, 30}; /* wide enough for all three buttons */
    td_scene_node_info info;
    memset(&info, 0, sizeof(info));
    td_vkcomp_layer wl[16];
    /* Colour content -> 8 decoration layers + 1 SOLID content. */
    info.has_color = 1;
    info.color[0] = 10;
    info.color[1] = 20;
    info.color[2] = 30;
    info.color[3] = 255;
    uint32_t wn = td_window_build_layers(&st, &col, frame, 1, &info, wl, 16);
    CHECK_EQ_INT(wn, 9);
    CHECK_EQ_INT(wl[8].kind, TD_VKCOMP_LAYER_SOLID);
    td_rect content;
    CHECK_EQ_INT(td_decor_content_rect(&st, frame, &content), TD_OK);
    CHECK_EQ_INT(wl[8].dst.x, content.x);
    CHECK_EQ_INT(wl[8].dst.y, content.y);
    CHECK_EQ_INT(wl[8].dst.width, content.w);
    CHECK_EQ_INT(wl[8].dst.height, content.h);
    CHECK_EQ_INT(wl[8].rgba[0], 10);
    /* No payload -> decoration only. */
    memset(&info, 0, sizeof(info));
    CHECK_EQ_INT(td_window_build_layers(&st, &col, frame, 0, &info, wl, 16),
                 8);
    /* Validation. */
    CHECK_EQ_INT(td_window_build_layers(NULL, &col, frame, 1, &info, wl, 16),
                 0);
    CHECK_EQ_INT(td_window_build_layers(&st, NULL, frame, 1, &info, wl, 16),
                 0);
    CHECK_EQ_INT(td_window_build_layers(&st, &col, frame, 1, NULL, wl, 16), 0);
    CHECK_EQ_INT(td_window_build_layers(&st, &col, frame, 1, &info, NULL, 16),
                 0);
    CHECK_EQ_INT(td_window_build_layers(&st, &col, frame, 1, &info, wl, 0), 0);
  }

  /* Desktop composition on the real GPU: two decorated windows (one focused),
   * content inside each frame, and the cursor on top. */
  {
    td_decor_style st = td_decor_default_style();
    td_decor_colors col = td_decor_default_colors();
    td_texture *cr = make_texture(RED, 38, 11);
    td_texture *cb = make_texture(BLUE, 38, 11);
    CHECK(cr != NULL && cb != NULL);
    td_scene *ds = td_scene_create();
    CHECK(ds != NULL);
    td_scene_node *w1 = td_scene_add(ds, TD_LAYER_NORMAL);
    td_scene_node *w2 = td_scene_add(ds, TD_LAYER_NORMAL);
    CHECK(w1 && w2);
    td_scene_node_set_geometry(w1, 10, 10, 40, 40);
    td_scene_node_set_texture(w1, cr);
    td_scene_node_set_geometry(w2, 60, 10, 40, 40);
    td_scene_node_set_texture(w2, cb);

    td_wm *wm = td_wm_create();
    CHECK(wm != NULL);
    CHECK_EQ_INT(td_wm_manage(wm, w1), TD_OK);
    CHECK_EQ_INT(td_wm_manage(wm, w2), TD_OK);
    CHECK_EQ_INT(td_wm_focus(wm, w1), TD_OK); /* w1 active, w2 inactive */

    td_texture *cur = make_texture(0xFFFFFFFFu, 4, 4);
    td_cursor *pc = td_cursor_create();
    CHECK(cur != NULL && pc != NULL);
    CHECK_EQ_INT(td_cursor_set_texture(pc, cur, 0, 0), TD_OK);
    CHECK_EQ_INT(td_cursor_set_position(pc, 5, 5), TD_OK);

    td_vkcomp_frame *df = NULL;
    CHECK_EQ_INT(td_desktop_render(ds, wm, &st, &col, pc, vk, 110, 64, &df),
                 TD_OK);
    if (df != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 20, 10), 0x303030FFu); /* w1 top border */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 20, 20), 0x2D5A88FFu); /* w1 active title */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 20, 40), 0xFF0000FFu); /* w1 content red */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 70, 20), 0x4A4A4AFFu); /* w2 inactive */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 70, 40), 0x0000FFFFu); /* w2 content blue */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 6, 6), 0xFFFFFFFFu);   /* cursor on top */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(df, 55, 55), 0x000000FFu); /* desktop bg */
      td_vkcomp_frame_free(df);
    }
    /* No cursor still draws the windows. */
    td_vkcomp_frame *nf = NULL;
    CHECK_EQ_INT(td_desktop_render(ds, wm, &st, &col, NULL, vk, 110, 64, &nf),
                 TD_OK);
    if (nf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(nf, 20, 20), 0x2D5A88FFu);
      td_vkcomp_frame_free(nf);
    }
    /* Unmanaged/undecorated path: wm NULL draws nodes plainly. */
    td_vkcomp_frame *pf = NULL;
    CHECK_EQ_INT(td_desktop_render(ds, NULL, NULL, NULL, NULL, vk, 110, 64,
                                   &pf),
                 TD_OK);
    if (pf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(pf, 12, 12), 0xFF0000FFu); /* no border */
      td_vkcomp_frame_free(pf);
    }
    /* Slide transition: every layer shifts horizontally by shift_x. */
    td_vkcomp_frame *sf = NULL;
    CHECK_EQ_INT(td_desktop_render_shifted(ds, wm, &st, &col, pc, 5, vk, 110, 64,
                                           &sf),
                 TD_OK);
    if (sf != NULL) {
      /* w1's top border (normally at x=11) moved right by 5. */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(sf, 12, 10), 0x000000FFu);
      CHECK_EQ_INT(td_vkcomp_frame_pixel(sf, 17, 10), 0x303030FFu);
      /* The cursor (normally at x=5) moved right by 5 too. */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(sf, 11, 6), 0xFFFFFFFFu);
      CHECK_EQ_INT(td_vkcomp_frame_pixel(sf, 6, 6), 0x000000FFu);
      td_vkcomp_frame_free(sf);
    }
    td_vkcomp_frame *se = NULL;
    CHECK_EQ_INT(td_desktop_render_shifted(NULL, wm, &st, &col, pc, 5, vk, 110,
                                           64, &se),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_desktop_render_shifted(ds, wm, &st, &col, pc, 5, NULL, 110,
                                           64, &se),
                 TD_ERR_INVALID);
    /* Panels/overlays composited in bands around the windows. */
    td_texture *mg = make_texture(MAGENTA, 8, 8);
    CHECK(mg != NULL);
    td_widget_panel pl[4];
    memset(pl, 0, sizeof(pl));
    /* background green over the top strip (under every window) */
    pl[0].has_color = 1;
    pl[0].color[0] = 0;
    pl[0].color[1] = 200;
    pl[0].color[2] = 0;
    pl[0].color[3] = 255;
    pl[0].rect = (td_rect){0, 0, 110, 14};
    pl[0].band = TD_PANEL_BACKGROUND;
    /* top red strip over the same strip (above the windows) */
    pl[1].has_color = 1;
    pl[1].color[0] = 255;
    pl[1].color[1] = 0;
    pl[1].color[2] = 0;
    pl[1].color[3] = 255;
    pl[1].rect = (td_rect){0, 0, 110, 6};
    pl[1].band = TD_PANEL_TOP;
    /* overlay blue over w1's content (above the windows) */
    pl[2].has_color = 1;
    pl[2].color[0] = 0;
    pl[2].color[1] = 0;
    pl[2].color[2] = 255;
    pl[2].color[3] = 255;
    pl[2].rect = (td_rect){20, 40, 10, 6};
    pl[2].band = TD_PANEL_OVERLAY;
    /* a texture panel (magenta) off to the right */
    pl[3].texture = mg;
    pl[3].rect = (td_rect){100, 55, 8, 8};
    pl[3].band = TD_PANEL_TOP;
    td_vkcomp_frame *lf = NULL;
    CHECK_EQ_INT(td_desktop_render_panels(ds, wm, &st, &col, pc, pl, 4, vk, 110,
                                          64, &lf),
                 TD_OK);
    if (lf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 2, 2), 0xFF0000FFu);   /* top over bg */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 55, 8), 0x00C800FFu);  /* background */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 20, 10), 0x303030FFu); /* window over bg */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 20, 40), 0x0000FFFFu); /* overlay over content */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 6, 6), 0xFFFFFFFFu);   /* cursor over top */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 6, 2), 0xFF0000FFu);   /* top, no cursor */
      CHECK_EQ_INT(td_vkcomp_frame_pixel(lf, 102, 57), 0xFF00FFFFu); /* texture panel */
      td_vkcomp_frame_free(lf);
    }
    /* Panels may be omitted (same as plain desktop), NULL with count > 0 fails. */
    td_vkcomp_frame *zf = NULL;
    CHECK_EQ_INT(td_desktop_render_panels(ds, wm, &st, &col, pc, NULL, 0, vk,
                                          110, 64, &zf),
                 TD_OK);
    if (zf != NULL) {
      CHECK_EQ_INT(td_vkcomp_frame_pixel(zf, 20, 40), 0xFF0000FFu); /* no overlay */
      td_vkcomp_frame_free(zf);
    }
    CHECK_EQ_INT(td_desktop_render_panels(ds, wm, &st, &col, pc, NULL, 2, vk,
                                          110, 64, &zf),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_desktop_render_panels(ds, wm, &st, &col, pc, pl, -1, vk,
                                          110, 64, &zf),
                 TD_ERR_INVALID);
    td_texture_destroy(mg);
    /* Validation. */
    td_vkcomp_frame *ef = NULL;
    CHECK_EQ_INT(td_desktop_render(NULL, wm, &st, &col, pc, vk, 110, 64, &ef),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_desktop_render(ds, wm, &st, &col, pc, NULL, 110, 64, &ef),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_desktop_render(ds, wm, &st, &col, pc, vk, 0, 64, &ef),
                 TD_ERR_INVALID);
    CHECK_EQ_INT(td_desktop_render(ds, wm, &st, &col, pc, vk, 110, 64, NULL),
                 TD_ERR_INVALID);
    /* A scene with no drawable node is NOTFOUND. */
    td_scene *blank = td_scene_create();
    CHECK(blank != NULL);
    td_vkcomp_frame *bf = NULL;
    CHECK_EQ_INT(td_desktop_render(blank, NULL, NULL, NULL, NULL, vk, 8, 8, &bf),
                 TD_ERR_NOTFOUND);
    CHECK(bf == NULL);

    td_scene_destroy(blank);
    td_cursor_destroy(pc);
    td_texture_destroy(cur);
    td_texture_destroy(cr);
    td_texture_destroy(cb);
    td_wm_destroy(wm);
    td_scene_destroy(ds);
  }

  /* Empty scene and argument validation. */
  td_scene *empty = td_scene_create();
  CHECK(empty != NULL);
  td_vkcomp_frame *f2 = NULL;
  CHECK_EQ_INT(td_scene_render(empty, vk, 8, 8, &f2), TD_ERR_NOTFOUND);
  CHECK(f2 == NULL);
  td_scene_destroy(empty);
  CHECK_EQ_INT(td_scene_render(NULL, vk, 8, 8, &f2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_render(sc, NULL, 8, 8, &f2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_render(sc, vk, 0, 8, &f2), TD_ERR_INVALID);
  CHECK_EQ_INT(td_scene_render(sc, vk, 8, 8, NULL), TD_ERR_INVALID);

  td_scene_destroy(sc);
  td_vkcomp_destroy(vk);
  td_texture_destroy(red);
  td_texture_destroy(blue);

  if (g_failures != 0) {
    fprintf(stderr, "test-scene-render: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-scene-render: ok\n");
  return 0;
}
