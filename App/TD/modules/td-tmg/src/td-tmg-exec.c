/* td-tmg-exec.c — run a project's TME build (build.js runBuild → native).
 *
 * The reference spawns `<tme> build` with cwd = project path and captures
 * stdout/stderr. This port keeps the same contract but:
 *   - no shell, fixed argv (`<cli> build`) and a fixed minimal environment;
 *   - stdout and stderr are drained together with poll(2), so a chatty build
 *     cannot deadlock on a full pipe;
 *   - each stream is captured up to 64 KiB (totals still count everything);
 *   - the child gets PR_SET_NO_NEW_PRIVS and a 300 s alarm.
 */
#include "td-tmg.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TD_TMG_BUILD_TIMEOUT 300

static void set_err(char *err, size_t cap, const char *fmt, ...) {
  if (err == NULL || cap == 0) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, cap, fmt, ap);
  va_end(ap);
}

void td_tmg_build_result_free(td_tmg_build_result *r) {
  if (r == NULL) {
    return;
  }
  free(r->stdout_text);
  free(r->stderr_text);
  memset(r, 0, sizeof(*r));
}

/* Candidate 0..3 that exists and is not a directory. */
int td_tmg_find_tme_cli(const char *project_path, char *out, size_t cap) {
  if (project_path == NULL || out == NULL || cap == 0 ||
      project_path[0] != '/') {
    return TD_ERR_INVALID;
  }
  char path[TD_TMG_CLI_MAX];
  for (int i = 0; i < 4; i++) {
    if (td_tmg_tme_path(project_path, i, path, sizeof(path)) != TD_OK) {
      continue;
    }
    struct stat st;
    if (stat(path, &st) == 0 && !S_ISDIR(st.st_mode)) {
      if (strlen(path) >= cap) {
        return TD_ERR_NOMEM;
      }
      memcpy(out, path, strlen(path) + 1);
      return TD_OK;
    }
  }
  return TD_ERR_NOTFOUND;
}

/* Append up to `cap`, always tracking the total. */
static void drain(char *buf, size_t cap, size_t *used, size_t *total,
                  const char *chunk, size_t chunk_len) {
  if (chunk_len == 0) {
    return;
  }
  *total += chunk_len;
  if (*used < cap) {
    size_t room = cap - *used;
    size_t take = chunk_len < room ? chunk_len : room;
    memcpy(buf + *used, chunk, take);
    *used += take;
    buf[*used] = '\0';
  }
}

