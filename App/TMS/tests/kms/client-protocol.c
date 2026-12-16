#define _GNU_SOURCE
#include "../../src/kms/client.h"

#include <assert.h>
#include <dirent.h>
#include <fcntl.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <unistd.h>

int tms_kms_test_client_fd = -1;
static int mock_broker_fd = -1;

static void *mock_broker(void *unused) {
  (void)unused;
  for (unsigned request_index = 0; request_index < 6; request_index++) {
    struct tms_kms_request request; assert(recv(mock_broker_fd, &request, sizeof(request), 0) == sizeof(request));
    struct tms_kms_response response = {0}; memcpy(response.magic, TMS_KMS_MAGIC, 4);
    response.version = TMS_KMS_VERSION; response.opcode = request.opcode; response.status = TMS_KMS_OK;
    if (request.opcode == TMS_KMS_LIST) {
      response.count = 1;
      struct tms_kms_display display = { .id = 0x0000000100000001u, .width = 1920, .height = 1080, .refresh_millihz = 60000 };
      strcpy(display.connector, "HDMI-A-1");
      struct iovec iov[] = {{ &response, sizeof(response) }, { &display, sizeof(display) }};
      struct msghdr message = { .msg_iov = iov, .msg_iovlen = 2 };
      assert(sendmsg(mock_broker_fd, &message, 0) == (ssize_t)(sizeof(response) + sizeof(display)));
    } else if (request_index == 2 || request_index == 3) {
      response.status = TMS_KMS_SESSION_INACTIVE;
      response.monotonic_ns = 1000 + request_index;
      assert(send(mock_broker_fd, &response, sizeof(response), 0) == sizeof(response));
    } else {
      assert(request.opcode == TMS_KMS_CAPTURE);
      if (request_index == 5) response.status = TMS_KMS_SESSION_INACTIVE;
      response.width = 1920; response.height = 1080; response.refresh_millihz = 60000;
      response.plane_count = 1; response.fd_count = 3; response.crtc_sequence = 6 + request_index;
      struct tms_kms_plane plane = { .plane_id = 2, .plane_type = 1, .format = 0x34325258u,
        .width = 1920, .height = 1080, .fd_count = 3, .src_w = 1920u << 16,
        .src_h = 1080u << 16, .dst_w = 1920, .dst_h = 1080 };
      int passed[3];
      for (size_t i = 0; i < 3; i++) { passed[i] = open("/dev/null", O_RDONLY | O_CLOEXEC); assert(passed[i] >= 0); }
      char control[CMSG_SPACE(sizeof(passed))]; struct iovec iov[] = {{ &response, sizeof(response) }, { &plane, sizeof(plane) }};
      struct msghdr message = { .msg_iov = iov, .msg_iovlen = 2, .msg_control = control, .msg_controllen = sizeof(control) };
      struct cmsghdr *cmsg = CMSG_FIRSTHDR(&message); cmsg->cmsg_level = SOL_SOCKET; cmsg->cmsg_type = SCM_RIGHTS;
      cmsg->cmsg_len = CMSG_LEN(sizeof(passed)); memcpy(CMSG_DATA(cmsg), passed, sizeof(passed));
      assert(sendmsg(mock_broker_fd, &message, 0) == (ssize_t)(sizeof(response) + sizeof(plane)));
      for (size_t i = 0; i < 3; i++) close(passed[i]);
    }
  }
  return NULL;
}

static unsigned open_fd_count(void) {
  DIR *directory = opendir("/proc/self/fd"); assert(directory);
  unsigned count = 0;
  while (readdir(directory)) count++;
  closedir(directory); return count;
}

int main(void) {
  int pair[2]; assert(socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) == 0);
  tms_kms_test_client_fd = pair[0]; mock_broker_fd = pair[1];
  pthread_t thread; assert(pthread_create(&thread, NULL, mock_broker, NULL) == 0);
  struct tms_kms_display display[TMS_KMS_MAX_DISPLAYS]; size_t count = 0; char error[256] = {0};
  int list_result = tms_kms_list_displays(display, TMS_KMS_MAX_DISPLAYS, &count, error, sizeof(error));
  if (list_result != 0) fprintf(stderr, "KMS list fixture: %s\n", error);
  assert(list_result == 0);
  assert(count == 1 && display[0].id == 0x0000000100000001u && display[0].width == 1920 && strcmp(display[0].connector, "HDMI-A-1") == 0);
  struct tms_kms_session session = { .fd = -1 };
  assert(tms_kms_session_open(&session, display[0].id, error, sizeof(error)) == 0);
  for (uint64_t sequence = 7; sequence <= 10; sequence++) {
    struct tms_kms_capture capture;
    if (sequence == 8 || sequence == 9) {
      const int connection = session.fd;
      assert(tms_kms_session_capture(&session, &capture, error, sizeof(error)) == TMS_KMS_CAPTURE_PAUSED);
      assert(capture.fd_count == 0 && capture.response.plane_count == 0);
      assert(session.fd == connection && session.display_id == display[0].id);
      assert(!error[0]);
      continue;
    }
    assert(tms_kms_session_capture(&session, &capture, error, sizeof(error)) == 0);
    assert(capture.response.crtc_sequence == sequence && capture.response.plane_count == 1 && capture.fd_count == 3);
    assert(capture.planes[0].fd_count == 3);
    for (size_t i = 0; i < capture.fd_count; i++) assert(fcntl(capture.fds[i], F_GETFD) >= 0);
    tms_kms_capture_close(&capture); assert(capture.fd_count == 0);
  }
  unsigned before = open_fd_count();
  struct tms_kms_capture malicious;
  assert(tms_kms_session_capture(&session, &malicious, error, sizeof(error)) < 0);
  assert(session.fd == -1 && malicious.fd_count == 0);
  assert(strstr(error, "Inactive KMS response contains image data"));
  pthread_join(thread, NULL);
  assert(open_fd_count() == before - 1); /* no leaked injected DMA-BUFs */
  tms_kms_session_close(&session);
  close(pair[0]); close(pair[1]); puts("KMS client protocol fixture passed"); return 0;
}
