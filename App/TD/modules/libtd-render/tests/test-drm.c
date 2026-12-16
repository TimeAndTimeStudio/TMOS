/* test-drm.c — pure DRM/KMS output + mode selection (fixtures, no hardware). */
#include <stdlib.h>
#include <string.h>

#include "test.h"
#include "td-core.h"
#include "td-drm.h"

static td_drm_mode mk_mode(uint32_t w, uint32_t h, uint32_t refresh, uint32_t type) {
  td_drm_mode m;
  memset(&m, 0, sizeof(m));
  m.hdisplay = w;
  m.vdisplay = h;
  m.vrefresh = refresh;
  m.type = type;
  return m;
}

int main(void) {
  /* --- connection-state values must match the DRM UAPI exactly ---
   * (DRM_MODE_CONNECTED=1, DRM_MODE_DISCONNECTED=2, DRM_MODE_UNKNOWNCONNECTION=3).
   * Swapping these makes select_output treat connected connectors as absent. */
  CHECK_EQ_INT(TD_DRM_CONNECTED, 1);
  CHECK_EQ_INT(TD_DRM_DISCONNECTED, 2);
  CHECK_EQ_INT(TD_DRM_UNKNOWN, 3);

  /* --- pick_mode: preferred wins even at lower resolution --- */
  {
    td_drm_connector c;
    memset(&c, 0, sizeof(c));
    c.mode_count = 2;
    c.modes = calloc(2, sizeof(td_drm_mode));
    c.modes[0] = mk_mode(3840, 2160, 60, 0);
    c.modes[1] = mk_mode(1920, 1080, 60, TD_DRM_MODE_PREFERRED);
    c.preferred = 1;
    td_drm_mode out;
    CHECK_EQ_INT(td_drm_pick_mode(&c, &out), 0);
    CHECK_EQ_INT(out.hdisplay, 1920);
    free(c.modes);
  }

  /* --- pick_mode: no preferred -> highest refresh, then highest pixels --- */
  {
    td_drm_connector c;
    memset(&c, 0, sizeof(c));
    c.mode_count = 3;
    c.modes = calloc(3, sizeof(td_drm_mode));
    c.modes[0] = mk_mode(1920, 1080, 60, 0);
    c.modes[1] = mk_mode(1280, 720, 120, 0);
    c.modes[2] = mk_mode(2560, 1440, 60, 0);
    c.preferred = -1;
    td_drm_mode out;
    CHECK_EQ_INT(td_drm_pick_mode(&c, &out), 0);
    CHECK_EQ_INT(out.vrefresh, 120); /* 120 Hz beats the rest */
    free(c.modes);
  }

  /* --- select_output: skips disconnected and mode-less connectors --- */
  {
    td_drm_resources r;
    memset(&r, 0, sizeof(r));
    r.count_crtcs = 1;
    r.crtcs = calloc(1, sizeof(td_drm_crtc));
    r.crtcs[0].id = 10;
    r.count_connectors = 3;
    r.connectors = calloc(3, sizeof(td_drm_connector));

    /* 0: disconnected with a mode */
    r.connectors[0].id = 1;
    r.connectors[0].connection = TD_DRM_DISCONNECTED;
    r.connectors[0].mode_count = 1;
    r.connectors[0].modes = calloc(1, sizeof(td_drm_mode));
    r.connectors[0].modes[0] = mk_mode(1024, 768, 60, 0);
    /* 1: connected but no modes */
    r.connectors[1].id = 2;
    r.connectors[1].connection = TD_DRM_CONNECTED;
    /* 2: connected, has modes, no bound crtc -> use first crtc */
    r.connectors[2].id = 3;
    r.connectors[2].connection = TD_DRM_CONNECTED;
    td_strlcpy(r.connectors[2].name, "DP-1", sizeof(r.connectors[2].name));
    r.connectors[2].mode_count = 1;
    r.connectors[2].modes = calloc(1, sizeof(td_drm_mode));
    r.connectors[2].modes[0] = mk_mode(1920, 1080, 60, 0);
    r.connectors[2].preferred = -1;

    td_drm_output out;
    CHECK_EQ_INT(td_drm_select_output(&r, &out), 0);
    CHECK_EQ_INT(out.connector_id, 3);
    CHECK_EQ_INT(out.crtc_id, 10); /* fell back to the only CRTC */
    CHECK_EQ_INT(out.width, 1920);
    CHECK(strcmp(out.name, "DP-1") == 0);
    td_drm_resources_free(&r);
  }

  /* --- select_output: nothing connected -> NOTFOUND --- */
  {
    td_drm_resources r;
    memset(&r, 0, sizeof(r));
    r.count_connectors = 1;
    r.connectors = calloc(1, sizeof(td_drm_connector));
    r.connectors[0].connection = TD_DRM_DISCONNECTED;
    td_drm_output out;
    CHECK(td_drm_select_output(&r, &out) != 0);
    td_drm_resources_free(&r);
  }

  /* --- choose_output returns the matching mode --- */
  {
    td_drm_resources r;
    memset(&r, 0, sizeof(r));
    r.count_connectors = 1;
    r.connectors = calloc(1, sizeof(td_drm_connector));
    r.connectors[0].id = 7;
    r.connectors[0].connection = TD_DRM_CONNECTED;
    r.connectors[0].crtc_id = 20;
    r.connectors[0].mode_count = 1;
    r.connectors[0].modes = calloc(1, sizeof(td_drm_mode));
    r.connectors[0].modes[0] = mk_mode(2560, 1440, 144, 0);
    r.connectors[0].preferred = -1;
    td_drm_output out;
    td_drm_mode mode;
    CHECK_EQ_INT(td_drm_choose_output(&r, &out, &mode), 0);
    CHECK_EQ_INT(out.crtc_id, 20);
    CHECK_EQ_INT(mode.hdisplay, 2560);
    CHECK_EQ_INT(mode.vrefresh, 144);
    td_drm_resources_free(&r);
  }

  /* --- snapshot: connected connectors only, mode picked, CRTC fallback --- */
  {
    td_drm_resources r;
    memset(&r, 0, sizeof(r));
    r.count_crtcs = 2;
    r.crtcs = calloc(2, sizeof(td_drm_crtc));
    r.crtcs[0].id = 10;
    r.crtcs[1].id = 11;
    r.count_connectors = 3;
    r.connectors = calloc(3, sizeof(td_drm_connector));
    /* 0: unplugged */
    r.connectors[0].id = 1;
    r.connectors[0].connection = TD_DRM_DISCONNECTED;
    r.connectors[0].mode_count = 1;
    r.connectors[0].modes = calloc(1, sizeof(td_drm_mode));
    r.connectors[0].modes[0] = mk_mode(1024, 768, 60, 0);
    /* 1: HDMI-1 bound to CRTC 11, preferred 1080p */
    r.connectors[1].id = 2;
    r.connectors[1].connection = TD_DRM_CONNECTED;
    r.connectors[1].crtc_id = 11;
    td_strlcpy(r.connectors[1].name, "HDMI-1", sizeof(r.connectors[1].name));
    r.connectors[1].mode_count = 2;
    r.connectors[1].modes = calloc(2, sizeof(td_drm_mode));
    r.connectors[1].modes[0] = mk_mode(3840, 2160, 30, 0);
    r.connectors[1].modes[1] = mk_mode(1920, 1080, 60, TD_DRM_MODE_PREFERRED);
    r.connectors[1].preferred = 1;
    /* 2: DP-2 unbound -> falls back to CRTC 10 */
    r.connectors[2].id = 3;
    r.connectors[2].connection = TD_DRM_CONNECTED;
    td_strlcpy(r.connectors[2].name, "DP-2", sizeof(r.connectors[2].name));
    r.connectors[2].mode_count = 1;
    r.connectors[2].modes = calloc(1, sizeof(td_drm_mode));
    r.connectors[2].modes[0] = mk_mode(2560, 1440, 75, 0);
    r.connectors[2].preferred = -1;

    td_drm_output_snapshot snap[4];
    memset(snap, 0, sizeof(snap));
    uint32_t n = td_drm_snapshot(&r, snap, 4);
    CHECK_EQ_INT(n, 2);
    CHECK_EQ_INT(snap[0].connector_id, 2);
    CHECK(strcmp(snap[0].name, "HDMI-1") == 0);
    CHECK_EQ_INT(snap[0].width, 1920); /* preferred mode wins */
    CHECK_EQ_INT(snap[0].crtc_id, 11);
    CHECK_EQ_INT(snap[1].connector_id, 3);
    CHECK_EQ_INT(snap[1].crtc_id, 10);
    CHECK_EQ_INT(snap[1].height, 1440);
    CHECK_EQ_INT(snap[1].vrefresh, 75);
    /* A short buffer reports the total but only fills what fits. */
    td_drm_output_snapshot one[1];
    memset(one, 0xAA, sizeof(one));
    CHECK_EQ_INT(td_drm_snapshot(&r, one, 1), 2);
    CHECK_EQ_INT(one[0].connector_id, 2);

    /* --- diff: unchanged snapshots produce no events --- */
    td_drm_hotplug_event ev[4];
    memset(ev, 0, sizeof(ev));
    CHECK_EQ_INT(td_drm_diff(snap, 2, snap, 2, ev, 4), 0);
    CHECK_EQ_INT(td_drm_diff(NULL, 0, NULL, 0, ev, 4), 0);

    /* --- diff: unplug DP-2 -> one REMOVED for connector 3 --- */
    CHECK_EQ_INT(td_drm_diff(snap, 2, snap, 1, ev, 4), 1);
    CHECK_EQ_INT(ev[0].kind, TD_DRM_HOTPLUG_REMOVED);
    CHECK_EQ_INT(ev[0].out.connector_id, 3);
    CHECK(strcmp(ev[0].out.name, "DP-2") == 0);

    /* --- diff: plug DP-2 back -> one ADDED for connector 3 --- */
    CHECK_EQ_INT(td_drm_diff(snap, 1, snap, 2, ev, 4), 1);
    CHECK_EQ_INT(ev[0].kind, TD_DRM_HOTPLUG_ADDED);
    CHECK_EQ_INT(ev[0].out.connector_id, 3);

    /* --- diff: HDMI-1 moves to 4K@60 -> CHANGED with new geometry --- */
    td_drm_output_snapshot moved[2];
    memcpy(moved, snap, sizeof(moved));
    moved[0].width = 3840;
    moved[0].height = 2160;
    moved[0].vrefresh = 60;
    CHECK_EQ_INT(td_drm_diff(snap, 2, moved, 2, ev, 4), 1);
    CHECK_EQ_INT(ev[0].kind, TD_DRM_HOTPLUG_CHANGED);
    CHECK_EQ_INT(ev[0].out.connector_id, 2);
    CHECK_EQ_INT(ev[0].out.width, 3840);

    /* --- diff: swap the whole set -> remove + add, in that order --- */
    td_drm_output_snapshot other[1];
    memset(other, 0, sizeof(other));
    other[0].connector_id = 9;
    td_strlcpy(other[0].name, "DP-9", sizeof(other[0].name));
    other[0].width = 1280;
    other[0].height = 720;
    CHECK_EQ_INT(td_drm_diff(snap, 2, other, 1, ev, 4), 3);
    CHECK_EQ_INT(ev[0].kind, TD_DRM_HOTPLUG_REMOVED);
    CHECK_EQ_INT(ev[1].kind, TD_DRM_HOTPLUG_REMOVED);
    CHECK_EQ_INT(ev[2].kind, TD_DRM_HOTPLUG_ADDED);
    CHECK_EQ_INT(ev[2].out.connector_id, 9);

    /* --- diff: tiny capacity reports the total and truncates safely --- */
    CHECK_EQ_INT(td_drm_diff(snap, 2, other, 1, ev, 1), 3);
    CHECK_EQ_INT(ev[0].kind, TD_DRM_HOTPLUG_REMOVED);
    td_drm_resources_free(&r);
  }

  /* --- poll: bad fd and NULL count are rejected without touching output --- */
  {
    td_drm_output_snapshot out[2];
    uint32_t n = 7;
    CHECK(td_drm_poll(-1, out, 2, &n) != TD_OK);
    CHECK_EQ_INT(n, 7);
    CHECK(td_drm_poll(0, out, 2, NULL) != TD_OK);
  }

  if (g_failures != 0) {
    fprintf(stderr, "test-drm: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-drm: ok\n");
  return 0;
}
