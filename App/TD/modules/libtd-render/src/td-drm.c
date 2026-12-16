/* td-drm.c — pure output selection + raw KMS ioctl enumeration. */
#include "td-drm.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "td-core.h"

/* --- minimal kernel UAPI mirrors (no libdrm) ------------------------------ */

struct k_mode_modeinfo {
  uint32_t clock;
  uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
  uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
  uint32_t vrefresh;
  uint32_t flags;
  uint32_t type;
  char name[32];
};

struct k_mode_card_res {
  uint64_t fb_id_ptr;
  uint64_t crtc_id_ptr;
  uint64_t connector_id_ptr;
  uint64_t encoder_id_ptr;
  uint32_t count_fbs;
  uint32_t count_crtcs;
  uint32_t count_connectors;
  uint32_t count_encoders;
  uint32_t min_width, max_width, min_height, max_height;
};

struct k_mode_get_connector {
  uint64_t encoders_ptr;
  uint64_t modes_ptr;
  uint64_t props_ptr;
  uint64_t prop_values_ptr;
  uint32_t count_modes;
  uint32_t count_props;
  uint32_t count_encoders;
  uint32_t encoder_id;
  uint32_t connector_id;
  uint32_t connector_type;
  uint32_t connector_type_id;
  uint32_t connection;
  uint32_t mm_width, mm_height;
  uint32_t subpixel;
  uint32_t pad;
};

struct k_mode_get_encoder {
  uint32_t encoder_id;
  uint32_t encoder_type;
  uint32_t crtc_id;
  uint32_t possible_crtcs;
  uint32_t possible_clones;
};

#define K_DRM_IOCTL_MODE_GETRESOURCES \
  _IOWR('d', 0xA0, struct k_mode_card_res)
#define K_DRM_IOCTL_MODE_GETCONNECTOR \
  _IOWR('d', 0xA7, struct k_mode_get_connector)
#define K_DRM_IOCTL_MODE_GETENCODER \
  _IOWR('d', 0xA6, struct k_mode_get_encoder)

/* --- pure selection ------------------------------------------------------- */

/* Connector type names matching the kernel's sysfs naming
 * (e.g. card1-DP-1); the ioctl only returns the type enum + type id. */
static const char *k_connector_type_name(uint32_t type) {
  switch (type) {
    case 1:
      return "VGA";
    case 2:
      return "DVI-I";
    case 3:
      return "DVI-D";
    case 4:
      return "DVI-A";
    case 5:
      return "Composite";
    case 6:
      return "SVIDEO";
    case 7:
      return "LVDS";
    case 8:
      return "Component";
    case 9:
      return "9PinDIN";
    case 10:
      return "DP";
    case 11:
      return "HDMI-A";
    case 12:
      return "HDMI-B";
    case 13:
      return "TV";
    case 14:
      return "eDP";
    case 15:
      return "Virtual";
    case 16:
      return "DSI";
    case 17:
      return "DPI";
    case 18:
      return "Writeback";
    case 19:
      return "SPI";
    case 20:
      return "USB";
    default:
      return "Unknown";
  }
}

int td_drm_pick_mode(const td_drm_connector *conn, td_drm_mode *out) {
  if (conn == NULL || out == NULL || conn->mode_count == 0 || conn->modes == NULL) {
    return TD_ERR_NOTFOUND;
  }
  int best = -1;
  if (conn->preferred >= 0 && (uint32_t)conn->preferred < conn->mode_count) {
    best = conn->preferred;
  }
  if (best < 0) {
    for (uint32_t i = 0; i < conn->mode_count; i++) {
      if (best < 0) {
        best = (int)i;
      } else if (conn->modes[i].vrefresh > conn->modes[best].vrefresh) {
        best = (int)i;
      } else if (conn->modes[i].vrefresh == conn->modes[best].vrefresh &&
                 (uint64_t)conn->modes[i].hdisplay * conn->modes[i].vdisplay >
                     (uint64_t)conn->modes[best].hdisplay *
                         conn->modes[best].vdisplay) {
        best = (int)i;
      }
    }
  }
  if (best < 0) {
    return TD_ERR_NOTFOUND;
  }
  *out = conn->modes[best];
  return TD_OK;
}

