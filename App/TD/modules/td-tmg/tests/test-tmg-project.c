/* test-tmg-project.c — path safety, rename names, root detection, tools. */
#include "test.h"
#include "td-tmg-test-util.h"

int main(void) {
  char out[4096];
  int status = -1;

  char *version[] = {"td-tmg", "--version", NULL};
  CHECK_EQ_INT(tmg_run(version, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "td-tmg 0.1.0") != NULL);

  char *r1[] = {"td-tmg", "--resolve-safe", "/home/u/MyGame", "TSL/main.tsl",
                NULL};
  CHECK_EQ_INT(tmg_run(r1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "path=/home/u/MyGame/TSL/main.tsl\n") != NULL);

  char *r2[] = {"td-tmg", "--resolve-safe", "/home/u/MyGame",
                "assets/../TSL/a.tsl", NULL};
  CHECK_EQ_INT(tmg_run(r2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "path=/home/u/MyGame/TSL/a.tsl\n") != NULL);

  char *r3[] = {"td-tmg", "--resolve-safe", "/home/u/MyGame", "../secret",
                NULL};
  CHECK_EQ_INT(tmg_run(r3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *r4[] = {"td-tmg", "--resolve-safe", "/home/u/MyGame",
                "/etc/passwd", NULL};
  CHECK_EQ_INT(tmg_run(r4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *r5[] = {"td-tmg", "--resolve-safe", "/home/u/MyGame",
                "/home/u/MyGame/../x", NULL};
  CHECK_EQ_INT(tmg_run(r5, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *n1[] = {"td-tmg", "--rename-name", "player.tsl", NULL};
  CHECK_EQ_INT(tmg_run(n1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  static const char *bad_names[] = {"", ".", "..", "a/b", "a\\b"};
  for (size_t i = 0; i < sizeof(bad_names) / sizeof(bad_names[0]); i++) {
    char *args[] = {"td-tmg", "--rename-name", (char *)bad_names[i], NULL};
    CHECK_EQ_INT(tmg_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
  }

  char *p1[] = {"td-tmg", "--project-name", "/home/u/games/My Game/", NULL};
  CHECK_EQ_INT(tmg_run(p1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "name=My Game\n") != NULL);
  char *p2[] = {"td-tmg", "--project-name", "/", NULL};
  CHECK_EQ_INT(tmg_run(p2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *root1[] = {"td-tmg", "--project-root", "1", "1", "0", NULL};
  CHECK_EQ_INT(tmg_run(root1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *root2[] = {"td-tmg", "--project-root", "1", "0", "1", NULL};
  CHECK_EQ_INT(tmg_run(root2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *root3[] = {"td-tmg", "--project-root", "0", "1", "1", NULL};
  CHECK_EQ_INT(tmg_run(root3, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);
  char *root4[] = {"td-tmg", "--project-root", "1", "0", "0", NULL};
  CHECK_EQ_INT(tmg_run(root4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  char *t1[] = {"td-tmg", "--tool", "pixel", NULL};
  CHECK_EQ_INT(tmg_run(t1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *t2[] = {"td-tmg", "--tool", "map", NULL};
  CHECK_EQ_INT(tmg_run(t2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *t3[] = {"td-tmg", "--tool", "tileset", NULL};
  CHECK_EQ_INT(tmg_run(t3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *t4[] = {"td-tmg", "--tool", "spotify", NULL};
  CHECK_EQ_INT(tmg_run(t4, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmg-project: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmg-project: ok\n");
  return 0;
}