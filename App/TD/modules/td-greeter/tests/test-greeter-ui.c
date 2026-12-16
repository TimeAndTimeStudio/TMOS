/* test-greeter-ui.c — the login screen as a real layer-shell client (M6).
 *
 * Runs `td-greeter --ui` against td-compositor's server in-process: the overlay
 * maps with the user rows, Up/Down moves the accent selection, a wrong password
 * paints the red attempt line, and the right password makes the client exit 0
 * and unmap its layer.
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

static uint32_t frame_hash(td_wl_server *srv) {
  uint32_t h = 2166136261u;
  for (int y = 0; y < 320; y++) {
    for (int x = 0; x < 640; x++) {
      h = (h ^ td_wl_server_composited_pixel(srv, x, y)) * 16777619u;
    }
  }
  return h;
}

static int count_color(td_wl_server *srv, uint32_t a, uint32_t b) {
  int n = 0;
  for (int y = 0; y < 320; y++) {
    for (int x = 0; x < 640; x++) {
      uint32_t p = td_wl_server_composited_pixel(srv, x, y);
      if (p == a || p == b) {
        n++;
      }
    }
  }
  return n;
}

static void key(td_wl_server *srv, uint32_t *t, uint32_t code) {
  CHECK_EQ_INT(td_wl_server_seat_key(srv, (*t)++, code, 1), 1);
  CHECK_EQ_INT(td_wl_server_seat_key(srv, (*t)++, code, 0), 1);
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-greeter-ui: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-greeter", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-greeter-ui: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-greeterui-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);
  /* The fixtures run against the configured password, not the host PAM. */
  CHECK_EQ_INT(setenv("TD_AUTH_BACKEND", "fallback", 1), 0);
  /* Fake session manager: records the environment the greeter hands over. */
  char sess[512], sess_log[512];
  snprintf(sess, sizeof(sess), "%s/fake-session.sh", run_dir);
  snprintf(sess_log, sizeof(sess_log), "%s/session.log", run_dir);
  {
    FILE *f = fopen(sess, "w");
    CHECK(f != NULL);
    if (f != NULL) {
      fprintf(f,
              "#!/bin/sh\nprintf '%%s %%s %%s' \"$USER\" \"$XDG_CURRENT_DESKTOP\" "
              "\"$XDG_SESSION_TYPE\" > '%s'\n",
              sess_log);
      fclose(f);
    }
    CHECK_EQ_INT(chmod(sess, 0755), 0);
  }

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 640, 320, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, "wayland-td-greeter"), TD_OK);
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
    execl(bin, "td-greeter", "--ui", "--socket", "wayland-td-greeter",
          "--user", "alice", "--user", "bob", "--password", "pw", "--session",
          sess, (char *)NULL);
    _exit(127);
  }

  int mapped = 0;
  for (int i = 0; i < 1500; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 1) {
      mapped = 1;
      break;
    }
  }
  CHECK(mapped && "greeter overlay did not map");
  int painted = 0;
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (count_color(srv, 0xFF8A1EFFu, 0xFFFF8A1Eu) > 100) {
      painted = 1;
      break;
    }
  }
  CHECK(painted && "greeter did not paint the accent rows/button");
  CHECK(count_color(srv, 0xFFFFFFFFu, 0xFFFFFFFFu) > 0);

  /* Up/Down moves the selection: the frame changes. */
  uint32_t before = frame_hash(srv);
  uint32_t t = 100;
  key(srv, &t, 108); /* Down */
  int changed = 0;
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (frame_hash(srv) != before) {
      changed = 1;
      break;
    }
  }
  CHECK(changed && "Down did not move the selection");

  /* Wrong password: red attempt line, still mapped. */
  key(srv, &t, 53); /* x */
  key(srv, &t, 28); /* Enter */
  int failed = 0;
  for (int i = 0; i < 300; i++) {
    CHECK(td_loop_run_once(loop, 10) >= 0);
    CHECK_EQ_INT(td_wl_server_composite(srv, 640, 320), TD_OK);
    if (count_color(srv, 0xFF5555FFu, 0xFFFF5555u) > 0 &&
        td_wl_server_layer_visible_count(srv) >= 1) {
      failed = 1;
      break;
    }
  }
  CHECK(failed && "wrong password did not show the attempt line");

  /* Right password: the client exits 0 and unmaps. */
  key(srv, &t, 14); /* backspace clears x */
  key(srv, &t, 25); /* p */
  key(srv, &t, 17); /* w */
  key(srv, &t, 28); /* Enter */
  int exited = 0;
  int status = 0;
  for (int i = 0; i < 800; i++) {
    if (waitpid(pid, &status, WNOHANG) == pid) {
      exited = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!exited) {
    kill(pid, SIGKILL);
    waitpid(pid, &status, 0);
  }
  CHECK(exited);
  CHECK(WIFEXITED(status));
  CHECK_EQ_INT(WEXITSTATUS(status), 0);

  /* The login spawned the session with the user + desktop environment. */
  int handed = 0;
  char handed_env[64] = "";
  for (int i = 0; i < 200; i++) {
    FILE *sf = fopen(sess_log, "r");
    if (sf != NULL) {
      if (fgets(handed_env, sizeof(handed_env), sf) != NULL && handed_env[0]) {
        handed = 1;
      }
      fclose(sf);
    }
    if (handed) {
      break;
    }
    usleep(10000);
  }
  CHECK(handed && "login did not spawn the session");
  /* Down selected bob above, so the handoff carries that user. */
  CHECK(strcmp(handed_env, "bob TD wayland") == 0);

  /* A missing session command must not break the login: still exit 0. */
  pid_t pid2 = fork();
  CHECK(pid2 >= 0);
  if (pid2 == 0) {
    int devnull = open("/dev/null", O_WRONLY);
    if (devnull >= 0) {
      dup2(devnull, STDOUT_FILENO);
      close(devnull);
    }
    execl(bin, "td-greeter", "--ui", "--socket", "wayland-td-greeter",
          "--user", "alice", "--password", "pw", "--session",
          "/nonexistent/td-session-xyz", (char *)NULL);
    _exit(127);
  }
  uint32_t t2 = 300;
  int mapped2 = 0;
  for (int i = 0; i < 1000; i++) {
    CHECK(td_loop_run_once(loop, 20) >= 0);
    if (td_wl_server_layer_visible_count(srv) >= 1) {
      mapped2 = 1;
      break;
    }
  }
  CHECK(mapped2 && "second greeter did not map");
  key(srv, &t2, 25);
  key(srv, &t2, 17);
  key(srv, &t2, 28);
  int exited2 = 0;
  int status2 = 0;
  for (int i = 0; i < 800; i++) {
    if (waitpid(pid2, &status2, WNOHANG) == pid2) {
      exited2 = 1;
      break;
    }
    CHECK(td_loop_run_once(loop, 20) >= 0);
  }
  if (!exited2) {
    kill(pid2, SIGKILL);
    waitpid(pid2, &status2, 0);
  }
  CHECK(exited2);
  CHECK(WIFEXITED(status2));
  CHECK_EQ_INT(WEXITSTATUS(status2), 0);

  td_wl_server_destroy(srv);
  td_loop_free(loop);
  unlink(sess);
  unlink(sess_log);
  rmdir(run_dir);

  if (g_failures != 0) {
    fprintf(stderr, "test-greeter-ui: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-greeter-ui: ok\n");
  return 0;
}