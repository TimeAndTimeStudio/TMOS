// Owner: Time And Time Studio
// Date: 2026-10-15 15:40 +0700
//
// TMT PTY helper — a framed stdio bridge to a pseudo-terminal.
//
// Spawned by the Node server as:
//   pty_helper --rows R --cols C -- /bin/bash
//
// stdin carries length-prefixed frames (5-byte header: type, u32be length):
//   0x00  payload bytes to type into the shell
//   0x01  exactly 8 bytes: u32be rows, u32be cols — resize (TIOCSWINSZ,
//         the kernel then signals the foreground process group with SIGWINCH)
//   0x02  zero-length payload — shut down this terminal session and its jobs
//
// stdout is the raw PTY output; stderr carries diagnostics for the server log.
// The exit status mirrors the shell's: its code, or 128+signal if it was
// killed. Needs only libc — posix_openpt/grantpt/unlockpt/ptsname are POSIX.

#define _XOPEN_SOURCE 600
#define _DEFAULT_SOURCE

#include <errno.h>
#include <dirent.h>
#include <fcntl.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/ioctl.h>
#include <sys/select.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

#define FRAME_INPUT   0x00
#define FRAME_CONTROL 0x01
#define FRAME_SHUTDOWN 0x02
#define HELPER_PROTOCOL_REVISION 2
#define HEADER_SIZE   5
#define MAX_FRAME     (1024u * 1024u)
#define OUT_CHUNK     65536

static volatile sig_atomic_t stop_requested = 0;
static pid_t tracked_shell = -1;
static int tracked_shell_status = 0;
static int tracked_shell_reaped = 0;

typedef struct {
  pid_t pid;
  pid_t ppid;
  pid_t pgrp;
  pid_t sid;
  unsigned long long starttime;
  char state;
  int selected;
} proc_info;

static void request_stop(int signal_number) {
  (void)signal_number;
  stop_requested = 1;
}

static int read_proc_stat(pid_t pid, proc_info *out) {
  char path[64];
  char line[4096];
  snprintf(path, sizeof path, "/proc/%ld/stat", (long)pid);
  FILE *file = fopen(path, "r");
  if (!file) return -1;
  if (!fgets(line, sizeof line, file)) { fclose(file); return -1; }
  fclose(file);

  char *end = strrchr(line, ')');
  if (!end || end[1] != ' ') return -1;
  char *save = NULL;
  char *token = strtok_r(end + 2, " ", &save); /* state, field 3 */
  if (!token || !token[0]) return -1;
  out->state = token[0];
  long values[3] = {0, 0, 0};
  for (int field = 0; field <= 19; field++) {
    if (!token) return -1;
    if (field >= 1 && field <= 3) values[field - 1] = strtol(token, NULL, 10);
    if (field == 19) out->starttime = strtoull(token, NULL, 10); /* field 22 */
    token = strtok_r(NULL, " ", &save);
  }
  out->pid = pid;
  out->ppid = (pid_t)values[0];
  out->pgrp = (pid_t)values[1];
  out->sid = (pid_t)values[2];
  return 0;
}

static size_t snapshot_processes(proc_info **items_out) {
  DIR *dir = opendir("/proc");
  if (!dir) return 0;
  size_t count = 0, capacity = 128;
  proc_info *items = (proc_info *)calloc(capacity, sizeof *items);
  if (!items) { closedir(dir); return 0; }
  struct dirent *entry;
  while ((entry = readdir(dir)) != NULL) {
    char *end = NULL;
    long value = strtol(entry->d_name, &end, 10);
    if (!end || *end || value <= 0) continue;
    proc_info info;
    memset(&info, 0, sizeof info);
    if (read_proc_stat((pid_t)value, &info) < 0) continue;
    if (count == capacity) {
      capacity *= 2;
      proc_info *next = (proc_info *)realloc(items, capacity * sizeof *items);
      if (!next) break;
      items = next;
    }
    items[count++] = info;
  }
  closedir(dir);
  *items_out = items;
  return count;
}

