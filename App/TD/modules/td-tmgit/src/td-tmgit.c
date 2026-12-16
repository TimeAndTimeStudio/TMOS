/* td-tmgit.c — TMGit native core models (validation + git argv). */
#include "td-tmgit.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

static void copy_bounded(char *dst, size_t cap, const char *src) {
  if (cap == 0) {
    return;
  }
  size_t n = strlen(src);
  if (n >= cap) {
    n = cap - 1;
  }
  memcpy(dst, src, n);
  dst[n] = '\0';
}

static char *trim_in_place(char *s) {
  while (*s != '\0' && isspace((unsigned char)*s)) {
    s++;
  }
  size_t n = strlen(s);
  while (n > 0 && isspace((unsigned char)s[n - 1])) {
    s[--n] = '\0';
  }
  return s;
}

static int windows_reserved(const char *name) {
  static const char *reserved[] = {
      "con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4", "com5",
      "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3", "lpt4", "lpt5",
      "lpt6", "lpt7", "lpt8", "lpt9"};
  for (size_t i = 0; i < sizeof(reserved) / sizeof(reserved[0]); i++) {
    if (strcmp(name, reserved[i]) == 0) {
      return 1;
    }
  }
  return 0;
}

int td_tmgit_validate_name(const char *name, char *out, size_t cap) {
  if (name == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  char buf[TD_TMGIT_NAME_MAX + 1];
  size_t n = strlen(name);
  if (n >= sizeof(buf)) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, name, n + 1);
  char *value = trim_in_place(buf);
  size_t len = strlen(value);
  if (len < 1 || len > 64) {
    return TD_ERR_INVALID;
  }
  if (!(isalnum((unsigned char)value[0]) != 0)) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 1; i < len; i++) {
    char c = value[i];
    if (!(isalnum((unsigned char)c) || c == '.' || c == '_' || c == '-')) {
      return TD_ERR_INVALID;
    }
  }
  if (value[len - 1] == '.') {
    return TD_ERR_INVALID;
  }
  if (len >= 4) {
    char lower_tail[4];
    for (int i = 0; i < 4; i++) {
      lower_tail[i] = (char)tolower((unsigned char)value[len - 4 + i]);
    }
    if (memcmp(lower_tail, ".git", 4) == 0) {
      return TD_ERR_INVALID;
    }
  }
  char lower[TD_TMGIT_NAME_MAX + 1];
  for (size_t i = 0; i <= len; i++) {
    lower[i] = (char)tolower((unsigned char)value[i]);
  }
  if (windows_reserved(lower)) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)value[i];
    if (c < 0x20 || c > 0x7e) {
      return TD_ERR_INVALID;
    }
  }
  if (len >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, value, len + 1);
  return TD_OK;
}

