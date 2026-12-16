/* td-apps-spawn.c — guarded app launch for the shell Overview (M4). */
#include "td-widget.h"

#include <fcntl.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "td-error.h"

/* Validate the first word of a Desktop Entry Exec line before forking, so a
 * missing binary is reported to the user instead of silently vanishing in a
 * child that exits 127.  Shell syntax (quotes, redirection, expansions) is left
 * to /bin/sh: only plain paths and PATH lookups are checked. */
static int executable_exists(const char *exec) {
  char tok[256];
  size_t n = 0;
  while (exec[n] != '\0' && exec[n] != ' ' && exec[n] != '\t') {
    if (n + 1 >= sizeof(tok)) {
      return 1; /* absurdly long: let the shell decide */
    }
    tok[n] = exec[n];
    n++;
  }
  tok[n] = '\0';
  if (n == 0) {
    return 0;
  }
  if (strpbrk(tok, "\"'$`;&|<>(){}*?[]~\\") != NULL) {
    return 1; /* shell syntax: not our job to resolve */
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
    if (len < sizeof(full) && n + len + 2 < sizeof(full)) {
      if (len > 0) {
        memcpy(full, p, len);
        full[len] = '/';
        memcpy(full + len + 1, tok, n + 1);
        if (access(full, X_OK) == 0) {
          return 1;
        }
      }
    }
    if (end == NULL) {
      break;
    }
    p = end + 1;
  }
  return 0;
}

int td_apps_spawn(const char *exec) {
  if (exec == NULL || exec[0] == '\0' || strlen(exec) > 1024) {
    return TD_ERR_INVALID;
  }
  if (!executable_exists(exec)) {
    return TD_ERR_NOTFOUND;
  }
  pid_t pid = fork();
  if (pid < 0) {
    return TD_ERR_IO;
  }
  if (pid == 0) {
    (void)setsid();
    int devnull = open("/dev/null", O_RDWR);
    if (devnull >= 0) {
      dup2(devnull, STDIN_FILENO);
      if (devnull > 2) {
        close(devnull);
      }
    }
    execl("/bin/sh", "sh", "-c", exec, (char *)NULL);
    _exit(127);
  }
  return TD_OK;
}