int td_drm_select_output(const td_drm_resources *res, td_drm_output *out) {
  if (res == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  for (uint32_t i = 0; i < res->count_connectors; i++) {
    const td_drm_connector *c = &res->connectors[i];
    if (c->connection != TD_DRM_CONNECTED || c->mode_count == 0) {
      continue;
    }
    uint32_t crtc_id = c->crtc_id;
    if (crtc_id == 0) {
      if (res->count_crtcs == 0 || res->crtcs == NULL) {
        continue; /* cannot drive this connector without a CRTC */
      }
      crtc_id = res->crtcs[0].id;
    }
    td_drm_mode mode;
    if (td_drm_pick_mode(c, &mode) != TD_OK) {
      continue;
    }
    out->connector_id = c->id;
    out->crtc_id = crtc_id;
    out->width = mode.hdisplay;
    out->height = mode.vdisplay;
    out->vrefresh = mode.vrefresh;
    td_strlcpy(out->name, c->name, sizeof(out->name));
    return TD_OK;
  }
  return TD_ERR_NOTFOUND;
}

int td_drm_choose_output(const td_drm_resources *res, td_drm_output *out,
                         td_drm_mode *mode) {
  int rc = td_drm_select_output(res, out);
  if (rc != TD_OK) {
    return rc;
  }
  for (uint32_t i = 0; i < res->count_connectors; i++) {
    if (res->connectors[i].id == out->connector_id) {
      return td_drm_pick_mode(&res->connectors[i], mode);
    }
  }
  return TD_ERR_NOTFOUND;
}

/* --- hotplug snapshots ---------------------------------------------------- */

uint32_t td_drm_snapshot(const td_drm_resources *res,
                         td_drm_output_snapshot *out, uint32_t cap) {
  if (res == NULL) {
    return 0;
  }
  uint32_t n = 0;
  uint32_t used_crtcs[TD_DRM_MAX_CRTCS];
  uint32_t used_count = 0;
  for (uint32_t i = 0; i < res->count_connectors; i++) {
    const td_drm_connector *c = &res->connectors[i];
    if (c->connection != TD_DRM_CONNECTED || c->mode_count == 0 ||
        c->modes == NULL) {
      continue;
    }
    td_drm_mode mode;
    if (td_drm_pick_mode(c, &mode) != TD_OK) {
      continue;
    }
    uint32_t crtc_id = c->crtc_id;
    if (crtc_id == 0 && res->count_crtcs > 0 && res->crtcs != NULL) {
      /* Unbound connector: take the first CRTC no earlier head claimed. */
      crtc_id = res->crtcs[0].id;
      for (uint32_t k = 0; k < res->count_crtcs && k < TD_DRM_MAX_CRTCS; k++) {
        int used = 0;
        for (uint32_t u = 0; u < used_count; u++) {
          if (used_crtcs[u] == res->crtcs[k].id) {
            used = 1;
            break;
          }
        }
        if (!used) {
          crtc_id = res->crtcs[k].id;
          break;
        }
      }
    }
    if (used_count < TD_DRM_MAX_CRTCS) {
      used_crtcs[used_count++] = crtc_id;
    }
    if (out != NULL && n < cap) {
      out[n].connector_id = c->id;
      out[n].crtc_id = crtc_id;
      out[n].width = mode.hdisplay;
      out[n].height = mode.vdisplay;
      out[n].vrefresh = mode.vrefresh;
      td_strlcpy(out[n].name, c->name, sizeof(out[n].name));
    }
    n++;
  }
  return n;
}

static int snapshot_same(const td_drm_output_snapshot *a,
                         const td_drm_output_snapshot *b) {
  return a->crtc_id == b->crtc_id && a->width == b->width &&
         a->height == b->height && a->vrefresh == b->vrefresh &&
         strcmp(a->name, b->name) == 0;
}

static int snapshot_find(const td_drm_output_snapshot *list, uint32_t count,
                         uint32_t connector_id) {
  for (uint32_t i = 0; i < count; i++) {
    if (list[i].connector_id == connector_id) {
      return (int)i;
    }
  }
  return -1;
}

uint32_t td_drm_diff(const td_drm_output_snapshot *prev, uint32_t prev_count,
                     const td_drm_output_snapshot *next, uint32_t next_count,
                     td_drm_hotplug_event *events, uint32_t cap) {
  uint32_t total = 0;
  if ((prev == NULL && prev_count > 0) || (next == NULL && next_count > 0)) {
    return 0;
  }
  /* Removals and changes first, in previous order. */
  for (uint32_t i = 0; i < prev_count; i++) {
    int j = snapshot_find(next, next_count, prev[i].connector_id);
    td_drm_hotplug_event ev;
    if (j < 0) {
      ev.kind = TD_DRM_HOTPLUG_REMOVED;
      ev.out = prev[i];
    } else if (!snapshot_same(&prev[i], &next[j])) {
      ev.kind = TD_DRM_HOTPLUG_CHANGED;
      ev.out = next[j];
    } else {
      continue;
    }
    if (events != NULL && total < cap) {
      events[total] = ev;
    }
    total++;
  }
  /* Additions, in next order. */
  for (uint32_t j = 0; j < next_count; j++) {
    if (snapshot_find(prev, prev_count, next[j].connector_id) >= 0) {
      continue;
    }
    if (events != NULL && total < cap) {
      events[total].kind = TD_DRM_HOTPLUG_ADDED;
      events[total].out = next[j];
    }
    total++;
  }
  return total;
}

int td_drm_poll(int fd, td_drm_output_snapshot *out, uint32_t cap,
                uint32_t *count) {
  if (fd < 0 || count == NULL) {
    return TD_ERR_INVALID;
  }
  td_drm_resources res;
  if (td_drm_enumerate(fd, &res) != 0) {
    return TD_ERR_IO;
  }
  *count = td_drm_snapshot(&res, out, cap);
  td_drm_resources_free(&res);
  return TD_OK;
}

void td_drm_resources_free(td_drm_resources *res) {
  if (res == NULL) {
    return;
  }
  for (uint32_t i = 0; i < res->count_connectors; i++) {
    free(res->connectors[i].modes);
  }
  free(res->connectors);
  free(res->crtcs);
  free(res->encoders);
  memset(res, 0, sizeof(*res));
}

/* --- hardware path -------------------------------------------------------- */

int td_drm_open_card(const char *path) {
  if (path == NULL) {
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDWR | O_CLOEXEC);
  return (fd < 0) ? TD_ERR_IO : fd;
}

int td_drm_enumerate(int fd, td_drm_resources *res) {
  if (fd < 0 || res == NULL) {
    return TD_ERR_INVALID;
  }
  memset(res, 0, sizeof(*res));

  struct k_mode_card_res cres;
  memset(&cres, 0, sizeof(cres));
  if (ioctl(fd, K_DRM_IOCTL_MODE_GETRESOURCES, &cres) != 0) {
    return TD_ERR_IO;
  }

  uint32_t connector_ids[64];
  uint32_t crtc_ids[64];
  uint32_t encoder_ids[64];
  uint32_t nconn = cres.count_connectors < 64 ? cres.count_connectors : 64;
  uint32_t ncrtc = cres.count_crtcs < 64 ? cres.count_crtcs : 64;
  uint32_t nenc = cres.count_encoders < 64 ? cres.count_encoders : 64;
  memset(connector_ids, 0, sizeof(connector_ids));
  memset(crtc_ids, 0, sizeof(crtc_ids));
  memset(encoder_ids, 0, sizeof(encoder_ids));
  /* We only want ids here.  count_fbs from the probe call must be cleared or
   * the kernel tries to copy that many framebuffer ids into NULL and fails
   * (seen once scanout has created framebuffers on the same fd). */
  cres.count_fbs = 0;
  cres.fb_id_ptr = 0;
  cres.connector_id_ptr = (uint64_t)(uintptr_t)connector_ids;
  cres.crtc_id_ptr = (uint64_t)(uintptr_t)crtc_ids;
  cres.encoder_id_ptr = (uint64_t)(uintptr_t)encoder_ids;
  cres.count_connectors = nconn;
  cres.count_crtcs = ncrtc;
  cres.count_encoders = nenc;
  if (ioctl(fd, K_DRM_IOCTL_MODE_GETRESOURCES, &cres) != 0) {
    return TD_ERR_IO;
  }

  res->crtcs = calloc(ncrtc ? ncrtc : 1, sizeof(*res->crtcs));
  res->encoders = calloc(nenc ? nenc : 1, sizeof(*res->encoders));
  res->connectors = calloc(nconn ? nconn : 1, sizeof(*res->connectors));
  if (res->crtcs == NULL || res->encoders == NULL || res->connectors == NULL) {
    td_drm_resources_free(res);
    return TD_ERR_NOMEM;
  }
  res->count_crtcs = ncrtc;
  res->count_encoders = nenc;
  for (uint32_t i = 0; i < ncrtc; i++) {
    res->crtcs[i].id = crtc_ids[i];
  }
  for (uint32_t i = 0; i < nenc; i++) {
    struct k_mode_get_encoder e;
    memset(&e, 0, sizeof(e));
    e.encoder_id = encoder_ids[i];
    if (ioctl(fd, K_DRM_IOCTL_MODE_GETENCODER, &e) == 0) {
      res->encoders[i].id = e.encoder_id;
      res->encoders[i].crtc_id = e.crtc_id;
    }
  }

  for (uint32_t i = 0; i < nconn; i++) {
    td_drm_connector *c = &res->connectors[res->count_connectors];
    struct k_mode_get_connector gc;
    memset(&gc, 0, sizeof(gc));
    gc.connector_id = connector_ids[i];
    if (ioctl(fd, K_DRM_IOCTL_MODE_GETCONNECTOR, &gc) != 0) {
      continue; /* leave this entry empty */
    }
    uint32_t nmodes = gc.count_modes;
    c->preferred = -1;
    c->modes = calloc(nmodes ? nmodes : 1, sizeof(*c->modes));
    if (c->modes == NULL) {
      td_drm_resources_free(res);
      return TD_ERR_NOMEM;
    }
    struct k_mode_modeinfo *kinfo =
        calloc(nmodes ? nmodes : 1, sizeof(*kinfo));
    if (kinfo == NULL) {
      td_drm_resources_free(res);
      return TD_ERR_NOMEM;
    }
    /* The first GETCONNECTOR reported counts but no arrays; the kernel fills
     * count_props/count_encoders even when the matching pointers are NULL.
     * Reusing that struct for the mode fetch would make the kernel try to copy
     * the (non-empty) encoder/property lists to NULL -> EFAULT, dropping every
     * connector.  Use a fresh request that asks only for the modes. */
    struct k_mode_get_connector gc_modes;
    memset(&gc_modes, 0, sizeof(gc_modes));
    gc_modes.connector_id = connector_ids[i];
    gc_modes.modes_ptr = (uint64_t)(uintptr_t)kinfo;
    gc_modes.count_modes = nmodes;
    if (ioctl(fd, K_DRM_IOCTL_MODE_GETCONNECTOR, &gc_modes) != 0) {
      free(kinfo);
      free(c->modes);
      c->modes = NULL;
      continue;
    }
    c->id = gc.connector_id;
    c->type = gc.connector_type;
    c->connection = gc.connection;
    c->encoder_id = gc.encoder_id;
    c->mm_width = gc.mm_width;
    c->mm_height = gc.mm_height;
    snprintf(c->name, sizeof(c->name), "%s-%u",
             k_connector_type_name(gc.connector_type), gc.connector_type_id);
    c->mode_count = nmodes;
    for (uint32_t m = 0; m < nmodes; m++) {
      c->modes[m].clock = kinfo[m].clock;
      c->modes[m].hdisplay = kinfo[m].hdisplay;
      c->modes[m].hsync_start = kinfo[m].hsync_start;
      c->modes[m].hsync_end = kinfo[m].hsync_end;
      c->modes[m].htotal = kinfo[m].htotal;
      c->modes[m].vdisplay = kinfo[m].vdisplay;
      c->modes[m].vsync_start = kinfo[m].vsync_start;
      c->modes[m].vsync_end = kinfo[m].vsync_end;
      c->modes[m].vtotal = kinfo[m].vtotal;
      c->modes[m].vrefresh = kinfo[m].vrefresh;
      c->modes[m].type = kinfo[m].type;
      td_strlcpy(c->modes[m].name, kinfo[m].name, sizeof(c->modes[m].name));
      if (kinfo[m].type & TD_DRM_MODE_PREFERRED) {
        c->preferred = (int)m;
      }
    }
    /* resolve crtc through the bound encoder */
    if (gc.encoder_id != 0) {
      for (uint32_t e = 0; e < nenc; e++) {
        if (res->encoders[e].id == gc.encoder_id) {
          c->crtc_id = res->encoders[e].crtc_id;
          break;
        }
      }
    }
    free(kinfo);
    res->count_connectors++;
  }
  return TD_OK;
}
