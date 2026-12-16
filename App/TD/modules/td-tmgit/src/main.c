/* main.c — td-tmgit entry point (phase M0.5: TMGit models → native C).
 *
 * Modes:
 *   --version
 *   --validate-name NAME
 *   --resolve-repo ROOT NAME
 *   --validate-path PATH
 *   --config
 *   --check-upload COUNT TOTAL_BYTES [SIZE,...]
 *   --upload-message COUNT [MESSAGE]
 *   --git-args CMD [ARG...]
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-core.h"
#include "td-tmgit.h"

static int cmd_validate_name(const char *name) {
  char out[TD_TMGIT_NAME_MAX + 1];
  int rc = td_tmgit_validate_name(name, out, sizeof(out));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: invalid repository name\n");
    return 3;
  }
  printf("ok=1\n");
  printf("name=%s\n", out);
  return 0;
}

static int cmd_resolve_repo(const char *root, const char *name) {
  char out[TD_TMGIT_PATH_MAX];
  int rc = td_tmgit_resolve_repo(root, name, out, sizeof(out));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: invalid repository path\n");
    return 3;
  }
  printf("ok=1\n");
  printf("path=%s\n", out);
  return 0;
}

static int cmd_validate_path(const char *path) {
  if (td_tmgit_validate_path(path) != TD_OK) {
    printf("valid=0\n");
    return 3;
  }
  printf("valid=1\n");
  return 0;
}

static int cmd_config(void) {
  td_tmgit_config cfg;
  td_tmgit_config_defaults(&cfg);
  printf("port=%u\n", cfg.port);
  printf("host=%s\n", cfg.host);
  printf("maxFileMB=%u\n", cfg.max_file_mb);
  printf("maxTotalMB=%u\n", cfg.max_total_mb);
  printf("maxReleaseAssetGB=%u\n", cfg.max_release_asset_gb);
  printf("maxFiles=%u\n", cfg.max_files);
  printf("maxMessageLength=%u\n", cfg.max_message_length);
  printf("gitTimeoutMs=%u\n", cfg.git_timeout_ms);
  printf("repoNamePattern=%s\n", cfg.repo_name_pattern);
  printf("commitName=%s\n", cfg.commit_name);
  printf("commitEmail=%s\n", cfg.commit_email);
  return 0;
}

static int cmd_check_upload(int argc, char **argv) {
  if (argc < 4) {
    fprintf(stderr, "td-tmgit: --check-upload needs COUNT TOTAL [SIZE,...]\n");
    return 3;
  }
  td_tmgit_config cfg;
  td_tmgit_config_defaults(&cfg);
  size_t count = (size_t)strtoull(argv[2], NULL, 10);
  unsigned long long total = strtoull(argv[3], NULL, 10);
  unsigned long long sizes[64];
  size_t n = 0;
  if (argc > 4 && argv[4][0] != '\0') {
    char *p = argv[4];
    while (*p != '\0' && n < 64) {
      char *end = NULL;
      unsigned long long v = strtoull(p, &end, 10);
      if (end == p) {
        break;
      }
      sizes[n++] = v;
      if (*end != ',') {
        break;
      }
      p = end + 1;
    }
  }
  int rc = td_tmgit_check_upload(&cfg, count, total, n > 0 ? sizes : NULL);
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: upload rejected\n");
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

static int cmd_upload_message(int argc, char **argv) {
  if (argc < 3) {
    return 3;
  }
  size_t count = (size_t)strtoull(argv[2], NULL, 10);
  const char *msg = argc > 3 ? argv[3] : NULL;
  char out[4096];
  int rc = td_tmgit_upload_message(msg, count, 1000, out, sizeof(out));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: message rejected\n");
    return 3;
  }
  printf("message=%s\n", out);
  return 0;
}

static int print_args(const td_tmgit_argv *args) {
  printf("argv=%zu\n", args->argc);
  for (size_t i = 0; i < args->argc; i++) {
    printf("arg%zu=%s\n", i, args->argv[i]);
  }
  return 0;
}

static int cmd_git_args(int argc, char **argv) {
  if (argc < 3) {
    return 3;
  }
  td_tmgit_argv args;
  memset(&args, 0, sizeof(args));
  const char *cmd = argv[2];
  int rc = TD_ERR_INVALID;
  if (strcmp(cmd, "init") == 0) {
    rc = td_tmgit_args_init(&args);
  } else if (strcmp(cmd, "status") == 0) {
    rc = td_tmgit_args_status(&args);
  } else if (strcmp(cmd, "add") == 0) {
    rc = td_tmgit_args_add(&args);
  } else if (strcmp(cmd, "commit") == 0) {
    rc = td_tmgit_args_commit(&args);
  } else if (strcmp(cmd, "log") == 0 && argc >= 5) {
    rc = td_tmgit_args_log(&args, (unsigned)strtoul(argv[3], NULL, 10),
                           (unsigned)strtoul(argv[4], NULL, 10));
  } else if (strcmp(cmd, "rev-parse") == 0 && argc >= 4) {
    rc = td_tmgit_args_rev_parse(&args, argv[3]);
  } else if (strcmp(cmd, "tag-create") == 0 && argc >= 5) {
    rc = td_tmgit_args_tag_create(&args, argv[3], argv[4]);
  } else if (strcmp(cmd, "tag-delete") == 0 && argc >= 4) {
    rc = td_tmgit_args_tag_delete(&args, argv[3]);
  } else if (strcmp(cmd, "archive") == 0 && argc >= 6) {
    rc = td_tmgit_args_archive(&args, argv[3], argv[4], argv[5]);
  }
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: bad git args request\n");
    return 3;
  }
  return print_args(&args);
}

static int cmd_repo_is(const char *dir) {
  printf("repo=%d\n", td_tmgit_is_repo(dir));
  return 0;
}

static int cmd_repo_init(const char *dir) {
  char err[1024];
  int rc = td_tmgit_init_repo(dir, err, sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: init failed (%d): %s\n", rc, err);
    return 3;
  }
  printf("repo=1\n");
  return 0;
}

static int cmd_repo_add(const char *dir) {
  char err[1024];
  int rc = td_tmgit_add_all(dir, err, sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: add failed (%d): %s\n", rc, err);
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

static int cmd_repo_commit(const char *dir, const char *message) {
  char err[1024];
  int rc = td_tmgit_commit(dir, message, err, sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: commit failed (%d): %s\n", rc, err);
    return 3;
  }
  printf("ok=1\n");
  return 0;
}

static int cmd_repo_files(const char *dir) {
  td_tmgit_file files[64];
  size_t count = 0;
  char err[1024];
  int rc = td_tmgit_head_files(dir, files, 64, &count, err, sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: file listing failed (%d): %s\n", rc, err);
    return 3;
  }
  printf("files=%zu\n", count);
  for (size_t i = 0; i < count && i < 64; i++) {
    printf("file path=%s size=%llu sha=%s\n", files[i].path, files[i].size,
           files[i].sha);
  }
  return 0;
}

static int cmd_repo_create(const char *root, const char *name) {
  char path[TD_TMGIT_PATH_MAX];
  char err[1024];
  int rc = td_tmgit_create_repo(root, name, path, sizeof(path), err,
                                sizeof(err));
  if (rc != TD_OK) {
    fprintf(stderr, "td-tmgit: create failed (%d): %s\n", rc, err);
    return 3;
  }
  printf("path=%s\n", path);
  return 0;
}

static int cmd_serve(const char *dir, const char *port_text) {
  char *end = NULL;
  unsigned long port = strtoul(port_text, &end, 10);
  if (end == port_text || *end != '\0' || port > 65535) {
    fprintf(stderr, "td-tmgit: bad port\n");
    return 3;
  }
  unsigned bound = 0;
  int fd = td_tmgit_http_open(dir, (unsigned)port, &bound);
  if (fd < 0) {
    fprintf(stderr, "td-tmgit: cannot bind 127.0.0.1:%lu\n", port);
    return 3;
  }
  printf("listening=%u\n", bound);
  fflush(stdout);
  int rc = td_tmgit_http_run(fd, dir);
  close(fd);
  return rc == TD_OK ? 0 : 3;
}

int main(int argc, char **argv) {
  (void)td_core_module_info();

  if (argc >= 2 && strcmp(argv[1], "--version") == 0) {
    printf("td-tmgit %s\n", TD_MODULE_VERSION);
    return 0;
  }
  if (argc >= 3 && strcmp(argv[1], "--validate-name") == 0) {
    return cmd_validate_name(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--resolve-repo") == 0) {
    return cmd_resolve_repo(argv[2], argv[3]);
  }
  if (argc >= 3 && strcmp(argv[1], "--validate-path") == 0) {
    return cmd_validate_path(argv[2]);
  }
  if (argc >= 2 && strcmp(argv[1], "--config") == 0) {
    return cmd_config();
  }
  if (argc >= 4 && strcmp(argv[1], "--check-upload") == 0) {
    return cmd_check_upload(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--upload-message") == 0) {
    return cmd_upload_message(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--git-args") == 0) {
    return cmd_git_args(argc, argv);
  }
  if (argc >= 3 && strcmp(argv[1], "--repo-is") == 0) {
    return cmd_repo_is(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--repo-init") == 0) {
    return cmd_repo_init(argv[2]);
  }
  if (argc >= 3 && strcmp(argv[1], "--repo-add") == 0) {
    return cmd_repo_add(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--repo-commit") == 0) {
    return cmd_repo_commit(argv[2], argv[3]);
  }
  if (argc >= 3 && strcmp(argv[1], "--repo-files") == 0) {
    return cmd_repo_files(argv[2]);
  }
  if (argc >= 4 && strcmp(argv[1], "--repo-create") == 0) {
    return cmd_repo_create(argv[2], argv[3]);
  }
  if (argc >= 4 && strcmp(argv[1], "--serve") == 0) {
    return cmd_serve(argv[2], argv[3]);
  }
  printf("td-tmgit %s: stub (models available via --validate-name/"
         "--resolve-repo/--validate-path/--config/--check-upload/"
         "--upload-message/--git-args)\n",
         TD_MODULE_VERSION);
  return 0;
}