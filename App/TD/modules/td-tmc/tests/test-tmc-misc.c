/* test-tmc-misc.c — wallpaper catalog JSON, SVG safety scan, spawn. */
#include "test.h"
#include "td-tmc-test-util.h"

static void write_file(const char *dir, const char *name, const char *body) {
  char path[4096];
  int n = snprintf(path, sizeof(path), "%s/%s", dir, name);
  CHECK(n > 0 && (size_t)n < sizeof(path));
  FILE *f = fopen(path, "w");
  CHECK(f != NULL);
  if (f != NULL) {
    fputs(body, f);
    fclose(f);
  }
}

int main(void) {
  char tmpl[] = "/tmp/td-tmc-misc.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }

  write_file(dir, "catalog.json",
             "[\n"
             "  {\"id\":\"aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
             "aaaaaaaaaaaaaaaa\",\"name\":\"Sunset\",\"file\":\"/lib/sunset.png\","
             "\"kind\":\"image\",\"source\":\"user\",\"bytes\":123},\n"
             "  {\"name\":\"No id\",\"file\":\"/x\",\"kind\":\"image\"},\n"
             "  {\"id\":\"bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
             "bbbbbbbbbbbb\",\"name\":\"Clip\",\"file\":\"/lib/clip.mp4\","
             "\"kind\":\"video\"}\n"
             "]\n");
  write_file(dir, "catalog-bad.json", "{\"not\":\"an array\"}\n");

  write_file(dir, "safe.svg",
             "<?xml version=\"1.0\"?>\n"
             "<svg xmlns=\"http://www.w3.org/2000/svg\" width=\"10\">\n"
             "  <defs><linearGradient id=\"g\"/></defs>\n"
             "  <rect fill=\"url(#g)\"/>\n"
             "  <image href=\"data:image/png;base64,AAAA\"/>\n"
             "</svg>\n");
  write_file(dir, "script.svg", "<svg><script>alert(1)</script></svg>\n");
  write_file(dir, "onload.svg", "<svg onload=\"alert(1)\"></svg>\n");
  write_file(dir, "foreign.svg",
             "<svg><foreignObject><body/></foreignObject></svg>\n");
  write_file(dir, "remote.svg",
             "<svg><image href=\"https://example.com/x.png\"/></svg>\n");
  write_file(dir, "import.svg",
             "<svg><style>@import url(https://example.com/x.css);</style>"
             "</svg>\n");
  write_file(dir, "no-root.svg", "<html><body/></html>\n");

  char out[16384];
  int status = -1;

  char cpath[4096];
  CHECK(snprintf(cpath, sizeof(cpath), "%s/catalog.json", dir) > 0);
  char *catalog[] = {"td-tmc", "--catalog-json", cpath, NULL};
  CHECK_EQ_INT(tmc_run(catalog, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "items=2\n") != NULL);
  CHECK(strstr(out, "item id=aaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaaa"
                    "aaaaaaaaaaaaaaaa name=Sunset file=/lib/sunset.png "
                    "kind=image\n") != NULL);
  CHECK(strstr(out, "item id=bbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbbb"
                    "bbbbbbbbbbbb name=Clip file=/lib/clip.mp4 kind=video\n") !=
        NULL);
  CHECK(strstr(out, "No id") == NULL);

  char bpath[4096];
  CHECK(snprintf(bpath, sizeof(bpath), "%s/catalog-bad.json", dir) > 0);
  char *badcat[] = {"td-tmc", "--catalog-json", bpath, NULL};
  CHECK_EQ_INT(tmc_run(badcat, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  struct {
    const char *file;
    const char *want;
  } svg[] = {
      {"safe.svg", "safe=1\n"},    {"script.svg", "safe=0\n"},
      {"onload.svg", "safe=0\n"},  {"foreign.svg", "safe=0\n"},
      {"remote.svg", "safe=0\n"},  {"import.svg", "safe=0\n"},
      {"no-root.svg", "safe=0\n"},
  };
  for (size_t i = 0; i < sizeof(svg) / sizeof(svg[0]); i++) {
    char path[4096];
    CHECK(snprintf(path, sizeof(path), "%s/%s", dir, svg[i].file) > 0);
    char *args[] = {"td-tmc", "--svg-safe", path, NULL};
    CHECK_EQ_INT(tmc_run(args, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, svg[i].want) != NULL);
  }

  /* Spawn: exit status and captured stderr. */
  char *spawn[] = {"td-tmc", "--spawn", "5000", "/bin/sh", "-c",
                   "echo boom >&2; exit 3", NULL};
  CHECK_EQ_INT(tmc_run(spawn, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "exit=3\n") != NULL);
  CHECK(strstr(out, "stderr=") != NULL);
  CHECK(strstr(out, "boom") != NULL);

  char *true_args[] = {"td-tmc", "--spawn", "5000", "/bin/true", NULL};
  CHECK_EQ_INT(tmc_run(true_args, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "exit=0\n") != NULL);

  /* Timeout kills the child. */
  char *slow[] = {"td-tmc", "--spawn", "300", "/bin/sh", "-c", "sleep 2", NULL};
  CHECK_EQ_INT(tmc_run(slow, out, sizeof(out), &status), 0);
  CHECK(strstr(out, "exit=-1\n") != NULL);

  for (size_t i = 0; i < 11; i++) {
    static const char *names[] = {
        "catalog.json",   "catalog-bad.json", "safe.svg",    "script.svg",
        "onload.svg",     "foreign.svg",      "remote.svg",  "import.svg",
        "no-root.svg",    "",                 ""};
    if (names[i][0] == '\0') {
      continue;
    }
    char path[4096];
    int m = snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
    CHECK(m > 0 && (size_t)m < sizeof(path));
    remove(path);
  }
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-misc: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-misc: ok\n");
  return 0;
}