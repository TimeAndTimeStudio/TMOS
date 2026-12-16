/* test-shell-overview-launch.c — Enter in the Overview launches the selected
 * app through td_apps_spawn.
 *
 * One app is staged in a temporary catalog whose Exec runs a script writing a
 * marker file.  The real td-shell --panel --open-overview maps the Overview,
 * the parent sends Enter through the seat, and the marker must appear.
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
#include "td-error.h"
#include "td-loop.h"
#include "td-wayland.h"

static void write_file(const char *path, const char *text, mode_t mode) {
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(text, f);
    fclose(f);
  }
  chmod(path, mode);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-overview-launch: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-overview-launch: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-ovlaunch-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  char apps_dir[512], script[512], marker[512], desktop[700];
  snprintf(apps_dir, sizeof(apps_dir), "%s/apps", run_dir);
  CHECK_EQ_INT(mkdir(apps_dir, 0755), 0);
  snprintf(script, sizeof(script), "%s/launch.sh", run_dir);
  snprintf(marker, sizeof(marker), "%s/launched", run_dir);
  char body[1200];
  snprintf(body, sizeof(body), "#!/bin/sh\nprintf launched > '%s'\n", marker);
  write_file(script, body, 0755);
  snprintf(desktop, sizeof(desktop), "%s/one.desktop", apps_dir);
  char desk[1500];
  snprintf(desk, sizeof(desk),
           "[Desktop Entry]\nType=Application\nName=ONLY\nExec=%s\n", script);
  write_file(desktop, desk, 0644);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 640, 320, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-ovlaunch"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    setenv("TD_APP_DIR", apps_dir, 1);
    setenv("TD_APPGRID_CONF", "/nonexistent/td-grid.conf", 1);
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-shell", "--panel", "--socket", "wayland-ovlaunch",
          "--height", "24", "--open-overview", (char *)NULL);
    _exit(127);
  }

  int ready = 0;
  for (int i = 0; i < 1500; i++) {
    if (td_wl_server_layer_visible_count(srv) >= 3) {
      ready = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(ready && "overview did not open");
  if (!ready) {
    kill(pid, SIGKILL);
    waitpid(pid, NULL, 0);
    return 1;
  }

  CHECK_EQ_INT(td_wl_server_seat_key(srv, 1, 28, 1), 1); /* Enter */
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 2, 28, 0), 1);

  int launched = 0;
  for (int i = 0; i < 2000; i++) {
    if (access(marker, F_OK) == 0) {
      launched = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  CHECK(launched && "Enter did not launch the selected app");
  if (launched) {
    FILE *f = fopen(marker, "r");
    char buf[32] = "";
    if (f != NULL) {
      if (fgets(buf, sizeof(buf), f) == NULL) {
        buf[0] = '\0';
      }
      fclose(f);
    }
    CHECK(strcmp(buf, "launched") == 0);
  }

  CHECK_EQ_INT(kill(pid, SIGTERM), 0);
  for (int i = 0; i < 500; i++) {
    int st = 0;
    if (waitpid(pid, &st, WNOHANG) == pid) {
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  kill(pid, SIGKILL);
  waitpid(pid, NULL, 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-overview-launch: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-overview-launch: ok\n");
  return 0;
}