/* Lexical path.relative(root, root/name) check. */
int td_tmgit_resolve_repo(const char *root, const char *name, char *out,
                          size_t cap) {
  if (root == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  char clean[TD_TMGIT_NAME_MAX + 1];
  int rc = td_tmgit_validate_name(name, clean, sizeof(clean));
  if (rc != TD_OK) {
    return rc;
  }
  size_t rl = strlen(root);
  while (rl > 1 && root[rl - 1] == '/') {
    rl--;
  }
  if (rl == 0) {
    return TD_ERR_INVALID;
  }
  int m = snprintf(out, cap, "%.*s/%s", (int)rl, root, clean);
  if (m < 0 || (size_t)m >= cap) {
    return TD_ERR_NOMEM;
  }
  /* The name cannot contain '/' and cannot be empty/./.., so the result is
   * always a direct child; verify the prefix anyway. */
  if (strncmp(out, root, rl) != 0 || out[rl] != '/') {
    out[0] = '\0';
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_tmgit_validate_path(const char *path) {
  if (path == NULL) {
    return TD_ERR_INVALID;
  }
  size_t len = strlen(path);
  if (len == 0 || len > TD_TMGIT_PATH_MAX) {
    return TD_ERR_INVALID;
  }
  if (path[0] == '/' || strchr(path, '\\') != NULL) {
    return TD_ERR_INVALID;
  }
  if (isalpha((unsigned char)path[0]) && len >= 2 && path[1] == ':') {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < len; i++) {
    unsigned char c = (unsigned char)path[i];
    if (c < 0x20 || c == 0x7f) {
      return TD_ERR_INVALID;
    }
  }
  size_t seg_start = 0;
  for (size_t i = 0; i <= len; i++) {
    if (i != len && path[i] != '/') {
      continue;
    }
    size_t seg_len = i - seg_start;
    if (seg_len == 0) {
      return TD_ERR_INVALID;
    }
    if (seg_len > 255) {
      return TD_ERR_INVALID;
    }
    if (seg_len == 1 && path[seg_start] == '.') {
      return TD_ERR_INVALID;
    }
    if (seg_len == 2 && path[seg_start] == '.' && path[seg_start + 1] == '.') {
      return TD_ERR_INVALID;
    }
    if (seg_len == 4) {
      char seg[5];
      for (int k = 0; k < 4; k++) {
        seg[k] = (char)tolower((unsigned char)path[seg_start + k]);
      }
      seg[4] = '\0';
      if (strcmp(seg, ".git") == 0) {
        return TD_ERR_INVALID;
      }
    }
    seg_start = i + 1;
  }
  return TD_OK;
}

void td_tmgit_config_defaults(td_tmgit_config *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->port = 8000;
  copy_bounded(out->host, sizeof(out->host), "127.0.0.1");
  out->max_file_mb = 100;
  out->max_total_mb = 500;
  out->max_release_asset_gb = 10;
  out->max_files = 5000;
  out->max_message_length = 1000;
  out->git_timeout_ms = 15u * 60u * 1000u;
  copy_bounded(out->repo_name_pattern, sizeof(out->repo_name_pattern),
               "^[A-Za-z0-9][A-Za-z0-9._-]{0,63}$");
  copy_bounded(out->commit_name, sizeof(out->commit_name), "TMGit");
  copy_bounded(out->commit_email, sizeof(out->commit_email), "tmgit@localhost");
}

int td_tmgit_check_upload(const td_tmgit_config *cfg, size_t file_count,
                          unsigned long long total_bytes,
                          const unsigned long long *file_bytes) {
  if (cfg == NULL) {
    return TD_ERR_INVALID;
  }
  if (file_count == 0 || file_count > cfg->max_files) {
    return TD_ERR_INVALID;
  }
  if (file_bytes != NULL) {
    unsigned long long max_file = (unsigned long long)cfg->max_file_mb * 1024ull *
                                  1024ull;
    for (size_t i = 0; i < file_count; i++) {
      if (file_bytes[i] > max_file) {
        return TD_ERR_INVALID;
      }
    }
  }
  unsigned long long max_total =
      (unsigned long long)cfg->max_total_mb * 1024ull * 1024ull;
  if (total_bytes > max_total) {
    return TD_ERR_INVALID;
  }
  return TD_OK;
}

int td_tmgit_upload_message(const char *message, size_t file_count,
                            unsigned max_length, char *out, size_t cap) {
  if (out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  char fallback[64];
  int m = snprintf(fallback, sizeof(fallback), "Upload: %zu file%s", file_count,
                   file_count == 1 ? "" : "s");
  if (m < 0 || (size_t)m >= sizeof(fallback)) {
    return TD_ERR_INVALID;
  }
  if (message == NULL) {
    copy_bounded(out, cap, fallback);
    return TD_OK;
  }
  char buf[4096];
  size_t o = 0;
  for (size_t i = 0; message[i] != '\0' && o + 1 < sizeof(buf); i++) {
    if (message[i] == '\r' && message[i + 1] == '\n') {
      continue;
    }
    buf[o++] = message[i];
  }
  buf[o] = '\0';
  char *value = trim_in_place(buf);
  size_t len = strlen(value);
  if (len > max_length) {
    return TD_ERR_INVALID;
  }
  if (len == 0) {
    copy_bounded(out, cap, fallback);
    return TD_OK;
  }
  if (len >= cap) {
    return TD_ERR_NOMEM;
  }
  memcpy(out, value, len + 1);
  return TD_OK;
}

static int arg_push(td_tmgit_argv *out, const char *arg) {
  if (out->argc >= TD_TMGIT_ARGV_MAX) {
    return TD_ERR_NOMEM;
  }
  size_t n = strlen(arg);
  if (n >= TD_TMGIT_ARG_MAX) {
    return TD_ERR_NOMEM;
  }
  memcpy(out->argv[out->argc], arg, n + 1);
  out->argc++;
  return TD_OK;
}

static int arg_pushf(td_tmgit_argv *out, const char *fmt, unsigned value) {
  char buf[TD_TMGIT_ARG_MAX];
  int n = snprintf(buf, sizeof(buf), fmt, value);
  if (n < 0 || (size_t)n >= sizeof(buf)) {
    return TD_ERR_NOMEM;
  }
  return arg_push(out, buf);
}

static int identity(td_tmgit_argv *out) {
  int rc = arg_push(out, "-c");
  if (rc == TD_OK) {
    rc = arg_push(out, "user.name=TMGit");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-c");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "user.email=tmgit@localhost");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-c");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "core.hooksPath=/dev/null");
  }
  return rc;
}

int td_tmgit_args_init(td_tmgit_argv *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  return arg_push(out, "init") == TD_OK && arg_push(out, "--initial-branch=main") ==
                                                  TD_OK
             ? TD_OK
             : TD_ERR_NOMEM;
}

int td_tmgit_args_status(td_tmgit_argv *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "status");
  if (rc == TD_OK) {
    rc = arg_push(out, "--porcelain=v1");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-z");
  }
  return rc;
}

int td_tmgit_args_add(td_tmgit_argv *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "add");
  if (rc == TD_OK) {
    rc = arg_push(out, "--force");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--pathspec-from-file=-");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--pathspec-file-nul");
  }
  return rc;
}

