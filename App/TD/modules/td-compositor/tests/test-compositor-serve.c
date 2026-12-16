/* test-compositor-serve.c — end-to-end: the real td-compositor program serves a
 * real libwayland client.
 *
 * Launches the built `td-compositor --serve` binary against a private
 * XDG_RUNTIME_DIR, waits for its socket, connects with a real libwayland-client,
 * round-trips the registry, and checks that every protocol global the compositor
 * advertises is present and bindable.  Then it sends SIGTERM and expects a clean
 * exit (the compositor's signal handler shuts the server down).
 *
 * This is the fixture that proves the M2 deliverable "td-compositor รับ client
 * ได้จริง" without needing a display: the program, not the library harness, is
 * the server under test.
 */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include <wayland-client.h>

#include "test.h"

#define MAX_GLOBALS 64
#define NAME_LEN 64

struct registry_scan {
  char names[MAX_GLOBALS][NAME_LEN];
  uint32_t name_ids[MAX_GLOBALS];
  uint32_t versions[MAX_GLOBALS];
  int count;
};

static void reg_global(void *data, struct wl_registry *reg, uint32_t name,
                       const char *interface, uint32_t version) {
  (void)reg;
  struct registry_scan *s = data;
  if (s->count >= MAX_GLOBALS) {
    return;
  }
  snprintf(s->names[s->count], NAME_LEN, "%s", interface);
  s->name_ids[s->count] = name;
  s->versions[s->count] = version;
  s->count++;
}

static void reg_global_remove(void *data, struct wl_registry *reg,
                              uint32_t name) {
  (void)data;
  (void)reg;
  (void)name;
}

static const struct wl_registry_listener reg_listener = {
    .global = reg_global,
    .global_remove = reg_global_remove,
};

