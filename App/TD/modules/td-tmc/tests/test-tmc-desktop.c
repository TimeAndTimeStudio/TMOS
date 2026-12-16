/* test-tmc-desktop.c — exec td-tmc --desktop-catalog over fixture entries. */
#include <sys/stat.h>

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
  char tmpl[] = "/tmp/td-tmc-test.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }
  char sub[4096];
  int n = snprintf(sub, sizeof(sub), "%s/sub", dir);
  CHECK(n > 0 && (size_t)n < sizeof(sub));
  CHECK_EQ_INT(mkdir(sub, 0700), 0);

  write_file(dir, "visible.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Visible App\n"
             "Comment=A visible application\n"
             "Icon=visible\n"
             "Exec=visible --flag\n"
             "Categories=Utility;TerminalEmulator;\n"
             "Terminal=true\n");
  write_file(dir, "thai.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Plain Name\n"
             "Name[th]=ชื่อไทย\n"
             "Exec=thai\n");
  write_file(dir, "hidden.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Hidden App\n"
             "Hidden=true\n"
             "Exec=hidden\n");
  write_file(dir, "nodisplay.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=No Display App\n"
             "NoDisplay=true\n"
             "Exec=nodisplay\n");
  write_file(dir, "link.desktop",
             "[Desktop Entry]\n"
             "Type=Link\n"
             "Name=Link Entry\n"
             "URL=https://example.com\n");
  write_file(dir, "only.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Only Other\n"
             "OnlyShowIn=GNOME;\n"
             "Exec=only\n");
  write_file(dir, "onlymatch.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Only TMOS\n"
             "OnlyShowIn=TMOS;\n"
             "Exec=onlymatch\n");
  write_file(dir, "notshow.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Not TMOS\n"
             "NotShowIn=TMOS;\n"
             "Exec=notshow\n");
  /* No trailing newline: the parser used to dereference the NULL returned by
   * strchr(line, '\n') and crash the whole App Center catalog. */
  write_file(dir, "nonl.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=No Newline App\n"
             "Exec=nonl");
  write_file(dir, "sub/nested.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Nested App\n"
             "Exec=nested\n");

  CHECK_EQ_INT(setenv("LC_MESSAGES", "th_TH.UTF-8", 1), 0);
  CHECK_EQ_INT(setenv("XDG_CURRENT_DESKTOP", "TMOS", 1), 0);

  char out[16384];
  int status = -1;
  char *args[] = {"td-tmc", "--desktop-catalog", dir, NULL};
  CHECK_EQ_INT(tmc_run(args, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);

  CHECK(strstr(out, "apps=5") != NULL);
  CHECK(strstr(out, "app id=visible name=Visible App "
                    "categories=Utility;TerminalEmulator; terminal=1") != NULL);
  CHECK(strstr(out, "app id=thai name=ชื่อไทย") != NULL);
  CHECK(strstr(out, "app id=onlymatch name=Only TMOS") != NULL);
  CHECK(strstr(out, "app id=nonl name=No Newline App") != NULL);
  CHECK(strstr(out, "app id=sub/nested name=Nested App") != NULL);
  CHECK(strstr(out, "Hidden App") == NULL);
  CHECK(strstr(out, "No Display App") == NULL);
  CHECK(strstr(out, "Link Entry") == NULL);
  CHECK(strstr(out, "Only Other") == NULL);
  CHECK(strstr(out, "Not TMOS") == NULL);

  /* A missing directory is a hard error (exit 3). */
  char *missing[] = {"td-tmc", "--desktop-catalog", "/tmp/td-tmc-no-such-dir",
                     NULL};
  CHECK_EQ_INT(tmc_run(missing, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  for (int i = 0; i < 10; i++) {
    static const char *names[] = {
        "visible.desktop", "thai.desktop",    "hidden.desktop",
        "nodisplay.desktop", "link.desktop",  "only.desktop",
        "onlymatch.desktop", "notshow.desktop", "nonl.desktop"};
    char path[4096];
    if (i < 9) {
      int m = snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
      CHECK(m > 0 && (size_t)m < sizeof(path));
      remove(path);
    }
  }
  char nested[4096];
  n = snprintf(nested, sizeof(nested), "%s/sub/nested.desktop", dir);
  CHECK(n > 0 && (size_t)n < sizeof(nested));
  remove(nested);
  CHECK_EQ_INT(rmdir(sub), 0);
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-desktop: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-desktop: ok\n");
  return 0;
}
