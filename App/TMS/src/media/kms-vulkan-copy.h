#ifndef TMS_KMS_VULKAN_COPY_H
#define TMS_KMS_VULKAN_COPY_H

#include "../kms/client.h"
#include <stddef.h>

struct tms_kms_vulkan_copy;

/* Uses the same DRM render device as EGL; software and other GPUs are refused. */
struct tms_kms_vulkan_copy *tms_kms_vulkan_copy_create(
    const char *render_node, char *error, size_t error_size);
/* Both images remain caller-owned. Waits for prior DMA-BUF users, performs a
 * GPU blit, and waits for GPU completion before returning either image to its
 * foreign owner. Does not map or read pixels on the CPU. All modifier memory
 * planes must be described explicitly and belong to one DMA-BUF object. */
int tms_kms_vulkan_copy_rgb(struct tms_kms_vulkan_copy *copy,
    const struct tms_kms_plane *source, const int *source_fds,
    const struct tms_kms_plane *destination, const int *destination_fds,
    char *error, size_t error_size);
void tms_kms_vulkan_copy_destroy(struct tms_kms_vulkan_copy *copy);

#endif
