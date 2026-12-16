#define _GNU_SOURCE
#include "overlay-frame-socket.h"

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/un.h>
#include <unistd.h>

#define TMS_OVERLAY_MAGIC "TMSO"
#define TMS_OVERLAY_ACK_MAGIC "TMSA"

_Static_assert(sizeof(struct tms_overlay_frame_ack) == 24,
               "Overlay DMA-BUF ACK protocol size changed");

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message);
}

static void close_frame(struct tms_overlay_frame *frame) {
  if (!frame) return;
  for (uint32_t i = 0; i < frame->fd_count && i < 4; i++) {
    if (frame->fds[i] >= 0) close(frame->fds[i]);
  }
  memset(frame, 0, sizeof(*frame));
  for (size_t i = 0; i < 4; i++) frame->fds[i] = -1;
}

static void clear_frames(struct tms_overlay_frame_socket *receiver) {
  for (size_t i = 0; i < TMS_OVERLAY_MAX_LAYERS; i++)
    close_frame(&receiver->frames[i]);
}

static void close_client(struct tms_overlay_frame_socket *receiver) {
  if (receiver->client_fd >= 0) close(receiver->client_fd);
  receiver->client_fd = -1;
  clear_frames(receiver);
  memset(receiver->ack_pending, 0, sizeof(receiver->ack_pending));
  memset(receiver->ack_monotonic_ns, 0, sizeof(receiver->ack_monotonic_ns));
}

static bool validate_plane(const struct tms_overlay_frame_message *message) {
  const struct tms_kms_plane *plane = &message->plane;
  if (message->fd_count < 1 || message->fd_count > 4 ||
      plane->fd_count != message->fd_count || !plane->width ||
      !plane->height || plane->width > 8192 || plane->height > 8192 ||
      !plane->format || !plane->src_w || !plane->src_h ||
      !plane->dst_w || !plane->dst_h || !plane->alpha_max ||
      plane->alpha > plane->alpha_max)
    return false;
  const uint64_t right = (uint64_t)plane->src_x + plane->src_w;
  const uint64_t bottom = (uint64_t)plane->src_y + plane->src_h;
  return right <= ((uint64_t)plane->width << 16) &&
         bottom <= ((uint64_t)plane->height << 16);
}

static void close_received_fds(int *fds, uint32_t count) {
  for (uint32_t i = 0; i < count && i < 4; i++)
    if (fds[i] >= 0) close(fds[i]);
}

static bool collect_received_fds(struct msghdr *header, int *fds,
                                uint32_t *fd_count) {
  bool valid = true;
  for (struct cmsghdr *cmsg = CMSG_FIRSTHDR(header); cmsg;
       cmsg = CMSG_NXTHDR(header, cmsg)) {
    if (cmsg->cmsg_level != SOL_SOCKET || cmsg->cmsg_type != SCM_RIGHTS ||
        cmsg->cmsg_len < CMSG_LEN(0))
      continue;
    const size_t bytes = cmsg->cmsg_len - CMSG_LEN(0);
    if (bytes % sizeof(int) != 0) valid = false;
    const uint32_t added = (uint32_t)(bytes / sizeof(int));
    const int *received = (const int *)CMSG_DATA(cmsg);
    for (uint32_t i = 0; i < added; i++) {
      if (*fd_count < 4) {
        fds[(*fd_count)++] = received[i];
      } else {
        close(received[i]);
        valid = false;
      }
    }
  }
  return valid;
}

