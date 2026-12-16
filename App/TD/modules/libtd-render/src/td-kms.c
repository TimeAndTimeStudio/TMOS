/* td-kms.c — KMS framebuffer / page-flip (pure builders + raw ioctls). */
#include "td-kms.h"

#include <poll.h>
#include <stddef.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>

#include "td-core.h"
#include "td-error.h"

/* kernel-layout page flip request */
struct k_mode_crtc_page_flip {
  uint32_t crtc_id;
  uint32_t fb_id;
  uint32_t flags;
  uint32_t reserved;
  uint64_t user_data;
};

#define K_DRM_IOCTL_MODE_ADDFB2 _IOWR('d', 0xB8, td_kms_addfb2_req)
#define K_DRM_IOCTL_MODE_RMFB _IOWR('d', 0xAF, uint32_t)
#define K_DRM_IOCTL_MODE_PAGE_FLIP \
  _IOWR('d', 0xB0, struct k_mode_crtc_page_flip)
#define K_DRM_IOCTL_PRIME_FD_TO_HANDLE _IOWR('d', 0x2E, struct k_prime_handle)
#define K_DRM_IOCTL_MODE_SETCRTC _IOWR('d', 0xA2, struct k_mode_crtc)

/* Mirror of the kernel UAPI `struct drm_prime_handle` (drm.h): the field order
 * is handle, flags, fd — NOT fd first.  Getting this wrong makes
 * PRIME_FD_TO_HANDLE read fd from the wrong offset and fail with EBADF/EINVAL. */
struct k_prime_handle {
  uint32_t handle;
  uint32_t flags;
  int32_t fd;
};
/* Guard the field order: drm_prime_handle.fd must sit at offset 8. */
_Static_assert(sizeof(struct k_prime_handle) == 12,
               "drm_prime_handle must be 12 bytes");
_Static_assert(offsetof(struct k_prime_handle, fd) == 8,
               "drm_prime_handle.fd must be at offset 8");

/* drm_mode_crtc (with the embedded drm_mode_modeinfo) */
struct k_mode_crtc {
  uint64_t set_connectors_ptr;
  uint32_t count_connectors;
  uint32_t crtc_id;
  uint32_t fb_id;
  uint32_t x;
  uint32_t y;
  uint32_t gamma_size;
  uint32_t mode_valid;
  td_kms_modeinfo mode;
};

/* drm_mode_create_dumb / drm_mode_map_dumb / drm_mode_destroy_dumb */
struct k_mode_create_dumb {
  uint32_t height;
  uint32_t width;
  uint32_t bpp;
  uint32_t flags;
  uint32_t handle;
  uint32_t pitch;
  uint64_t size;
};
struct k_mode_map_dumb {
  uint32_t handle;
  uint32_t pad;
  uint64_t offset;
};
struct k_mode_destroy_dumb {
  uint32_t handle;
};

#define K_DRM_IOCTL_MODE_CREATE_DUMB \
  _IOWR('d', 0xB2, struct k_mode_create_dumb)
#define K_DRM_IOCTL_MODE_MAP_DUMB _IOWR('d', 0xB3, struct k_mode_map_dumb)
#define K_DRM_IOCTL_MODE_DESTROY_DUMB \
  _IOWR('d', 0xB4, struct k_mode_destroy_dumb)


/* --- pure --- */

int td_kms_fill_addfb2(const td_kms_fb *fb, td_kms_addfb2_req *req) {
  if (fb == NULL || req == NULL) {
    return TD_ERR_INVALID;
  }
  if (fb->width == 0 || fb->height == 0) {
    return TD_ERR_INVALID;
  }
  if (fb->plane_count == 0 || fb->plane_count > TD_KMS_MAX_PLANES) {
    return TD_ERR_INVALID;
  }
  memset(req, 0, sizeof(*req));
  req->width = fb->width;
  req->height = fb->height;
  req->pixel_format = fb->format;
  for (uint32_t i = 0; i < fb->plane_count; i++) {
    if (fb->handles[i] == 0) {
      return TD_ERR_INVALID; /* each plane needs a GEM/dmabuf handle */
    }
    if (fb->pitches[i] == 0) {
      return TD_ERR_INVALID; /* each plane needs a stride */
    }
    req->handles[i] = fb->handles[i];
    req->pitches[i] = fb->pitches[i];
    req->offsets[i] = fb->offsets[i];
    req->modifier[i] = fb->modifiers[i];
  }
  return TD_OK;
}

