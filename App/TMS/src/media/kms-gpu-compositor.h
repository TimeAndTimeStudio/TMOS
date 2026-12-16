#ifndef TMS_KMS_GPU_COMPOSITOR_H
#define TMS_KMS_GPU_COMPOSITOR_H

#include "../kms/client.h"

#include <stddef.h>
#include <stdint.h>

#define TMS_KMS_GPU_COMPOSITOR_ABI_VERSION 4u

struct tms_kms_gpu_compositor;

uint32_t tms_kms_gpu_compositor_abi_version(void);
uint64_t tms_kms_gpu_compositor_vulkan_copies(const struct tms_kms_gpu_compositor *compositor);
const char *tms_kms_gpu_compositor_render_node(const struct tms_kms_gpu_compositor *compositor);

struct tms_gpu_frame {
  int fd;
  uint32_t width;
  uint32_t height;
  uint32_t fourcc;
  uint32_t pitch;
  uint32_t offset;
  uint64_t modifier;
  uint64_t monotonic_ns;
};

struct tms_kms_gpu_compositor *tms_kms_gpu_compositor_create(
    uint32_t width, uint32_t height, char *error, size_t error_size);
/* Select the matching supported AMD/Intel render node for display_id. */
struct tms_kms_gpu_compositor *tms_kms_gpu_compositor_create_for_display(
    uint32_t width, uint32_t height, uint64_t display_id,
    char *error, size_t error_size);
int tms_kms_gpu_compositor_render(struct tms_kms_gpu_compositor *compositor,
    const struct tms_kms_capture *capture, struct tms_gpu_frame *output,
    char *error, size_t error_size);
/* Compose caller-owned DMA-BUF layers on the same GPU path used by KMS.
 * `planes` and `fds` remain owned by the caller and must stay valid until this
 * function returns. Each plane's fd_count entries are contiguous in `fds`;
 * source/destination geometry, zpos, alpha, rotation and DRM modifier are read
 * from the existing broker plane metadata structure. Zero planes and zero FDs
 * produce a fresh opaque black GPU frame (privacy pause; no cached layers). */
int tms_kms_gpu_compositor_render_layers(
    struct tms_kms_gpu_compositor *compositor, uint32_t source_width,
    uint32_t source_height, const struct tms_kms_plane *planes,
    uint32_t plane_count, const int *fds, uint32_t fd_count,
    uint64_t monotonic_ns, struct tms_gpu_frame *output, char *error,
    size_t error_size);
/* Timestamped variant used by live browser overlays. The compositor snapshots
 * each new overlay DMA-BUF into an owned GPU texture before returning, so the
 * producer may safely recycle its FrameSink buffer after the call. */
int tms_kms_gpu_compositor_render_layers_timestamped(
    struct tms_kms_gpu_compositor *compositor, uint32_t source_width,
    uint32_t source_height, const struct tms_kms_plane *planes,
    const uint64_t *plane_timestamps_ns, uint32_t plane_count, const int *fds,
    uint32_t fd_count, uint64_t monotonic_ns, struct tms_gpu_frame *output,
    char *error, size_t error_size);
/* Opaque capture mask, in captured-frame pixels. TMS keeps its own window out
 * of the composed capture so the stream never contains a preview of itself:
 * the mask is drawn after every other layer. Coordinates are relative to the
 * captured display; (0,0,0,0) disables the mask. */
void tms_kms_gpu_compositor_set_capture_mask(
    struct tms_kms_gpu_compositor *compositor, int32_t x, int32_t y,
    uint32_t width, uint32_t height);
void tms_gpu_frame_close(struct tms_gpu_frame *frame);
void tms_kms_gpu_compositor_destroy(struct tms_kms_gpu_compositor *compositor);

#endif