static int receive_message(struct tms_overlay_frame_socket *receiver,
                           char *error, size_t error_size) {
  struct tms_overlay_frame_message message;
  memset(&message, 0, sizeof(message));
  char control[CMSG_SPACE(sizeof(int) * 4)] = {0};
  struct iovec iov = {.iov_base = &message, .iov_len = sizeof(message)};
  struct msghdr header = {0};
  header.msg_iov = &iov;
  header.msg_iovlen = 1;
  header.msg_control = control;
  header.msg_controllen = sizeof(control);
  const ssize_t received = recvmsg(receiver->client_fd, &header,
                                   MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
  if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK)) return 0;
  if (received < 0 && errno == EINTR) return 0;
  int fds[4] = {-1, -1, -1, -1};
  uint32_t fd_count = 0;
  const bool fds_valid = collect_received_fds(&header, fds, &fd_count);
  if (received <= 0 || (header.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) ||
      !fds_valid) {
    close_client(receiver);
    close_received_fds(fds, fd_count);
    if (received < 0) set_error(error, error_size, "Overlay peer disconnected");
    else if (received > 0)
      set_error(error, error_size, "Overlay packet was truncated or carried too many DMA-BUF descriptors");
    return received == 0 ? -2 : -1;
  }

  const bool header_valid = received == (ssize_t)sizeof(message) &&
      memcmp(message.magic, TMS_OVERLAY_MAGIC, 4) == 0 &&
      message.version == TMS_OVERLAY_FRAME_ABI_VERSION &&
      message.layer_id < TMS_OVERLAY_MAX_LAYERS;
  if (!header_valid) {
    set_error(error, error_size, "Invalid TMS overlay frame header");
    close_received_fds(fds, fd_count);
    close_client(receiver);
    return -1;
  }

  struct tms_overlay_frame *frame = &receiver->frames[message.layer_id];
  if (message.opcode == TMS_OVERLAY_FRAME_CLEAR && message.fd_count == 0 &&
      fd_count == 0) {
    close_frame(frame);
    receiver->ack_pending[message.layer_id] = true;
    receiver->ack_monotonic_ns[message.layer_id] = message.monotonic_ns;
    return 1;
  }
  if (message.opcode != TMS_OVERLAY_FRAME_SET || !validate_plane(&message) ||
      fd_count != message.fd_count) {
    set_error(error, error_size, "Invalid TMS overlay plane metadata or DMA-BUF count");
    close_received_fds(fds, fd_count);
    close_client(receiver);
    return -1;
  }
  for (uint32_t i = 0; i < fd_count; i++) {
    if (fds[i] < 0 || fcntl(fds[i], F_GETFD) < 0) {
      set_error(error, error_size, "TMS overlay frame contains an invalid DMA-BUF descriptor");
      close_received_fds(fds, fd_count);
      close_client(receiver);
      return -1;
    }
  }
  close_frame(frame);
  frame->active = true;
  frame->plane = message.plane;
  frame->fd_count = fd_count;
  frame->monotonic_ns = message.monotonic_ns;
  memcpy(frame->fds, fds, sizeof(int) * fd_count);
  receiver->ack_pending[message.layer_id] = true;
  receiver->ack_monotonic_ns[message.layer_id] = message.monotonic_ns;
  return 1;
}

int tms_overlay_frame_socket_open(struct tms_overlay_frame_socket *receiver,
                                  const char *path, uid_t expected_uid,
                                  char *error, size_t error_size) {
  if (!receiver || !path || path[0] != '/' ||
      strlen(path) >= sizeof(receiver->path)) {
    set_error(error, error_size, "Overlay socket path is invalid");
    return -1;
  }
  memset(receiver, 0, sizeof(*receiver));
  receiver->listener_fd = -1;
  receiver->client_fd = -1;
  receiver->expected_uid = expected_uid;
  for (size_t i = 0; i < TMS_OVERLAY_MAX_LAYERS; i++)
    for (size_t j = 0; j < 4; j++) receiver->frames[i].fds[j] = -1;
  snprintf(receiver->path, sizeof(receiver->path), "%s", path);

  struct stat parent;
  char parent_path[sizeof(receiver->path)];
  snprintf(parent_path, sizeof(parent_path), "%s", path);
  char *slash = strrchr(parent_path, '/');
  if (!slash || slash == parent_path) {
    set_error(error, error_size, "Overlay socket must be inside a private runtime directory");
    return -1;
  }
  *slash = '\0';
  if (stat(parent_path, &parent) != 0 || !S_ISDIR(parent.st_mode) ||
      parent.st_uid != expected_uid || (parent.st_mode & 0077) != 0) {
    set_error(error, error_size, "Overlay socket parent must be a private directory owned by the current user");
    return -1;
  }

  struct stat existing;
  if (lstat(path, &existing) == 0) {
    if (!S_ISSOCK(existing.st_mode) || existing.st_uid != expected_uid) {
      set_error(error, error_size, "Refusing to replace an unsafe overlay socket path");
      return -1;
    }
    int probe = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
    if (probe < 0) {
      set_error(error, error_size, "Cannot check the existing overlay socket");
      return -1;
    }
    struct sockaddr_un probe_address = {0};
    probe_address.sun_family = AF_UNIX;
    memcpy(probe_address.sun_path, path, strlen(path) + 1);
    const int connected = connect(probe, (struct sockaddr *)&probe_address,
                                  sizeof(probe_address));
    const int probe_error = errno;
    close(probe);
    if (connected == 0 || probe_error != ECONNREFUSED || unlink(path) != 0) {
      set_error(error, error_size, connected == 0
          ? "Overlay frame socket is already in use"
          : "Cannot safely remove the stale overlay socket");
      return -1;
    }
  } else if (errno != ENOENT) {
    set_error(error, error_size, "Cannot inspect overlay socket path");
    return -1;
  }

  receiver->listener_fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC |
                                   SOCK_NONBLOCK, 0);
  if (receiver->listener_fd < 0) {
    set_error(error, error_size, "Cannot create overlay frame socket");
    return -1;
  }
  struct sockaddr_un address = {0};
  address.sun_family = AF_UNIX;
  memcpy(address.sun_path, path, strlen(path) + 1);
  if (bind(receiver->listener_fd, (struct sockaddr *)&address,
           sizeof(address)) != 0) {
    set_error(error, error_size, "Cannot bind private overlay frame socket");
    close(receiver->listener_fd);
    receiver->listener_fd = -1;
    receiver->path[0] = '\0';
    return -1;
  }
  receiver->owns_path = true;
  if (chmod(path, 0600) != 0 || listen(receiver->listener_fd, 1) != 0) {
    set_error(error, error_size, "Cannot secure or listen on overlay frame socket");
    tms_overlay_frame_socket_close(receiver);
    return -1;
  }
  return 0;
}

