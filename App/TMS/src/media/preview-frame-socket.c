#define _GNU_SOURCE
#include "preview-frame-socket.h"
#include <errno.h>
#include <fcntl.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>

/* Wire layouts are mirrored by TMA's tma_kms_preview.cc. */
struct preview_message {
  char magic[4];
  uint32_t version, width, height, fourcc, pitch, offset;
  uint64_t modifier, monotonic_ns;
};
struct preview_ack {
  char magic[4];
  uint32_t version, status;
  uint64_t monotonic_ns;
};
_Static_assert(sizeof(struct preview_message) == 48, "Preview frame ABI changed");
_Static_assert(sizeof(struct preview_ack) == 24, "Preview ACK ABI changed");

void tms_preview_socket_close(struct tms_preview_socket *p) {
  if (!p) return;
  if (p->fd >= 0) close(p->fd);
  p->fd = -1;
  p->dropped += p->pending_count;
  p->pending_count = 0;
}

void tms_preview_socket_poll(struct tms_preview_socket *p) {
  if (!p || p->fd < 0) return;
  for (;;) {
    struct preview_ack ack = {0};
    ssize_t received = recv(p->fd, &ack, sizeof(ack), MSG_DONTWAIT | MSG_TRUNC);
    if (received < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno == EINTR)) return;
    if (received != sizeof(ack) || memcmp(ack.magic, "TMGA", 4) || ack.version != 2 || ack.status > 2) {
      tms_preview_socket_close(p); return;
    }
    /* Status 2 is actual compositor presentation feedback. Resource release
     * alone is not proof that a frame reached the screen. Coalesced feedback
     * for one display refresh is counted once, independent of UI timers. */
    if (ack.status == 2) {
      if (ack.monotonic_ns > p->last_presentation_ns) {
        p->last_presentation_ns = ack.monotonic_ns;
        p->presented++;
      }
      continue;
    }
    /* Duplicate or unknown ACKs cannot free another frame or inflate FPS. */
    for (uint32_t i = 0; i < p->pending_count; i++) {
      if (p->pending[i] != ack.monotonic_ns) continue;
      memmove(p->pending + i, p->pending + i + 1,
          (p->pending_count - i - 1) * sizeof(p->pending[0]));
      p->pending_count--;
      if (ack.status == 1) p->dropped++;
      break;
    }
  }
}

static int connect_preview(const char *path) {
  if (!path || path[0] != '/' || strlen(path) >= sizeof(((struct sockaddr_un *)0)->sun_path)) return -1;
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC | SOCK_NONBLOCK, 0);
  if (fd < 0) return -1;
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  memcpy(address.sun_path, path, strlen(path) + 1);
  struct ucred peer = {0}; socklen_t size = sizeof(peer);
  if (connect(fd, (struct sockaddr *)&address, sizeof(address)) ||
      getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &peer, &size) || peer.uid != getuid()) {
    close(fd); return -1;
  }
  return fd;
}

int tms_preview_socket_send(struct tms_preview_socket *p, const char *path,
    const struct tms_gpu_frame *frame, uint64_t now_ns) {
  if (!p || !frame || frame->fd < 0 || !frame->monotonic_ns) return -1;
  tms_preview_socket_poll(p);
  if (p->fd < 0) {
    if (now_ns < p->retry_after_ns) return 0;
    p->retry_after_ns = now_ns + 500000000u;
    p->fd = connect_preview(path);
  }
  if (p->fd < 0) return 0;
  if (p->pending_count == TMS_PREVIEW_MAX_PENDING) { p->dropped++; return 0; }
  for (uint32_t i = 0; i < p->pending_count; i++)
    if (p->pending[i] == frame->monotonic_ns) { p->dropped++; return 0; }
  struct preview_message message = {.magic = {'T','M','G','P'}, .version = 2,
      .width = frame->width, .height = frame->height, .fourcc = frame->fourcc,
      .pitch = frame->pitch, .offset = frame->offset,
      .modifier = frame->modifier, .monotonic_ns = frame->monotonic_ns};
  struct iovec iov = {.iov_base = &message, .iov_len = sizeof(message)};
  char control[CMSG_SPACE(sizeof(int))] = {0};
  struct msghdr msg = {.msg_iov = &iov, .msg_iovlen = 1,
      .msg_control = control, .msg_controllen = sizeof(control)};
  struct cmsghdr *cmsg = CMSG_FIRSTHDR(&msg);
  cmsg->cmsg_level = SOL_SOCKET; cmsg->cmsg_type = SCM_RIGHTS;
  cmsg->cmsg_len = CMSG_LEN(sizeof(int));
  memcpy(CMSG_DATA(cmsg), &frame->fd, sizeof(frame->fd));
  ssize_t sent = sendmsg(p->fd, &msg, MSG_DONTWAIT | MSG_NOSIGNAL);
  if (sent == sizeof(message)) {
    p->pending[p->pending_count++] = frame->monotonic_ns;
  } else {
    p->dropped++;
    if (sent >= 0 || (errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR)) tms_preview_socket_close(p);
  }
  return 0;
}