static int commit_args(td_tmgit_argv *out, int allow_empty) {
  out->argc = 0;
  int rc = identity(out);
  if (rc == TD_OK) {
    rc = arg_push(out, "commit");
  }
  if (rc == TD_OK && allow_empty) {
    rc = arg_push(out, "--allow-empty");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--no-verify");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-F");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-");
  }
  return rc;
}

int td_tmgit_args_commit(td_tmgit_argv *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  return commit_args(out, 0);
}

int td_tmgit_args_commit_empty(td_tmgit_argv *out) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  return commit_args(out, 1);
}

int td_tmgit_args_log(td_tmgit_argv *out, unsigned limit, unsigned skip) {
  if (out == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "log");
  if (rc == TD_OK) {
    rc = arg_push(out, "-n");
  }
  if (rc == TD_OK) {
    rc = arg_pushf(out, "%u", limit);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--skip");
  }
  if (rc == TD_OK) {
    rc = arg_pushf(out, "%u", skip);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--format=%H%x1f%h%x1f%an%x1f%aI%x1f%P%x1f%s%x1f"
                       "%(trailers:key=Reverted-To,valueonly,separator=%x2C)%x1e");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "HEAD");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--");
  }
  return rc;
}

int td_tmgit_args_rev_parse(td_tmgit_argv *out, const char *rev) {
  if (out == NULL || rev == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  char spec[TD_TMGIT_ARG_MAX];
  int n = snprintf(spec, sizeof(spec), "%s^{commit}", rev);
  if (n < 0 || (size_t)n >= sizeof(spec)) {
    return TD_ERR_NOMEM;
  }
  int rc = arg_push(out, "rev-parse");
  if (rc == TD_OK) {
    rc = arg_push(out, "--verify");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "--quiet");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, spec);
  }
  return rc;
}

int td_tmgit_args_tag_create(td_tmgit_argv *out, const char *tag,
                             const char *sha) {
  if (out == NULL || tag == NULL || sha == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = identity(out);
  if (rc == TD_OK) {
    rc = arg_push(out, "tag");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-a");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, tag);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, sha);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-F");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, "-");
  }
  return rc;
}

int td_tmgit_args_tag_delete(td_tmgit_argv *out, const char *tag) {
  if (out == NULL || tag == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "tag");
  if (rc == TD_OK) {
    rc = arg_push(out, "-d");
  }
  if (rc == TD_OK) {
    rc = arg_push(out, tag);
  }
  return rc;
}

int td_tmgit_args_archive(td_tmgit_argv *out, const char *format,
                          const char *prefix, const char *tree) {
  if (out == NULL || format == NULL || prefix == NULL || tree == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  char fmt[64];
  char pre[TD_TMGIT_ARG_MAX];
  int n = snprintf(fmt, sizeof(fmt), "--format=%s", format);
  if (n < 0 || (size_t)n >= sizeof(fmt)) {
    return TD_ERR_NOMEM;
  }
  n = snprintf(pre, sizeof(pre), "--prefix=%s/", prefix);
  if (n < 0 || (size_t)n >= sizeof(pre)) {
    return TD_ERR_NOMEM;
  }
  int rc = arg_push(out, "archive");
  if (rc == TD_OK) {
    rc = arg_push(out, fmt);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, pre);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, tree);
  }
  return rc;
}
/* ------------------------------------------------------------------ */
/* repository operations                                              */

int td_tmgit_args_config(td_tmgit_argv *out, const char *key,
                         const char *value) {
  if (out == NULL || key == NULL || value == NULL) {
    return TD_ERR_INVALID;
  }
  out->argc = 0;
  int rc = arg_push(out, "config");
  if (rc == TD_OK) {
    rc = arg_push(out, key);
  }
  if (rc == TD_OK) {
    rc = arg_push(out, value);
  }
  return rc;
}

