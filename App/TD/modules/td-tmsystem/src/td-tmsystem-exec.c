/* td-tmsystem-exec.c — run disk action plans and rewrite fstab.
 *
 * Nothing here uses a shell: plans are fixed argv arrays executed with
 * fork/execv, and the fstab rewrite is a read/modify/fsync/rename cycle.
 */
#include "td-tmsystem.h"

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <grp.h>
#include <sys/prctl.h>
#include <sys/stat.h>
#include <sys/types.h>
#include <sys/wait.h>
#include <unistd.h>

#define TD_FSTAB_MAX 65536

static void set_err(char *err, size_t cap, const char *fmt, ...) {
  if (err == NULL || cap == 0) {
    return;
  }
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(err, cap, fmt, ap);
  va_end(ap);
}

/* Shared runner. `drop_uid` < 0 keeps the current ids; otherwise the child
 * drops to drop_uid/drop_gid before exec. `restrict` applies
 * td_tmsys_priv_restrict in the child. */
static int run_plan(const td_tmsys_plan *plan, const char *tool_root,
                    char *const envp[], int drop_uid, unsigned drop_gid,
                    int harden, char *err, size_t errcap) {
  if (plan == NULL || plan->count == 0) {
    set_err(err, errcap, "empty plan");
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < plan->count; i++) {
    const td_tmsys_argv *cmd = &plan->cmds[i];
    if (cmd->argc == 0 || cmd->argc > TD_TMSYS_ARGV_MAX) {
      set_err(err, errcap, "empty command");
      return TD_ERR_INVALID;
    }
    char tool[4096];
    if (tool_root != NULL && tool_root[0] != '\0') {
      const char *base = strrchr(cmd->argv[0], '/');
      base = base != NULL ? base + 1 : cmd->argv[0];
      int n = snprintf(tool, sizeof(tool), "%s/%s", tool_root, base);
      if (n < 0 || (size_t)n >= sizeof(tool)) {
        set_err(err, errcap, "tool path too long");
        return TD_ERR_INVALID;
      }
    } else {
      int n = snprintf(tool, sizeof(tool), "%s", cmd->argv[0]);
      if (n < 0 || (size_t)n >= sizeof(tool)) {
        set_err(err, errcap, "tool path too long");
        return TD_ERR_INVALID;
      }
    }
    char *av[TD_TMSYS_ARGV_MAX + 1];
    for (size_t a = 0; a < cmd->argc; a++) {
      av[a] = (char *)cmd->argv[a];
    }
    av[cmd->argc] = NULL;

    pid_t pid = fork();
    if (pid < 0) {
      set_err(err, errcap, "fork failed: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (pid == 0) {
      if (harden && td_tmsys_priv_restrict(NULL, 0) != TD_OK) {
        _exit(126);
      }
      if (drop_uid >= 0 && td_tmsys_priv_drop((unsigned)drop_uid, drop_gid,
                                              NULL, 0) != TD_OK) {
        _exit(126);
      }
      if (envp != NULL) {
        execve(tool, av, envp);
      } else {
        execv(tool, av);
      }
      _exit(127);
    }
    int status = 0;
    while (waitpid(pid, &status, 0) < 0) {
      if (errno != EINTR) {
        set_err(err, errcap, "waitpid failed: %s", strerror(errno));
        return TD_ERR_IO;
      }
    }
    if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
      int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
      set_err(err, errcap, "%s exited %d", tool, code);
      return TD_ERR_IO;
    }
  }
  return TD_OK;
}

int td_tmsys_disk_execute(const td_tmsys_plan *plan, const char *tool_root,
                          char *err, size_t errcap) {
  return run_plan(plan, tool_root, NULL, -1, 0, 0, err, errcap);
}

int td_tmsys_disk_execute_env(const td_tmsys_plan *plan, const char *tool_root,
                              char *const envp[], char *err, size_t errcap) {
  return run_plan(plan, tool_root, envp, -1, 0, 0, err, errcap);
}