int tms_overlay_frame_socket_poll(struct tms_overlay_frame_socket *receiver,
                                  char *error, size_t error_size) {
  if (!receiver || receiver->listener_fd < 0) {
    set_error(error, error_size, "Overlay frame socket is not open");
    return -1;
  }
  if (receiver->client_fd < 0) {
    const int client = accept4(receiver->listener_fd, NULL, NULL,
                               SOCK_CLOEXEC | SOCK_NONBLOCK);
    if (client >= 0) {
      struct ucred credentials;
      socklen_t size = sizeof(credentials);
      if (getsockopt(client, SOL_SOCKET, SO_PEERCRED, &credentials, &size) != 0 ||
          credentials.uid != receiver->expected_uid || credentials.pid <= 0) {
        close(client);
        set_error(error, error_size, "Overlay frame peer credentials were rejected");
        return -1;
      }
      receiver->client_fd = client;
    } else if (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR) {
      set_error(error, error_size, "Cannot accept overlay frame connection");
      return -1;
    }
  }
  if (receiver->client_fd < 0) return 0;
  int received = 0;
  for (unsigned i = 0; i < 32; i++) {
    int result = receive_message(receiver, error, error_size);
    if (result == -2) break;
    if (result < 0) return -1;
    if (result == 0) break;
    received += result;
  }
  return received;
}

int tms_overlay_frame_socket_acknowledge(
    struct tms_overlay_frame_socket *receiver, char *error,
    size_t error_size) {
  if (!receiver || receiver->client_fd < 0) return 0;
  int sent_count = 0;
  for (uint32_t layer_id = 0; layer_id < TMS_OVERLAY_MAX_LAYERS; layer_id++) {
    if (!receiver->ack_pending[layer_id]) continue;
    const struct tms_overlay_frame_ack ack = {
      .magic = {'T', 'M', 'S', 'A'},
      .version = TMS_OVERLAY_FRAME_ABI_VERSION,
      .layer_id = layer_id,
      .status = 0,
      .monotonic_ns = receiver->ack_monotonic_ns[layer_id],
    };
    const ssize_t sent = send(receiver->client_fd, &ack, sizeof(ack),
                              MSG_DONTWAIT | MSG_NOSIGNAL);
    if (sent == (ssize_t)sizeof(ack)) {
      receiver->ack_pending[layer_id] = false;
      sent_count++;
      continue;
    }
    if (sent < 0 && (errno == EAGAIN || errno == EWOULDBLOCK ||
                     errno == EINTR))
      continue;
    set_error(error, error_size,
              "Overlay DMA-BUF peer disconnected before GPU ACK");
    close_client(receiver);
    return 0;
  }
  return sent_count;
}

void tms_overlay_frame_socket_close(struct tms_overlay_frame_socket *receiver) {
  if (!receiver) return;
  close_client(receiver);
  if (receiver->listener_fd >= 0) close(receiver->listener_fd);
  receiver->listener_fd = -1;
  if (receiver->owns_path && receiver->path[0]) {
    struct stat st;
    if (lstat(receiver->path, &st) == 0 && S_ISSOCK(st.st_mode) &&
        st.st_uid == receiver->expected_uid)
      unlink(receiver->path);
  }
  receiver->owns_path = false;
  memset(receiver->ack_pending, 0, sizeof(receiver->ack_pending));
  memset(receiver->ack_monotonic_ns, 0, sizeof(receiver->ack_monotonic_ns));
  receiver->path[0] = '\0';
}
