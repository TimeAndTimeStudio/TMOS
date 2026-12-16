/* test-kms.c — pure ADDFB2 request builder + page-flip state machine. */
#include <string.h>

#include "test.h"
#include "td-core.h"
#include "td-error.h"
#include "td-kms.h"

static td_kms_fb one_plane(void) {
  td_kms_fb fb;
  memset(&fb, 0, sizeof(fb));
  fb.width = 1920;
  fb.height = 1080;
  fb.format = TD_KMS_FORMAT_XRGB8888;
  fb.plane_count = 1;
  fb.handles[0] = 42;
  fb.pitches[0] = 1920 * 4;
  fb.offsets[0] = 0;
  fb.modifiers[0] = 0; /* linear */
  return fb;
}

int main(void) {
  /* --- fill_addfb2: valid single plane --- */
  {
    td_kms_fb fb = one_plane();
    td_kms_addfb2_req req;
    CHECK_EQ_INT(td_kms_fill_addfb2(&fb, &req), 0);
    CHECK_EQ_INT(req.width, 1920);
    CHECK_EQ_INT(req.height, 1080);
    CHECK_EQ_INT(req.pixel_format, TD_KMS_FORMAT_XRGB8888);
    CHECK_EQ_INT(req.handles[0], 42);
    CHECK_EQ_INT(req.pitches[0], 7680);
    CHECK_EQ_INT(req.offsets[0], 0);
    CHECK_EQ_INT(req.modifier[0], 0);
  }

  /* --- fill_addfb2: multi-plane keeps per-plane data --- */
  {
    td_kms_fb fb = one_plane();
    fb.plane_count = 2;
    fb.handles[1] = 43;
    fb.pitches[1] = 960;
    fb.offsets[1] = 4096;
    fb.modifiers[1] = 0x0100000000000002ull;
    td_kms_addfb2_req req;
    CHECK_EQ_INT(td_kms_fill_addfb2(&fb, &req), 0);
    CHECK_EQ_INT(req.handles[1], 43);
    CHECK_EQ_INT(req.pitches[1], 960);
    CHECK_EQ_INT(req.offsets[1], 4096);
    CHECK(req.modifier[1] == 0x0100000000000002ull);
  }

  /* --- fill_addfb2: rejects bad descriptors --- */
  {
    td_kms_addfb2_req req;
    td_kms_fb fb = one_plane();
    fb.plane_count = 0;
    CHECK(td_kms_fill_addfb2(&fb, &req) != 0);

    fb = one_plane();
    fb.handles[0] = 0;
    CHECK(td_kms_fill_addfb2(&fb, &req) != 0);

    fb = one_plane();
    fb.pitches[0] = 0;
    CHECK(td_kms_fill_addfb2(&fb, &req) != 0);

    fb = one_plane();
    fb.plane_count = TD_KMS_MAX_PLANES + 1;
    CHECK(td_kms_fill_addfb2(&fb, &req) != 0);

    fb = one_plane();
    fb.width = 0;
    CHECK(td_kms_fill_addfb2(&fb, &req) != 0);

    CHECK(td_kms_fill_addfb2(NULL, &req) != 0);
  }

  /* --- flip state machine --- */
  {
    td_flip_state st;
    td_flip_state_init(&st, 99);
    CHECK_EQ_INT(st.crtc_id, 99);
    CHECK_EQ_INT(st.in_flight, 0);

    CHECK_EQ_INT(td_flip_state_begin(&st, 1000), 0);
    CHECK_EQ_INT(st.in_flight, 1);
    CHECK_EQ_INT(st.submitted, 1);
    CHECK_EQ_INT(td_flip_state_begin(&st, 1001), TD_ERR_BUSY);

    int current = 0;
    CHECK_EQ_INT(td_flip_state_complete(&st, 1000, &current), 0);
    CHECK_EQ_INT(current, 1);
    CHECK_EQ_INT(st.in_flight, 0);
    CHECK(st.completed == 1000);

    /* a completion without a pending flip is dropped */
    current = 5;
    CHECK(td_flip_state_complete(&st, 1000, &current) != 0);
    CHECK_EQ_INT(current, 0);
    CHECK(st.dropped >= 1);

    /* mismatched completion while in flight is dropped */
    CHECK_EQ_INT(td_flip_state_begin(&st, 2000), 0);
    CHECK(td_flip_state_complete(&st, 9999, &current) != 0);
    CHECK_EQ_INT(st.in_flight, 1); /* still waiting for 2000 */
    CHECK_EQ_INT(td_flip_state_complete(&st, 2000, &current), 0);
    CHECK_EQ_INT(current, 1);
  }

  /* --- modeinfo expansion --- */
  {
    td_drm_mode m;
    memset(&m, 0, sizeof(m));
    m.clock = 148500;
    m.hdisplay = 1920;
    m.hsync_start = 2008;
    m.hsync_end = 2052;
    m.htotal = 2200;
    m.vdisplay = 1080;
    m.vsync_start = 1084;
    m.vsync_end = 1089;
    m.vtotal = 1125;
    m.vrefresh = 60;
    m.type = TD_DRM_MODE_PREFERRED;
    td_strlcpy(m.name, "1920x1080", sizeof(m.name));

    td_kms_modeinfo mi;
    CHECK_EQ_INT(td_kms_fill_modeinfo(&m, &mi), 0);
    CHECK_EQ_INT(mi.hdisplay, 1920);
    CHECK_EQ_INT(mi.vdisplay, 1080);
    CHECK_EQ_INT(mi.htotal, 2200);
    CHECK_EQ_INT(mi.vtotal, 1125);
    CHECK_EQ_INT(mi.vrefresh, 60);
    CHECK_EQ_INT(mi.type, TD_DRM_MODE_PREFERRED);
    CHECK(strcmp(mi.name, "1920x1080") == 0);

    /* rejects a mode with no dimensions, and NULL */
    td_drm_mode bad;
    memset(&bad, 0, sizeof(bad));
    CHECK(td_kms_fill_modeinfo(&bad, &mi) != 0);
    CHECK(td_kms_fill_modeinfo(NULL, &mi) != 0);
    CHECK(td_kms_fill_modeinfo(&m, NULL) != 0);
  }

  /* --- dumb buffer argument validation (pure; rejected before any ioctl) --- */
  {
    td_kms_dumb d;
    uint64_t off = 0;
    CHECK_EQ_INT(td_kms_dumb_create(-1, 100, 100, 32, &d), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_create(3, 0, 100, 32, &d), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_create(3, 100, 0, 32, &d), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_create(3, 100, 100, 0, &d), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_create(3, 100, 100, 32, NULL), TD_ERR_INVALID);
    memset(&d, 0, sizeof(d));
    CHECK_EQ_INT(td_kms_dumb_map(-1, &d, &off), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_map(3, &d, &off), TD_ERR_INVALID); /* handle 0 */
    CHECK_EQ_INT(td_kms_dumb_map(3, NULL, &off), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_map(3, &d, NULL), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_destroy(-1, 5), TD_ERR_INVALID);
    CHECK_EQ_INT(td_kms_dumb_destroy(3, 0), TD_ERR_INVALID);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-kms: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-kms: ok\n");
  return 0;
}