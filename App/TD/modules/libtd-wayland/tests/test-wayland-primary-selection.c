/* test-wayland-primary-selection.c — zwp_primary_selection_device_manager_v1.
 *
 * A real libwayland-client child creates a primary-selection source offering two
 * mime types and sets it through one device; a second device of the same client
 * (standing in for another app) must receive data_offer + mime types + selection.
 * The destination calls receive(), and the server forwards send() to the source,
 * so the payload travels through a pipe over the Wayland socket.  The parent
 * observes the live objects and the recorded selection, then verifies full
 * teardown on disconnect.
 */
#include <errno.h>
#include <fcntl.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "primary-selection-unstable-v1-client-protocol.h"
#include "test.h"
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

#define PRIMARY_TEXT "primary-paste-text"

struct c_globals {
  uint32_t seat_name, seat_version;
  uint32_t mgr_name, mgr_version;
};

static void c_reg_global(void *data, struct wl_registry *reg, uint32_t name,
                         const char *interface, uint32_t version) {
  (void)reg;
  struct c_globals *g = data;
  if (strcmp(interface, "wl_seat") == 0) {
    g->seat_name = name;
    g->seat_version = version;
  } else if (strcmp(interface, "zwp_primary_selection_device_manager_v1") ==
             0) {
    g->mgr_name = name;
    g->mgr_version = version;
  }
}
static void c_reg_global_remove(void *data, struct wl_registry *reg,
                                uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}
static const struct wl_registry_listener c_reg_listener = {
    .global = c_reg_global,
    .global_remove = c_reg_global_remove,
};

struct clip_state {
  int send_count;
  struct zwp_primary_selection_offer_v1 *offer;
  int data_offers;
  int selections;
  int mime_count;
};

static void offer_offer(void *data, struct zwp_primary_selection_offer_v1 *o,
                        const char *mime_type) {
  (void)o;
  (void)mime_type;
  ((struct clip_state *)data)->mime_count++;
}
static const struct zwp_primary_selection_offer_v1_listener offer_listener = {
    .offer = offer_offer,
};

static void dev_data_offer(void *data, struct zwp_primary_selection_device_v1 *d,
                           struct zwp_primary_selection_offer_v1 *id) {
  (void)d;
  struct clip_state *st = data;
  st->offer = id;
  st->data_offers++;
  zwp_primary_selection_offer_v1_add_listener(id, &offer_listener, st);
}
static void dev_selection(void *data, struct zwp_primary_selection_device_v1 *d,
                          struct zwp_primary_selection_offer_v1 *id) {
  (void)d;
  struct clip_state *st = data;
  st->selections++;
  if (id != NULL) {
    st->offer = id;
  }
}
static const struct zwp_primary_selection_device_v1_listener device_listener = {
    .data_offer = dev_data_offer,
    .selection = dev_selection,
};

static void src_send(void *data, struct zwp_primary_selection_source_v1 *s,
                     const char *mime_type, int32_t fd) {
  (void)s;
  (void)mime_type;
  struct clip_state *st = data;
  const char *msg = PRIMARY_TEXT;
  ssize_t n = write(fd, msg, strlen(msg));
  (void)n;
  close(fd);
  st->send_count++;
}
static void src_cancelled(void *data, struct zwp_primary_selection_source_v1 *s) {
  (void)data;
  (void)s;
}
static const struct zwp_primary_selection_source_v1_listener source_listener = {
    .send = src_send,
    .cancelled = src_cancelled,
};

static int run_client(const char *socket_name, int stop_fd, int ready_fd) {
  struct wl_display *dpy = wl_display_connect(socket_name);
  if (dpy == NULL) {
    return 2;
  }
  struct c_globals g;
  memset(&g, 0, sizeof(g));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &c_reg_listener, &g);
  if (wl_display_roundtrip(dpy) < 0) {
    return 3;
  }
  if (g.seat_name == 0 || g.mgr_name == 0) {
    return 4;
  }

  uint32_t sver = g.seat_version < 5 ? g.seat_version : 5;
  struct wl_seat *seat =
      wl_registry_bind(reg, g.seat_name, &wl_seat_interface, sver);
  struct zwp_primary_selection_device_manager_v1 *mgr = wl_registry_bind(
      reg, g.mgr_name, &zwp_primary_selection_device_manager_v1_interface,
      g.mgr_version < 1 ? g.mgr_version : 1);

  struct clip_state st;
  memset(&st, 0, sizeof(st));

  struct zwp_primary_selection_source_v1 *source =
      zwp_primary_selection_device_manager_v1_create_source(mgr);
  zwp_primary_selection_source_v1_add_listener(source, &source_listener, &st);
  zwp_primary_selection_source_v1_offer(source, "text/plain");
  zwp_primary_selection_source_v1_offer(source, "text/plain;charset=utf-8");

  struct zwp_primary_selection_device_v1 *setter =
      zwp_primary_selection_device_manager_v1_get_device(mgr, seat);
  struct zwp_primary_selection_device_v1 *dest =
      zwp_primary_selection_device_manager_v1_get_device(mgr, seat);
  zwp_primary_selection_device_v1_add_listener(setter, &device_listener, &st);
  zwp_primary_selection_device_v1_add_listener(dest, &device_listener, &st);

  zwp_primary_selection_device_v1_set_selection(setter, source, 1);
  if (wl_display_roundtrip(dpy) < 0) {
    return 5;
  }
  if (st.data_offers < 1 || st.selections < 1) {
    return 6;
  }
  if (st.offer == NULL || st.mime_count < 2) {
    return 7;
  }

  int pfd[2];
  if (pipe(pfd) != 0) {
    return 8;
  }
  zwp_primary_selection_offer_v1_receive(st.offer, "text/plain", pfd[1]);
  if (wl_display_flush(dpy) < 0) {
    return 9;
  }
  close(pfd[1]);
  if (wl_display_roundtrip(dpy) < 0) {
    return 10;
  }

  char buf[128];
  ssize_t n;
  do {
    n = read(pfd[0], buf, sizeof(buf) - 1);
  } while (n < 0 && errno == EINTR);
  close(pfd[0]);
  if (n <= 0) {
    return 11;
  }
  buf[n] = '\0';
  if (strcmp(buf, PRIMARY_TEXT) != 0) {
    return 12;
  }
  if (st.send_count < 1) {
    return 13;
  }

  char sig = 'R';
  if (write(ready_fd, &sig, 1) != 1) {
    return 14;
  }
  close(ready_fd);
  char c;
  ssize_t r;
  do {
    r = read(stop_fd, &c, 1);
  } while (r < 0 && errno == EINTR);
  close(stop_fd);

  zwp_primary_selection_offer_v1_destroy(st.offer);
  zwp_primary_selection_device_v1_destroy(setter);
  zwp_primary_selection_device_v1_destroy(dest);
  zwp_primary_selection_source_v1_destroy(source);
  zwp_primary_selection_device_manager_v1_destroy(mgr);
  wl_seat_destroy(seat);
  wl_display_disconnect(dpy);
  return 0;
}

