/* td-scanout.h — dmabuf-backed scanout buffer -> KMS framebuffer (M1).
 *
 * A Vulkan image is exported as a dma_buf fd; KMS needs a GEM handle.  The
 * modifier choice and the td_kms_fb construction are pure and unit tested; the
 * PRIME import ioctl is the hardware path.
 */
#ifndef TD_SCANOUT_H
#define TD_SCANOUT_H

#include <stdint.h>

#include "td-kms.h"

#define TD_DRM_FORMAT_MOD_LINEAR 0ull
#define TD_DRM_FORMAT_MOD_INVALID 0x00ffffffffffffffull

/* A single-plane scanout buffer exported from Vulkan. */
typedef struct {
  int dmabuf_fd;
  uint32_t width;
  uint32_t height;
  uint32_t format;  /* TD_KMS_FORMAT_* */
  uint32_t stride;  /* bytes per row, plane 0 */
  uint32_t offset;  /* plane 0 offset into the buffer */
  uint64_t modifier;
} td_scanout_buffer;

/* Pure: prefer a LINEAR modifier from a Vulkan-reported modifier list; else the
 * first valid one.  Returns TD_ERR_NOTFOUND when the list is empty/all-invalid. */
int td_scanout_pick_modifier(const uint64_t *mods, uint32_t count,
                             uint64_t *out);

/* Pure: build the kernel ADDFB2 descriptor for `buf` using `gem_handle`. */
int td_scanout_buffer_to_fb(const td_scanout_buffer *buf, uint32_t gem_handle,
                            td_kms_fb *fb);

/* --- KMS dumb-buffer scanout target (M2: composited frame -> display) ---
 *
 * A small self-contained presenter: open a card, choose an output+mode, make
 * two XRGB8888 dumb buffers/framebuffers, SETCRTC the first, then page-flip the
 * second on every present while waiting for vblank.  The source is the tight
 * BGRA8 frame produced by td_vkcomp; rows are converted on the CPU because the
 * Vulkan frame is already read back to host memory.
 */
#define TD_SCANOUT_DUMB_FORMAT TD_KMS_FORMAT_XRGB8888

typedef struct td_scanout_target td_scanout_target;

/* Pure: bytes per row of a 32-bit scanout buffer (0 on overflow). */
uint32_t td_scanout_pitch(uint32_t width);
/* Pure: convert one BGRA8 row (bytes B,G,R,A) to XRGB8888 words.  Returns the
 * number of pixels written (0 on bad args). */
uint32_t td_scanout_convert_row(const uint8_t *bgra, uint32_t *xrgb,
                                uint32_t width);
/* Pure: refresh period in ns for a mode's vrefresh (0 -> 60 Hz). */
uint32_t td_scanout_refresh_ns(uint32_t vrefresh);

/* Open `card_path`, pick an output+mode and set it up.  Requires DRM master
 * for the SETCRTC step; without it this returns TD_ERR_IO after the ADDFB2s
 * succeed (the same limitation as the M1 bring-up path).  On failure *out is
 * left untouched.  TD_OK / TD_ERR_INVALID / TD_ERR_IO / TD_ERR_NOTFOUND /
 * TD_ERR_NOMEM. */
int td_scanout_target_open(const char *card_path, td_scanout_target **out);
void td_scanout_target_close(td_scanout_target *t);

uint32_t td_scanout_target_width(const td_scanout_target *t);
uint32_t td_scanout_target_height(const td_scanout_target *t);
/* Human-readable output name (e.g. "Virtual-1"), or "" for a bad handle. */
const char *td_scanout_target_output(const td_scanout_target *t);
/* Page-flip a BGRA8 frame and wait for vblank.  `src_stride` is in bytes.
 * Frames smaller than the mode are placed at 0,0 on a black background.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_scanout_target_present(td_scanout_target *t, const uint8_t *bgra,
                              int32_t width, int32_t height,
                              uint32_t src_stride);
/* Successful page flips (completed vblank) since open. */
uint64_t td_scanout_target_flip_count(const td_scanout_target *t);
/* Kernel vblank timestamp (CLOCK_MONOTONIC ns) of the last completed flip, the
 * refresh period of the selected mode, and the mode's vrefresh (Hz).  0 before
 * the first flip / for a bad handle. */
uint64_t td_scanout_target_last_flip_ns(const td_scanout_target *t);
uint32_t td_scanout_target_refresh_ns(const td_scanout_target *t);
uint32_t td_scanout_target_vrefresh(const td_scanout_target *t);
/* Open DRM fd used by the target, or -1 for a bad handle.  Lets the compositor
 * poll connector state for hotplug without reopening the card. */
int td_scanout_target_fd(const td_scanout_target *t);

#endif /* TD_SCANOUT_H */