int td_tmsys_disk_execute_safe(const td_tmsys_plan *plan,
                               const char *tool_root, char *const envp[],
                               char *err, size_t errcap) {
  int self_test = tool_root != NULL && tool_root[0] != '\0';
  int drop_uid = self_test ? (int)getuid() : -1;
  unsigned drop_gid = self_test ? (unsigned)getgid() : 0;
  return run_plan(plan, tool_root, envp, drop_uid, drop_gid, 1, err, errcap);
}

int td_tmsys_tmux_run(const td_tmsys_argv *args, const char *tool_root,
                      char *err, size_t errcap) {
  static char *const envp[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                               "LC_ALL=C", "LANG=C", "HOME=/", NULL};
  if (args == NULL || args->argc == 0 ||
      args->argc + 1 > TD_TMSYS_ARGV_MAX) {
    set_err(err, errcap, "tmux argv is too long");
    return TD_ERR_INVALID;
  }
  td_tmsys_plan plan;
  memset(&plan, 0, sizeof(plan));
  plan.count = 1;
  td_tmsys_argv *cmd = &plan.cmds[0];
  int n = snprintf(cmd->argv[0], TD_TMSYS_ARG_MAX, "%s", "/usr/bin/tmux");
  if (n < 0 || (size_t)n >= TD_TMSYS_ARG_MAX) {
    return TD_ERR_INVALID;
  }
  cmd->argc = 1;
  for (size_t i = 0; i < args->argc; i++) {
    n = snprintf(cmd->argv[cmd->argc], TD_TMSYS_ARG_MAX, "%s", args->argv[i]);
    if (n < 0 || (size_t)n >= TD_TMSYS_ARG_MAX) {
      set_err(err, errcap, "tmux argument is too long");
      return TD_ERR_INVALID;
    }
    cmd->argc++;
  }
  return td_tmsys_disk_execute_safe(&plan, tool_root, envp, err, errcap);
}

#define TD_TMUX_CAPTURE_MAX (256 * 1024)

int td_tmsys_tmux_capture(const td_tmsys_argv *args, const char *tool_root,
                          char **out, size_t *len, char *err, size_t errcap) {
  static char *const envp[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                               "LC_ALL=C", "LANG=C", "HOME=/", NULL};
  if (args == NULL || args->argc == 0 || out == NULL || len == NULL ||
      args->argc + 1 > TD_TMSYS_ARGV_MAX) {
    set_err(err, errcap, "tmux argv is too long");
    return TD_ERR_INVALID;
  }
  *out = NULL;
  *len = 0;
  char tool[4096];
  if (tool_root != NULL && tool_root[0] != '\0') {
    int n = snprintf(tool, sizeof(tool), "%s/tmux", tool_root);
    if (n < 0 || (size_t)n >= sizeof(tool)) {
      set_err(err, errcap, "tool path too long");
      return TD_ERR_INVALID;
    }
  } else {
    snprintf(tool, sizeof(tool), "%s", "/usr/bin/tmux");
  }
  char *av[TD_TMSYS_ARGV_MAX + 1];
  av[0] = (char *)"/usr/bin/tmux";
  for (size_t i = 0; i < args->argc; i++) {
    av[i + 1] = (char *)args->argv[i];
  }
  av[args->argc + 1] = NULL;

  int fds[2];
  if (pipe(fds) != 0) {
    set_err(err, errcap, "pipe failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  int self_test = tool_root != NULL && tool_root[0] != '\0';
  int drop_uid = self_test ? (int)getuid() : -1;
  unsigned drop_gid = self_test ? (unsigned)getgid() : 0;
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    set_err(err, errcap, "fork failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (pid == 0) {
    close(fds[0]);
    if (dup2(fds[1], STDOUT_FILENO) < 0) {
      _exit(126);
    }
    close(fds[1]);
    if (td_tmsys_priv_restrict(NULL, 0) != TD_OK) {
      _exit(126);
    }
    if (drop_uid >= 0 && td_tmsys_priv_drop((unsigned)drop_uid, drop_gid,
                                            NULL, 0) != TD_OK) {
      _exit(126);
    }
    execve(tool, av, envp);
    _exit(127);
  }
  close(fds[1]);
  char *buf = malloc(TD_TMUX_CAPTURE_MAX + 1);
  if (buf == NULL) {
    close(fds[0]);
    waitpid(pid, NULL, 0);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t used = 0;
  int read_failed = 0;
  while (used < TD_TMUX_CAPTURE_MAX) {
    ssize_t r = read(fds[0], buf + used, TD_TMUX_CAPTURE_MAX - used);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      read_failed = 1;
      break;
    }
    if (r == 0) {
      break;
    }
    used += (size_t)r;
  }
  close(fds[0]);
  buf[used] = '\0';
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      free(buf);
      set_err(err, errcap, "waitpid failed: %s", strerror(errno));
      return TD_ERR_IO;
    }
  }
  if (read_failed || !WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    free(buf);
    int code = WIFEXITED(status) ? WEXITSTATUS(status) : 128;
    set_err(err, errcap, "%s exited %d", tool, code);
    return TD_ERR_IO;
  }
  *out = buf;
  *len = used;
  return TD_OK;
}

