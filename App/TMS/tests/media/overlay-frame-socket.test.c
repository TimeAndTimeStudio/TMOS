#define _GNU_SOURCE
#include "../../src/media/overlay-frame-socket.h"

#include <assert.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

static int connect_socket(const char *path) {
  int fd = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  assert(fd >= 0);
  struct sockaddr_un address = {0};
  address.sun_family = AF_UNIX;
  snprintf(address.sun_path, sizeof(address.sun_path), "%s", path);
  assert(connect(fd, (struct sockaddr *)&address, sizeof(address)) == 0);
  return fd;
}

static void send_frame(int socket_fd, uint32_t opcode, uint32_t layer_id,
                       int descriptor) {
  struct tms_overlay_frame_message message = {0};
  memcpy(message.magic, "TMSO", 4);
  message.version = TMS_OVERLAY_FRAME_ABI_VERSION;
  message.opcode = opcode;
  message.layer_id = layer_id;
  if (opcode == TMS_OVERLAY_FRAME_SET) {
    message.fd_count = 1;
    message.plane.format = 0x34325241u; /* DRM_FORMAT_ARGB8888 */
    message.plane.width = 320;
    message.plane.height = 180;
    message.plane.fd_count = 1;
    message.plane.pitches[0] = 1280;
    message.plane.src_w = 320u << 16;
    message.plane.src_h = 180u << 16;
    message.plane.dst_x = 32;
    message.plane.dst_y = 48;
    message.plane.dst_w = 320;
    message.plane.dst_h = 180;
    message.plane.alpha = 75;
    message.plane.alpha_max = 100;
    message.plane.rotation = 1;
    message.monotonic_ns = 123456789;
  }
  struct iovec iov = {.iov_base = &message, .iov_len = sizeof(message)};
  struct msghdr header = {.msg_iov = &iov, .msg_iovlen = 1};
  char control[CMSG_SPACE(sizeof(int))] = {0};
  if (descriptor >= 0) {
    header.msg_control = control;
    header.msg_controllen = sizeof(control);
    struct cmsghdr *cmsg = CMSG_FIRSTHDR(&header);
    cmsg->cmsg_level = SOL_SOCKET;
    cmsg->cmsg_type = SCM_RIGHTS;
    cmsg->cmsg_len = CMSG_LEN(sizeof(int));
    memcpy(CMSG_DATA(cmsg), &descriptor, sizeof(descriptor));
  }
  assert(sendmsg(socket_fd, &header, 0) == (ssize_t)sizeof(message));
}

int main(void) {
  char directory[] = "/tmp/tms-overlay-socket.XXXXXX";
  assert(mkdtemp(directory));
  assert(chmod(directory, 0700) == 0);
  char path[sizeof(((struct sockaddr_un *)0)->sun_path)];
  snprintf(path, sizeof(path), "%s/frames.sock", directory);
  struct tms_overlay_frame_socket receiver;
  char error[256] = {0};
  int opened = tms_overlay_frame_socket_open(&receiver, path, getuid(), error,
                                              sizeof(error));
  if (opened != 0) fprintf(stderr, "socket open fixture: %s\n", error);
  assert(opened == 0);
  struct tms_overlay_frame_socket duplicate;
  assert(tms_overlay_frame_socket_open(&duplicate, path, getuid(), error,
                                       sizeof(error)) != 0);
  assert(access(path, F_OK) == 0);
  int client = connect_socket(path);
  assert(tms_overlay_frame_socket_poll(&receiver, error, sizeof(error)) == 0);

  int source = open("/dev/null", O_RDONLY | O_CLOEXEC);
  assert(source >= 0);
  send_frame(client, TMS_OVERLAY_FRAME_SET, 2, source);
  assert(tms_overlay_frame_socket_poll(&receiver, error, sizeof(error)) == 1);
  const struct tms_overlay_frame *frame = &receiver.frames[2];
  assert(frame->active && frame->fd_count == 1);
  assert(frame->plane.dst_x == 32 && frame->plane.dst_y == 48);
  assert(frame->plane.alpha == 75 && frame->monotonic_ns == 123456789);
  assert(fcntl(frame->fds[0], F_GETFD) >= 0);
  assert(tms_overlay_frame_socket_acknowledge(&receiver, error,
                                              sizeof(error)) == 1);
  struct tms_overlay_frame_ack ack = {0};
  assert(recv(client, &ack, sizeof(ack), 0) == (ssize_t)sizeof(ack));
  assert(memcmp(ack.magic, "TMSA", 4) == 0);
  assert(ack.version == TMS_OVERLAY_FRAME_ABI_VERSION && ack.layer_id == 2);
  assert(ack.status == 0 && ack.monotonic_ns == 123456789);

  send_frame(client, TMS_OVERLAY_FRAME_CLEAR, 2, -1);
  assert(tms_overlay_frame_socket_poll(&receiver, error, sizeof(error)) == 1);
  assert(!receiver.frames[2].active && receiver.frames[2].fds[0] == -1);
  assert(tms_overlay_frame_socket_acknowledge(&receiver, error,
                                              sizeof(error)) == 1);
  assert(recv(client, &ack, sizeof(ack), 0) == (ssize_t)sizeof(ack));
  assert(ack.layer_id == 2 && ack.monotonic_ns == 0);

  send_frame(client, TMS_OVERLAY_FRAME_SET, 2, source);
  assert(tms_overlay_frame_socket_poll(&receiver, error, sizeof(error)) == 1);
  close(client);
  assert(tms_overlay_frame_socket_poll(&receiver, error, sizeof(error)) == 0);
  assert(!receiver.frames[2].active && receiver.client_fd == -1);

  close(source);
  tms_overlay_frame_socket_close(&receiver);
  assert(access(path, F_OK) != 0);
  assert(rmdir(directory) == 0);
  puts("TMS overlay DMA-BUF socket fixture passed");
  return 0;
}
