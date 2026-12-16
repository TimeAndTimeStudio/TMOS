#define _GNU_SOURCE
#include "client.h"

#include <errno.h>
#include <fcntl.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

static void set_error(char *error, size_t size, const char *message) {
  if (error && size) snprintf(error, size, "%.*s", (int)(size - 1), message ? message : "KMS broker error");
}

static int connect_broker(char *error, size_t error_size) {
#ifdef TMS_KMS_TESTING
  extern int tms_kms_test_client_fd;
  int test_fd = dup(tms_kms_test_client_fd);
  if (test_fd < 0) set_error(error, error_size, strerror(errno));
  return test_fd;
#else
  const char *socket_path = TMS_KMS_SOCKET;
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  if (fd < 0) { set_error(error, error_size, strerror(errno)); return -1; }
  struct sockaddr_un address; memset(&address, 0, sizeof(address)); address.sun_family = AF_UNIX;
  if (strlen(socket_path) >= sizeof(address.sun_path)) {
    set_error(error, error_size, "KMS broker socket path is too long"); close(fd); return -1;
  }
  memcpy(address.sun_path, socket_path, strlen(socket_path) + 1);
  if (connect(fd, (struct sockaddr *)&address, sizeof(address)) != 0) {
    set_error(error, error_size, strerror(errno)); close(fd); return -1;
  }
  return fd;
#endif
}

static int request(int fd, uint16_t opcode, uint64_t id, char *error, size_t error_size) {
  struct tms_kms_request req; memset(&req, 0, sizeof(req));
  memcpy(req.magic, TMS_KMS_MAGIC, 4); req.version = TMS_KMS_VERSION; req.opcode = opcode; req.display_id = id;
  if (send(fd, &req, sizeof(req), MSG_NOSIGNAL) != (ssize_t)sizeof(req)) {
    set_error(error, error_size, strerror(errno)); return -1;
  }
  return 0;
}

static int validate_response(const struct tms_kms_response *response, uint16_t opcode,
                             char *error, size_t error_size) {
  if (memcmp(response->magic, TMS_KMS_MAGIC, 4) != 0 || response->version != TMS_KMS_VERSION || response->opcode != opcode) {
    set_error(error, error_size, "Invalid response header from KMS broker"); return -1;
  }
  if (response->status != TMS_KMS_OK) {
    char message[sizeof(response->message) + 1];
    memcpy(message, response->message, sizeof(response->message)); message[sizeof(response->message)] = '\0';
    set_error(error, error_size, message[0] ? message : "KMS broker rejected the request"); return -1;
  }
  return 0;
}

static int receive_packet(int fd, void *buffer, size_t capacity, size_t *received,
                          int *fds, size_t fd_capacity, size_t *fd_count,
                          char *error, size_t error_size) {
  char control[CMSG_SPACE(sizeof(int) * TMS_KMS_MAX_FDS)];
  struct iovec iov = { .iov_base = buffer, .iov_len = capacity };
  struct msghdr msg; memset(&msg, 0, sizeof(msg));
  msg.msg_iov = &iov; msg.msg_iovlen = 1; msg.msg_control = control; msg.msg_controllen = sizeof(control);
  ssize_t n = recvmsg(fd, &msg, MSG_CMSG_CLOEXEC);
  if (n < 0) { set_error(error, error_size, strerror(errno)); return -1; }
  if (n == 0) { set_error(error, error_size, "KMS broker closed the connection"); return -1; }
  size_t found = 0;
  for (struct cmsghdr *c = CMSG_FIRSTHDR(&msg); c; c = CMSG_NXTHDR(&msg, c)) {
    if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS) continue;
    if (c->cmsg_len < CMSG_LEN(0)) continue;
    size_t bytes = c->cmsg_len - CMSG_LEN(0);
    if (bytes % sizeof(int) != 0) {
      int *incoming = (int *)CMSG_DATA(c);
      size_t amount = bytes / sizeof(int);
      for (size_t i = 0; i < amount; i++) close(incoming[i]);
      set_error(error, error_size, "Malformed file descriptor list from KMS broker"); goto fail;
    }
    size_t amount = bytes / sizeof(int);
    int *incoming = (int *)CMSG_DATA(c);
    bool overflow = false;
    for (size_t i = 0; i < amount; i++) {
      if (found >= fd_capacity) { close(incoming[i]); overflow = true; }
      else fds[found++] = incoming[i];
    }
    if (overflow) { set_error(error, error_size, "Too many file descriptors from KMS broker"); goto fail; }
  }
  if (msg.msg_flags & (MSG_TRUNC | MSG_CTRUNC)) {
    set_error(error, error_size, "Truncated response from KMS broker"); goto fail;
  }
  *received = (size_t)n; *fd_count = found; return 0;
fail:
  for (size_t i = 0; i < found; i++) close(fds[i]);
  return -1;
}

int tms_kms_list_displays(struct tms_kms_display *displays, size_t capacity,
                          size_t *count, char *error, size_t error_size) {
  if (!displays || !count || capacity > TMS_KMS_MAX_DISPLAYS) { set_error(error, error_size, "Invalid display-list buffer"); return -1; }
  int fd = connect_broker(error, error_size); if (fd < 0) return -1;
  if (request(fd, TMS_KMS_LIST, 0, error, error_size) != 0) { close(fd); return -1; }
  unsigned char packet[sizeof(struct tms_kms_response) + TMS_KMS_MAX_DISPLAYS * sizeof(struct tms_kms_display)];
  int fds[TMS_KMS_MAX_FDS]; size_t received = 0, fd_count = 0;
  int result = receive_packet(fd, packet, sizeof(packet), &received, fds, TMS_KMS_MAX_FDS, &fd_count, error, error_size);
  close(fd);
  for (size_t i = 0; i < fd_count; i++) close(fds[i]);
  if (result != 0) return -1;
  if (received < sizeof(struct tms_kms_response)) { set_error(error, error_size, "Short display-list response from KMS broker"); return -1; }
  struct tms_kms_response response; memcpy(&response, packet, sizeof(response));
  if (validate_response(&response, TMS_KMS_LIST, error, error_size) != 0) return -1;
  if (response.count > capacity || received != sizeof(response) + response.count * sizeof(struct tms_kms_display) || fd_count) {
    set_error(error, error_size, "Malformed display-list response from KMS broker"); return -1;
  }
  memcpy(displays, packet + sizeof(response), response.count * sizeof(*displays));
  *count = response.count; return 0;
}