int td_tmsys_tmux_session_running(const char *session, const char *tool_root,
                                  int *running, char *err, size_t errcap) {
  if (running == NULL) {
    return TD_ERR_INVALID;
  }
  *running = 0;
  td_tmsys_argv args;
  memset(&args, 0, sizeof(args));
  if (td_tmsys_tmux_has(&args, session) != TD_OK) {
    return TD_ERR_INVALID;
  }
  char probe_err[160] = "";
  if (td_tmsys_tmux_run(&args, tool_root, probe_err, sizeof(probe_err)) ==
      TD_OK) {
    *running = 1;
  }
  /* A missing server/tmux binary is "not running", not an API failure. */
  if (err != NULL && errcap > 0) {
    err[0] = '\0';
  }
  return TD_OK;
}

int td_tmsys_priv_restrict(char *err, size_t errcap) {
  if (prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0) != 0) {
    set_err(err, errcap, "no_new_privs: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (geteuid() == 0 && setgroups(0, NULL) != 0) {
    set_err(err, errcap, "setgroups: %s", strerror(errno));
    return TD_ERR_IO;
  }
  umask(022);
  return TD_OK;
}

int td_tmsys_priv_drop(unsigned uid, unsigned gid, char *err, size_t errcap) {
  if (geteuid() == 0) {
    if (setgroups(0, NULL) != 0) {
      set_err(err, errcap, "setgroups: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (setgid((gid_t)gid) != 0) {
      set_err(err, errcap, "setgid: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (setuid((uid_t)uid) != 0) {
      set_err(err, errcap, "setuid: %s", strerror(errno));
      return TD_ERR_IO;
    }
  }
  if (getuid() != (uid_t)uid || geteuid() != (uid_t)uid ||
      getgid() != (gid_t)gid || getegid() != (gid_t)gid) {
    set_err(err, errcap, "privilege drop verification failed");
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_helper_allowed(int ruid, int euid, int sudo_mode,
                            const char *tool_root) {
  int has_root = tool_root != NULL && tool_root[0] != '\0';
  if (sudo_mode) {
    /* Reached root through sudo/setuid: a user controls the request. */
    return euid == 0 && !has_root ? TD_OK : TD_ERR_INVALID;
  }
  if (ruid == 0 && euid == 0) {
    return TD_OK;
  }
  if (ruid != 0 && euid == 0) {
    return TD_ERR_INVALID;
  }
  return has_root ? TD_OK : TD_ERR_INVALID;
}

static const char *const plan_tools[] = {
    "/usr/bin/mount",         "/usr/bin/umount",
    "/usr/bin/udevadm",       "/usr/sbin/parted",
    "/usr/sbin/wipefs",       "/usr/bin/systemctl",
    "/usr/sbin/mkfs.ext4",    "/usr/sbin/mkfs.vfat",
    "/usr/sbin/mkfs.exfat",   "/usr/sbin/e2label",
    "/usr/sbin/fatlabel",     "/usr/sbin/exfatlabel"};

int td_tmsys_plan_tools_valid(const td_tmsys_plan *plan) {
  if (plan == NULL || plan->count == 0) {
    return TD_ERR_INVALID;
  }
  for (size_t i = 0; i < plan->count; i++) {
    if (plan->cmds[i].argc == 0) {
      return TD_ERR_INVALID;
    }
    int found = 0;
    for (size_t t = 0; t < sizeof(plan_tools) / sizeof(plan_tools[0]); t++) {
      if (strcmp(plan->cmds[i].argv[0], plan_tools[t]) == 0) {
        found = 1;
        break;
      }
    }
    if (!found) {
      return TD_ERR_INVALID;
    }
  }
  return TD_OK;
}

int td_tmsys_lsblk_capture(const char *tool_root, char **out, size_t *len,
                           char *err, size_t errcap) {
  static char *const envp[] = {"PATH=/usr/sbin:/usr/bin:/sbin:/bin",
                               "LC_ALL=C", "LANG=C", NULL};
  *out = NULL;
  *len = 0;
  char tool[4096];
  if (tool_root != NULL && tool_root[0] != '\0') {
    int n = snprintf(tool, sizeof(tool), "%s/lsblk", tool_root);
    if (n < 0 || (size_t)n >= sizeof(tool)) {
      set_err(err, errcap, "tool path too long");
      return TD_ERR_INVALID;
    }
  } else {
    snprintf(tool, sizeof(tool), "%s", "/usr/bin/lsblk");
  }
  char *av[] = {tool, "-P", "-b",
                "-o", "NAME,PATH,TYPE,SIZE,RM,MODEL,TRAN,FSTYPE,UUID,"
                       "MOUNTPOINTS,PKNAME",
                NULL};
  int fds[2];
  if (pipe(fds) != 0) {
    set_err(err, errcap, "pipe: %s", strerror(errno));
    return TD_ERR_IO;
  }
  pid_t pid = fork();
  if (pid < 0) {
    close(fds[0]);
    close(fds[1]);
    set_err(err, errcap, "fork failed: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (pid == 0) {
    close(fds[0]);
    if (dup2(fds[1], STDOUT_FILENO) < 0) {
      _exit(127);
    }
    close(fds[1]);
    execve(tool, av, envp);
    _exit(127);
  }
  close(fds[1]);
  size_t cap = 4096;
  char *buf = malloc(cap);
  if (buf == NULL) {
    close(fds[0]);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t used = 0;
  for (;;) {
    if (used + 2048 + 1 > cap) {
      if (cap >= 1048576) {
        free(buf);
        close(fds[0]);
        set_err(err, errcap, "lsblk output too large");
        return TD_ERR_IO;
      }
      char *grown = realloc(buf, cap * 2);
      if (grown == NULL) {
        free(buf);
        close(fds[0]);
        set_err(err, errcap, "out of memory");
        return TD_ERR_NOMEM;
      }
      buf = grown;
      cap *= 2;
    }
    ssize_t r = read(fds[0], buf + used, cap - used - 1);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      free(buf);
      close(fds[0]);
      set_err(err, errcap, "lsblk read: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (r == 0) {
      break;
    }
    used += (size_t)r;
  }
  close(fds[0]);
  buf[used] = '\0';
  int status = 0;
  while (waitpid(pid, &status, 0) < 0) {
    if (errno != EINTR) {
      free(buf);
      set_err(err, errcap, "waitpid failed: %s", strerror(errno));
      return TD_ERR_IO;
    }
  }
  if (!WIFEXITED(status) || WEXITSTATUS(status) != 0) {
    free(buf);
    set_err(err, errcap, "lsblk failed");
    return TD_ERR_IO;
  }
  *out = buf;
  *len = used;
  return TD_OK;
}

static int uuid_valid(const char *uuid) {
  if (uuid == NULL) {
    return 0;
  }
  size_t n = strlen(uuid);
  if (n < 8 || n > 64) {
    return 0;
  }
  for (size_t i = 0; i < n; i++) {
    unsigned char c = (unsigned char)uuid[i];
    if (!isxdigit(c) && c != '-') {
      return 0;
    }
  }
  return 1;
}

static int uid_gid_fs(const char *fs) {
  return fs != NULL &&
         (strcmp(fs, "vfat") == 0 || strcmp(fs, "fat") == 0 ||
          strcmp(fs, "exfat") == 0 || strcmp(fs, "ntfs") == 0 ||
          strcmp(fs, "ntfs3") == 0);
}

static void escape_mount(const char *in, char *out, size_t cap) {
  size_t used = 0;
  for (const char *p = in; *p != '\0'; p++) {
    const char *rep = NULL;
    if (*p == '\\') {
      rep = "\\134";
    } else if (*p == ' ') {
      rep = "\\040";
    } else if (*p == '\t') {
      rep = "\\011";
    }
    if (rep != NULL) {
      size_t n = strlen(rep);
      if (used + n + 1 >= cap) {
        break;
      }
      memcpy(out + used, rep, n);
      used += n;
    } else {
      if (used + 2 >= cap) {
        break;
      }
      out[used++] = *p;
    }
  }
  out[used] = '\0';
}

static int read_fstab(const char *path, char **data, size_t *len, mode_t *mode,
                      uid_t *uid, gid_t *gid, char *err, size_t errcap) {
  struct stat st;
  if (lstat(path, &st) != 0) {
    set_err(err, errcap, "fstab: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (S_ISLNK(st.st_mode)) {
    set_err(err, errcap, "fstab must not be a symlink");
    return TD_ERR_INVALID;
  }
  if (!S_ISREG(st.st_mode)) {
    set_err(err, errcap, "fstab is not a regular file");
    return TD_ERR_INVALID;
  }
  if (st.st_size < 0 || st.st_size > TD_FSTAB_MAX) {
    set_err(err, errcap, "fstab too large");
    return TD_ERR_INVALID;
  }
  int fd = open(path, O_RDONLY | O_CLOEXEC);
  if (fd < 0) {
    set_err(err, errcap, "fstab: %s", strerror(errno));
    return TD_ERR_IO;
  }
  size_t cap = (size_t)st.st_size + 1;
  char *buf = malloc(cap);
  if (buf == NULL) {
    close(fd);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t used = 0;
  while (used < (size_t)st.st_size) {
    ssize_t r = read(fd, buf + used, (size_t)st.st_size - used);
    if (r < 0) {
      if (errno == EINTR) {
        continue;
      }
      close(fd);
      free(buf);
      set_err(err, errcap, "fstab read: %s", strerror(errno));
      return TD_ERR_IO;
    }
    if (r == 0) {
      break;
    }
    used += (size_t)r;
  }
  close(fd);
  buf[used] = '\0';
  *data = buf;
  *len = used;
  *mode = st.st_mode & 07777;
  *uid = st.st_uid;
  *gid = st.st_gid;
  return TD_OK;
}

static int write_fstab(const char *path, const char *data, size_t len,
                       mode_t mode, uid_t uid, gid_t gid, char *err,
                       size_t errcap) {
  char dir[4096];
  const char *slash = strrchr(path, '/');
  if (slash == NULL) {
    snprintf(dir, sizeof(dir), ".");
  } else if (slash == path) {
    snprintf(dir, sizeof(dir), "/");
  } else {
    size_t n = (size_t)(slash - path);
    if (n >= sizeof(dir)) {
      set_err(err, errcap, "fstab path too long");
      return TD_ERR_INVALID;
    }
    memcpy(dir, path, n);
    dir[n] = '\0';
  }
  char tmp[4096];
  int n = snprintf(tmp, sizeof(tmp), "%s/.tmsystem-fstab-XXXXXX", dir);
  if (n < 0 || (size_t)n >= sizeof(tmp)) {
    set_err(err, errcap, "fstab path too long");
    return TD_ERR_INVALID;
  }
  int fd = mkstemp(tmp);
  if (fd < 0) {
    set_err(err, errcap, "fstab temp: %s", strerror(errno));
    return TD_ERR_IO;
  }
  if (fchmod(fd, mode) != 0 || (fchown(fd, uid, gid) != 0 && errno != EPERM)) {
    set_err(err, errcap, "fstab temp mode: %s", strerror(errno));
    close(fd);
    unlink(tmp);
    return TD_ERR_IO;
  }
  size_t used = 0;
  while (used < len) {
    ssize_t w = write(fd, data + used, len - used);
    if (w < 0) {
      if (errno == EINTR) {
        continue;
      }
      set_err(err, errcap, "fstab write: %s", strerror(errno));
      close(fd);
      unlink(tmp);
      return TD_ERR_IO;
    }
    used += (size_t)w;
  }
  if (fsync(fd) != 0) {
    set_err(err, errcap, "fstab sync: %s", strerror(errno));
    close(fd);
    unlink(tmp);
    return TD_ERR_IO;
  }
  if (close(fd) != 0) {
    set_err(err, errcap, "fstab close: %s", strerror(errno));
    unlink(tmp);
    return TD_ERR_IO;
  }
  if (rename(tmp, path) != 0) {
    set_err(err, errcap, "fstab rename: %s", strerror(errno));
    unlink(tmp);
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_tmsys_fstab_update(const char *fstab_path, const char *data_dir,
                          const char *uuid, const char *fs,
                          const char *mountpoint, unsigned uid, unsigned gid,
                          int enable, char *err, size_t errcap) {
  if (fstab_path == NULL || !uuid_valid(uuid)) {
    set_err(err, errcap, "invalid filesystem UUID");
    return TD_ERR_INVALID;
  }
  char base[4096];
  char real_mp[4096];
  if (enable) {
    if (data_dir == NULL || mountpoint == NULL || mountpoint[0] != '/') {
      set_err(err, errcap, "mount folder must be absolute");
      return TD_ERR_INVALID;
    }
    char *base_real = realpath(data_dir, NULL);
    char *mp_real = realpath(mountpoint, NULL);
    if (base_real == NULL || mp_real == NULL) {
      free(base_real);
      free(mp_real);
      set_err(err, errcap, "mount folder does not exist");
      return TD_ERR_INVALID;
    }
    struct stat mst;
    if (stat(mp_real, &mst) != 0 || !S_ISDIR(mst.st_mode)) {
      free(base_real);
      free(mp_real);
      set_err(err, errcap, "mount folder is not a directory");
      return TD_ERR_INVALID;
    }
    size_t blen = strlen(base_real);
    int inside = 0;
    if (strcmp(base_real, "/") == 0) {
      inside = mp_real[0] == '/' && strcmp(mp_real, "/") != 0;
    } else if (strncmp(mp_real, base_real, blen) == 0 && mp_real[blen] == '/') {
      inside = 1;
    }
    if (!inside || strlen(mp_real) >= sizeof(base) ||
        strlen(mp_real) >= sizeof(real_mp)) {
      free(base_real);
      free(mp_real);
      set_err(err, errcap, "mount folder must be inside the data directory");
      return TD_ERR_INVALID;
    }
    snprintf(base, sizeof(base), "%s", base_real);
    snprintf(real_mp, sizeof(real_mp), "%s", mp_real);
    free(base_real);
    free(mp_real);
  }

  char *data = NULL;
  size_t len = 0;
  mode_t mode = 0;
  uid_t file_uid = 0;
  gid_t file_gid = 0;
  int rc = read_fstab(fstab_path, &data, &len, &mode, &file_uid, &file_gid,
                      err, errcap);
  if (rc != TD_OK) {
    return rc;
  }

  char marker[128];
  snprintf(marker, sizeof(marker), "# TMSYSTEM-AUTOMOUNT=%s", uuid);
  size_t mlen = strlen(marker);
  size_t out_cap = len + 4096;
  char *out = malloc(out_cap);
  if (out == NULL) {
    free(data);
    set_err(err, errcap, "out of memory");
    return TD_ERR_NOMEM;
  }
  size_t out_len = 0;
  const char *p = data;
  while (p < data + len) {
    const char *nl = memchr(p, '\n', (size_t)(data + len - p));
    const char *end = nl != NULL ? nl + 1 : data + len;
    size_t line_len = (size_t)(end - p);
    int has_marker = memmem(p, line_len, marker, mlen) != NULL;
    if (has_marker) {
      p = end;
      continue;
    }
    if (enable) {
      const char *q = p;
      while (q < end && (*q == ' ' || *q == '\t')) {
        q++;
      }
      size_t need = strlen(uuid) + 5; /* "UUID=" */
      if ((size_t)(end - q) >= need && memcmp(q, "UUID=", 5) == 0 &&
          memcmp(q + 5, uuid, strlen(uuid)) == 0) {
        free(data);
        free(out);
        set_err(err, errcap, "this UUID already has a system mount entry");
        return TD_ERR_INVALID;
      }
    }
    if (out_len + line_len + 1 >= out_cap) {
      free(data);
      free(out);
      set_err(err, errcap, "fstab too large after update");
      return TD_ERR_INVALID;
    }
    memcpy(out + out_len, p, line_len);
    out_len += line_len;
    p = end;
  }

  if (enable) {
    char escaped[4096];
    char line[8192];
    escape_mount(real_mp, escaped, sizeof(escaped));
    char opts[256];
    int n = snprintf(opts, sizeof(opts),
                     "defaults,nofail,x-systemd.device-timeout=10s");
    if (n < 0 || (size_t)n >= sizeof(opts)) {
      free(data);
      free(out);
      set_err(err, errcap, "fstab options too long");
      return TD_ERR_INVALID;
    }
    if (uid_gid_fs(fs)) {
      int m = snprintf(opts + n, sizeof(opts) - (size_t)n,
                       ",uid=%u,gid=%u,umask=0022", uid, gid);
      if (m < 0 || (size_t)m >= sizeof(opts) - (size_t)n) {
        free(data);
        free(out);
        set_err(err, errcap, "fstab options too long");
        return TD_ERR_INVALID;
      }
    }
    if (out_len > 0 && out[out_len - 1] != '\n') {
      if (out_len + 2 >= out_cap) {
        free(data);
        free(out);
        set_err(err, errcap, "fstab too large after update");
        return TD_ERR_INVALID;
      }
      out[out_len++] = '\n';
    }
    n = snprintf(line, sizeof(line), "UUID=%s %s auto %s 0 0 %s\n", uuid,
                 escaped, opts, marker);
    if (n < 0 || (size_t)n >= sizeof(line) ||
        out_len + (size_t)n + 1 >= out_cap) {
      free(data);
      free(out);
      set_err(err, errcap, "fstab line too long");
      return TD_ERR_INVALID;
    }
    memcpy(out + out_len, line, (size_t)n);
    out_len += (size_t)n;
  }

  rc = write_fstab(fstab_path, out, out_len, mode, file_uid, file_gid, err,
                   errcap);
  free(data);
  free(out);
  return rc;
}
