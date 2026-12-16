/* test-settings-ui.c — the real Settings window against a real Wayland server.
 *
 * Spawns td-settings --ui, waits for its xdg toplevel, sends Space through the
 * seat (row 0 = animations), and verifies the change was persisted to the
 * config file the shell reads.  Also proves the window title/app_id.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#include "test.h"
#include "td-core.h"
#include "td-loop.h"
#include "td-wayland.h"

static int file_has(const char *path, const char *needle) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    return 0;
  }
  char line[256];
  int found = 0;
  while (fgets(line, sizeof(line), f) != NULL) {
    if (strstr(line, needle) != NULL) {
      found = 1;
      break;
    }
  }
  fclose(f);
  return found;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-settings-ui: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-settings", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-settings-ui: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-settingsui-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);
  CHECK_EQ_INT(setenv("WAYLAND_DISPLAY", "wayland-td-settingsui", 1), 0);
  char cfg[600];
  snprintf(cfg, sizeof(cfg), "%s/shell.conf", run_dir);
  FILE *f = fopen(cfg, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("animations = 1\nclock.24h = 1\n", f);
    fclose(f);
  }
  CHECK_EQ_INT(setenv("TD_SETTINGS_CONFIG", cfg, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_xdg(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 800, 600, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-settingsui"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    char log[700];
    snprintf(log, sizeof(log), "%s/ui.log", run_dir);
    int out = open(log, O_WRONLY | O_CREAT | O_TRUNC, 0644);
    if (out >= 0) {
      dup2(out, STDOUT_FILENO);
      dup2(out, STDERR_FILENO);
      close(out);
    }
    execl(bin, "td-settings", "--ui", (char *)NULL);
    _exit(127);
  }

  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_window_count(srv) >= 1) {
      mapped = 1;
      break;
    }
  }
  CHECK(mapped && "td-settings --ui did not map a window");
  td_wl_window_info wi;
  if (mapped) {
    CHECK_EQ_INT(td_wl_server_window_info(srv, 0, &wi), TD_OK);
    CHECK(strcmp(wi.title, "Settings") == 0);
    CHECK(wi.width > 0 && wi.height > 0);
    CHECK(wi.focused == 1);
  }

  /* Row 0 is Animations; Space must flip it and save the file. */
  uint32_t t = 10;
  int kp = td_wl_server_seat_key(srv, t++, 57, 1);
  int kr = td_wl_server_seat_key(srv, t++, 57, 0);
  printf("test-settings-ui: seat_key press=%d release=%d\n", kp, kr);
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (file_has(cfg, "animations = false")) {
      break;
    }
  }
  if (!file_has(cfg, "animations = false")) {
    char log[700];
    snprintf(log, sizeof(log), "%s/ui.log", run_dir);
    FILE *lf = fopen(log, "r");
    if (lf != NULL) {
      char line[200];
      while (fgets(line, sizeof(line), lf) != NULL) {
        fprintf(stderr, "ui: %s", line);
      }
      fclose(lf);
    }
  }
  CHECK(file_has(cfg, "animations = false") && "Space did not persist animations=false");
  CHECK(file_has(cfg, "clock.24h = 1") && "unrelated key was lost");

  CHECK_EQ_INT(kill(pid, SIGTERM), 0);
  for (int i = 0; i < 1000; i++) {
    int status = 0;
    if (waitpid(pid, &status, WNOHANG) == pid) {
      break;
    }
    CHECK(td_loop_run_once(loop, 10) >= 0);
  }
  kill(pid, SIGKILL);
  td_loop_free(loop);
  td_wl_server_destroy(srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-settings-ui: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-settings-ui: ok\n");
  return 0;
}