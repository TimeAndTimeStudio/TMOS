/* test-scanout.c — pure scanout modifier choice + fb build. */
#include <string.h>

#include "test.h"
#include "td-error.h"
#include "td-kms.h"
#include "td-scanout.h"

int main(void) {
  /* --- modifier choice --- */
  {
    uint64_t out = 123;
    /* empty list -> not found */
    CHECK(td_scanout_pick_modifier(NULL, 0, &out) != 0);
    uint64_t none[1] = {TD_DRM_FORMAT_MOD_INVALID};
    CHECK(td_scanout_pick_modifier(none, 1, &out) != 0);

    /* linear present -> chosen even if not first */
    uint64_t with_linear[3] = {0x0100000000000002ull, TD_DRM_FORMAT_MOD_LINEAR,
                               0x0100000000000009ull};
    CHECK_EQ_INT(td_scanout_pick_modifier(with_linear, 3, &out), 0);
    CHECK(out == TD_DRM_FORMAT_MOD_LINEAR);

    /* no linear -> first valid, skipping INVALID */
    uint64_t tiled[3] = {TD_DRM_FORMAT_MOD_INVALID, 0x0100000000000002ull,
                         0x0100000000000009ull};
    CHECK_EQ_INT(td_scanout_pick_modifier(tiled, 3, &out), 0);
    CHECK(out == 0x0100000000000002ull);
  }

  /* --- buffer -> KMS fb --- */
  {
    td_scanout_buffer buf;
    memset(&buf, 0, sizeof(buf));
    buf.dmabuf_fd = 9;
    buf.width = 1920;
    buf.height = 1080;
    buf.format = TD_KMS_FORMAT_ARGB8888;
    buf.stride = 1920 * 4;
    buf.offset = 0;
    buf.modifier = TD_DRM_FORMAT_MOD_LINEAR;

    td_kms_fb fb;
    CHECK_EQ_INT(td_scanout_buffer_to_fb(&buf, 77, &fb), 0);
    CHECK_EQ_INT(fb.width, 1920);
    CHECK_EQ_INT(fb.height, 1080);
    CHECK_EQ_INT(fb.format, TD_KMS_FORMAT_ARGB8888);
    CHECK_EQ_INT(fb.plane_count, 1);
    CHECK_EQ_INT(fb.handles[0], 77);
    CHECK_EQ_INT(fb.pitches[0], 7680);
    CHECK_EQ_INT(fb.offsets[0], 0);
    CHECK(fb.modifiers[0] == TD_DRM_FORMAT_MOD_LINEAR);

    /* the produced fb feeds the ADDFB2 builder cleanly */
    td_kms_addfb2_req req;
    CHECK_EQ_INT(td_kms_fill_addfb2(&fb, &req), 0);
    CHECK_EQ_INT(req.handles[0], 77);
    CHECK_EQ_INT(req.pixel_format, TD_KMS_FORMAT_ARGB8888);

    /* bad inputs */
    CHECK(td_scanout_buffer_to_fb(&buf, 0, &fb) != 0); /* no GEM handle */
    CHECK(td_scanout_buffer_to_fb(NULL, 1, &fb) != 0);
    CHECK(td_scanout_buffer_to_fb(&buf, 1, NULL) != 0);
    buf.stride = 0;
    CHECK(td_scanout_buffer_to_fb(&buf, 1, &fb) != 0);
  }

  /* --- dumb-buffer presenter: pure helpers + open failure --- */
  {
    CHECK_EQ_INT(td_scanout_pitch(0), 0);
    CHECK_EQ_INT(td_scanout_pitch(1920), 7680);
    CHECK_EQ_INT(td_scanout_pitch(0x40000000u), 0); /* overflow guard */

    /* BGRA8 rows convert to XRGB8888 words (B,G,R,A bytes -> 0x00RRGGBB). */
    const uint8_t bgra[8] = {0x10, 0x20, 0x30, 0xff, /* B=10 G=20 R=30 */
                             0x00, 0x00, 0xff, 0x80}; /* B=0 G=0 R=ff */
    uint32_t xrgb[2] = {0, 0};
    CHECK_EQ_INT(td_scanout_convert_row(bgra, xrgb, 2), 2);
    CHECK_EQ_INT(xrgb[0], 0x00302010u);
    CHECK_EQ_INT(xrgb[1], 0x00ff0000u);
    CHECK_EQ_INT(td_scanout_convert_row(NULL, xrgb, 2), 0);
    CHECK_EQ_INT(td_scanout_convert_row(bgra, NULL, 2), 0);
    CHECK_EQ_INT(td_scanout_convert_row(bgra, xrgb, 0), 0);

    /* refresh period from the mode's vrefresh (fallback 60 Hz) */
    CHECK_EQ_INT(td_scanout_refresh_ns(0), 16666667);
    CHECK_EQ_INT(td_scanout_refresh_ns(60), 16666666);
    CHECK_EQ_INT(td_scanout_refresh_ns(75), 13333333);

    /* bad handles/sources are rejected before any ioctl */
    td_scanout_target *t = NULL;
    CHECK(td_scanout_target_open(NULL, &t) != TD_OK);
    CHECK(t == NULL);
    CHECK(td_scanout_target_open("/nonexistent/td-card", &t) != TD_OK);
    CHECK(t == NULL);
    CHECK_EQ_INT(td_scanout_target_width(NULL), 0);
    CHECK_EQ_INT(td_scanout_target_height(NULL), 0);
    CHECK(td_scanout_target_output(NULL)[0] == '\0');
    CHECK_EQ_INT(td_scanout_target_flip_count(NULL), 0);
    CHECK_EQ_INT(td_scanout_target_last_flip_ns(NULL), 0);
    CHECK_EQ_INT(td_scanout_target_refresh_ns(NULL), 0);
    CHECK_EQ_INT(td_scanout_target_vrefresh(NULL), 0);
    CHECK(td_scanout_target_present(NULL, bgra, 1, 1, 4) != TD_OK);
    td_scanout_target_close(NULL); /* no-op */
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-scanout: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-scanout: ok\n");
  return 0;
}
