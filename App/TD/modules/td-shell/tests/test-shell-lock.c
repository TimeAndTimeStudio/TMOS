/* test-shell-lock.c — lock screen overlay in td-shell --panel (M6).
 *
 * Brings up the panel with --lock-at-start and a config password, then drives
 * the real seat: wrong password keeps the overlay with an error line, backspace
 * clears the masked entry, and the right password unmaps the lock layer.
 */
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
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

static void key(td_wl_server *srv, uint32_t *t, uint32_t code) {
  CHECK_EQ_INT(td_wl_server_seat_key(srv, (*t)++, code, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, (*t)++, code, 0), 1);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-lock: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-lock: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-shelllock-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);
  CHECK_EQ_INT(setenv("TD_APP_DIR", "/nonexistent/td-apps", 1), 0);
  CHECK_EQ_INT(setenv("TD_APPGRID_CONF", "/nonexistent/td-grid.conf", 1), 0);
  char cfg[600];
  snprintf(cfg, sizeof(cfg), "%s/shell.conf", run_dir);
  FILE *f = fopen(cfg, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs("lock.password = td\nlock.user = TEST\nanimations = true\n"
          "lock.idle-seconds = 1\nlock.backend = fallback\n",
          f);
    fclose(f);
  }
  CHECK_EQ_INT(setenv("TD_SHELL_CONFIG", cfg, 1), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 640, 320, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-shelllock"), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-shell", "--panel", "--socket", "wayland-td-shelllock",
          "--height", "24", "--color", "0xFF112233", "--lock-at-start",
          (char *)NULL);
    _exit(127);
  }

  /* Lock overlay maps above wallpaper+panel: three visible layer surfaces. */
  int locked = 0;
  for (int i = 0; i < 1500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 3) {
      locked = 1;
      break;
    }
  }
  CHECK(locked && "lock overlay did not map");
  CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);

  /* Dark lock background, accent button and masked entry fill pixels. */
  int accent = 0;
  int white = 0;
  for (int y = 0; y < 320; y++) {
    for (int x = 0; x < 640; x++) {
      uint32_t p = td_wl_server_composited_pixel(srv, x, y);
      if (p == 0xFF8A1EFFu || p == 0xFFFF8A1Eu) {
        accent++;
      }
      if (p == 0xFFFFFFFFu) {
        white++;
      }
    }
  }
  CHECK(accent > 1000 && "accent UNLOCK button missing");
  CHECK(white > 0 && "user name text missing");

  /* Wrong password: entry 'x' then Enter keeps the overlay and shows the red
   * attempt line. */
  uint32_t t = 100;
  key(srv, &t, 53);  /* x */
  key(srv, &t, 28);  /* Enter */
  int failed = 0;
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    int red = 0;
    for (int y = 0; y < 320; y++) {
      for (int x = 0; x < 640; x++) {
        uint32_t p = td_wl_server_composited_pixel(srv, x, y);
        if (p == 0xFF5555FFu || p == 0xFFFF5555u) {
          red++;
        }
      }
    }
    if (red > 0 && td_wl_server_layer_visible_count(srv) >= 3) {
      failed = 1;
      break;
    }
  }
  CHECK(failed && "wrong password did not show the attempt line");

  /* Backspace clears the entry; the right password unlocks. */
  key(srv, &t, 14);
  key(srv, &t, 20); /* t */
  key(srv, &t, 32); /* d */
  key(srv, &t, 28); /* Enter */
  int unlocked = 0;
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_layer_visible_count(srv) == 2) {
      unlocked = 1;
      break;
    }
  }
  CHECK(unlocked && "correct password did not unlock");

  /* Super+L opens the lock again (modifiers + L through the seat). */
  CHECK(td_wl_server_seat_modifiers(srv, 64, 0, 0, 0) >= 1);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, t++, 38, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, t++, 38, 0), 1);
  CHECK(td_wl_server_seat_modifiers(srv, 0, 0, 0, 0) >= 1);
  int relocked = 0;
  for (int i = 0; i < 400; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 3) {
      relocked = 1;
      break;
    }
  }
  CHECK(relocked && "Super+L did not open the lock screen");

  /* Unlock it again, then stay idle: lock.idle-seconds = 1 must relock. */
  key(srv, &t, 20);
  key(srv, &t, 32);
  key(srv, &t, 28);
  int unlocked2 = 0;
  for (int i = 0; i < 500; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_layer_visible_count(srv) == 2) {
      unlocked2 = 1;
      break;
    }
  }
  CHECK(unlocked2 && "second unlock failed");
  int idle_locked = 0;
  for (int i = 0; i < 600; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 3) {
      idle_locked = 1;
      break;
    }
  }
  CHECK(idle_locked && "idle timeout did not lock the screen");

  CHECK_EQ_INT(kill(pid, SIGTERM), 0);
  int status = 0;
  int reaped = 0;
  for (int i = 0; i < 1000; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      reaped = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!reaped) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(reaped);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-lock: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-lock: ok\n");
  return 0;
}