int td_tmgit_is_repo(const char *dir) {
  if (dir == NULL || dir[0] == '\0') {
    return 0;
  }
  char path[TD_TMGIT_PATH_MAX + 8];
  int n = snprintf(path, sizeof(path), "%s/.git", dir);
  if (n < 0 || (size_t)n >= sizeof(path)) {
    return 0;
  }
  struct stat st;
  return stat(path, &st) == 0 && S_ISDIR(st.st_mode);
}

static long git_now_ms(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (long)ts.tv_sec * 1000L + ts.tv_nsec / 1000000L;
}

static void buf_append(char *buf, size_t cap, size_t *used, const char *data,
                       size_t len) {
  if (buf == NULL || cap == 0 || *used + 1 >= cap) {
    return;
  }
  size_t n = len;
  if (*used + n >= cap) {
    n = cap - 1 - *used;
  }
  memcpy(buf + *used, data, n);
  *used += n;
  buf[*used] = '\0';
}

int td_tmgit_run_git(const char *dir, const td_tmgit_argv *args,
                     const char *input, char *out, size_t outcap, char *err,
                     size_t errcap, int *exit_code, size_t *out_len) {
  if (args == NULL || args->argc == 0 || exit_code == NULL) {
    return TD_ERR_INVALID;
  }
  *exit_code = -1;
  if (out != NULL && outcap > 0) {
    out[0] = '\0';
  }
  if (out_len != NULL) {
    *out_len = 0;
  }
  if (err != NULL && errcap > 0) {
    err[0] = '\0';
  }

  int inpipe[2];
  int outpipe[2];
  int errpipe[2];
  if (pipe(inpipe) != 0) {
    return TD_ERR_IO;
  }
  if (pipe(outpipe) != 0) {
    close(inpipe[0]);
    close(inpipe[1]);
    return TD_ERR_IO;
  }
  if (pipe(errpipe) != 0) {
    close(inpipe[0]);
    close(inpipe[1]);
    close(outpipe[0]);
    close(outpipe[1]);
    return TD_ERR_IO;
  }

  pid_t pid = fork();
  if (pid < 0) {
    close(inpipe[0]);
    close(inpipe[1]);
    close(outpipe[0]);
    close(outpipe[1]);
    close(errpipe[0]);
    close(errpipe[1]);
    return TD_ERR_IO;
  }
  if (pid == 0) {
    dup2(inpipe[0], STDIN_FILENO);
    dup2(outpipe[1], STDOUT_FILENO);
    dup2(errpipe[1], STDERR_FILENO);
    close(inpipe[0]);
    close(inpipe[1]);
    close(outpipe[0]);
    close(outpipe[1]);
    close(errpipe[0]);
    close(errpipe[1]);
    if (dir != NULL && dir[0] != '\0' && chdir(dir) != 0) {
      _exit(127);
    }
    char *argv[TD_TMGIT_ARGV_MAX + 2];
    size_t argc = 0;
    argv[argc++] = (char *)"git";
    for (size_t i = 0; i < args->argc; i++) {
      argv[argc++] = (char *)args->argv[i];
    }
    argv[argc] = NULL;
    execvp("git", argv);
    _exit(127);
  }

  close(inpipe[0]);
  close(outpipe[1]);
  close(errpipe[1]);

  if (input != NULL && input[0] != '\0') {
    size_t len = strlen(input);
    size_t written = 0;
    while (written < len) {
      ssize_t w = write(inpipe[1], input + written, len - written);
      if (w <= 0) {
        break;
      }
      written += (size_t)w;
    }
  }
  close(inpipe[1]);

  long deadline = git_now_ms() + 30000;
  size_t out_used = 0;
  size_t err_used = 0;
  int out_fd = outpipe[0];
  int err_fd = errpipe[0];
  int status = 0;
  int reaped = 0;
  int killed = 0;

  while (!reaped && (out_fd >= 0 || err_fd >= 0)) {
    long left = deadline - git_now_ms();
    if (left < 0) {
      left = 0;
    }
    struct pollfd fds[2];
    int nfds = 0;
    if (out_fd >= 0) {
      fds[nfds].fd = out_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }
    if (err_fd >= 0) {
      fds[nfds].fd = err_fd;
      fds[nfds].events = POLLIN;
      fds[nfds].revents = 0;
      nfds++;
    }
    int pr = poll(fds, (nfds_t)nfds, (int)left);
    if (pr == 0) {
      kill(pid, SIGKILL);
      killed = 1;
      break;
    }
    if (pr < 0) {
      if (errno == EINTR) {
        continue;
      }
      break;
    }
    for (int i = 0; i < nfds; i++) {
      if (!(fds[i].revents & (POLLIN | POLLHUP))) {
        continue;
      }
      char buf[1024];
      ssize_t r = read(fds[i].fd, buf, sizeof(buf));
      if (r > 0) {
        if (fds[i].fd == out_fd) {
          buf_append(out, outcap, &out_used, buf, (size_t)r);
        } else {
          buf_append(err, errcap, &err_used, buf, (size_t)r);
        }
      } else if (r == 0) {
        if (fds[i].fd == out_fd) {
          close(out_fd);
          out_fd = -1;
        } else {
          close(err_fd);
          err_fd = -1;
        }
      }
    }
    pid_t w = waitpid(pid, &status, WNOHANG);
    if (w == pid) {
      reaped = 1;
    }
  }

  if (out_fd >= 0) {
    char buf[1024];
    ssize_t r;
    while ((r = read(out_fd, buf, sizeof(buf))) > 0) {
      buf_append(out, outcap, &out_used, buf, (size_t)r);
    }
    close(out_fd);
  }
  if (err_fd >= 0) {
    char buf[1024];
    ssize_t r;
    while ((r = read(err_fd, buf, sizeof(buf))) > 0) {
      buf_append(err, errcap, &err_used, buf, (size_t)r);
    }
    close(err_fd);
  }
  if (!reaped) {
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
  }
  if (out_len != NULL) {
    *out_len = out_used;
  }
  if (WIFEXITED(status)) {
    *exit_code = WEXITSTATUS(status);
  } else {
    *exit_code = killed ? -1 : 128;
  }
  return TD_OK;
}

