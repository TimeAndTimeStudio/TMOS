#define _GNU_SOURCE
#include "../../src/media/preview-frame-socket.h"
#include <assert.h>
#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

struct wire_frame {
  char magic[4]; uint32_t version, width, height, fourcc, pitch, offset;
  uint64_t modifier, monotonic_ns;
};
struct wire_ack { char magic[4]; uint32_t version, status; uint64_t monotonic_ns; };

static void receive_frame(int fd, uint64_t timestamp, int original) {
  struct wire_frame frame = {0};
  char control[CMSG_SPACE(sizeof(int))] = {0};
  struct iovec iov = {.iov_base = &frame, .iov_len = sizeof(frame)};
  struct msghdr message = {.msg_iov = &iov, .msg_iovlen = 1,
      .msg_control = control, .msg_controllen = sizeof(control)};
  assert(recvmsg(fd, &message, MSG_CMSG_CLOEXEC) == sizeof(frame));
  assert(!memcmp(frame.magic, "TMGP", 4) && frame.version == 2 && frame.monotonic_ns == timestamp);
  struct cmsghdr *cmsg = CMSG_FIRSTHDR(&message);
  assert(cmsg && cmsg->cmsg_type == SCM_RIGHTS && cmsg->cmsg_len == CMSG_LEN(sizeof(int)));
  int received;
  memcpy(&received, CMSG_DATA(cmsg), sizeof(received));
  assert(received >= 0 && (fcntl(received, F_GETFD) & FD_CLOEXEC));
  struct stat a, b;
  assert(!fstat(original, &a) && !fstat(received, &b) && a.st_ino == b.st_ino);
  close(received);
  assert(fcntl(original, F_GETFD) >= 0);
}
static void ack(int fd, uint64_t timestamp, uint32_t status) {
  struct wire_ack message = {.magic = {'T','M','G','A'}, .version = 2,
      .status = status, .monotonic_ns = timestamp};
  assert(send(fd, &message, sizeof(message), MSG_NOSIGNAL) == sizeof(message));
}

int main(void) {
  char directory[] = "/tmp/tms-preview-fixture.XXXXXX";
  assert(mkdtemp(directory));
  struct sockaddr_un address = {.sun_family = AF_UNIX};
  assert(snprintf(address.sun_path, sizeof(address.sun_path), "%s/preview.sock", directory) > 0);
  int listener = socket(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0);
  assert(listener >= 0 && !bind(listener, (struct sockaddr *)&address, sizeof(address)) && !listen(listener, 1));
  int object = memfd_create("preview fixture descriptor", MFD_CLOEXEC);
  assert(object >= 0 && !ftruncate(object, 4096));
  struct tms_gpu_frame frame = {.fd = object, .width = 16, .height = 16, .pitch = 64, .monotonic_ns = 1};
  struct tms_preview_socket p = {.fd = -1};
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 1));
  int receiver = accept4(listener, NULL, NULL, SOCK_CLOEXEC);
  assert(receiver >= 0);
  receive_frame(receiver, 1, object);
  for (unsigned i = 2; i <= 3; i++) {
    frame.monotonic_ns = i;
    assert(!tms_preview_socket_send(&p, address.sun_path, &frame, i));
    receive_frame(receiver, i, object);
  }
  frame.monotonic_ns = 4;
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 4));
  char buffer[128];
  assert(recv(receiver, buffer, sizeof(buffer), MSG_DONTWAIT) < 0 && errno == EAGAIN);
  assert(p.pending_count == 3 && p.dropped == 1);
  ack(receiver, 2, 0); ack(receiver, 2, 0); ack(receiver, 999, 0);
  tms_preview_socket_poll(&p);
  assert(p.pending_count == 2 && p.presented == 0);
  ack(receiver, 100, 2); ack(receiver, 100, 2); ack(receiver, 99, 2);
  tms_preview_socket_poll(&p);
  assert(p.pending_count == 2 && p.presented == 1);
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 5));
  receive_frame(receiver, 4, object);
  ack(receiver, 1, 1); ack(receiver, 3, 0); ack(receiver, 4, 0);
  ack(receiver, 101, 2); ack(receiver, 102, 2);
  tms_preview_socket_poll(&p);
  assert(!p.pending_count && p.presented == 3 && p.dropped == 2);
  frame.monotonic_ns = 5;
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 6));
  receive_frame(receiver, 5, object);
  /* Oversized ACKs must not be accepted as a valid prefix. */
  memset(buffer, 0, sizeof(buffer)); memcpy(buffer, "TMGA", 4);
  assert(send(receiver, buffer, sizeof(buffer), MSG_NOSIGNAL) == sizeof(buffer));
  tms_preview_socket_poll(&p);
  assert(p.fd == -1 && !p.pending_count && p.dropped == 3);
  close(receiver);
  frame.monotonic_ns = 6;
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 1000000000));
  receiver = accept4(listener, NULL, NULL, SOCK_CLOEXEC); assert(receiver >= 0);
  receive_frame(receiver, 6, object);
  close(receiver);
  tms_preview_socket_poll(&p);
  assert(p.fd == -1 && !p.pending_count && p.dropped == 4);
  /* A privacy transition must discard a full lease queue and admit a fresh
   * black stream immediately, without the normal reconnect backoff. */
  for (uint64_t timestamp = 7; timestamp <= 9; timestamp++) {
    frame.monotonic_ns = timestamp;
    assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 2000000000u));
    if (timestamp == 7) {
      receiver = accept4(listener, NULL, NULL, SOCK_CLOEXEC); assert(receiver >= 0);
    }
    receive_frame(receiver, timestamp, object);
  }
  assert(p.pending_count == 3);
  tms_preview_socket_close(&p);
  assert(p.fd == -1 && !p.pending_count);
  assert(recv(receiver, buffer, sizeof(buffer), MSG_DONTWAIT) == 0);
  close(receiver);
  p.retry_after_ns = 0;
  frame.monotonic_ns = 10;
  assert(!tms_preview_socket_send(&p, address.sun_path, &frame, 2000000001u));
  receiver = accept4(listener, NULL, NULL, SOCK_CLOEXEC); assert(receiver >= 0);
  receive_frame(receiver, 10, object);
  assert(p.pending_count == 1);
  tms_preview_socket_close(&p);
  close(receiver);
  close(object); close(listener); unlink(address.sun_path); rmdir(directory);
  puts("Preview bounded queue, FD lifetime, ACK validation and reconnect fixtures passed");
  return 0;
}
