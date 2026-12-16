/* main.c — td-login: run the TD session inside a PAM/logind Wayland session.
 *
 * The TMS DRM/KMS broker only answers callers that belong to an active,
 * unlocked local Wayland logind session.  TD's session is a system unit, so
 * this helper opens such a session with pam_systemd (dlopen'd libpam — the
 * module does not link it), exports the session environment to
 * /run/tmos/session-env, runs the session command as a child, and closes the
 * session when it exits.  When PAM is missing it simply runs the command.
 *
 * Usage: td-login [--service NAME] [--user USER] [--tty TTY] -- CMD [ARG...]
 */
#include <dlfcn.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>

#define TD_MODULE_NAME "td-login"
#define TD_MODULE_VERSION "0.1.0"

/* Minimal PAM ABI (opaque handle, conversation callback, item indexes). */
typedef struct pam_handle pam_handle_t;

struct pam_message {
  int msg_style;
  const char *msg;
};

struct pam_response {
  char *resp;
  int resp_retcode;
};

struct pam_conv {
  int (*conv)(int num_msg, const struct pam_message **msg,
              struct pam_response **resp, void *appdata_ptr);
  void *appdata_ptr;
};

enum {
  TD_PAM_SUCCESS = 0,
  TD_PAM_TTY = 3,
  TD_PAM_USER = 2,
  TD_PAM_CONV_ERR = 19,
};

static int td_conv(int num_msg, const struct pam_message **msg,
                   struct pam_response **resp, void *appdata) {
  (void)num_msg;
  (void)msg;
  (void)resp;
  (void)appdata;
  return TD_PAM_CONV_ERR; /* the session stack must not prompt */
}

typedef int (*start_fn)(const char *, const char *, const struct pam_conv *,
                        pam_handle_t **);
typedef int (*end_fn)(pam_handle_t *, int);
typedef int (*item_fn)(pam_handle_t *, int, const void *);
typedef int (*session_fn)(pam_handle_t *, int);
typedef int (*putenv_fn)(pam_handle_t *, const char *);
typedef char **(*envlist_fn)(pam_handle_t *);

struct pam_api {
  void *lib;
  start_fn start;
  end_fn end;
  item_fn set_item;
  session_fn open_session;
  session_fn close_session;
  putenv_fn putenv;
  envlist_fn getenvlist;
};

static int pam_load(struct pam_api *api) {
  memset(api, 0, sizeof(*api));
  api->lib = dlopen("libpam.so.0", RTLD_NOW);
  if (api->lib == NULL) {
    return -1;
  }
#define TD_SYM(field, name)                                                    \
  do {                                                                         \
    *(void **)(&api->field) = dlsym(api->lib, name);                           \
    if (api->field == NULL) {                                                  \
      dlclose(api->lib);                                                       \
      api->lib = NULL;                                                         \
      return -1;                                                               \
    }                                                                          \
  } while (0)
  TD_SYM(start, "pam_start");
  TD_SYM(end, "pam_end");
  TD_SYM(set_item, "pam_set_item");
  TD_SYM(open_session, "pam_open_session");
  TD_SYM(close_session, "pam_close_session");
  TD_SYM(putenv, "pam_putenv");
  TD_SYM(getenvlist, "pam_getenvlist");
#undef TD_SYM
  return 0;
}

static void write_env(const char *path, char **pam_env, const char *user,
                      const char *tty) {
  if (path == NULL) {
    return;
  }
  FILE *f = fopen(path, "w");
  if (f == NULL) {
    return;
  }
  fprintf(f, "TD_LOGIN_USER=%s\nTD_LOGIN_TTY=%s\nXDG_SESSION_TYPE=wayland\n",
          user != NULL ? user : "root", tty != NULL ? tty : "tty1");
  for (char **e = pam_env; e != NULL && *e != NULL; e++) {
    if (strncmp(*e, "XDG_", 4) == 0 || strncmp(*e, "WAYLAND_", 8) == 0) {
      fprintf(f, "%s\n", *e);
    }
  }
  fclose(f);
  chmod(path, 0644);
}

