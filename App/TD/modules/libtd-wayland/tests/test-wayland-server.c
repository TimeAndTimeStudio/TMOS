/* test-wayland-server.c — real-integration fixture for the libtd-wayland server
 * core: a genuine libwayland-client connects to our wl_display and completes a
 * registry roundtrip, driven entirely by the libtd-core epoll loop.
 *
 * The server runs in the parent; the client is a forked child so its blocking
 * wl_display_roundtrip() is serviced by the parent's td_loop_run_once().
 */
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

int main(void) {
  /* Use a private XDG_RUNTIME_DIR so we never disturb the live session socket. */
  char run_dir[] = "/tmp/td-wl-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  /* --- create + bind the display --- */
  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK(td_wl_server_display(srv) != NULL);

  /* bad args */
  CHECK_EQ_INT(td_wl_server_add_socket(NULL, "x"), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, ""), TD_ERR_INVALID);

  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-test"), TD_OK);
  {
    char sock[256];
    snprintf(sock, sizeof(sock), "%s/wayland-td-test", run_dir);
    CHECK(access(sock, F_OK) == 0); /* the listening socket exists */
  }

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_ERR_BUSY); /* no double attach */

  /* --- fork a real Wayland client --- */
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    /* child: connect, get a registry, roundtrip (needs the parent to serve). */
    struct wl_display *c = wl_display_connect("wayland-td-test");
    if (c == NULL) {
      _exit(2);
    }
    struct wl_registry *reg = wl_display_get_registry(c);
    if (reg == NULL) {
      _exit(3);
    }
    int rc = wl_display_roundtrip(c);
    wl_registry_destroy(reg);
    wl_display_disconnect(c);
    _exit(rc < 0 ? 4 : 0);
  }

  /* --- parent: pump the libtd-core loop until the child exits --- */
  int status = 0;
  uint64_t peak = 0;
  int saw_child = 0;
  for (int i = 0; i < 600; i++) { /* up to ~30 s of 50 ms iterations */
    if (waitpid(pid, &status, WNOHANG) == pid) {
      saw_child = 1;
      break;
    }
    CHECK_EQ_INT(td_loop_run_once(loop, 50) >= 0, 1);
    uint64_t n = td_wl_server_client_count(srv);
    if (n > peak) {
      peak = n;
    }
  }
  if (!saw_child) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "client did not finish in time");
  } else {
    CHECK(WIFEXITED(status));
    CHECK_EQ_INT(WEXITSTATUS(status), 0);
  }

  /* The server really accepted a live client at least once. */
  CHECK(peak >= 1);

  /* --- detach: the libtd-core loop no longer watches Wayland --- */
  td_wl_server_detach(srv);
  td_wl_server_detach(srv); /* idempotent */

  /* dispatch/flush still usable directly after detach */
  CHECK_EQ_INT(td_wl_server_dispatch(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_flush(srv), TD_OK);

  td_loop_free(loop);
  td_wl_server_destroy(srv);

  /* destroy unlinks the socket it created */
  {
    char sock[256];
    snprintf(sock, sizeof(sock), "%s/wayland-td-test", run_dir);
    CHECK(access(sock, F_OK) != 0);
  }
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-server: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-server: ok\n");
  return 0;
}