int td_kms_fill_modeinfo(const td_drm_mode *mode, td_kms_modeinfo *out) {
  if (mode == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  if (mode->hdisplay == 0 || mode->vdisplay == 0) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  out->clock = mode->clock;
  out->hdisplay = (uint16_t)mode->hdisplay;
  out->hsync_start = (uint16_t)mode->hsync_start;
  out->hsync_end = (uint16_t)mode->hsync_end;
  out->htotal = (uint16_t)mode->htotal;
  out->vdisplay = (uint16_t)mode->vdisplay;
  out->vsync_start = (uint16_t)mode->vsync_start;
  out->vsync_end = (uint16_t)mode->vsync_end;
  out->vtotal = (uint16_t)mode->vtotal;
  out->vrefresh = mode->vrefresh;
  out->type = mode->type;
  td_strlcpy(out->name, mode->name, sizeof(out->name));
  return TD_OK;
}

void td_flip_state_init(td_flip_state *st, uint32_t crtc_id) {
  if (st == NULL) {
    return;
  }
  memset(st, 0, sizeof(*st));
  st->crtc_id = crtc_id;
}

int td_flip_state_begin(td_flip_state *st, uint64_t user_data) {
  if (st == NULL) {
    return TD_ERR_INVALID;
  }
  if (st->in_flight) {
    return TD_ERR_BUSY;
  }
  st->in_flight = 1;
  st->pending = user_data;
  st->submitted++;
  return TD_OK;
}

int td_flip_state_complete(td_flip_state *st, uint64_t user_data,
                           int *was_current) {
  if (st == NULL) {
    return TD_ERR_INVALID;
  }
  if (was_current != NULL) {
    *was_current = 0;
  }
  if (!st->in_flight) {
    st->dropped++;
    return TD_ERR_NOTFOUND;
  }
  if (user_data != st->pending) {
    st->dropped++;
    return TD_ERR_INVALID;
  }
  st->in_flight = 0;
  st->completed = user_data;
  if (was_current != NULL) {
    *was_current = 1;
  }
  return TD_OK;
}

/* --- hardware path --- */

int td_kms_addfb2(int fd, td_kms_fb *fb) {
  if (fd < 0 || fb == NULL) {
    return TD_ERR_INVALID;
  }
  td_kms_addfb2_req req;
  int rc = td_kms_fill_addfb2(fb, &req);
  if (rc != TD_OK) {
    return rc;
  }
  if (ioctl(fd, K_DRM_IOCTL_MODE_ADDFB2, &req) != 0) {
    return TD_ERR_IO;
  }
  fb->fb_id = req.fb_id;
  return TD_OK;
}

int td_kms_rmfb(int fd, uint32_t fb_id) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  return ioctl(fd, K_DRM_IOCTL_MODE_RMFB, &fb_id) == 0 ? TD_OK : TD_ERR_IO;
}

int td_kms_prime_fd_to_handle(int drm_fd, int dmabuf_fd, uint32_t *gem_handle) {
  if (drm_fd < 0 || dmabuf_fd < 0 || gem_handle == NULL) {
    return TD_ERR_INVALID;
  }
  struct k_prime_handle ph;
  memset(&ph, 0, sizeof(ph));
  ph.fd = dmabuf_fd;
  if (ioctl(drm_fd, K_DRM_IOCTL_PRIME_FD_TO_HANDLE, &ph) != 0) {
    return TD_ERR_IO;
  }
  *gem_handle = ph.handle;
  return TD_OK;
}

int td_kms_dumb_create(int fd, uint32_t width, uint32_t height, uint32_t bpp,
                       td_kms_dumb *out) {
  if (fd < 0 || out == NULL || width == 0 || height == 0 || bpp == 0) {
    return TD_ERR_INVALID;
  }
  struct k_mode_create_dumb cd;
  memset(&cd, 0, sizeof(cd));
  cd.width = width;
  cd.height = height;
  cd.bpp = bpp;
  if (ioctl(fd, K_DRM_IOCTL_MODE_CREATE_DUMB, &cd) != 0) {
    return TD_ERR_IO;
  }
  out->handle = cd.handle;
  out->pitch = cd.pitch;
  out->size = cd.size;
  return TD_OK;
}