int main(int argc, char **argv) {
  const char *service = "tmos-session";
  const char *user = "root";
  const char *tty = "/dev/tty1";
  const char *env_path = "/run/tmos/session-env";
  int cmd_at = -1;

  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--service") == 0 && i + 1 < argc) {
      service = argv[++i];
    } else if (strcmp(argv[i], "--user") == 0 && i + 1 < argc) {
      user = argv[++i];
    } else if (strcmp(argv[i], "--tty") == 0 && i + 1 < argc) {
      tty = argv[++i];
    } else if (strcmp(argv[i], "--env-out") == 0 && i + 1 < argc) {
      env_path = argv[++i];
    } else if (strcmp(argv[i], "--") == 0) {
      cmd_at = i + 1;
      break;
    }
  }
  if (cmd_at <= 0 || cmd_at >= argc) {
    fprintf(stderr, "usage: %s [--service S] [--user U] [--tty T] "
                    "[--env-out P] -- CMD [ARG...]\n",
            TD_MODULE_NAME);
    return 2;
  }

  struct pam_api api;
  pam_handle_t *ph = NULL;
  char **pam_env = NULL;
  int opened = 0;
  if (pam_load(&api) == 0) {
    struct pam_conv conv = {.conv = td_conv, .appdata_ptr = NULL};
    int rc = api.start(service, user, &conv, &ph);
    if (rc == TD_PAM_SUCCESS) {
      (void)api.set_item(ph, TD_PAM_USER, user);
      (void)api.set_item(ph, TD_PAM_TTY, tty);
      (void)api.putenv(ph, "XDG_SESSION_TYPE=wayland");
      (void)api.putenv(ph, "XDG_SEAT=seat0");
      rc = api.open_session(ph, 0);
      if (rc == TD_PAM_SUCCESS) {
        opened = 1;
        pam_env = api.getenvlist(ph);
        printf("td-login: pam session opened user=%s service=%s\n", user,
               service);
        fflush(stdout);
      } else {
        fprintf(stderr, "td-login: pam_open_session failed rc=%d (running "
                        "without a logind session)\n",
                rc);
      }
    } else {
      fprintf(stderr, "td-login: pam_start failed rc=%d\n", rc);
    }
  } else {
    fprintf(stderr, "td-login: libpam unavailable; running directly\n");
  }

  write_env(env_path, pam_env, user, tty);

  pid_t pid = fork();
  if (pid < 0) {
    fprintf(stderr, "td-login: fork failed: %s\n", strerror(errno));
    if (opened) {
      (void)api.close_session(ph, 0);
      (void)api.end(ph, 0);
    }
    return 1;
  }
  if (pid == 0) {
    if (pam_env != NULL) {
      for (char **e = pam_env; *e != NULL; e++) {
        char *eq = strchr(*e, '=');
        if (eq == NULL) {
          continue;
        }
        *eq = '\0';
        (void)setenv(*e, eq + 1, 1);
        *eq = '=';
      }
      if (pam_env != NULL) {
        free(pam_env);
      }
    }
    (void)setenv("XDG_SESSION_TYPE", "wayland", 0);
    execvp(argv[cmd_at], &argv[cmd_at]);
    fprintf(stderr, "td-login: cannot exec %s: %s\n", argv[cmd_at],
            strerror(errno));
    _exit(127);
  }

  int status = 0;
  (void)waitpid(pid, &status, 0);
  if (opened) {
    (void)api.close_session(ph, 0);
    (void)api.end(ph, 0);
    printf("td-login: pam session closed\n");
    fflush(stdout);
    dlclose(api.lib);
  }
  if (WIFEXITED(status)) {
    return WEXITSTATUS(status);
  }
  return 1;
}