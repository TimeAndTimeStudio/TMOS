/* test-shell-overview-data.c — Overview grid uses real .desktop + allowlist +
 * query filtering in the real td-shell binary.
 *
 * Runs `td-shell --panel --open-overview` three times against a minimal server
 * and checks its startup line: (1) two apps listed, (2) allowlist keeps one,
 * (3) query keeps one.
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

static void write_file(const char *path, const char *text) {
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(text, f);
    fclose(f);
  }
}

/* Run one panel case and return the "visible=N" value (or -1). */
static int run_case(const char *bin, const char *socket, const char *env_dir,
                    const char *env_conf, const char *env_query,
                    int want_loaded) {
  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_core(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_output(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_install_layer_shell(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_set_output_geometry(srv, 640, 320, 60000), TD_OK);
  CHECK_EQ_INT(td_wl_server_add_socket(srv, socket), TD_OK);
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_wl_server_attach(srv, loop), TD_OK);

  int pfd[2];
  CHECK_EQ_INT(pipe(pfd), 0);
  pid_t pid = fork();
  CHECK(pid >= 0);
  if (pid == 0) {
    close(pfd[0]);
    dup2(pfd[1], STDOUT_FILENO);
    close(pfd[1]);
    setenv("TD_APP_DIR", env_dir, 1);
    if (env_conf != NULL) {
      setenv("TD_APPGRID_CONF", env_conf, 1);
    }
    if (env_query != NULL) {
      setenv("TD_APP_QUERY", env_query, 1);
    }
    execl(bin, "td-shell", "--panel", "--socket", socket, "--height", "24",
          "--open-overview", (char *)NULL);
    _exit(127);
  }
  close(pfd[1]);
  int flags = fcntl(pfd[0], F_GETFL, 0);
  if (flags >= 0) {
    (void)fcntl(pfd[0], F_SETFL, flags | O_NONBLOCK);
  }

  char line[512];
  int visible = -1;
  int got = 0;
  for (int i = 0; i < 1500 && !got; i++) {
    char c;
    ssize_t n = read(pfd[0], &c, 1);
    if (n == 1) {
      size_t len = strlen(line);
      if (len + 1 < sizeof(line)) {
        line[len] = c;
        line[len + 1] = '\0';
        if (c == '\n') {
          if (strncmp(line, "apps: ", 6) == 0) {
            int loaded = 0;
            if (sscanf(line, "apps: loaded=%d visible=%d", &loaded,
                       &visible) == 2 &&
                loaded == want_loaded) {
              got = 1;
            }
          }
          line[0] = '\0';
        }
      }
    } else {
      CHECK(td_loop_run_once(loop, 20) >= 0);
    }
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
  close(pfd[0]);
  td_wl_server_destroy(srv);
  td_loop_free(loop);
  return got ? visible : -1;
}

int main(void) {
  const char *moddir = getenv("TD_TEST_MODULE_DIR");
  if (moddir == NULL) {
    printf("test-shell-overview-data: SKIP (TD_TEST_MODULE_DIR unset)\n");
    return 0;
  }
  char bin[4096];
  snprintf(bin, sizeof(bin), "%s/build/td-shell", moddir);
  if (access(bin, X_OK) != 0) {
    printf("test-shell-overview-data: SKIP (%s not built)\n", bin);
    return 0;
  }

  char run_dir[] = "/tmp/td-ovdata-XXXXXX";
  CHECK(mkdtemp(run_dir) != NULL);
  CHECK_EQ_INT(setenv("XDG_RUNTIME_DIR", run_dir, 1), 0);

  char apps_dir[512], conf_all[512], conf_alpha[512];
  snprintf(apps_dir, sizeof(apps_dir), "%s/apps", run_dir);
  CHECK_EQ_INT(mkdir(apps_dir, 0755), 0);
  char path[600];
  snprintf(path, sizeof(path), "%s/alpha.desktop", apps_dir);
  write_file(path, "[Desktop Entry]\nType=Application\nName=ALPHA\nExec=alpha\n");
  snprintf(path, sizeof(path), "%s/beta.desktop", apps_dir);
  write_file(path, "[Desktop Entry]\nType=Application\nName=BETA\nExec=beta\n");
  snprintf(conf_all, sizeof(conf_all), "%s/all.conf", run_dir);
  write_file(conf_all, "mode = all\n");
  snprintf(conf_alpha, sizeof(conf_alpha), "%s/alpha.conf", run_dir);
  write_file(conf_alpha, "mode = allowlist\nallow = alpha\n");

  CHECK_EQ_INT(run_case(bin, "wayland-ov-a", apps_dir, conf_all, NULL, 2), 2);
  CHECK_EQ_INT(run_case(bin, "wayland-ov-b", apps_dir, conf_alpha, NULL, 2),
               1);
  CHECK_EQ_INT(run_case(bin, "wayland-ov-c", apps_dir, conf_all, "BET", 2), 1);

  if (g_failures != 0) {
    fprintf(stderr, "test-shell-overview-data: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-shell-overview-data: ok\n");
  return 0;
}