#ifndef TMS_KMS_CLIENT_H
#define TMS_KMS_CLIENT_H

#include "protocol.h"

#include <stddef.h>

struct tms_kms_capture {
  struct tms_kms_response response;
  struct tms_kms_plane planes[TMS_KMS_MAX_PLANES];
  int fds[TMS_KMS_MAX_FDS];
  size_t fd_count;
};

struct tms_kms_session {
  int fd;
  uint64_t display_id;
};

/* Capture result: paused is nonfatal, contains no planes/FDs, and preserves
 * the same authenticated broker connection for session revalidation. */
enum { TMS_KMS_CAPTURE_OK = 0, TMS_KMS_CAPTURE_PAUSED = 1 };

/* Connects to the root-owned broker and requests display-plane DMA-BUFs.
 * Every returned FD belongs to the caller and must be closed. */
int tms_kms_capture_display(uint64_t display_id, struct tms_kms_capture *capture,
                            char *error, size_t error_size);
int tms_kms_session_open(struct tms_kms_session *session, uint64_t display_id,
                         char *error, size_t error_size);
int tms_kms_session_capture(struct tms_kms_session *session, struct tms_kms_capture *capture,
                            char *error, size_t error_size);
void tms_kms_session_close(struct tms_kms_session *session);
void tms_kms_capture_close(struct tms_kms_capture *capture);

/* Requests active displays backed by supported AMD or Intel DRM devices. */
int tms_kms_list_displays(struct tms_kms_display *displays, size_t capacity,
                          size_t *count, char *error, size_t error_size);

#endif