static int selected_pid(proc_info *items, size_t count, pid_t pid) {
  for (size_t i = 0; i < count; i++) if (items[i].pid == pid) return items[i].selected;
  return 0;
}

static size_t select_session_tree(proc_info *items, size_t count, pid_t root) {
  size_t selected = 0;
  for (size_t i = 0; i < count; i++) {
    if (items[i].pid == root || items[i].sid == root || items[i].ppid == getpid()) {
      items[i].selected = 1;
      selected++;
    }
  }
  int changed = 1;
  while (changed) {
    changed = 0;
    for (size_t i = 0; i < count; i++) {
      if (!items[i].selected && selected_pid(items, count, items[i].ppid)) {
        items[i].selected = 1;
        selected++;
        changed = 1;
      }
    }
  }
  return selected;
}

static int process_identity_matches(const proc_info *expected) {
  proc_info current;
  memset(&current, 0, sizeof current);
  return read_proc_stat(expected->pid, &current) == 0 && current.starttime == expected->starttime;
}

static size_t signal_session_tree(pid_t root, int signal_number) {
  proc_info *items = NULL;
  size_t count = snapshot_processes(&items);
  if (!items) return 0;
  select_session_tree(items, count, root);
  size_t selected = 0;
  for (size_t i = 0; i < count; i++) {
    if (!items[i].selected || items[i].pid == getpid() || items[i].state == 'Z' || items[i].state == 'X') continue;
    selected++;
    if (process_identity_matches(&items[i])) kill(items[i].pid, signal_number);
  }
  free(items);
  return selected;
}

static size_t live_session_tree(pid_t root) {
  proc_info *items = NULL;
  size_t count = snapshot_processes(&items);
  if (!items) return 0;
  select_session_tree(items, count, root);
  size_t live = 0;
  for (size_t i = 0; i < count; i++) {
    if (items[i].selected && items[i].pid != getpid() && items[i].state != 'Z' && items[i].state != 'X') live++;
  }
  free(items);
  return live;
}

static void reap_children(void) {
  int status;
  pid_t got;
  while ((got = waitpid(-1, &status, WNOHANG)) > 0) {
    if (got == tracked_shell) {
      tracked_shell_status = status;
      tracked_shell_reaped = 1;
    }
  }
}

static void wait_for_tree(pid_t root, long milliseconds) {
  struct timespec delay = {0, 100 * 1000 * 1000};
  for (long elapsed = 0; elapsed < milliseconds; elapsed += 100) {
    reap_children();
    if (live_session_tree(root) == 0) return;
    nanosleep(&delay, NULL);
  }
  reap_children();
}

static int cleanup_session(pid_t shell_pid, int master, int child_status, int *reaped_out) {
  tracked_shell = shell_pid;
  tracked_shell_status = child_status;
  tracked_shell_reaped = 0;
  if (master >= 0) close(master); /* closing the controlling PTY also sends HUP */
  signal_session_tree(shell_pid, SIGHUP);
  wait_for_tree(shell_pid, 2000);
  if (live_session_tree(shell_pid) > 0) {
    signal_session_tree(shell_pid, SIGTERM);
    wait_for_tree(shell_pid, 3000);
  }
  if (live_session_tree(shell_pid) > 0) {
    signal_session_tree(shell_pid, SIGKILL);
    wait_for_tree(shell_pid, 300);
  }
  for (;;) {
    if (tracked_shell_reaped) { *reaped_out = 1; child_status = tracked_shell_status; break; }
    pid_t got = waitpid(shell_pid, &child_status, WNOHANG);
    if (got == shell_pid) { *reaped_out = 1; tracked_shell_reaped = 1; tracked_shell_status = child_status; break; }
    if (got < 0 && errno == ECHILD) { *reaped_out = 1; child_status = tracked_shell_status; break; }
    if (got < 0 && errno != EINTR) break;
    struct timespec delay = {0, 20 * 1000 * 1000};
    nanosleep(&delay, NULL);
  }
  return child_status;
}

static uint32_t be32(const uint8_t *p) {
  return ((uint32_t)p[0] << 24) | ((uint32_t)p[1] << 16) | ((uint32_t)p[2] << 8) | (uint32_t)p[3];
}