static int mkdir_p(const char *path) {
  char buf[TD_TMGIT_PATH_MAX];
  size_t n = strlen(path);
  if (n == 0 || n >= sizeof(buf)) {
    return TD_ERR_INVALID;
  }
  memcpy(buf, path, n + 1);
  for (size_t i = 1; i < n; i++) {
    if (buf[i] != '/') {
      continue;
    }
    buf[i] = '\0';
    if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
      return TD_ERR_IO;
    }
    buf[i] = '/';
  }
  if (mkdir(buf, 0755) != 0 && errno != EEXIST) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int remove_tree(const char *path) {
  DIR *d = opendir(path);
  if (d == NULL) {
    return errno == ENOENT ? TD_OK : TD_ERR_IO;
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (strcmp(ent->d_name, ".") == 0 || strcmp(ent->d_name, "..") == 0) {
      continue;
    }
    char child[TD_TMGIT_PATH_MAX];
    int n = snprintf(child, sizeof(child), "%s/%s", path, ent->d_name);
    if (n < 0 || (size_t)n >= sizeof(child)) {
      continue;
    }
    struct stat st;
    if (lstat(child, &st) != 0) {
      continue;
    }
    if (S_ISDIR(st.st_mode)) {
      remove_tree(child);
    } else {
      unlink(child);
    }
  }
  closedir(d);
  return rmdir(path) == 0 ? TD_OK : TD_ERR_IO;
}

int td_tmgit_init_repo(const char *dir, char *err, size_t errcap) {
  if (dir == NULL || dir[0] == '\0') {
    return TD_ERR_INVALID;
  }
  int rc = mkdir_p(dir);
  if (rc != TD_OK) {
    return rc;
  }
  td_tmgit_argv args;
  int code = -1;
  char out[256];
  rc = td_tmgit_args_init(&args);
  if (rc != TD_OK ||
      td_tmgit_run_git(dir, &args, NULL, out, sizeof(out), err, errcap,
                       &code, NULL) != TD_OK ||
      code != 0) {
    return TD_ERR_IO;
  }
  rc = td_tmgit_args_config(&args, "core.autocrlf", "false");
  if (rc != TD_OK ||
      td_tmgit_run_git(dir, &args, NULL, out, sizeof(out), err, errcap,
                       &code, NULL) != TD_OK ||
      code != 0) {
    return TD_ERR_IO;
  }
  char hooks[TD_TMGIT_PATH_MAX + 8];
  int n = snprintf(hooks, sizeof(hooks), "%s/.git/hooks", dir);
  if (n > 0 && (size_t)n < sizeof(hooks)) {
    remove_tree(hooks);
  }
  return TD_OK;
}

static int args_add_all(td_tmgit_argv *out) {
  out->argc = 0;
  int rc = arg_push(out, "add");
  if (rc == TD_OK) {
    rc = arg_push(out, "-A");
  }
  return rc;
}

