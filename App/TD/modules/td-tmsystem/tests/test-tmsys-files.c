/* test-tmsys-files.c — files-root jail, listing, file read, startup store. */
#include "test.h"
#include "td-tmsystem-test-util.h"

#include <sys/stat.h>

static void make_fixture(char *root, size_t cap) {
  snprintf(root, cap, "/tmp/td-tmsys-files-%ld", (long)getpid());
  char cmd[2048];
  snprintf(cmd, sizeof(cmd),
           "rm -rf '%s' && mkdir -p '%s/sub/deep' '%s/data' && "
           "printf 'hello\\n' > '%s/a.txt' && printf 'x' > '%s/sub/b.txt' && "
           "ln -s a.txt '%s/link.txt' && ln -s /etc/passwd '%s/outside' && "
           "ln -s nowhere '%s/broken' && mkdir '%s/.tmsystem-tmp'",
           root, root, root, root, root, root, root, root, root);
  CHECK_EQ_INT(system(cmd), 0);
}

static void write_tool(const char *path, const char *log) {
  FILE *f = fopen(path, "wb");
  CHECK(f != NULL);
  if (f == NULL) {
    return;
  }
  /* Stateful fake: new-session creates a per-session stamp, has-session
   * reports it, kill-session removes it. Lets tests exercise live detection
   * without a real tmux server. */
  fprintf(f,
          "#!/bin/sh\n"
          "printf '%%s\\n' \"$@\" >> '%s'\n"
          "cmd=\"\"\nsess=\"\"\nprev=\"\"\n"
          "for a in \"$@\"; do\n"
          "  case \"$a\" in\n"
          "    has-session|new-session|kill-session|attach|capture-pane|send-keys) cmd=\"$a\";;\n"
          "  esac\n"
          "  if [ \"$prev\" = \"-s\" ] || [ \"$prev\" = \"-t\" ]; then sess=\"$a\"; fi\n"
          "  prev=\"$a\"\n"
          "done\n"
          "case \"$cmd\" in\n"
          "  new-session) : > '%s.state.'\"$sess\";;\n"
          "  has-session) [ -f '%s.state.'\"$sess\" ] || exit 1;;\n"
          "  kill-session) rm -f '%s.state.'\"$sess\";;\n"
          "  capture-pane) printf 'pane:%%s\\n' \"$sess\";;\n"
          "esac\n"
          "exit 0\n",
          log, path, path, path);
  fclose(f);
  CHECK_EQ_INT(chmod(path, 0755), 0);
}

static int read_text(const char *path, char *out, size_t cap) {
  FILE *f = fopen(path, "rb");
  if (f == NULL) {
    return -1;
  }
  size_t n = fread(out, 1, cap - 1, f);
  int err = ferror(f);
  fclose(f);
  out[n] = '\0';
  return err ? -1 : 0;
}

static void expect_cli(char *const argv[], int want_rc, const char *want) {
  char out[8192];
  int status = 0;
  CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
  if (status != want_rc || (want != NULL && strstr(out, want) == NULL)) {
    fprintf(stderr, "cli rc=%d want=%d out=%.400s\n", status, want_rc, out);
  }
  CHECK_EQ_INT(status, want_rc);
  if (want != NULL) {
    CHECK(strstr(out, want) != NULL);
  }
}