int tms_kms_session_open(struct tms_kms_session *session, uint64_t display_id,
                         char *error, size_t error_size) {
  if (!session || !display_id) { set_error(error, error_size, "Invalid display capture session"); return -1; }
  session->fd = -1; session->display_id = 0;
  int fd = connect_broker(error, error_size); if (fd < 0) return -1;
  session->fd = fd; session->display_id = display_id; return 0;
}

int tms_kms_session_capture(struct tms_kms_session *session, struct tms_kms_capture *capture,
                            char *error, size_t error_size) {
  if (!session || session->fd < 0 || !session->display_id || !capture) {
    set_error(error, error_size, "KMS capture session is not open"); return -1;
  }
  memset(capture, 0, sizeof(*capture));
  for (size_t i = 0; i < TMS_KMS_MAX_FDS; i++) capture->fds[i] = -1;
  if (request(session->fd, TMS_KMS_CAPTURE, session->display_id, error, error_size) != 0) {
    tms_kms_session_close(session); return -1;
  }
  unsigned char packet[sizeof(struct tms_kms_response) + TMS_KMS_MAX_PLANES * sizeof(struct tms_kms_plane)];
  size_t received = 0, fd_count = 0;
  int result = receive_packet(session->fd, packet, sizeof(packet), &received, capture->fds, TMS_KMS_MAX_FDS, &fd_count, error, error_size);
  if (result != 0) { tms_kms_session_close(session); return -1; }
  capture->fd_count = fd_count;
  if (received < sizeof(capture->response)) { set_error(error, error_size, "Short plane response from KMS broker"); goto fail; }
  memcpy(&capture->response, packet, sizeof(capture->response));
  if (!memcmp(capture->response.magic, TMS_KMS_MAGIC, 4) &&
      capture->response.version == TMS_KMS_VERSION &&
      capture->response.opcode == TMS_KMS_CAPTURE &&
      capture->response.status == TMS_KMS_SESSION_INACTIVE) {
    if (received != sizeof(capture->response) || fd_count ||
        capture->response.plane_count || capture->response.fd_count ||
        capture->response.count) {
      set_error(error, error_size, "Inactive KMS response contains image data");
      goto fail;
    }
    if (error && error_size) error[0] = '\0';
    return TMS_KMS_CAPTURE_PAUSED;
  }
  if (validate_response(&capture->response, TMS_KMS_CAPTURE, error, error_size) != 0) goto fail;
  if (!capture->response.width || !capture->response.height ||
      capture->response.width > 8192 || capture->response.height > 8192 ||
      !capture->response.plane_count || capture->response.plane_count > TMS_KMS_MAX_PLANES ||
      capture->response.fd_count != fd_count ||
      received != sizeof(capture->response) + capture->response.plane_count * sizeof(struct tms_kms_plane)) {
    set_error(error, error_size, "Malformed plane response from KMS broker"); goto fail;
  }
  memcpy(capture->planes, packet + sizeof(capture->response), capture->response.plane_count * sizeof(capture->planes[0]));
  size_t expected_fds = 0; bool primary = false;
  for (uint32_t i = 0; i < capture->response.plane_count; i++) {
    const struct tms_kms_plane *plane = &capture->planes[i];
    if (!plane->width || !plane->height || plane->width > 16384 || plane->height > 16384 ||
        plane->fd_count == 0 || plane->fd_count > 4 || plane->fd_count > TMS_KMS_MAX_FDS - expected_fds ||
        !plane->src_w || !plane->src_h || !plane->dst_w || !plane->dst_h) {
      set_error(error, error_size, "KMS broker returned invalid plane geometry or FD count"); goto fail;
    }
    if (plane->plane_type == 1u) primary = true; /* DRM_PLANE_TYPE_PRIMARY */
    expected_fds += plane->fd_count;
  }
  if (!primary || expected_fds != fd_count) { set_error(error, error_size, "KMS broker returned an incomplete plane set"); goto fail; }
  return 0;
fail:
  tms_kms_capture_close(capture); tms_kms_session_close(session); return -1;
}

int tms_kms_capture_display(uint64_t display_id, struct tms_kms_capture *capture,
                            char *error, size_t error_size) {
  struct tms_kms_session session = { .fd = -1 };
  if (tms_kms_session_open(&session, display_id, error, error_size) != 0) return -1;
  int result = tms_kms_session_capture(&session, capture, error, error_size);
  tms_kms_session_close(&session); return result;
}

void tms_kms_session_close(struct tms_kms_session *session) {
  if (!session) return;
  if (session->fd >= 0) close(session->fd);
  session->fd = -1; session->display_id = 0;
}

void tms_kms_capture_close(struct tms_kms_capture *capture) {
  if (!capture) return;
  for (size_t i = 0; i < capture->fd_count && i < TMS_KMS_MAX_FDS; i++) {
    if (capture->fds[i] >= 0) close(capture->fds[i]);
    capture->fds[i] = -1;
  }
  capture->fd_count = 0;
}
