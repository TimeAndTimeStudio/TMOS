/* td-kms.h — KMS modeset / framebuffer / page-flip (plan section 4.4).
 *
 * Raw ioctls (no libdrm).  The request builders and the flip state machine are
 * pure and unit tested; the ioctl wrappers are the hardware path.
 */
#ifndef TD_KMS_H
#define TD_KMS_H

#include <stddef.h>
#include <stdint.h>

#include "td-drm.h"

#define TD_KMS_MAX_PLANES 4

/* DRM_FORMAT_XRGB8888 etc. (fourcc) */
#define TD_KMS_FORMAT_XRGB8888 0x34325258u /* 'XR24' */
#define TD_KMS_FORMAT_ARGB8888 0x34325241u /* 'AR24' */
#define TD_KMS_FORMAT_XBGR8888 0x34324258u /* 'XB24' */
#define TD_KMS_FORMAT_ABGR8888 0x34324241u /* 'AB24' */

/* page-flip flags (mirror DRM_MODE_PAGE_FLIP_*) */
#define TD_KMS_FLIP_EVENT 0x1u
#define TD_KMS_FLIP_ASYNC 0x2u

/* A framebuffer made of up to 4 planes (dmabuf handles from Vulkan export). */
typedef struct {
  uint32_t width;
  uint32_t height;
  uint32_t format; /* TD_KMS_FORMAT_* */
  uint32_t plane_count;
  uint32_t handles[TD_KMS_MAX_PLANES];
  uint32_t pitches[TD_KMS_MAX_PLANES];
  uint32_t offsets[TD_KMS_MAX_PLANES];
  uint64_t modifiers[TD_KMS_MAX_PLANES];
  uint32_t fb_id; /* filled by td_kms_addfb2 */
} td_kms_fb;

/* Kernel-layout ADDFB2 request (exposed so it can be unit tested). */
typedef struct {
  uint32_t fb_id;
  uint32_t width;
  uint32_t height;
  uint32_t pixel_format;
  uint32_t flags;
  uint32_t handles[TD_KMS_MAX_PLANES];
  uint32_t pitches[TD_KMS_MAX_PLANES];
  uint32_t offsets[TD_KMS_MAX_PLANES];
  uint64_t modifier[TD_KMS_MAX_PLANES];
} td_kms_addfb2_req;

/* Pure: validate the descriptor and fill the ADDFB2 request. */
int td_kms_fill_addfb2(const td_kms_fb *fb, td_kms_addfb2_req *req);

/* Kernel-layout mode timing (drm_mode_modeinfo), for SETCRTC. */
typedef struct {
  uint32_t clock;
  uint16_t hdisplay, hsync_start, hsync_end, htotal, hskew;
  uint16_t vdisplay, vsync_start, vsync_end, vtotal, vscan;
  uint32_t vrefresh;
  uint32_t flags;
  uint32_t type;
  char name[32];
} td_kms_modeinfo;

/* Pure: expand a td_drm_mode into kernel modeinfo (no truncation surprises). */
int td_kms_fill_modeinfo(const td_drm_mode *mode, td_kms_modeinfo *out);

/* --- hardware path --- */
int td_kms_addfb2(int fd, td_kms_fb *fb); /* on success sets fb->fb_id */
int td_kms_rmfb(int fd, uint32_t fb_id);
int td_kms_page_flip(int fd, uint32_t crtc_id, uint32_t fb_id, uint32_t flags,
                     uint64_t user_data);
/* Legacy modeset: program CRTC with fb+mode and attach one connector. */
int td_kms_set_crtc(int fd, uint32_t crtc_id, uint32_t fb_id,
                    uint32_t connector_id, const td_drm_mode *mode);
/* Wait for a flip/vblank event; stores its user_data. timeout_ms < 0 = block. */
int td_kms_wait_flip(int fd, int timeout_ms, uint64_t *user_data);
/* Same, but also returns the kernel vblank timestamp as CLOCK_MONOTONIC ns
 * (from drm_event_vblank tv_sec/tv_usec).  `tv_nsec` may be NULL. */
int td_kms_wait_flip_time(int fd, int timeout_ms, uint64_t *user_data,
                          uint64_t *tv_nsec);

/* Import a dma_buf fd (Vulkan export) into a GEM handle on the DRM fd. */
int td_kms_prime_fd_to_handle(int drm_fd, int dmabuf_fd, uint32_t *gem_handle);

/* --- dumb buffers (native KMS fallback) ---
 * CREATE_DUMB/MAP_DUMB allocate a driver-owned, mappable framebuffer with a
 * linear layout, so the compositor can still modeset + page-flip a filled scene
 * on drivers that cannot import a Vulkan-exported dma_buf (e.g. virtio-gpu under
 * Mesa llvmpipe in QEMU, where the lavapipe "dmabuf" PRIME import fails). */
typedef struct {
  uint32_t handle;
  uint32_t pitch; /* bytes per row */
  uint64_t size;  /* total bytes */
} td_kms_dumb;

int td_kms_dumb_create(int fd, uint32_t width, uint32_t height, uint32_t bpp,
                       td_kms_dumb *out);
int td_kms_dumb_map(int fd, const td_kms_dumb *dumb, uint64_t *offset);
int td_kms_dumb_destroy(int fd, uint32_t handle);

/* --- pure flip state machine --- */
typedef struct {
  uint32_t crtc_id;
  int in_flight;
  uint64_t pending;
  uint64_t completed;
  uint64_t submitted;
  uint64_t dropped; /* completions that did not match the pending flip */
} td_flip_state;

void td_flip_state_init(td_flip_state *st, uint32_t crtc_id);
/* Register a submitted flip; returns TD_ERR_* (busy if one is in flight). */
int td_flip_state_begin(td_flip_state *st, uint64_t user_data);
/* Record a completion; *was_current set if it matched the pending flip. */
int td_flip_state_complete(td_flip_state *st, uint64_t user_data,
                           int *was_current);

#endif /* TD_KMS_H */
