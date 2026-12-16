/* td-session-run.c — start/stop the session components (phase M6).
 *
 * The plan lists what runs; this drives it for real: each component is a
 * detached `/bin/sh -c <exec>` child with the plan's environment exported
 * (XDG_CURRENT_DESKTOP=TD and friends), started in plan order and stopped in
 * reverse order with SIGTERM then SIGKILL.  Required components are validated
 * before anything starts, so a bad plan never leaves a half session behind.
 */
#include "td-core.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

#include "td-error.h"

#define TD_SESSION_RUN_MAX 16

struct td_session_run {
  const td_session_plan *plan; /* not owned */
  pid_t pid[TD_SESSION_RUN_MAX];
  int running[TD_SESSION_RUN_MAX];
  uint32_t count;
};

/* Plain path / PATH lookup of the first word, like td_apps_spawn().  Shell
 * syntax is left to /bin/sh. */
static int exec_exists(const char *exec) {
  char tok[256];
  size_t n = 0;
  while (exec[n] != '\0' && exec[n] != ' ' && exec[n] != '\t') {
    if (n + 1 >= sizeof(tok)) {
      return 1;
    }
    tok[n] = exec[n];
    n++;
  }
  tok[n] = '\0';
  if (n == 0) {
    return 0;
  }
  if (strpbrk(tok, "\"'$`;&|<>(){}*?[]~\\") != NULL) {
    return 1;
  }
  if (strchr(tok, '/') != NULL) {
    return access(tok, X_OK) == 0;
  }
  const char *path = getenv("PATH");
  if (path == NULL || path[0] == '\0') {
    path = "/usr/local/bin:/usr/bin:/bin";
  }
  const char *p = path;
  while (*p != '\0') {
    const char *end = strchr(p, ':');
    size_t len = end != NULL ? (size_t)(end - p) : strlen(p);
    char full[512];
    if (len > 0 && len + n + 2 < sizeof(full)) {
      memcpy(full, p, len);
      full[len] = '/';
      memcpy(full + len + 1, tok, n + 1);
      if (access(full, X_OK) == 0) {
        return 1;
      }
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return 0;
}

td_session_run *td_session_run_create(const td_session_plan *plan) {
  if (plan == NULL) {
    return NULL;
  }
  td_session_run *run = calloc(1, sizeof(*run));
  if (run != NULL) {
    run->plan = plan;
  }
  return run;
}

void td_session_run_destroy(td_session_run *run) { free(run); }

static int start_components(td_session_run *run, const char *ready_path,
                            int timeout_ms) {
  if (run == NULL) {
    return TD_ERR_INVALID;
  }
  if (run->count > 0) {
    return TD_ERR_BUSY;
  }
  uint32_t total = td_session_plan_count(run->plan);
  if (total > TD_SESSION_RUN_MAX) {
    total = TD_SESSION_RUN_MAX;
  }
  /* Validate required components first: nothing starts on a broken plan. */
  for (uint32_t i = 0; i < total; i++) {
    const char *exec = td_session_plan_exec_at(run->plan, i);
    if (exec != NULL && td_session_plan_required_at(run->plan, i) == 1 &&
        !exec_exists(exec)) {
      return TD_ERR_NOTFOUND;
    }
  }
  for (uint32_t i = 0; i < total; i++) {
    const char *name = td_session_plan_name_at(run->plan, i);
    const char *exec = td_session_plan_exec_at(run->plan, i);
    int required = td_session_plan_required_at(run->plan, i);
    if (exec == NULL || name == NULL) {
      continue;
    }
    if (!exec_exists(exec)) {
      if (required) {
        (void)td_session_run_stop(run, 200);
        return TD_ERR_NOTFOUND;
      }
      continue; /* optional component not installed */
    }
    pid_t pid = fork();
    if (pid < 0) {
      (void)td_session_run_stop(run, 200);
      return TD_ERR_IO;
    }
    if (pid == 0) {
      (void)setsid();
      for (uint32_t e = 0; e < td_session_plan_env_count(run->plan); e++) {
        const char *k = td_session_plan_env_key_at(run->plan, e);
        const char *v = td_session_plan_env_value_at(run->plan, e);
        if (k != NULL && v != NULL) {
          (void)setenv(k, v, 1);
        }
      }
      execl("/bin/sh", "sh", "-c", exec, (char *)NULL);
      _exit(127);
    }
    run->pid[run->count] = pid;
    run->running[run->count] = 1;
    run->count++;
    if (ready_path != NULL && ready_path[0] != '\0') {
      int waited = 0;
      while (access(ready_path, F_OK) != 0) {
        if (waited >= timeout_ms) {
          (void)td_session_run_stop(run, 200);
          return TD_ERR_NOTFOUND;
        }
        if (td_session_run_poll(run) > 0 &&
            !run->running[run->count - 1]) {
          /* This component died before becoming ready. */
          (void)td_session_run_stop(run, 200);
          return TD_ERR_NOTFOUND;
        }
        usleep(10000);
        waited += 10;
      }
    }
  }
  return TD_OK;
}

int td_session_run_start(td_session_run *run) {
  return start_components(run, NULL, 0);
}

int td_session_run_start_ready(td_session_run *run, const char *ready_path,
                               int timeout_ms) {
  if (timeout_ms < 0) {
    timeout_ms = 0;
  }
  return start_components(run, ready_path, timeout_ms);
}

int td_session_run_poll(td_session_run *run) {
  if (run == NULL) {
    return TD_ERR_INVALID;
  }
  int reaped = 0;
  for (uint32_t i = 0; i < run->count; i++) {
    if (!run->running[i]) {
      continue;
    }
    int status = 0;
    pid_t r = waitpid(run->pid[i], &status, WNOHANG);
    if (r == run->pid[i]) {
      run->running[i] = 0;
      reaped++;
    }
  }
  return reaped;
}

int td_session_run_stop(td_session_run *run, int timeout_ms) {
  if (run == NULL) {
    return TD_ERR_INVALID;
  }
  if (timeout_ms < 0) {
    timeout_ms = 0;
  }
  int signalled = 0;
  for (uint32_t k = run->count; k > 0; k--) {
    uint32_t i = k - 1; /* reverse start order */
    if (!run->running[i]) {
      continue;
    }
    (void)kill(run->pid[i], SIGTERM);
    signalled++;
  }
  /* Wait up to timeout_ms for all of them, then SIGKILL the rest. */
  int waited = 0;
  while (waited < timeout_ms) {
    if (td_session_run_poll(run) > 0 && td_session_run_alive(run) == 0) {
      break;
    }
    if (td_session_run_alive(run) == 0) {
      break;
    }
    usleep(10000);
    waited += 10;
  }
  for (uint32_t i = 0; i < run->count; i++) {
    if (run->running[i]) {
      (void)kill(run->pid[i], SIGKILL);
      int status = 0;
      (void)waitpid(run->pid[i], &status, 0);
      run->running[i] = 0;
    }
  }
  return signalled;
}

uint32_t td_session_run_alive(const td_session_run *run) {
  if (run == NULL) {
    return 0;
  }
  uint32_t n = 0;
  for (uint32_t i = 0; i < run->count; i++) {
    if (run->running[i]) {
      n++;
    }
  }
  return n;
}

pid_t td_session_run_pid(const td_session_run *run, uint32_t index) {
  if (run == NULL || index >= run->count) {
    return -1;
  }
  return run->pid[index];
}