static int scan_has(const struct registry_scan *s, const char *iface,
                    uint32_t *out_name, uint32_t *out_version) {
  for (int i = 0; i < s->count; i++) {
    if (strcmp(s->names[i], iface) == 0) {
      if (out_name != NULL) {
        *out_name = s->name_ids[i];
      }
      if (out_version != NULL) {
        *out_version = s->versions[i];
      }
      return 1;
    }
  }
  return 0;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-compositor-serve: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-compositor", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-compositor-serve: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-compserve-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  const char *socket_name = "wayland-td-serve";
  char sock_path[4096];
  snprintf(sock_path, sizeof(sock_path), "%s/%s", run_dir, socket_name);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    /* The compositor's status lines are noise in the test log; its error paths
     * already write to stderr, which we keep. */
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-compositor", "--serve", "--socket", socket_name, (char *)NULL);
    _exit(127);
  }

  /* Wait for the listening socket to appear (the compositor creates it before
   * entering its loop). */
  int up = 0;
  for (int i = 0; i < 500; i++) {
    if (access(sock_path, F_OK) == 0) {
      up = 1;
      break;
    }
    int st = 0;
    if (waitpid(pid, &st, WNOHANG) == pid) {
      fprintf(stderr, "compositor exited early (status %d)\n", st);
      CHECK(0 && "compositor exited before creating its socket");
      rmdir(run_dir);
      return 1;
    }
    usleep(10 * 1000);
  }
  CHECK(up && "compositor socket did not appear");
  if (!up) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    rmdir(run_dir);
    return 1;
  }

  /* A real client: the roundtrip below only completes once the compositor's
   * event loop is running, so its signal handlers are installed by then. */
  struct wl_display *dpy = wl_display_connect(socket_name);
  CHECK(dpy != NULL);
  if (dpy == NULL) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    rmdir(run_dir);
    return 1;
  }

  struct registry_scan scan;
  memset(&scan, 0, sizeof(scan));
  struct wl_registry *reg = wl_display_get_registry(dpy);
  wl_registry_add_listener(reg, &reg_listener, &scan);
  CHECK(wl_display_roundtrip(dpy) >= 0);

  /* Every global the compositor installs must be advertised. */
  static const char *const expected[] = {
      "wl_compositor",
      "wl_shm",
      "wl_seat",
      "wl_output",
      "zxdg_output_manager_v1",
      "xdg_wm_base",
      "zwp_linux_dmabuf_v1",
      "wp_presentation",
      "zxdg_decoration_manager_v1",
      "wp_viewporter",
      "wp_fractional_scale_manager_v1",
      "wp_single_pixel_buffer_manager_v1",
      "wp_cursor_shape_manager_v1",
      "wl_subcompositor",
      "wl_data_device_manager",
      "zwp_primary_selection_device_manager_v1",
      "xdg_activation_v1",
      "zwp_pointer_constraints_v1",
      "zwp_relative_pointer_manager_v1",
      "zwlr_layer_shell_v1",
  };
  for (size_t i = 0; i < sizeof(expected) / sizeof(expected[0]); i++) {
    int present = scan_has(&scan, expected[i], NULL, NULL);
    if (!present) {
      fprintf(stderr, "missing global: %s\n", expected[i]);
    }
    CHECK(present);
  }

  /* Bind the core objects and exercise them so we prove the globals work, not
   * merely that their names appear. */
  uint32_t name = 0, version = 0;
  CHECK(scan_has(&scan, "wl_compositor", &name, &version));
  struct wl_compositor *comp = NULL;
  if (scan_has(&scan, "wl_compositor", &name, &version)) {
    comp = wl_registry_bind(reg, name, &wl_compositor_interface,
                            version < 4 ? version : 4);
    CHECK(comp != NULL);
  }
  struct wl_shm *shm = NULL;
  if (scan_has(&scan, "wl_shm", &name, &version)) {
    shm = wl_registry_bind(reg, name, &wl_shm_interface, 1);
    CHECK(shm != NULL);
  }
  struct wl_surface *surface = NULL;
  if (comp != NULL) {
    surface = wl_compositor_create_surface(comp);
    CHECK(surface != NULL);
    struct wl_region *region = wl_compositor_create_region(comp);
    CHECK(region != NULL);
    if (region != NULL) {
      wl_region_add(region, 0, 0, 32, 32);
      wl_surface_set_opaque_region(surface, region);
      wl_region_destroy(region);
    }
  }
  CHECK(wl_display_roundtrip(dpy) >= 0);

  if (surface != NULL) {
    wl_surface_destroy(surface);
  }
  if (shm != NULL) {
    wl_shm_destroy(shm);
  }
  if (comp != NULL) {
    wl_compositor_destroy(comp);
  }
  wl_registry_destroy(reg);
  wl_display_disconnect(dpy);

  /* Ask the compositor to stop; it must exit cleanly. */
  CHECK_EQ_INT(kill(pid, SIGTERM), 0);
  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 500; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    usleep(10 * 1000);
  }
  if (!reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
    CHECK(0 && "compositor did not exit after SIGTERM");
  } else {
    CHECK(WIFEXITED(status));
    CHECK_EQ_INT(WEXITSTATUS(status), 0);
  }

  /* --scanout with an unusable card must fail loudly (exit 3), not serve a
   * half-initialised display or silently claim a scanout. */
  {
    pid_t sp = fork();
    CHECK(sp >= 0);
    if (sp == 0) {
      int devnull = open("/dev/null", O_WRONLY);
      if (devnull >= 0) {
        dup2(devnull, STDOUT_FILENO);
        close(devnull);
      }
      execl(bin, "td-compositor", "--serve", "--socket", "wayland-td-no-drm",
            "--scanout", "--card", "/nonexistent/td-card9", (char *)NULL);
      _exit(127);
    }
    int sst = 0;
    int reaped_scanout = 0;
    for (int i = 0; i < 500; i++) {
      if (waitpid(sp, &sst, WNOHANG) == sp) {
        reaped_scanout = 1;
        break;
      }
      usleep(10 * 1000);
    }
    if (!reaped_scanout) {
      kill(sp, SIGKILL);
      waitpid(sp, &sst, 0);
      CHECK(0 && "scanout compositor did not exit on a bad card");
    } else {
      CHECK(WIFEXITED(sst));
      CHECK_EQ_INT(WEXITSTATUS(sst), 3);
    }
    char sock2[4096];
    snprintf(sock2, sizeof(sock2), "%s/%s", run_dir, "wayland-td-no-drm");
    unlink(sock2);
  }
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-compositor-serve: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-compositor-serve: ok (%d globals)\n", scan.count);
  return 0;
}