int main(void) {
  char root[128];
  make_fixture(root, sizeof(root));
  char data[512];
  snprintf(data, sizeof(data), "%s/data", root);
  char tools[512];
  snprintf(tools, sizeof(tools), "%s/tools", root);
  CHECK_EQ_INT(mkdir(tools, 0755), 0);
  char tmlog[640];
  snprintf(tmlog, sizeof(tmlog), "%s/tmux.log", root);
  char tmux[640];
  snprintf(tmux, sizeof(tmux), "%s/tmux", tools);
  write_tool(tmux, tmlog);

  /* --- path cleaning ------------------------------------------------- */
  {
    char argv0[] = "td-tmsystem";
    char argv1[] = "--path-clean";
    char *argv[] = {argv0, argv1, root, NULL, NULL};
    char abspath[512];
    snprintf(abspath, sizeof(abspath), "%s/sub/../a.txt", root);
    argv[3] = abspath;
    expect_cli(argv, 3, "clean=0"); /* `..` is rejected even inside root */
    argv[3] = (char *)"a.txt";
    expect_cli(argv, 0, "rel=a.txt");
    argv[3] = (char *)"sub/deep/";
    expect_cli(argv, 0, "rel=sub/deep");
    argv[3] = (char *)"../etc/passwd";
    expect_cli(argv, 3, "clean=0");
    argv[3] = (char *)"a\\b";
    expect_cli(argv, 3, "clean=0");
    argv[3] = (char *)".tmsystem-tmp/x";
    expect_cli(argv, 3, "clean=0");
    argv[3] = (char *)"/etc/passwd";
    expect_cli(argv, 3, "clean=0");
    argv[3] = (char *)"";
    expect_cli(argv, 0, "rel=");
  }

  /* --- listing ------------------------------------------------------- */
  {
    char argv0[] = "td-tmsystem";
    char argv1[] = "--files-list";
    char *argv[] = {argv0, argv1, root, NULL, NULL};
    char out[8192];
    int status = 0;
    argv[3] = (char *)"";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "count=7") != NULL);
    CHECK(strstr(out, "entry=sub|dir|0|-") != NULL);
    CHECK(strstr(out, "entry=data|dir|0|-") != NULL);
    CHECK(strstr(out, "entry=a.txt|file|0|6|") != NULL);
    CHECK(strstr(out, "entry=link.txt|file|1|6|") != NULL);
    CHECK(strstr(out, "entry=outside|file|1|") != NULL);
    CHECK(strstr(out, "entry=broken|symlink|1|-") != NULL);
    CHECK(strstr(out, ".tmsystem-tmp") == NULL);
    /* dirs first: `data` and `sub` before any file entry */
    const char *data_at = strstr(out, "entry=data|");
    const char *sub_at = strstr(out, "entry=sub|");
    const char *file_at = strstr(out, "entry=a.txt|");
    CHECK(data_at != NULL && sub_at != NULL && file_at != NULL);
    if (data_at != NULL && sub_at != NULL && file_at != NULL) {
      CHECK(data_at < file_at && sub_at < file_at);
    }
    argv[3] = (char *)"sub";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "entry=b.txt|file|0|1|") != NULL);
    CHECK(strstr(out, "entry=deep|dir|0|-") != NULL);
    argv[3] = (char *)"../etc";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=path escapes the files root") != NULL);
    argv[3] = (char *)"a.txt";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=not a directory") != NULL);
  }

  /* --- file read ----------------------------------------------------- */
  {
    char argv0[] = "td-tmsystem";
    char argv1[] = "--files-read";
    char *argv[] = {argv0, argv1, root, NULL, NULL};
    char out[8192];
    int status = 0;
    argv[3] = (char *)"a.txt";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "size=6\nhello\n") != NULL);
    argv[3] = (char *)"outside";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=path escapes the files root") != NULL);
    argv[3] = (char *)"sub";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=path is a directory") != NULL);
    argv[3] = (char *)"missing";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=not found") != NULL);
  }

  /* --- startup store ------------------------------------------------- */
  {
    char argv0[] = "td-tmsystem";
    char argv1[] = "--startup-add";
    char *argv[] = {argv0, argv1, data, NULL, NULL, NULL, NULL};
    char out[8192];
    int status = 0;
    argv[3] = (char *)"  Build server  ";
    argv[4] = (char *)"  make serve  ";
    argv[5] = (char *)"sub";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char id[32] = "";
    CHECK(sscanf(out, "id=%15s", id) == 1);
    CHECK_EQ_INT(strlen(id), 8);
    argv[3] = (char *)"";
    argv[4] = (char *)"echo hi";
    argv[5] = (char *)"";
    CHECK_EQ_INT(tmsys_run(argv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3); /* empty name rejected */

    char list0[] = "td-tmsystem";
    char list1[] = "--startup-list";
    char *list[] = {list0, list1, data, NULL};
    CHECK_EQ_INT(tmsys_run(list, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "count=1") != NULL);
    CHECK(strstr(out, "Build server|make serve|sub|1|") != NULL);

    char json[2048];
    char store[640];
    snprintf(store, sizeof(store), "%s/startup.json", data);
    CHECK_EQ_INT(read_text(store, json, sizeof(json)), 0);
    CHECK(strstr(json, "\"version\":1") != NULL);
    CHECK(strstr(json, "\"name\":\"Build server\"") != NULL);
    struct stat st;
    CHECK_EQ_INT(stat(store, &st), 0);
    CHECK_EQ_INT(st.st_mode & 0777, 0600);

    char run0[] = "td-tmsystem";
    char run1[] = "--startup-run";
    char *run[] = {run0, run1, data, id, root, tools, NULL};
    CHECK_EQ_INT(tmsys_run(run, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char want_session[64];
    snprintf(want_session, sizeof(want_session), "session=tm-st-%s", id);
    CHECK(strstr(out, want_session) != NULL);
    char log[2048];
    CHECK_EQ_INT(read_text(tmlog, log, sizeof(log)), 0);
    CHECK(strstr(log, "-L\ntmsystem\n-f\n/run/user/tmsystem/tmux.conf\n"
                     "new-session\n-d\n-s\n") != NULL);
    CHECK(strstr(log, want_session + 8) != NULL);
    CHECK(strstr(log, "\n-c\n") != NULL);
    char want_cwd[512];
    snprintf(want_cwd, sizeof(want_cwd), "\n%s/sub\n", root);
    CHECK(strstr(log, want_cwd) != NULL);
    CHECK(strstr(log, "\nmake serve\n") != NULL);

    /* Live tmux detection: the fake stamp now exists, so run is refused. */
    CHECK_EQ_INT(tmsys_run(run, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);

    /* Output captures a live pane; an unknown id cannot. */
    char output_opt[] = "--startup-output";
    char *output[] = {run0, output_opt, data, id, tools, NULL};
    CHECK_EQ_INT(tmsys_run(output, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "running=1") != NULL);
    CHECK(strstr(out, "output-begin") != NULL);
    CHECK(strstr(out, "pane:tm-st-") != NULL);
    CHECK(strstr(out, id) != NULL);
    char *output_bad[] = {run0, output_opt, data, (char *)"deadbeef", tools,
                          NULL};
    CHECK_EQ_INT(tmsys_run(output_bad, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);

    /* Enable/disable persists through the store. */
    char enable0[] = "--startup-enable";
    char *disable[] = {run0, enable0, data, id, (char *)"0", NULL};
    CHECK_EQ_INT(tmsys_run(disable, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "enabled=0") != NULL);
    char store_off[2048];
    CHECK_EQ_INT(read_text(store, store_off, sizeof(store_off)), 0);
    CHECK(strstr(store_off, "\"enabled\":false") != NULL);
    char *enable[] = {run0, enable0, data, id, (char *)"1", NULL};
    CHECK_EQ_INT(tmsys_run(enable, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "enabled=1") != NULL);
    char *bad_enable[] = {run0, enable0, data, id, (char *)"2", NULL};
    CHECK_EQ_INT(tmsys_run(bad_enable, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    char *no_entry[] = {run0, enable0, data, (char *)"deadbeef", (char *)"0",
                        NULL};
    CHECK_EQ_INT(tmsys_run(no_entry, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);

    /* cwd escaping the files root must not reach the tool */
    CHECK_EQ_INT(unlink(tmlog), 0);
    char argv1rm[] = "--startup-remove";
    (void)argv1rm;
    char add0[] = "td-tmsystem";
    char add1[] = "--startup-add";
    char *add[] = {add0, add1, data, (char *)"Escape", (char *)"id",
                   (char *)"../..", NULL};
    CHECK_EQ_INT(tmsys_run(add, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char id2[32] = "";
    CHECK(sscanf(out, "id=%15s", id2) == 1);
    char runbad[] = "td-tmsystem";
    char *run2[] = {runbad, run1, data, id2, root, tools, NULL};
    CHECK_EQ_INT(tmsys_run(run2, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK_EQ_INT(access(tmlog, F_OK), -1); /* tool never ran */

    char rm0[] = "td-tmsystem";
    char rm1[] = "--startup-remove";
    char *rmv[] = {rm0, rm1, data, id, NULL};
    CHECK_EQ_INT(tmsys_run(rmv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "deleted=") != NULL);
    CHECK_EQ_INT(tmsys_run(rmv, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK_EQ_INT(tmsys_run(list, out, sizeof(out), &status), 0);
    CHECK(strstr(out, "count=1") != NULL);
    CHECK(strstr(out, "Escape") != NULL);
  }

  /* --- boot pass: enabled/disabled/running/invalid entries ----------- */
  {
    char data2[640];
    snprintf(data2, sizeof(data2), "%s/data2", root);
    CHECK_EQ_INT(mkdir(data2, 0755), 0);
    char a0[] = "td-tmsystem";
    char add1[] = "--startup-add";
    char out[8192];
    int status = 0;
    char good[32] = "";
    char off[32] = "";
    char bad[32] = "";
    char *add_good[] = {a0, add1, data2, (char *)"Good", (char *)"run-good",
                        (char *)"sub", NULL};
    CHECK_EQ_INT(tmsys_run(add_good, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(sscanf(out, "id=%15s", good) == 1);
    char *add_off[] = {a0, add1, data2, (char *)"Off", (char *)"run-off",
                       (char *)"sub", NULL};
    CHECK_EQ_INT(tmsys_run(add_off, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(sscanf(out, "id=%15s", off) == 1);
    char *add_bad[] = {a0, add1, data2, (char *)"Bad", (char *)"run-bad",
                       (char *)"../..", NULL};
    CHECK_EQ_INT(tmsys_run(add_bad, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(sscanf(out, "id=%15s", bad) == 1);

    char enable_opt[] = "--startup-enable";
    char *disable_off[] = {a0, enable_opt, data2, off, (char *)"0", NULL};
    CHECK_EQ_INT(tmsys_run(disable_off, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);

    char boot_opt[] = "--startup-boot";
    char *boot[] = {a0, boot_opt, data2, root, tools, NULL};
    CHECK_EQ_INT(tmsys_run(boot, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "started=1 skipped=0 disabled=1 failed=1") != NULL);
    /* Second pass is idempotent: Good is already running. */
    CHECK_EQ_INT(tmsys_run(boot, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "started=0 skipped=1 disabled=1 failed=1") != NULL);
    (void)bad;
  }

  /* --- create/save/mkdir/rename/delete/upload ------------------------ */
  {
    char a0[] = "td-tmsystem";
    char create1[] = "--files-create";
    char *create[] = {a0, create1, root, (char *)"ops/nested.txt",
                      (char *)"one", NULL};
    char out[8192];
    int status = 0;
    CHECK_EQ_INT(tmsys_run(create, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "created=ops/nested.txt") != NULL);
    char opsfile[640];
    snprintf(opsfile, sizeof(opsfile), "%s/ops/nested.txt", root);
    char text[128];
    CHECK_EQ_INT(read_text(opsfile, text, sizeof(text)), 0);
    CHECK(strcmp(text, "one") == 0);
    CHECK_EQ_INT(tmsys_run(create, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=already exists") != NULL);

    char save1[] = "--files-save";
    char *save[] = {a0, save1, root, (char *)"ops/nested.txt",
                    (char *)"two", NULL};
    CHECK_EQ_INT(tmsys_run(save, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "saved=ops/nested.txt") != NULL);
    CHECK_EQ_INT(read_text(opsfile, text, sizeof(text)), 0);
    CHECK(strcmp(text, "two") == 0);

    char mkdir1[] = "--files-mkdir";
    char *mk[] = {a0, mkdir1, root, (char *)"ops/deep/dir", NULL};
    CHECK_EQ_INT(tmsys_run(mk, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    struct stat st;
    char deepdir[640];
    snprintf(deepdir, sizeof(deepdir), "%s/ops/deep/dir", root);
    CHECK_EQ_INT(stat(deepdir, &st), 0);
    CHECK(S_ISDIR(st.st_mode));
    CHECK_EQ_INT(tmsys_run(mk, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=already exists") != NULL);

    char rename1[] = "--files-rename";
    char *ren[] = {a0, rename1, root, (char *)"ops/nested.txt",
                   (char *)"renamed.txt", NULL};
    CHECK_EQ_INT(tmsys_run(ren, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "renamed=ops/renamed.txt") != NULL);
    char renamed[640];
    snprintf(renamed, sizeof(renamed), "%s/ops/renamed.txt", root);
    CHECK_EQ_INT(access(renamed, F_OK), 0);
    CHECK_EQ_INT(access(opsfile, F_OK), -1);

    CHECK_EQ_INT(tmsys_run(ren, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3); /* source gone */
    char *ren2[] = {a0, rename1, root, (char *)"ops/renamed.txt",
                    (char *)"bad/name", NULL};
    CHECK_EQ_INT(tmsys_run(ren2, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=invalid entry name") != NULL);
    char *ren3[] = {a0, rename1, root, (char *)"",
                    (char *)"newroot", NULL};
    CHECK_EQ_INT(tmsys_run(ren3, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=cannot rename the root directory") != NULL);
    char *ren4[] = {a0, rename1, root, (char *)"ops/renamed.txt",
                    (char *)"deep", NULL};/* `ops/deep` exists */
    CHECK_EQ_INT(tmsys_run(ren4, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=already exists") != NULL);

    char delete1[] = "--files-delete";
    char *del[] = {a0, delete1, root, (char *)"ops/renamed.txt", NULL};
    CHECK_EQ_INT(tmsys_run(del, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "deleted=ops/renamed.txt") != NULL);
    CHECK_EQ_INT(access(renamed, F_OK), -1);
    CHECK_EQ_INT(tmsys_run(del, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=not found") != NULL);

    /* Deleting a symlink unlinks the link, never the target. */
    char *del_link[] = {a0, delete1, root, (char *)"outside", NULL};
    CHECK_EQ_INT(tmsys_run(del_link, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK_EQ_INT(access("/etc/passwd", F_OK), 0);
    char *del_dir[] = {a0, delete1, root, (char *)"ops", NULL};
    CHECK_EQ_INT(tmsys_run(del_dir, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char opsdir[640];
    snprintf(opsdir, sizeof(opsdir), "%s/ops", root);
    CHECK_EQ_INT(access(opsdir, F_OK), -1);
    char *del_root[] = {a0, delete1, root, (char *)"", NULL};
    CHECK_EQ_INT(tmsys_run(del_root, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=cannot delete the root directory") != NULL);

    /* Upload: write the source file, then stage it under the root. */
    char src[640];
    snprintf(src, sizeof(src), "%s/upload-src.txt", root);
    FILE *f = fopen(src, "wb");
    CHECK(f != NULL);
    if (f != NULL) {
      fputs("payload", f);
      fclose(f);
    }
    char upload1[] = "--files-upload";
    char *up[] = {a0, upload1, root, (char *)"sub", (char *)"up.txt", src,
                  NULL};
    CHECK_EQ_INT(tmsys_run(up, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    CHECK(strstr(out, "uploaded=sub/up.txt") != NULL);
    char upfile[640];
    snprintf(upfile, sizeof(upfile), "%s/sub/up.txt", root);
    CHECK_EQ_INT(read_text(upfile, text, sizeof(text)), 0);
    CHECK(strcmp(text, "payload") == 0);
    CHECK_EQ_INT(tmsys_run(up, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=already exists") != NULL);
    char *up2[] = {a0, upload1, root, (char *)"sub", (char *)"up.txt", src,
                   (char *)"1", NULL};
    CHECK_EQ_INT(tmsys_run(up2, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 0);
    char *up_bad[] = {a0, upload1, root, (char *)"sub", (char *)"../x", src,
                      NULL};
    CHECK_EQ_INT(tmsys_run(up_bad, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=invalid file name") != NULL);
    char *up_missing[] = {a0, upload1, root, (char *)"missing", (char *)"x",
                          src, NULL};
    CHECK_EQ_INT(tmsys_run(up_missing, out, sizeof(out), &status), 0);
    CHECK_EQ_INT(status, 3);
    CHECK(strstr(out, "error=not a directory") != NULL);
    CHECK_EQ_INT(unlink(src), 0);
  }

  char cleanup[512];
  snprintf(cleanup, sizeof(cleanup), "rm -rf '%s'", root);
  CHECK_EQ_INT(system(cleanup), 0);
  if (g_failures != 0) {
    fprintf(stderr, "test-tmsys-files: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-tmsys-files: ok\n");
  return 0;
}