static int write_all(int fd, const void *data, size_t len) {
  const uint8_t *p = (const uint8_t *)data;
  while (len > 0) {
    ssize_t n = write(fd, p, len);
    if (n < 0) {
      if (errno == EINTR) continue;
      return -1;
    }
    p += (size_t)n;
    len -= (size_t)n;
  }
  return 0;
}

static int open_pty(int rows, int cols, int *master_out) {
  int master = posix_openpt(O_RDWR | O_NOCTTY);
  if (master < 0) return -1;
  if (grantpt(master) < 0 || unlockpt(master) < 0) {
    close(master);
    return -1;
  }
  struct winsize ws;
  memset(&ws, 0, sizeof ws);
  ws.ws_row = (unsigned short)rows;
  ws.ws_col = (unsigned short)cols;
  if (ioctl(master, TIOCSWINSZ, &ws) < 0) {
    close(master);
    return -1;
  }
  *master_out = master;
  return 0;
}

static int dispatch(uint8_t type, const uint8_t *payload, uint32_t len, int master) {
  if (type == FRAME_INPUT) {
    // EIO here just means the shell is not there (yet) — drop the keystrokes.
    if (len > 0) write_all(master, payload, len);
    return 0;
  }
  if (type == FRAME_CONTROL && len == 8) {
    uint32_t rows = be32(payload);
    uint32_t cols = be32(payload + 4);
    if (rows == 0 || cols == 0 || rows > 65535 || cols > 65535) return 0;
    struct winsize ws;
    memset(&ws, 0, sizeof ws);
    ws.ws_row = (unsigned short)rows;
    ws.ws_col = (unsigned short)cols;
    ioctl(master, TIOCSWINSZ, &ws);
  }
  return type == FRAME_SHUTDOWN && len == 0;
}

// --probe: can this environment hand out a PTY at all?
static int run_probe(void) {
  int master;
  if (open_pty(24, 80, &master) < 0) return 1;
  struct winsize ws;
  memset(&ws, 0, sizeof ws);
  int ok = ioctl(master, TIOCGWINSZ, &ws) == 0 && ws.ws_row == 24 && ws.ws_col == 80;
  close(master);
  return ok ? 0 : 1;
}

