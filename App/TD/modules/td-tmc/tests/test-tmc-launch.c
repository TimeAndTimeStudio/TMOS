/* test-tmc-launch.c — exec parsing, spawn planning, blacklist and Wayland pick. */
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
  char tmpl[] = "/tmp/td-tmc-launch.XXXXXX";
  char *dir = mkdtemp(tmpl);
  CHECK(dir != NULL);
  if (dir == NULL) {
    return 1;
  }

  /* Quoting, %% and %i expansion, dropped %f/%u, embedded %c/%k. */
  write_file(dir, "quoted.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Quoted App\n"
             "Icon=quoted-icon\n"
             "Exec=\"quoted\" --name=%c --file=%k --literal=%% %i %f %U plain\n");
  /* Terminal apps are wrapped in $TERMINAL -e; managed ids only apply to
   * non-terminal entries. */
  write_file(dir, "term.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Term App\n"
             "Terminal=true\n"
             "Exec=termbin -x\n");
  /* Relative Path resolves against the entry directory. */
  write_file(dir, "cwd.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Cwd App\n"
             "Exec=cwdapp\n"
             "Path=data/../assets\n");
  /* A managed launcher: apps/tms/run-tms.sh (non-terminal). */
  write_file(dir, "managed.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Stream Studio\n"
             "Exec=apps/tms/run-tms.sh\n");
  /* Same basename but outside app(s)/ is not managed. */
  write_file(dir, "unmanaged.desktop",
             "[Desktop Entry]\n"
             "Type=Application\n"
             "Name=Fake Managed\n"
             "Exec=fake/tms/run-tms.sh\n");

  CHECK_EQ_INT(setenv("TERMINAL", "tm-term -T", 1), 0);

  char out[16384];
  int status = -1;

  char qpath[4096];
  CHECK(snprintf(qpath, sizeof(qpath), "%s/quoted.desktop", dir) > 0);
  char *quoted[] = {"td-tmc", "--launch-plan", qpath, NULL};
  CHECK_EQ_INT(tmc_run(quoted, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "command=quoted\n") != NULL);
  CHECK(strstr(out, "argc=6\n") != NULL);
  CHECK(strstr(out, "arg0=--name=Quoted App\n") != NULL);
  CHECK(strstr(out, "arg1=--file=") != NULL);
  CHECK(strstr(out, "quoted.desktop\n") != NULL);
  CHECK(strstr(out, "arg2=--literal=%\n") != NULL);
  CHECK(strstr(out, "arg3=--icon\n") != NULL);
  CHECK(strstr(out, "arg4=quoted-icon\n") != NULL);
  CHECK(strstr(out, "arg5=plain\n") != NULL);
  CHECK(strstr(out, "cwd=-\n") != NULL);
  CHECK(strstr(out, "managed=-\n") != NULL);

  char tpath[4096];
  CHECK(snprintf(tpath, sizeof(tpath), "%s/term.desktop", dir) > 0);
  char *term[] = {"td-tmc", "--launch-plan", tpath, NULL};
  CHECK_EQ_INT(tmc_run(term, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "command=tm-term -T\n") != NULL);
  CHECK(strstr(out, "argc=3\n") != NULL);
  CHECK(strstr(out, "arg0=-e\n") != NULL);
  CHECK(strstr(out, "arg1=termbin\n") != NULL);
  CHECK(strstr(out, "arg2=-x\n") != NULL);

  char cpath[4096];
  CHECK(snprintf(cpath, sizeof(cpath), "%s/cwd.desktop", dir) > 0);
  char *cwd[] = {"td-tmc", "--launch-plan", cpath, NULL};
  CHECK_EQ_INT(tmc_run(cwd, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "cwd=") != NULL);
  CHECK(strstr(out, "/assets\n") != NULL);
  CHECK(strstr(out, "/data/assets\n") == NULL);

  char mpath[4096];
  CHECK(snprintf(mpath, sizeof(mpath), "%s/managed.desktop", dir) > 0);
  char *managed[] = {"td-tmc", "--launch-plan", mpath, NULL};
  CHECK_EQ_INT(tmc_run(managed, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "managed=tms\n") != NULL);

  char upath[4096];
  CHECK(snprintf(upath, sizeof(upath), "%s/unmanaged.desktop", dir) > 0);
  char *unmanaged[] = {"td-tmc", "--launch-plan", upath, NULL};
  CHECK_EQ_INT(tmc_run(unmanaged, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "managed=-\n") != NULL);

  /* Blacklist: strings kept, other JSON values ignored. */
  write_file(dir, "blacklist.json",
             "[\"tms\", 42, \"tmv\", {\"x\":1}, \"tmt\"]\n");
  char bpath[4096];
  CHECK(snprintf(bpath, sizeof(bpath), "%s/blacklist.json", dir) > 0);
  char *blacklist[] = {"td-tmc", "--blacklist", bpath, NULL};
  CHECK_EQ_INT(tmc_run(blacklist, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "blacklist=3\n") != NULL);
  CHECK(strstr(out, "id=tms\n") != NULL);
  CHECK(strstr(out, "id=tmv\n") != NULL);
  CHECK(strstr(out, "id=tmt\n") != NULL);
  CHECK(strstr(out, "contains-tms=1\n") != NULL);

  write_file(dir, "blacklist-bad.json", "{\"not\":\"an array\"}\n");
  char bbad[4096];
  CHECK(snprintf(bbad, sizeof(bbad), "%s/blacklist-bad.json", dir) > 0);
  char *badlist[] = {"td-tmc", "--blacklist", bbad, NULL};
  CHECK_EQ_INT(tmc_run(badlist, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 3);

  /* Wayland fallback picks the lexicographically-first wayland-<digits>. */
  char runtime[4096];
  CHECK(snprintf(runtime, sizeof(runtime), "%s/runtime", dir) > 0);
  CHECK_EQ_INT(mkdir(runtime, 0700), 0);
  write_file(runtime, "wayland-1.lock", "");
  write_file(runtime, "wayland-0", "");
  write_file(runtime, "wayland-10", "");
  write_file(runtime, "wayland-2", "");
  write_file(runtime, "notwayland-3", "");
  write_file(runtime, "wayland-x", "");
  char *wayland[] = {"td-tmc", "--wayland", runtime, NULL};
  CHECK_EQ_INT(tmc_run(wayland, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "wayland=wayland-0\n") != NULL);

  char *nowayland[] = {"td-tmc", "--wayland", "/tmp/td-tmc-no-runtime-dir",
                       NULL};
  CHECK_EQ_INT(tmc_run(nowayland, out, sizeof(out), &status), 0);
  CHECK_EQ_INT(status, 0);
  CHECK(strstr(out, "wayland=none\n") != NULL);

  for (int i = 0; i < 10; i++) {
    static const char *names[] = {
        "quoted.desktop", "term.desktop",      "cwd.desktop",
        "managed.desktop", "unmanaged.desktop", "blacklist.json",
        "blacklist-bad.json", "runtime/wayland-0", "runtime/wayland-1.lock",
        "runtime/wayland-10"};
    char path[4096];
    if (i < 10) {
      int m = snprintf(path, sizeof(path), "%s/%s", dir, names[i]);
      CHECK(m > 0 && (size_t)m < sizeof(path));
      remove(path);
    }
  }
  char extra[4096];
  CHECK(snprintf(extra, sizeof(extra), "%s/runtime/wayland-2", dir) > 0);
  remove(extra);
  CHECK(snprintf(extra, sizeof(extra), "%s/runtime/notwayland-3", dir) > 0);
  remove(extra);
  CHECK(snprintf(extra, sizeof(extra), "%s/runtime/wayland-x", dir) > 0);
  remove(extra);
  CHECK_EQ_INT(rmdir(runtime), 0);
  CHECK_EQ_INT(rmdir(dir), 0);

  if (g_failures != 0) {
    fprintf(stderr, "test-tmc-launch: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmc-launch: ok\n");
  return 0;
}
