#ifndef TMS_PREVIEW_FRAME_SOCKET_H
#define TMS_PREVIEW_FRAME_SOCKET_H
#include "kms-gpu-compositor.h"

#define TMS_PREVIEW_MAX_PENDING 3u
struct tms_preview_socket {
  int fd;
  uint64_t retry_after_ns;
  uint64_t pending[TMS_PREVIEW_MAX_PENDING];
  uint32_t pending_count;
  uint64_t presented, dropped;
  uint64_t last_presentation_ns;
};

/* Socket carries FDs, never image bytes. Caller retains its frame FD. A slow
 * receiver may hold at most three frames; capture/encoding never waits for it. */
void tms_preview_socket_poll(struct tms_preview_socket *preview);
int tms_preview_socket_send(struct tms_preview_socket *preview, const char *path,
    const struct tms_gpu_frame *frame, uint64_t now_ns);
void tms_preview_socket_close(struct tms_preview_socket *preview);
#endif
