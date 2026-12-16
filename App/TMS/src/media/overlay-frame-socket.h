#ifndef TMS_OVERLAY_FRAME_SOCKET_H
#define TMS_OVERLAY_FRAME_SOCKET_H

#include "../kms/protocol.h"

#include <stdbool.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/types.h>

#define TMS_OVERLAY_FRAME_ABI_VERSION 1u
#define TMS_OVERLAY_MAX_LAYERS 4u
#define TMS_OVERLAY_COMPOSITOR_PLANE_TYPE 0x544d5300u

enum tms_overlay_frame_opcode {
  TMS_OVERLAY_FRAME_SET = 1,
  TMS_OVERLAY_FRAME_CLEAR = 2
};

struct tms_overlay_frame_message {
  char magic[4];
  uint32_t version;
  uint32_t opcode;
  uint32_t layer_id;
  uint32_t fd_count;
  struct tms_kms_plane plane;
  uint64_t monotonic_ns;
};

struct tms_overlay_frame {
  bool active;
  struct tms_kms_plane plane;
  int fds[4];
  uint32_t fd_count;
  uint64_t monotonic_ns;
};

struct tms_overlay_frame_ack {
  char magic[4];
  uint32_t version;
  uint32_t layer_id;
  uint32_t status;
  uint64_t monotonic_ns;
};

struct tms_overlay_frame_socket {
  int listener_fd;
  int client_fd;
  uid_t expected_uid;
  bool owns_path;
  bool ack_pending[TMS_OVERLAY_MAX_LAYERS];
  uint64_t ack_monotonic_ns[TMS_OVERLAY_MAX_LAYERS];
  char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
  struct tms_overlay_frame frames[TMS_OVERLAY_MAX_LAYERS];
};

/* Creates a per-user SOCK_SEQPACKET receiver. The socket is mode 0600 and
 * accepts DMA-BUFs only from a process with `expected_uid`. */
int tms_overlay_frame_socket_open(struct tms_overlay_frame_socket *receiver,
                                  const char *path, uid_t expected_uid,
                                  char *error, size_t error_size);

/* Accepts a waiting TMA connection and drains all currently available frame
 * messages. A slow producer never blocks the KMS capture loop. */
int tms_overlay_frame_socket_poll(struct tms_overlay_frame_socket *receiver,
                                  char *error, size_t error_size);

/* Acknowledges DMA-BUF frames only after the GPU compositor has finished
 * sampling them. The producer holds its FrameSink lease until this returns. */
int tms_overlay_frame_socket_acknowledge(
    struct tms_overlay_frame_socket *receiver, char *error,
    size_t error_size);

void tms_overlay_frame_socket_close(struct tms_overlay_frame_socket *receiver);

#endif