int td_tmgit_add_all(const char *dir, char *err, size_t errcap) {
  if (dir == NULL || !td_tmgit_is_repo(dir)) {
    return TD_ERR_NOTFOUND;
  }
  td_tmgit_argv args;
  int code = -1;
  args.argc = 0;
  if (args_add_all(&args) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  char out[256];
  if (td_tmgit_run_git(dir, &args, NULL, out, sizeof(out), err, errcap,
                       &code, NULL) != TD_OK ||
      code != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmgit_commit(const char *dir, const char *message, char *err,
                    size_t errcap) {
  if (dir == NULL || message == NULL || !td_tmgit_is_repo(dir)) {
    return TD_ERR_NOTFOUND;
  }
  td_tmgit_argv args;
  int rc = td_tmgit_args_commit(&args);
  if (rc != TD_OK) {
    return rc;
  }
  int code = -1;
  char out[256];
  if (td_tmgit_run_git(dir, &args, message, out, sizeof(out), err, errcap,
                       &code, NULL) != TD_OK ||
      code != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

static int is_hex_sha(const char *s, size_t n) {
  if (n != 40) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    char c = s[i];
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f'))) {
      return 0;
    }
  }
  return 1;
}

int td_tmgit_head_files(const char *dir, td_tmgit_file *out, size_t max,
                        size_t *count, char *err, size_t errcap) {
  if (dir == NULL || count == NULL || (out == NULL && max > 0)) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  if (!td_tmgit_is_repo(dir)) {
    return TD_ERR_NOTFOUND;
  }
  td_tmgit_argv args;
  args.argc = 0;
  const char *parts[] = {"ls-tree", "-r", "-l", "-z", "HEAD"};
  for (size_t i = 0; i < sizeof(parts) / sizeof(parts[0]); i++) {
    if (arg_push(&args, parts[i]) != TD_OK) {
      return TD_ERR_NOMEM;
    }
  }
  size_t cap = 512 * 1024;
  char *raw = malloc(cap);
  if (raw == NULL) {
    return TD_ERR_NOMEM;
  }
  int code = -1;
  size_t len = 0;
  int rc =
      td_tmgit_run_git(dir, &args, NULL, raw, cap, err, errcap, &code, &len);
  if (rc != TD_OK || code != 0) {
    free(raw);
    return TD_ERR_IO;
  }

  size_t pos = 0;
  while (pos < len) {
    const char *rec = raw + pos;
    size_t rec_len = strlen(rec);
    const char *tab = memchr(rec, '\t', rec_len);
    if (tab != NULL) {
      char meta[256];
      size_t meta_len = (size_t)(tab - rec);
      if (meta_len >= sizeof(meta)) {
        meta_len = sizeof(meta) - 1;
      }
      memcpy(meta, rec, meta_len);
      meta[meta_len] = '\0';
      char type[16];
      char sha[41];
      unsigned long long size = 0;
      if (sscanf(meta, "%*s %15s %40s %llu", type, sha, &size) == 3 &&
          strcmp(type, "blob") == 0 && is_hex_sha(sha, 40)) {
        if (*count < max) {
          td_tmgit_file *f = &out[*count];
          memset(f, 0, sizeof(*f));
          copy_bounded(f->path, sizeof(f->path), tab + 1);
          copy_bounded(f->sha, sizeof(f->sha), sha);
          f->size = size;
        }
        (*count)++;
      }
    }
    pos += rec_len + 1;
  }
  free(raw);
  return TD_OK;
}

int td_tmgit_create_repo(const char *root, const char *name, char *out,
                         size_t cap, char *err, size_t errcap) {
  if (root == NULL || out == NULL || cap == 0) {
    return TD_ERR_INVALID;
  }
  int rc = td_tmgit_resolve_repo(root, name, out, cap);
  if (rc != TD_OK) {
    return rc;
  }
  rc = td_tmgit_init_repo(out, err, errcap);
  if (rc != TD_OK) {
    return rc;
  }
  td_tmgit_argv empty;
  int code = -1;
  char log[256];
  if (td_tmgit_args_commit_empty(&empty) != TD_OK ||
      td_tmgit_run_git(out, &empty, "Initial commit", log, sizeof(log), err,
                       errcap, &code, NULL) != TD_OK ||
      code != 0) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

/* ------------------------------------------------------------------ */
/* summaries / history / file writes                                  */

static int parse_count(const char *text, unsigned *out) {
  const char *p = text;
  while (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t') {
    p++;
  }
  if (!isdigit((unsigned char)*p)) {
    return TD_ERR_INVALID;
  }
  unsigned long v = strtoul(p, NULL, 10);
  *out = (unsigned)v;
  return TD_OK;
}

/* Split a commit record (FIELD_SEP 0x1f) into the six fields. */
static int parse_commit_record(const char *rec, td_tmgit_commit_record *out) {
  memset(out, 0, sizeof(*out));
  const char *fields[6];
  size_t lens[6];
  const char *p = rec;
  for (int i = 0; i < 6; i++) {
    fields[i] = p;
    const char *sep = strchr(p, '\x1f');
    if (sep == NULL) {
      lens[i] = strlen(p);
      p += lens[i];
    } else {
      lens[i] = (size_t)(sep - p);
      p = sep + 1;
    }
  }
  char *const dest[6] = {out->hash, out->short_hash, out->author, out->date,
                         out->parents, out->subject};
  const size_t caps[6] = {sizeof(out->hash), sizeof(out->short_hash),
                          sizeof(out->author), sizeof(out->date),
                          sizeof(out->parents), sizeof(out->subject)};
  for (int i = 0; i < 6; i++) {
    size_t n = lens[i];
    if (n >= caps[i]) {
      n = caps[i] - 1;
    }
    memcpy(dest[i], fields[i], n);
    dest[i][n] = '\0';
  }
  return is_hex_sha(out->hash, strlen(out->hash)) ? TD_OK : TD_ERR_INVALID;
}

int td_tmgit_repo_summary(const char *data_dir, const char *name,
                          td_tmgit_repo *out, char *err,
                          size_t errcap) {
  if (data_dir == NULL || name == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  memset(out, 0, sizeof(*out));
  char root[TD_TMGIT_PATH_MAX];
  int n = snprintf(root, sizeof(root), "%s/repos", data_dir);
  if (n < 0 || (size_t)n >= sizeof(root)) {
    return TD_ERR_NOMEM;
  }
  char dir[TD_TMGIT_PATH_MAX];
  int rc = td_tmgit_resolve_repo(root, name, dir, sizeof(dir));
  if (rc != TD_OK) {
    return rc;
  }
  if (!td_tmgit_is_repo(dir)) {
    return TD_ERR_NOTFOUND;
  }
  copy_bounded(out->name, sizeof(out->name), name);

  td_tmgit_argv args;
  args.argc = 0;
  if (arg_push(&args, "rev-list") != TD_OK ||
      arg_push(&args, "--count") != TD_OK ||
      arg_push(&args, "HEAD") != TD_OK) {
    return TD_ERR_NOMEM;
  }
  char text[256];
  int code = -1;
  if (td_tmgit_run_git(dir, &args, NULL, text, sizeof(text), err, errcap,
                       &code, NULL) != TD_OK ||
      code != 0) {
    /* An unborn HEAD is an empty repository. */
    out->commits = 0;
    out->has_last = 0;
    return TD_OK;
  }
  unsigned commits = 0;
  if (parse_count(text, &commits) == TD_OK) {
    out->commits = commits;
  }

  if (td_tmgit_args_log(&args, 1, 0) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  size_t len = 0;
  if (td_tmgit_run_git(dir, &args, NULL, text, sizeof(text), err, errcap,
                       &code, &len) == TD_OK &&
      code == 0 && len > 0) {
    td_tmgit_commit_record c;
    if (parse_commit_record(text, &c) == TD_OK) {
      out->has_last = 1;
      copy_bounded(out->hash, sizeof(out->hash), c.hash);
      copy_bounded(out->short_hash, sizeof(out->short_hash), c.short_hash);
      copy_bounded(out->subject, sizeof(out->subject), c.subject);
      copy_bounded(out->date, sizeof(out->date), c.date);
    }
  }
  return TD_OK;
}

static int cmp_summary(const void *a, const void *b) {
  const td_tmgit_repo *aa = a;
  const td_tmgit_repo *bb = b;
  return strcmp(aa->name, bb->name);
}

int td_tmgit_list_repos(const char *data_dir, td_tmgit_repo *out,
                        size_t max, size_t *count, char *err, size_t errcap) {
  if (data_dir == NULL || count == NULL || (out == NULL && max > 0)) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  char root[TD_TMGIT_PATH_MAX];
  int n = snprintf(root, sizeof(root), "%s/repos", data_dir);
  if (n < 0 || (size_t)n >= sizeof(root)) {
    return TD_ERR_NOMEM;
  }
  DIR *d = opendir(root);
  if (d == NULL) {
    return TD_OK; /* no repositories yet */
  }
  struct dirent *ent;
  while ((ent = readdir(d)) != NULL) {
    if (ent->d_name[0] == '.') {
      continue;
    }
    if (*count >= max) {
      break;
    }
    td_tmgit_repo summary;
    if (td_tmgit_repo_summary(data_dir, ent->d_name, &summary, err, errcap) ==
        TD_OK) {
      out[(*count)++] = summary;
    }
  }
  closedir(d);
  qsort(out, *count, sizeof(*out), cmp_summary);
  return TD_OK;
}

int td_tmgit_history(const char *dir, unsigned limit, unsigned skip,
                     td_tmgit_commit_record *out, size_t max, size_t *count, char *err,
                     size_t errcap) {
  if (dir == NULL || count == NULL || (out == NULL && max > 0)) {
    return TD_ERR_INVALID;
  }
  *count = 0;
  if (!td_tmgit_is_repo(dir)) {
    return TD_ERR_NOTFOUND;
  }
  td_tmgit_argv args;
  if (td_tmgit_args_log(&args, limit, skip) != TD_OK) {
    return TD_ERR_NOMEM;
  }
  size_t cap = 1024 * 1024;
  char *raw = malloc(cap);
  if (raw == NULL) {
    return TD_ERR_NOMEM;
  }
  int code = -1;
  size_t len = 0;
  int rc = td_tmgit_run_git(dir, &args, NULL, raw, cap, err, errcap, &code,
                            &len);
  if (rc != TD_OK || code != 0) {
    free(raw);
    return TD_ERR_IO;
  }
  size_t pos = 0;
  while (pos < len) {
    const char *rec = raw + pos;
    size_t rec_len = strlen(rec);
    if (rec_len > 0 && *count < max) {
      td_tmgit_commit_record c;
      if (parse_commit_record(rec, &c) == TD_OK) {
        out[(*count)++] = c;
      }
    }
    pos += rec_len + 1;
  }
  free(raw);
  return TD_OK;
}

static int has_symlink_parent(const char *repo_dir, const char *rel) {
  char path[TD_TMGIT_PATH_MAX];
  size_t rl = strlen(repo_dir);
  if (rl >= sizeof(path)) {
    return 1;
  }
  memcpy(path, repo_dir, rl + 1);
  const char *p = rel;
  while (*p != '\0') {
    const char *seg = p;
    while (*p != '\0' && *p != '/') {
      p++;
    }
    size_t n = (size_t)(p - seg);
    if (*p == '\0') {
      break; /* final component may not exist yet */
    }
    if (rl + 1 + n + 1 >= sizeof(path)) {
      return 1;
    }
    path[rl] = '/';
    memcpy(path + rl + 1, seg, n);
    path[rl + 1 + n] = '\0';
    struct stat st;
    if (lstat(path, &st) == 0) {
      if (S_ISLNK(st.st_mode)) {
        return 1;
      }
      if (!S_ISDIR(st.st_mode)) {
        return 1;
      }
    }
    if (*p == '/') {
      p++;
    }
  }
  return 0;
}

int td_tmgit_write_file(const char *repo_dir, const char *rel, const char *data,
                        size_t len, char *err, size_t errcap) {
  if (repo_dir == NULL || rel == NULL || data == NULL) {
    return TD_ERR_INVALID;
  }
  if (td_tmgit_validate_path(rel) != TD_OK) {
    return TD_ERR_INVALID;
  }
  if (has_symlink_parent(repo_dir, rel)) {
    return TD_ERR_INVALID;
  }
  char path[TD_TMGIT_PATH_MAX];
  int n = snprintf(path, sizeof(path), "%s/%s", repo_dir, rel);
  if (n < 0 || (size_t)n >= sizeof(path)) {
    return TD_ERR_NOMEM;
  }
  /* Create parent directories (rel has no leading slash). */
  char dirs[TD_TMGIT_PATH_MAX];
  memcpy(dirs, path, strlen(path) + 1);
  for (size_t i = strlen(repo_dir) + 1; dirs[i] != '\0'; i++) {
    if (dirs[i] != '/') {
      continue;
    }
    dirs[i] = '\0';
    if (mkdir(dirs, 0755) != 0 && errno != EEXIST) {
      return TD_ERR_IO;
    }
    dirs[i] = '/';
  }
  int fd = open(path, O_WRONLY | O_CREAT | O_TRUNC, 0644);
  if (fd < 0) {
    return TD_ERR_IO;
  }
  size_t written = 0;
  while (written < len) {
    ssize_t w = write(fd, data + written, len - written);
    if (w <= 0) {
      close(fd);
      return TD_ERR_IO;
    }
    written += (size_t)w;
  }
  close(fd);
  (void)err;
  (void)errcap;
  return TD_OK;
}