int main(void) {
  char run_dir[] = "/tmp/td-wlprimary-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_primary_selection(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_primary_selection(srv), TD_ERR_BUSY);
  CHECK_EQ_INT(td_wl_server_install_primary_selection(NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-primary"), TD_OK);

  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  CHECK_EQ_INT(td_wl_server_primary_selection(srv, NULL), TD_ERR_INVALID);
  td_wl_selection_info before;
  CHECK_EQ_INT(td_wl_server_primary_selection(srv, &before), TD_ERR_NOTFOUND);

  int rel[2];
  int ready[2];
  CHECK_EQ_INT(pipe(rel), 0);
  CHECK_EQ_INT(pipe(ready), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(rel[1]);
    close(ready[0]);
    _exit(run_client("wayland-td-primary", rel[0], ready[1]));
  }
  close(rel[0]);
  close(ready[1]);
  CHECK_EQ_INT(fcntl(ready[0], F_SETFL, O_NONBLOCK), 0);

  int child_done = 0;
  int child_exited = 0;
  int status = 0;
  for (int i = 0; i < 3000; i++) {
    char b;
    if (read(ready[0], &b, 1) == 1) {
      child_done = 1;
      break;
    }
    if (waitpid(pid, &status, WNOHANG) == pid) {
      child_exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  close(ready[0]);

  if (!child_done && !child_exited) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "primary-selection client did not finish in time");
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }
  CHECK(child_done && "primary-selection client failed");
  if (!child_done) {
    td_wl_server_detach(srv);
    td_loop_free(loop);
    td_wl_server_destroy(srv);
    rmdir(run_dir);
    return 1;
  }

  CHECK(td_wl_server_primary_source_count(srv) >= 1);
  CHECK(td_wl_server_primary_device_count(srv) >= 2);
  CHECK(td_wl_server_primary_offer_count(srv) >= 1);
  CHECK(td_wl_server_primary_set_selection_count(srv) >= 1);
  CHECK(td_wl_server_primary_receive_count(srv) >= 1);

  td_wl_selection_info sel;
  CHECK_EQ_INT(td_wl_server_primary_selection(srv, &sel), TD_OK);
  CHECK(sel.has_selection);
  CHECK(strcmp(sel.mime, "text/plain") == 0);

  /* The receive-path tee kept the primary-selection bytes in the store. */
  {
    char cb[128];
    size_t cbn = 0;
    CHECK_EQ_INT(td_wl_server_clipboard_get(srv, 1, "text/plain", cb, sizeof(cb),
                                            &cbn),
                 TD_OK);
    CHECK(strcmp(cb, PRIMARY_TEXT) == 0);
    CHECK_EQ_INT((int)cbn, (int)strlen(PRIMARY_TEXT));
    CHECK(td_wl_server_clipboard_mime_count(srv, 1) >= 1);
    CHECK(td_wl_server_clipboard_mime_count(srv, 0) == 0); /* not regular */
  }

  CHECK_EQ_INT((int)write(rel[1], "x", 1), 1);
  close(rel[1]);
  waitpid(pid, &status, 0);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  for (int i = 0; i < 300 && td_wl_server_client_count(srv) != 0; i++) {
    CHECK(td_loop_run_once(loop, 50) >= 0);
  }
  CHECK_EQ_INT(td_wl_server_primary_source_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_primary_device_count(srv), 0);
  CHECK_EQ_INT(td_wl_server_primary_offer_count(srv), 0);

  td_wl_server_detach(srv);
  td_loop_free(loop);
  td_wl_server_destroy(srv);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-primary-selection: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-primary-selection: ok\n");
  return 0;
}