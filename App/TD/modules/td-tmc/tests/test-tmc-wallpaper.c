/* test-tmc-wallpaper.c — exec td-tmc wallpaper model modes. */
#include "test.h"
#include "td-tmc-test-util.h"

static const char *ID_A =
    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa";
static const char *ID_B =
    "bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb";

int main(void) {
  char out[16384];
  int status = -1;

  /* safeName: allowed characters, basename, leading dots, empty fallback. */
  char *n1[] = {"td-tmc", "--wallpaper-name", "My Wallpaper!.png", NULL};
  CHECK_EQ_INT(tmc_run(n1, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "safe=My Wallpaper_.png\n") != NULL);

  char *n2[] = {"td-tmc", "--wallpaper-name", "../../etc/passwd", NULL};
  CHECK_EQ_INT(tmc_run(n2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "safe=passwd\n") != NULL);

  char *n3[] = {"td-tmc", "--wallpaper-name", "..hidden", NULL};
  CHECK_EQ_INT(tmc_run(n3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "safe=hidden\n") != NULL);

  char *n4[] = {"td-tmc", "--wallpaper-name", "", NULL};
  CHECK_EQ_INT(tmc_run(n4, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "safe=wallpaper\n") != NULL);

  /* Thai file names keep their UTF-8 bytes. */
  char *n5[] = {"td-tmc", "--wallpaper-name", "ภาพพื้นหลัง.png", NULL};
  CHECK_EQ_INT(tmc_run(n5, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "safe=ภาพพื้นหลัง.png\n") != NULL);

  /* Long names truncate to 128 bytes. */
  char longname[300];
  for (size_t i = 0; i < sizeof(longname) - 1; i++) {
    longname[i] = 'a';
  }
  longname[sizeof(longname) - 1] = '\0';
  char *n6[] = {"td-tmc", "--wallpaper-name", longname, NULL};
  CHECK_EQ_INT(tmc_run(n6, out, sizeof(out), &status), 0);
  char expect[160];
  int m = snprintf(expect, sizeof(expect), "safe=%.128s\n", longname);
  CHECK(m > 0 && (size_t)m < sizeof(expect));
  CHECK(strstr(out, expect) != NULL);
  CHECK(strstr(out, "safe=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                    "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                    "aaaaaaaaaaaaaaaaaaaaaaaaaaaa\n") != NULL);

  /* Extension classification (case-insensitive, with or without the dot). */
  struct {
    const char *ext;
    const char *kind;
  } kinds[] = {
      {".PNG", "image"}, {".jpeg", "image"}, {".svg", "image"},
      {".gif", "animated"}, {"gif", "animated"}, {".MP4", "video"},
      {".mkv", "video"},   {".txt", "none"},    {".", "none"},
  };
  for (size_t i = 0; i < sizeof(kinds) / sizeof(kinds[0]); i++) {
    char *args[] = {"td-tmc", "--wallpaper-kind", (char *)kinds[i].ext, NULL};
    CHECK_EQ_INT(tmc_run(args, out, sizeof(out), &status), 0);
    char want[64];
    m = snprintf(want, sizeof(want), "kind=%s\n", kinds[i].kind);
    CHECK(m > 0 && (size_t)m < sizeof(want));
    CHECK(strstr(out, want) != NULL);
  }

  /* sha256 id shape. */
  char *id_ok[] = {"td-tmc", "--wallpaper-id", (char *)ID_A, NULL};
  CHECK_EQ_INT(tmc_run(id_ok, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *id_short[] = {"td-tmc", "--wallpaper-id",
                      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                      "aaaaaaaaaaaaaaaaaaaaaaaaaaaaaa",
                      NULL};
  CHECK_EQ_INT(tmc_run(id_short, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=0\n") != NULL);
  char *id_upper[] = {"td-tmc", "--wallpaper-id",
                      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAAA"
                      "AAAAAAAAAAAAAAAAAAAAAAAAAAAAAA",
                      NULL};
  CHECK_EQ_INT(tmc_run(id_upper, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=0\n") != NULL);

  /* Display id rules. */
  char *d_ok[] = {"td-tmc", "--display-id", "HDMI-A-1", NULL};
  CHECK_EQ_INT(tmc_run(d_ok, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=1\n") != NULL);
  char *d_bad[] = {"td-tmc", "--display-id", "HDMI A 1", NULL};
  CHECK_EQ_INT(tmc_run(d_bad, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=0\n") != NULL);
  char dlong[300];
  for (size_t i = 0; i < 221; i++) {
    dlong[i] = 'a';
  }
  dlong[221] = '\0';
  char *d_long[] = {"td-tmc", "--display-id", dlong, NULL};
  CHECK_EQ_INT(tmc_run(d_long, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "valid=0\n") != NULL);

  /* normalizeConfig: known ids, default fit, both assignments kept. */
  char catalog[1024];
  m = snprintf(catalog, sizeof(catalog), "%s|Sunset|/lib/sunset.png|image;"
                                         "%s|Clip|/lib/clip.mp4|video",
               ID_A, ID_B);
  CHECK(m > 0 && (size_t)m < sizeof(catalog));
  char assign1[80];
  char assign2[80];
  CHECK(snprintf(assign1, sizeof(assign1), "DP-1|%s|contain", ID_A) > 0);
  CHECK(snprintf(assign2, sizeof(assign2), "HDMI-A-1|%s|bogus", ID_B) > 0);
  char *plan[] = {"td-tmc", "--wallpaper-plan", catalog, assign1, assign2, NULL};
  CHECK_EQ_INT(tmc_run(plan, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "version=1\n") != NULL);
  CHECK(strstr(out, "assignments=2\n") != NULL);
  CHECK(strstr(out, "assignment display=DP-1 id=") != NULL);
  CHECK(strstr(out, "name=Sunset kind=image fit=contain "
                    "file=/lib/sunset.png\n") != NULL);
  CHECK(strstr(out, "assignment display=HDMI-A-1 id=") != NULL);
  CHECK(strstr(out, "name=Clip kind=video fit=cover "
                    "file=/lib/clip.mp4\n") != NULL);

  /* Duplicate display id is rejected. */
  char *dup[] = {"td-tmc", "--wallpaper-plan", catalog, assign1, assign1, NULL};
  CHECK_EQ_INT(tmc_run(dup, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Unknown wallpaper id is rejected. */
  char unknown[128];
  CHECK(snprintf(unknown, sizeof(unknown),
                 "DP-1|cccccccccccccccccccccccccccccccccccccccccccccccccccccc"
                 "cccccccccccccc|cover") > 0);
  char *miss[] = {"td-tmc", "--wallpaper-plan", catalog, unknown, NULL};
  CHECK_EQ_INT(tmc_run(miss, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Invalid display id is rejected. */
  char *bad_display[] = {"td-tmc", "--wallpaper-plan", catalog, "DP 1|x|cover",
                         NULL};
  CHECK_EQ_INT(tmc_run(bad_display, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Allowed-asset root check. */
  char *p1[] = {"td-tmc", "--path-within", "/lib/wallpapers",
                "/lib/wallpapers/a.png", NULL};
  CHECK_EQ_INT(tmc_run(p1, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "within=1\n") != NULL);
  char *p2[] = {"td-tmc", "--path-within", "/lib/wallpapers",
                "/lib/wallpapersX/a.png", NULL};
  CHECK_EQ_INT(tmc_run(p2, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "within=0\n") != NULL);
  char *p3[] = {"td-tmc", "--path-within", "/lib/wallpapers",
                "/lib/wallpapers", NULL};
  CHECK_EQ_INT(tmc_run(p3, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "within=1\n") != NULL);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-wallpaper: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-wallpaper: ok\n");
  return 0;
}