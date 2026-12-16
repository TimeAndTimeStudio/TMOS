/* td-scanout.c — pure scanout-buffer helpers (modifier choice, fb build) and
 * the KMS dumb-buffer presenter that puts a composited frame on the display. */
#include "td-scanout.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <unistd.h>

#include "td-error.h"

#define TD_SCANOUT_BUFFERS 2

int td_scanout_pick_modifier(const uint64_t *mods, uint32_t count,
                             uint64_t *out) {
  if (mods == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  int64_t first_valid = -1;
  for (uint32_t i = 0; i < count; i++) {
    if (mods[i] == TD_DRM_FORMAT_MOD_INVALID) {
      continue;
    }
    if (mods[i] == TD_DRM_FORMAT_MOD_LINEAR) {
      *out = TD_DRM_FORMAT_MOD_LINEAR;
      return TD_OK; /* linear is the safe default for the first bring-up */
    }
    if (first_valid < 0) {
      first_valid = (int64_t)i;
    }
  }
  if (first_valid >= 0) {
    *out = mods[first_valid];
    return TD_OK;
  }
  return TD_ERR_NOTFOUND;
}

int td_scanout_buffer_to_fb(const td_scanout_buffer *buf, uint32_t gem_handle,
                            td_kms_fb *fb) {
  if (buf == NULL || fb == NULL || gem_handle == 0) {
    return TD_ERR_INVALID;
  }
  if (buf->width == 0 || buf->height == 0 || buf->stride == 0) {
    return TD_ERR_INVALID;
  }
  memset(fb, 0, sizeof(*fb));
  fb->width = buf->width;
  fb->height = buf->height;
  fb->format = buf->format;
  fb->plane_count = 1;
  fb->handles[0] = gem_handle;
  fb->pitches[0] = buf->stride;
  fb->offsets[0] = buf->offset;
  fb->modifiers[0] = buf->modifier;
  return TD_OK;
}

/* ------------------------------------------------- KMS dumb-buffer target */

struct td_scanout_target {
  int fd;
  td_drm_output output;
  td_drm_mode mode;
  td_kms_dumb dumb[TD_SCANOUT_BUFFERS];
  td_kms_fb fb[TD_SCANOUT_BUFFERS];
  void *map[TD_SCANOUT_BUFFERS];
  int front; /* index currently scanned out */
  uint64_t flips;
  uint64_t last_flip_ns; /* kernel vblank timestamp of the last flip */
};

uint32_t td_scanout_pitch(uint32_t width) {
  if (width == 0 || width > UINT32_MAX / 4u) {
    return 0;
  }
  return width * 4u;
}

uint32_t td_scanout_refresh_ns(uint32_t vrefresh) {
  if (vrefresh == 0) {
    return 16666667u; /* 60 Hz fallback */
  }
  return (uint32_t)(1000000000ull / vrefresh);
}

uint32_t td_scanout_convert_row(const uint8_t *bgra, uint32_t *xrgb,
                                uint32_t width) {
  if (bgra == NULL || xrgb == NULL || width == 0) {
    return 0;
  }
  for (uint32_t x = 0; x < width; x++) {
    const uint8_t *p = bgra + (size_t)x * 4u;
    xrgb[x] = ((uint32_t)p[2] << 16) | ((uint32_t)p[1] << 8) | (uint32_t)p[0];
  }
  return width;
}

static void target_release(td_scanout_target *t) {
  if (t == NULL) {
    return;
  }
  for (int i = 0; i < TD_SCANOUT_BUFFERS; i++) {
    if (t->map[i] != NULL && t->dumb[i].size > 0) {
      munmap(t->map[i], t->dumb[i].size);
      t->map[i] = NULL;
    }
    if (t->fd >= 0 && t->fb[i].fb_id != 0) {
      (void)td_kms_rmfb(t->fd, t->fb[i].fb_id);
      t->fb[i].fb_id = 0;
    }
    if (t->fd >= 0 && t->dumb[i].handle != 0) {
      (void)td_kms_dumb_destroy(t->fd, t->dumb[i].handle);
      t->dumb[i].handle = 0;
    }
  }
  if (t->fd >= 0) {
    close(t->fd);
    t->fd = -1;
  }
}

int td_scanout_target_open(const char *card_path, td_scanout_target **out) {
  if (card_path == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  td_scanout_target *t = calloc(1, sizeof(*t));
  if (t == NULL) {
    return TD_ERR_NOMEM;
  }
  t->fd = -1;
  t->fd = td_drm_open_card(card_path);
  if (t->fd < 0) {
    free(t);
    return TD_ERR_IO;
  }
  td_drm_resources res;
  memset(&res, 0, sizeof(res));
  int rc = td_drm_enumerate(t->fd, &res);
  if (rc == TD_OK) {
    rc = td_drm_choose_output(&res, &t->output, &t->mode);
  }
  td_drm_resources_free(&res);
  if (rc != TD_OK) {
    target_release(t);
    free(t);
    return rc;
  }
  if (t->output.width == 0 || t->output.height == 0) {
    target_release(t);
    free(t);
    return TD_ERR_NOTFOUND;
  }
  for (int i = 0; i < TD_SCANOUT_BUFFERS; i++) {
    rc = td_kms_dumb_create(t->fd, t->output.width, t->output.height, 32,
                            &t->dumb[i]);
    if (rc != TD_OK) {
      target_release(t);
      free(t);
      return rc;
    }
    uint64_t offset = 0;
    rc = td_kms_dumb_map(t->fd, &t->dumb[i], &offset);
    if (rc != TD_OK) {
      target_release(t);
      free(t);
      return rc;
    }
    t->map[i] = mmap(NULL, t->dumb[i].size, PROT_READ | PROT_WRITE,
                     MAP_SHARED, t->fd, (off_t)offset);
    if (t->map[i] == MAP_FAILED) {
      t->map[i] = NULL;
      target_release(t);
      free(t);
      return TD_ERR_IO;
    }
    memset(t->map[i], 0, t->dumb[i].size);
    memset(&t->fb[i], 0, sizeof(t->fb[i]));
    t->fb[i].width = t->output.width;
    t->fb[i].height = t->output.height;
    t->fb[i].format = TD_SCANOUT_DUMB_FORMAT;
    t->fb[i].plane_count = 1;
    t->fb[i].handles[0] = t->dumb[i].handle;
    t->fb[i].pitches[0] = t->dumb[i].pitch;
    t->fb[i].offsets[0] = 0;
    rc = td_kms_addfb2(t->fd, &t->fb[i]);
    if (rc != TD_OK) {
      target_release(t);
      free(t);
      return rc;
    }
  }
  rc = td_kms_set_crtc(t->fd, t->output.crtc_id, t->fb[0].fb_id,
                       t->output.connector_id, &t->mode);
  if (rc != TD_OK) {
    target_release(t);
    free(t);
    return rc;
  }
  t->front = 0;
  *out = t;
  return TD_OK;
}

void td_scanout_target_close(td_scanout_target *t) {
  if (t == NULL) {
    return;
  }
  target_release(t);
  free(t);
}

uint32_t td_scanout_target_width(const td_scanout_target *t) {
  return t != NULL ? t->output.width : 0;
}

uint32_t td_scanout_target_height(const td_scanout_target *t) {
  return t != NULL ? t->output.height : 0;
}

const char *td_scanout_target_output(const td_scanout_target *t) {
  return t != NULL ? t->output.name : "";
}

uint64_t td_scanout_target_last_flip_ns(const td_scanout_target *t) {
  return t != NULL ? t->last_flip_ns : 0;
}

uint32_t td_scanout_target_refresh_ns(const td_scanout_target *t) {
  return t != NULL ? td_scanout_refresh_ns(t->mode.vrefresh) : 0;
}

uint32_t td_scanout_target_vrefresh(const td_scanout_target *t) {
  return t != NULL ? t->mode.vrefresh : 0;
}

int td_scanout_target_fd(const td_scanout_target *t) {
  return t != NULL ? t->fd : -1;
}

uint64_t td_scanout_target_flip_count(const td_scanout_target *t) {
  return t != NULL ? t->flips : 0;
}

int td_scanout_target_present(td_scanout_target *t, const uint8_t *bgra,
                              int32_t width, int32_t height,
                              uint32_t src_stride) {
  if (t == NULL || bgra == NULL || width <= 0 || height <= 0) {
    return TD_ERR_INVALID;
  }
  if ((uint32_t)width > t->output.width || (uint32_t)height > t->output.height) {
    return TD_ERR_INVALID;
  }
  if (src_stride < (uint32_t)width * 4u) {
    return TD_ERR_INVALID;
  }
  int next = 1 - t->front;
  if (t->map[next] == NULL) {
    return TD_ERR_INVALID;
  }
  /* New frame fully replaces the old one; margins are black. */
  memset(t->map[next], 0, t->dumb[next].size);
  uint8_t *dst = t->map[next];
  for (int32_t y = 0; y < height; y++) {
    const uint8_t *src = bgra + (size_t)y * src_stride;
    uint32_t *row = (uint32_t *)(void *)(dst + (size_t)y * t->dumb[next].pitch);
    (void)td_scanout_convert_row(src, row, (uint32_t)width);
  }
  int rc = td_kms_page_flip(t->fd, t->output.crtc_id, t->fb[next].fb_id,
                            TD_KMS_FLIP_EVENT, t->flips + 1);
  if (rc != TD_OK) {
    return rc;
  }
  uint64_t vblank_ns = 0;
  rc = td_kms_wait_flip_time(t->fd, 200, NULL, &vblank_ns);
  if (rc != TD_OK) {
    return rc;
  }
  t->front = next;
  t->flips++;
  t->last_flip_ns = vblank_ns;
  return TD_OK;
}