int td_kms_dumb_map(int fd, const td_kms_dumb *dumb, uint64_t *offset) {
  if (fd < 0 || dumb == NULL || offset == NULL || dumb->handle == 0) {
    return TD_ERR_INVALID;
  }
  struct k_mode_map_dumb md;
  memset(&md, 0, sizeof(md));
  md.handle = dumb->handle;
  if (ioctl(fd, K_DRM_IOCTL_MODE_MAP_DUMB, &md) != 0) {
    return TD_ERR_IO;
  }
  *offset = md.offset;
  return TD_OK;
}

int td_kms_dumb_destroy(int fd, uint32_t handle) {
  if (fd < 0 || handle == 0) {
    return TD_ERR_INVALID;
  }
  struct k_mode_destroy_dumb dd;
  memset(&dd, 0, sizeof(dd));
  dd.handle = handle;
  return ioctl(fd, K_DRM_IOCTL_MODE_DESTROY_DUMB, &dd) == 0 ? TD_OK : TD_ERR_IO;
}

int td_kms_set_crtc(int fd, uint32_t crtc_id, uint32_t fb_id,
                    uint32_t connector_id, const td_drm_mode *mode) {
  if (fd < 0 || mode == NULL) {
    return TD_ERR_INVALID;
  }
  struct k_mode_crtc crtc;
  memset(&crtc, 0, sizeof(crtc));
  uint32_t conn = connector_id;
  crtc.set_connectors_ptr = (uint64_t)(uintptr_t)&conn;
  crtc.count_connectors = 1;
  crtc.crtc_id = crtc_id;
  crtc.fb_id = fb_id;
  crtc.mode_valid = 1;
  if (td_kms_fill_modeinfo(mode, &crtc.mode) != TD_OK) {
    return TD_ERR_INVALID;
  }
  return ioctl(fd, K_DRM_IOCTL_MODE_SETCRTC, &crtc) == 0 ? TD_OK : TD_ERR_IO;
}

int td_kms_page_flip(int fd, uint32_t crtc_id, uint32_t fb_id, uint32_t flags,
                     uint64_t user_data) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  struct k_mode_crtc_page_flip flip;
  memset(&flip, 0, sizeof(flip));
  flip.crtc_id = crtc_id;
  flip.fb_id = fb_id;
  flip.flags = flags;
  flip.user_data = user_data;
  return ioctl(fd, K_DRM_IOCTL_MODE_PAGE_FLIP, &flip) == 0 ? TD_OK : TD_ERR_IO;
}

int td_kms_wait_flip_time(int fd, int timeout_ms, uint64_t *user_data,
                          uint64_t *tv_nsec) {
  if (fd < 0) {
    return TD_ERR_INVALID;
  }
  struct pollfd pfd;
  pfd.fd = fd;
  pfd.events = POLLIN;
  int pr = poll(&pfd, 1, timeout_ms);
  if (pr < 0) {
    return TD_ERR_IO;
  }
  if (pr == 0) {
    return TD_ERR_NOTFOUND; /* timed out */
  }
  /* drm_event_vblank: drm_event(8) + user_data(8) + ... */
  struct {
    uint32_t type;
    uint32_t length;
    uint64_t user_data;
    uint32_t tv_sec;
    uint32_t tv_usec;
    uint32_t sequence;
    uint32_t crtc_id;
  } ev;
  ssize_t n = read(fd, &ev, sizeof(ev));
  if (n < (ssize_t)(sizeof(uint32_t) * 2 + sizeof(uint64_t))) {
    return TD_ERR_IO;
  }
  if (user_data != NULL) {
    *user_data = ev.user_data;
  }
  if (tv_nsec != NULL) {
    *tv_nsec = (uint64_t)ev.tv_sec * 1000000000ull +
               (uint64_t)ev.tv_usec * 1000ull;
  }
  return TD_OK;
}

int td_kms_wait_flip(int fd, int timeout_ms, uint64_t *user_data) {
  return td_kms_wait_flip_time(fd, timeout_ms, user_data, NULL);
}