int main(int argc, char **argv) {
  int rows = 24;
  int cols = 80;
  int probe = 0;
  int i = 1;

  while (i < argc) {
    if (strcmp(argv[i], "--protocol-revision") == 0 && argc == 2) {
      printf("%d\n", HELPER_PROTOCOL_REVISION);
      return 0;
    } else if (strcmp(argv[i], "--probe") == 0 && argc == 2) {
      probe = 1;
      i += 1;
      break;
    } else if (strcmp(argv[i], "--rows") == 0 && i + 1 < argc) {
      rows = atoi(argv[i + 1]);
      i += 2;
    } else if (strcmp(argv[i], "--cols") == 0 && i + 1 < argc) {
      cols = atoi(argv[i + 1]);
      i += 2;
    } else if (strcmp(argv[i], "--") == 0) {
      i += 1;
      break;
    } else {
      fprintf(stderr, "pty_helper: cannot parse arguments at `%s`\n", argv[i]);
      return 2;
    }
  }

  if (probe) return run_probe();
  if (i >= argc) {
    fprintf(stderr, "usage: pty_helper [--rows N] [--cols N] -- <command> [args...]\n");
    return 2;
  }
  if (rows <= 0 || rows > 65535) rows = 24;
  if (cols <= 0 || cols > 65535) cols = 80;

  int master;
  if (open_pty(rows, cols, &master) < 0) {
    perror("pty_helper: posix_openpt");
    return 1;
  }
  struct sigaction stop_action;
  memset(&stop_action, 0, sizeof stop_action);
  stop_action.sa_handler = request_stop;
  sigemptyset(&stop_action.sa_mask);
  sigaction(SIGTERM, &stop_action, NULL);
  sigaction(SIGINT, &stop_action, NULL);
  sigaction(SIGHUP, &stop_action, NULL);
  prctl(PR_SET_CHILD_SUBREAPER, 1);
  pid_t parent = getppid();
  prctl(PR_SET_PDEATHSIG, SIGTERM);
  if (getppid() != parent) stop_requested = 1;
  char *slave_name = ptsname(master);
  if (slave_name == NULL) {
    perror("pty_helper: ptsname");
    return 1;
  }

  pid_t child = fork();
  if (child < 0) {
    perror("pty_helper: fork");
    return 1;
  }

  if (child == 0) {
    close(master);
    if (setsid() < 0) _exit(126);
    int slave = open(slave_name, O_RDWR);
    if (slave < 0) _exit(126);
    ioctl(slave, TIOCSCTTY, 0);
    dup2(slave, STDIN_FILENO);
    dup2(slave, STDOUT_FILENO);
    dup2(slave, STDERR_FILENO);
    if (slave > STDERR_FILENO) close(slave);
    execvp(argv[i], &argv[i]);
    perror("pty_helper: exec");
    _exit(127);
  }

  // Parent: frames in, PTY output out, until the shell closes its side.
  uint8_t header[HEADER_SIZE];
  size_t header_have = 0;
  uint8_t *payload = NULL;
  uint32_t payload_len = 0;
  uint32_t payload_have = 0;
  uint8_t frame_type = 0;
  int stdin_open = 1;

  for (;;) {
    if (stop_requested) break;
    fd_set readable;
    FD_ZERO(&readable);
    FD_SET(master, &readable);
    if (stdin_open) FD_SET(STDIN_FILENO, &readable);
    int top = master > STDIN_FILENO ? master : STDIN_FILENO;

    if (select(top + 1, &readable, NULL, NULL, NULL) < 0) {
      if (errno == EINTR && !stop_requested) continue;
      break;
    }

    if (FD_ISSET(master, &readable)) {
      uint8_t out[OUT_CHUNK];
      ssize_t n = read(master, out, sizeof out);
      if (n > 0) {
        if (write_all(STDOUT_FILENO, out, (size_t)n) < 0) break;
      } else if (n == 0 || errno == EIO) {
        break; // the shell exited and the queue is drained
      } else if (errno != EINTR) {
        break;
      }
    }

    if (stdin_open && FD_ISSET(STDIN_FILENO, &readable)) {
      int hangup = 0;

      if (header_have < HEADER_SIZE) {
        ssize_t n = read(STDIN_FILENO, header + header_have, HEADER_SIZE - header_have);
        if (n > 0) header_have += (size_t)n;
        else hangup = 1;
      }

      if (!hangup && header_have == HEADER_SIZE) {
        if (payload_len == 0) {
          frame_type = header[0];
          payload_len = be32(header + 1);
          payload_have = 0;
          if (payload_len > MAX_FRAME) {
            fprintf(stderr, "pty_helper: oversized frame (%u bytes)\n", payload_len);
            break;
          }
          if (payload_len > 0) {
            uint8_t *next = (uint8_t *)realloc(payload, payload_len);
            if (next == NULL) break;
            payload = next;
          }
        }

        if (payload_have < payload_len) {
          ssize_t n = read(STDIN_FILENO, payload + payload_have, payload_len - payload_have);
          if (n > 0) payload_have += (size_t)n;
          else hangup = 1;
        }

        if (!hangup && payload_have == payload_len) {
          if (dispatch(frame_type, payload, payload_len, master)) stop_requested = 1;
          header_have = 0;
          payload_len = 0;
          payload_have = 0;
        }
      }

      if (hangup) {
        stdin_open = 0;
        stop_requested = 1; // EOF from Node means this terminal session is closing.
      }
    }
  }

  free(payload);
  int status = 0;
  int reaped = 0;
  status = cleanup_session(child, master, status, &reaped);

  if (!reaped) return 1;
  if (WIFEXITED(status)) return WEXITSTATUS(status);
  if (WIFSIGNALED(status)) return 128 + WTERMSIG(status);
  return 1;
}
