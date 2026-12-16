/* test-tmc-save.c — atomic wallpaper config save with revision bump. */
#include <sys/stat.h>

#include "test.h"
#include "td-tmc-test-util.h"

static const char *ID_A =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const char *ID_B =
    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

int main(void) {
  char tmpl[] = "/tmp/td-tmc-save.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }
  char path[4096];
  CHECK(snprintf(path, sizeof(path), "%s/config/wallpaper.json", dir) > 0);

  char catalog[1024];
  CHECK(snprintf(catalog, sizeof(catalog), "%s|Sunset|/lib/sunset.png|image;"
                                           "%s|Clip|/lib/clip.mp4|video",
                 ID_A, ID_B) > 0);
  char a1[160];
  char a2[160];
  CHECK(snprintf(a1, sizeof(a1), "DP-1|%s|contain", ID_A) > 0);
  CHECK(snprintf(a2, sizeof(a2), "HDMI-A-1|%s|stretch", ID_B) > 0);

  char out[4096];
  int status = -1;
  char *save1[] = {"td-tmc", "--wallpaper-save", path, "500", catalog,
                   a1,     a2, NULL};
  CHECK_EQ_INT(tmc_run(save1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "revision=500\n") != NULL);

  struct stat st;
  CHECK_EQ_INT(stat(path, &st), 0);
  CHECK((st.st_mode & 0777) == 0600);
  char cdir[4096];
  CHECK(snprintf(cdir, sizeof(cdir), "%s/config", dir) > 0);
  CHECK_EQ_INT(stat(cdir, &st), 0);
  CHECK((st.st_mode & 0777) == 0700);

  FILE *f = fopen(path, "r");
  CHECK(f != NULL);
  char text[8192];
  size_t n = 0;
  if (f != NULL) {
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
  }
  text[n] = '\0';
  CHECK(strstr(text, "\"version\": 1") != NULL);
  CHECK(strstr(text, "\"revision\": 500") != NULL);
  CHECK(strstr(text, "\"displayId\": \"DP-1\"") != NULL);
  CHECK(strstr(text, "\"fit\": \"contain\"") != NULL);
  CHECK(strstr(text, "\"name\": \"Clip\"") != NULL);
  CHECK(strstr(text, "\"revision\": 500\n}\n") != NULL);

  /* A second save bumps the revision from the file, not the fallback. */
  char *save2[] = {"td-tmc", "--wallpaper-save", path, "500", catalog,
                   a1,     NULL};
  CHECK_EQ_INT(tmc_run(save2, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "revision=501\n") != NULL);

  f = fopen(path, "r");
  CHECK(f != NULL);
  if (f != NULL) {
    n = fread(text, 1, sizeof(text) - 1, f);
    fclose(f);
  }
  text[n] = '\0';
  CHECK(strstr(text, "\"revision\": 501") != NULL);
  CHECK(strstr(text, "HDMI-A-1") == NULL);

  remove(path);
  CHECK_EQ_INT(rmdir(cdir), 0);
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-save: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-save: ok\n");
  return 0;
}