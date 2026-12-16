/* test-tmc-env.c — exec td-tmc --desktop-env (TMC desktopEnvironment). */
#include <sys/stat.h>

#include "test.h"
#include "td-tmc-test-util.h"

static void write_file(const char *dir, const char *name) {
  char path[4096];
  int n = snprintf(path, sizeof(path), "%s/%s", dir, name);
  CHECK(n > 0 && (size_t)n < sizeof(path));
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fclose(f);
  }
}

int main(void) {
  char tmpl[] = "/tmp/td-tmc-env.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }
  write_file(dir, "wayland-1");
  write_file(dir, "wayland-0.lock");

  char out[16384];
  int status = -1;

  /* Defaults: wayland session, first socket, derived D-Bus address. */
  char *args[] = {"td-tmc", "--desktop-env", dir, "1000", "-", "-", "-", NULL};
  CHECK_EQ_INT(tmc_run(args, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "env count=4\n") != NULL);
  CHECK(strstr(out, "env XDG_RUNTIME_DIR=") != NULL);
  CHECK(strstr(out, "env XDG_SESSION_TYPE=wayland\n") != NULL);
  CHECK(strstr(out, "env WAYLAND_DISPLAY=wayland-1\n") != NULL);
  CHECK(strstr(out, "env DBUS_SESSION_BUS_ADDRESS=unix:path=") != NULL);
  CHECK(strstr(out, "/bus\n") != NULL);

  /* Explicit values win and are passed through unchanged. */
  char *explicit_args[] = {"td-tmc", "--desktop-env", dir, "1000",
                           "gnome", "wayland-7", "unix:path=/x/bus", NULL};
  CHECK_EQ_INT(tmc_run(explicit_args, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "env count=4\n") != NULL);
  CHECK(strstr(out, "env XDG_SESSION_TYPE=gnome\n") != NULL);
  CHECK(strstr(out, "env WAYLAND_DISPLAY=wayland-7\n") != NULL);
  CHECK(strstr(out, "env DBUS_SESSION_BUS_ADDRESS=unix:path=/x/bus\n") != NULL);

  /* No socket and no explicit display: only runtime + session type. */
  char empty[4096];
  CHECK(snprintf(empty, sizeof(empty), "%s/empty", dir) > 0);
  CHECK_EQ_INT(mkdir(empty, 0700), 0);
  char *none_args[] = {"td-tmc", "--desktop-env", empty, "1000", "-", "-", "-",
                       NULL};
  CHECK_EQ_INT(tmc_run(none_args, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "env count=2\n") != NULL);
  CHECK(strstr(out, "WAYLAND_DISPLAY") == NULL);
  CHECK(strstr(out, "DBUS_SESSION_BUS_ADDRESS") == NULL);

  /* Unset runtime falls back to /run/user/<uid>. */
  char *fallback[] = {"td-tmc", "--desktop-env", "-", "1234", "-", "-", "-",
                      NULL};
  CHECK_EQ_INT(tmc_run(fallback, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "env XDG_RUNTIME_DIR=/run/user/1234\n") != NULL);
  /* /run/user/1234 normally has no wayland socket in the test environment. */
  CHECK(strstr(out, "env XDG_SESSION_TYPE=wayland\n") != NULL);

  char *bad_uid[] = {"td-tmc", "--desktop-env", dir, "abc", NULL};
  CHECK_EQ_INT(tmc_run(bad_uid, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char w1[4096];
  char w2[4096];
  CHECK(snprintf(w1, sizeof(w1), "%s/wayland-1", dir) > 0);
  CHECK(snprintf(w2, sizeof(w2), "%s/wayland-0.lock", dir) > 0);
  remove(w1);
  remove(w2);
  CHECK_EQ_INT(rmdir(empty), 0);
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-env: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-env: ok\n");
  return 0;
}