int td_tmg_build_run(const char *project_path, td_tmg_build_result *result,
                     char *err, size_t errcap) {
  if (project_path == NULL || result == NULL || project_path[0] != '/' ||
      strlen(project_path) >= TD_TMG_CLI_MAX) {
    set_err(err, errcap, "invalid project path");
    return TD_ERR_INVALID;
  }
  struct stat pst;
  if (stat(project_path, &pst) != 0 || !S_ISDIR(pst.st_mode)) {
    set_err(err, errcap, "project path is not a directory");
    return TD_ERR_INVALID;
  }
  memset(result, 0, sizeof(*result));
  static char *const envp[] = {"PATH=/usr/local/bin:/usr/bin:/bin:/usr/sbin:"
                               "/sbin",
                               "LC_ALL=C", "LANG=C", NULL};
  char cli[TD_TMG_CLI_MAX];
  int found = td_tmg_find_tme_cli(project_path, cli, sizeof(cli));
  if (found == TD_ERR_INVALID) {
    set_err(err, errcap, "invalid project path");
    return found;
  }
  if (found != TD_OK) {
    set_err(err, errcap,
            "TME CLI not found. Make sure the project has TME installed.");
    return TD_ERR_NOTFOUND;
  }
  memcpy(result->cli, cli, strlen(cli) + 1);

  int out_pipe[2];
  int err_pipe[2];
  int exec_pipe[2];
  if (pipe(out_pipe) != 0 || pipe(err_pipe) != 0) {
    set_err(err, errcap, "pipe failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (pipe2(exec_pipe, O_CLOEXEC) != 0) {
    close(out_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);
    set_err(err, errcap, "pipe failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(out_pipe[0]);
    close(out_pipe[1]);
    close(err_pipe[0]);
    close(err_pipe[1]);
    close(exec_pipe[0]);
    close(exec_pipe[1]);
    set_err(err, errcap, "fork failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (pid == 0) {
    close(out_pipe[0]);
    close(err_pipe[0]);
    close(exec_pipe[0]);
    if (chdir(project_path) != 0 || dup2(out_pipe[1], STDOUT_FILENO) < 0 ||
        dup2(err_pipe[1], STDERR_FILENO) < 0) {
      _exit(126);
    }
    close(out_pipe[1]);
    close(err_pipe[1]);
    (void)prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    alarm(TD_TMG_BUILD_TIMEOUT);
    char *av[3];
    av[0] = cli;
    av[1] = (char *)"build";
    av[2] = NULL;
    execve(cli, av, envp);
    int saved = errno;
    ssize_t ignored = write(exec_pipe[1], &saved, sizeof(saved));
    (void)ignored;
    _exit(127);
  }
  close(out_pipe[1]);
  close(err_pipe[1]);
  close(exec_pipe[1]);

  int exec_errno = 0;
  for (;;) {
    ssize_t r = read(exec_pipe[0], &exec_errno, sizeof(exec_errno));
    if (r < 0 && errno == EINTR) {
      continue;
    }
    if (r <= 0) {
      exec_errno = 0;
    }
    break;
  }
  close(exec_pipe[0]);
  if (exec_errno != 0) {
    close(out_pipe[0]);
    close(err_pipe[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    set_err(err, errcap, "cannot start %s: %s", cli, strerror(exec_errno));
    return TD_ERR_IO;
  }

  const size_t cap = TD_TMG_BUILD_OUTPUT_MAX;
  result->stdout_text = calloc(1, cap + 1);
  result->stderr_text = calloc(1, cap + 1);
  if (result->stdout_text == NULL || result->stderr_text == NULL) {
    close(out_pipe[0]);
    close(err_pipe[0]);
    int status = 0;
    while (waitpid(pid, &status, 0) < 0 && errno == EINTR) {
    }
    td_tmg_build_result_free(result);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  struct pollfd pfd[2];
  pfd[0].fd = out_pipe[0];
  pfd[0].events = POLLIN;
  pfd[0].revents = 0;
  pfd[1].fd = err_pipe[0];
  pfd[1].events = POLLIN;
  pfd[1].revents = 0;
  int open_fds = 2;
  int read_failed = 0;
  while (open_fds > 0) {
    int pr = poll(pfd, 2, -1);
    if (pr < 0) {
      if (errno == EINTR) {
        continue;
      }
      read_failed = 1;
      break;
    }
    for (int i = 0; i < 2; i++) {
      if (pfd[i].fd < 0) {
        continue;
      }
      if ((pfd[i].revents & (POLLIN | POLLHUP | POLLERR)) == 0) {
        continue;
      }
      char chunk[8192];
      ssize_t r = read(pfd[i].fd, chunk, sizeof(chunk));
      if (r < 0) {
        if (errno == EINTR || errno == EAGAIN) {
          continue;
        }
        read_failed = 1;
        close(pfd[i].fd);
        pfd[i].fd = -1;
        open_fds--;
        continue;
      }
      if (r == 0) {
        close(pfd[i].fd);
        pfd[i].fd = -1;
        open_fds--;
        continue;
      }
      if (i == 0) {
        drain(result->stdout_text, cap, &result->stdout_len,
              &result->stdout_total, chunk, (size_t)r);
      } else {
        drain(result->stderr_text, cap, &result->stderr_len,
              &result->stderr_total, chunk, (size_t)r);
      }
    }
  }
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      read_failed = 1;
      break;
    }
  }
  if (read_failed) {
    td_tmg_build_result_free(result);
    set_err(err, errcap, "reading build output failed");
    return TD_ERR_IO;
  }
  if (WIFEXITED(status)) {
    result->exit_code = WEXITSTATUS(status);
  } else if (WIFSIGNALED(status)) {
    result->exit_code = 128 + WTERMSIG(status);
  } else {
    result->exit_code = 128;
  }
  result->success = WIFEXITED(status) && result->exit_code == 0;
  return TD_OK;
}
