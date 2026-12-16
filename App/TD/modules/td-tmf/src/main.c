/* main.c — td-tmf entry point (phase M0.5: TMF models → native C). */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmf.h"

static FILE *open_read(const char *path) {
  FILE *f = fopen(path, "r");
  if (f == NULL) {
    fprintf(stderr, "td-tmf: cannot read %s\n", path);
  }
  return f;
}

static int cmd_resolve(const char *base, const char *target) {
  char out[4096];
  if (td_tmf_resolve_within(base, target, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: path escapes base\n");
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_abs(const char *cwd, const char *value) {
  char out[4096];
  if (td_tmf_abs_path(cwd, value, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: invalid path\n");
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_copy_name(const char *name, const char *number) {
  char out[1024];
  unsigned n = (unsigned)strtoul(number, NULL, 10);
  if (n == 0) {
    n = 1;
  }
  if (td_tmf_copy_name(name, n, out, sizeof(out)) != TD_OK) {
    return 3;
  }
  printf("name=%s\n", out);
  return 0;
}

static int cmd_archive_kind(const char *path) {
  const char *kind = td_tmf_archive_kind(path);
  printf("kind=%s\n", kind != NULL ? kind : "none");
  return 0;
}

static int cmd_archive_folder(const char *path) {
  char out[1024];
  if (td_tmf_archive_folder(path, out, sizeof(out)) != TD_OK) {
    return 3;
  }
  printf("folder=%s\n", out);
  return 0;
}

static int cmd_tar_compression(const char *path) {
  printf("args=%s\n", td_tmf_tar_compression(path));
  return 0;
}

static int cmd_archive_members(const char *path) {
  FILE *f = open_read(path);
  if (f == NULL) {
    return 3;
  }
  static char text[1024 * 1024];
  size_t n = fread(text, 1, sizeof(text) - 1, f);
  int failed = ferror(f);
  fclose(f);
  if (failed) {
    return 3;
  }
  text[n] = '\0';
  if (td_tmf_archive_members_valid(text) != TD_OK) {
    fprintf(stderr, "td-tmf: unsafe archive members\n");
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

static int cmd_fs(const char *fstype) {
  printf("auto=%d\n", td_tmf_fs_auto_mount(fstype));
  printf("uidgid=%d\n", td_tmf_fs_mount_uid_gid(fstype));
  printf("rootown=%d\n", td_tmf_fs_root_ownership(fstype));
  return 0;
}

static int cmd_bool(const char *value, int (*fn)(const char *)) {
  printf("valid=%d\n", fn(value));
  return fn(value) ? 0 : 3;
}

static int cmd_name_valid(const char *name) {
  int ok = td_tmf_name_valid(name);
  printf("valid=%d\n", ok);
  return ok ? 0 : 3;
}

static int cmd_list(const char *path) {
  static td_tmf_entry entries[4096];
  size_t count = 0;
  int rc = td_tmf_list_dir(path, entries, 4096, &count);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmf: cannot list %s\n", path);
    return 3;
  }
  printf("count=%zu\n", count);
  for (size_t i = 0; i < count; i++) {
    const char *kind = entries[i].broken ? "broken"
                       : entries[i].is_symlink ? "link"
                       : entries[i].is_dir ? "dir"
                                           : "file";
    printf("entry=%s|%llu|%s\n", kind, entries[i].size, entries[i].name);
  }
  return 0;
}

static int cmd_mkdir(const char *parent, const char *name) {
  char out[4096];
  if (td_tmf_mkdir(parent, name, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot create %s/%s\n", parent, name);
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_touch(const char *parent, const char *name) {
  char out[4096];
  if (td_tmf_touch(parent, name, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot create file %s/%s\n", parent, name);
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_rename(const char *from, const char *to) {
  char out[4096];
  if (td_tmf_rename(from, to, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot rename %s -> %s\n", from, to);
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_copy(const char *from, const char *to_dir) {
  char out[4096];
  if (td_tmf_copy(from, to_dir, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot copy %s -> %s\n", from, to_dir);
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_file_kind(const char *name, int is_dir) {
  printf("kind=%s\n", td_tmf_file_kind(name, is_dir));
  return 0;
}

static int cmd_search(const char *root, const char *query, size_t limit) {
  td_tmf_hit *hits = calloc(4096, sizeof(*hits));
  if (hits == NULL) {
    return 3;
  }
  size_t count = 0;
  int truncated = 0;
  int rc = td_tmf_search(root, query, limit, 64, hits, 4096, &count,
                         &truncated);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmf: cannot search %s\n", root);
    free(hits);
    return 3;
  }
  printf("count=%zu\n", count);
  printf("truncated=%d\n", truncated);
  for (size_t i = 0; i < count; i++) {
    printf("hit=%s|%llu|%s\n", hits[i].is_dir ? "dir" : "file", hits[i].size,
           hits[i].path);
  }
  free(hits);
  return 0;
}

static int cmd_archive_create(int argc, char **argv) {
  char out[4096];
  if (argc < 6) {
    fprintf(stderr,
            "td-tmf: usage: --archive-create DEST NAME FORMAT SOURCE...\n");
    return 3;
  }
  size_t n = (size_t)(argc - 5);
  if (td_tmf_archive_create(&argv[5], n, argv[2], argv[3], argv[4], out,
                            sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot create archive\n");
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_archive_extract(const char *archive, const char *dest) {
  char out[4096];
  if (td_tmf_archive_extract(archive, dest, out, sizeof(out)) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot extract %s\n", archive);
    return 3;
  }
  printf("path=%s\n", out);
  return 0;
}

static int cmd_serve(const char *root, const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmf: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tmf_http_open(root, (unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmf: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmf_http_run(fd, root);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

static int cmd_remove(const char *path, int recursive) {
  if (td_tmf_remove(path, recursive) != TD_OK) {
    fprintf(stderr, "td-tmf: cannot remove %s\n", path);
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmf %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 4 && strcmp(argv[1], "--resolve-within") == 0) {
    return cmd_resolve(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--abs-path") == 0) {
    return cmd_abs(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--copy-name") == 0) {
    return cmd_copy_name(argv[2], argv[3]);
  }
  if (argc >= 3 && strcmp(argv[1], "--archive-kind") == 0) {
    return cmd_archive_kind(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--archive-folder") == 0) {
    return cmd_archive_folder(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--tar-compression") == 0) {
    return cmd_tar_compression(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--archive-members") == 0) {
    return cmd_archive_members(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--fs") == 0) {
    return cmd_fs(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--device-path") == 0) {
    return cmd_bool(argv[2], td_tmf_device_path_valid);
  }
  if (argc >= 3 && strcmp(argv[1], "--uuid") == 0) {
    return cmd_bool(argv[2], td_tmf_uuid_valid);
  }
  if (argc >= 3 && strcmp(argv[1], "--fstype") == 0) {
    return cmd_bool(argv[2], td_tmf_fstype_valid);
  }
  if (argc >= 3 && strcmp(argv[1], "--name-valid") == 0) {
    return cmd_name_valid(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--list") == 0) {
    return cmd_list(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--mkdir") == 0) {
    return cmd_mkdir(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--touch") == 0) {
    return cmd_touch(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--rename") == 0) {
    return cmd_rename(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--copy") == 0) {
    return cmd_copy(argv[2], argv[3]);
  }
  if (argc >= 3 && strcmp(argv[1], "--remove") == 0) {
    int recursive = argc >= 4 && strcmp(argv[3], "recursive") == 0;
    return cmd_remove(argv[2], recursive);
  }
  if (argc >= 3 && strcmp(argv[1], "--file-kind") == 0) {
    int is_dir = argc >= 4 && strcmp(argv[3], "dir") == 0;
    return cmd_file_kind(argv[2], is_dir);
  }
  if (argc >= 4 && strcmp(argv[1], "--search") == 0) {
    size_t limit = argc >= 5 ? (size_t)strtoul(argv[4], NULL, 10) : 3000;
    if (limit == 0) {
      limit = 3000;
    }
    return cmd_search(argv[2], argv[3], limit);
  }
  if (argc >= 2 && strcmp(argv[1], "--archive-create") == 0) {
    return cmd_archive_create(argc, argv);
  }
  if (argc >= 4 && strcmp(argv[1], "--archive-extract") == 0) {
    return cmd_archive_extract(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2], argv[3]);
  }
  printf("td-tmf %s: stub (models via --resolve-within/--abs-path/"
         "--copy-name/--archive-*/--fs/--device-path/--uuid/--fstype; "
         "fs via --list/--mkdir/--touch/--rename/--copy/--remove/"
         "--search/--file-kind; archives via --archive-create/"
         "--archive-extract; serve via --serve ROOT PORT)\n",
         TD_MODULE_VERSION);
  return 0;
}