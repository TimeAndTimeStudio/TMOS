#define _GNU_SOURCE
#include <gio/gio.h>
#include <sys/types.h>
#include <stdbool.h>
#include "../../src/kms/client.h"
struct peer;
static bool fixture_session(pid_t, uid_t, const char *, gchar **);
static bool fixture_authorize(const struct peer *);
static int fixture_capture(uint64_t, struct tms_kms_response *, struct tms_kms_plane *, int *);
#define TMS_KMS_TEST_SESSION_CHECK fixture_session
#define TMS_KMS_TEST_AUTHORIZE fixture_authorize
#define TMS_KMS_TEST_CAPTURE fixture_capture
#define main unused_broker_entrypoint
#include "../../src/kms/tms-kms-broker.c"
#undef main
#include <assert.h>

int tms_kms_test_client_fd = -1;
static unsigned session_checks, authorizations, exports;
static int raced_fd = -1;
static bool fixture_session(pid_t pid, uid_t uid, const char *pinned, gchar **resolved) {
  assert(pid == getpid() && uid == getuid());
  session_checks++;
  if (session_checks == 1) {
    assert(!pinned && resolved);
    *resolved = g_strdup("/fixture/original-session");
  } else assert(pinned && !strcmp(pinned, "/fixture/original-session"));
  /* Checks 1/2: successful frame. 3: locked before DRM. 4/5: locks
   * during DRM export. 6/7: same session unlocked, no reauthorization. */
  return session_checks != 3 && session_checks != 5;
}
static bool fixture_authorize(const struct peer *p) {
  assert(p->pid == getpid()); authorizations++; return true;
}
static int fixture_capture(uint64_t id, struct tms_kms_response *r,
                            struct tms_kms_plane *planes, int *fds) {
  assert(id == 42); exports++;
  r->width = r->height = 64; r->plane_count = r->fd_count = 1;
  r->monotonic_ns = exports;
  planes[0] = (struct tms_kms_plane){.plane_type = 1, .format = 1,
      .width = 64, .height = 64, .fd_count = 1, .src_w = 64u << 16,
      .src_h = 64u << 16, .dst_w = 64, .dst_h = 64};
  fds[0] = open("/dev/null", O_RDONLY | O_CLOEXEC); assert(fds[0] >= 0);
  if (exports == 2) raced_fd = fds[0];
  return 0;
}
int main(void) {
  int pair[2]; assert(!socketpair(AF_UNIX, SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair));
  int *server = malloc(sizeof(*server)); assert(server); *server = pair[1];
  pthread_t thread; assert(!pthread_create(&thread, NULL, serve_client, server));
  tms_kms_test_client_fd = pair[0];
  struct tms_kms_session session = {.fd = -1};
  struct tms_kms_capture frame; char error[256] = {0};
  assert(!tms_kms_session_open(&session, 42, error, sizeof(error)));
  assert(tms_kms_session_capture(&session, &frame, error, sizeof(error)) == TMS_KMS_CAPTURE_OK);
  assert(frame.fd_count == 1); tms_kms_capture_close(&frame);
  for (int i = 0; i < 2; i++) {
    assert(tms_kms_session_capture(&session, &frame, error, sizeof(error)) == TMS_KMS_CAPTURE_PAUSED);
    assert(!frame.fd_count && !frame.response.fd_count && !frame.response.plane_count);
    assert(frame.response.monotonic_ns > 0 && session.fd >= 0);
  }
  assert(raced_fd >= 0 && fcntl(raced_fd, F_GETFD) < 0 && errno == EBADF);
  assert(tms_kms_session_capture(&session, &frame, error, sizeof(error)) == TMS_KMS_CAPTURE_OK);
  assert(frame.fd_count == 1); tms_kms_capture_close(&frame);
  tms_kms_session_close(&session); close(pair[0]);
  assert(!pthread_join(thread, NULL));
  assert(session_checks == 7 && exports == 3 && authorizations == 1);
  puts("KMS privacy fixture: pinned-session pause/resume and lock-during-export FD discard passed");
}
