/* td-loop.c — epoll event loop (epoll + timerfd + signalfd + eventfd). */
#include "td-loop.h"

#include <errno.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <sys/epoll.h>
#include <sys/eventfd.h>
#include <sys/signalfd.h>
#include <sys/timerfd.h>
#include <unistd.h>

#include "td-error.h"

enum td_fd_kind { TD_FD_GENERIC = 0, TD_FD_TIMER, TD_FD_SIGNAL, TD_FD_WAKEUP };

struct td_entry {
  int fd;
  uint32_t events;
  td_loop_cb cb;
  void *user;
  enum td_fd_kind kind;
};

struct td_loop {
  int epfd;
  int wake_fd;
  int quit;
  struct td_entry **entries; /* stable pointers, indexed sparsely */
  size_t count;
  size_t cap;
};

static int entries_grow(td_loop *loop) {
  if (loop->count < loop->cap) {
    return TD_OK;
  }
  size_t ncap = loop->cap ? loop->cap * 2 : 8;
  struct td_entry **grown = realloc(loop->entries, ncap * sizeof(*grown));
  if (grown == NULL) {
    return TD_ERR_NOMEM;
  }
  loop->entries = grown;
  loop->cap = ncap;
  return TD_OK;
}

static struct td_entry *entry_find(td_loop *loop, int fd) {
  for (size_t i = 0; i < loop->count; i++) {
    if (loop->entries[i]->fd == fd) {
      return loop->entries[i];
    }
  }
  return NULL;
}

static int entry_register(td_loop *loop, int fd, uint32_t events, td_loop_cb cb,
                          void *user, enum td_fd_kind kind) {
  if (loop == NULL || fd < 0 || cb == NULL) {
    return TD_ERR_INVALID;
  }
  if (entry_find(loop, fd) != NULL) {
    return TD_ERR_INVALID;
  }
  struct td_entry *e = calloc(1, sizeof(*e));
  if (e == NULL) {
    return TD_ERR_NOMEM;
  }
  e->fd = fd;
  e->events = events;
  e->cb = cb;
  e->user = user;
  e->kind = kind;

  struct epoll_event ev;
  memset(&ev, 0, sizeof(ev));
  ev.events = events;
  ev.data.ptr = e;
  if (epoll_ctl(loop->epfd, EPOLL_CTL_ADD, fd, &ev) != 0) {
    free(e);
    return TD_ERR_IO;
  }
  if (entries_grow(loop) != TD_OK) {
    epoll_ctl(loop->epfd, EPOLL_CTL_DEL, fd, NULL);
    free(e);
    return TD_ERR_NOMEM;
  }
  loop->entries[loop->count++] = e;
  return TD_OK;
}

td_loop *td_loop_new(void) {
  td_loop *loop = calloc(1, sizeof(*loop));
  if (loop == NULL) {
    return NULL;
  }
  loop->epfd = epoll_create1(EPOLL_CLOEXEC);
  if (loop->epfd < 0) {
    free(loop);
    return NULL;
  }
  loop->wake_fd = -1;
  return loop;
}

static void entry_destroy(td_loop *loop, struct td_entry *e) {
  epoll_ctl(loop->epfd, EPOLL_CTL_DEL, e->fd, NULL);
  if (e->kind != TD_FD_GENERIC) {
    close(e->fd);
  }
  for (size_t i = 0; i < loop->count; i++) {
    if (loop->entries[i] == e) {
      loop->entries[i] = loop->entries[--loop->count];
      break;
    }
  }
  free(e);
}

void td_loop_free(td_loop *loop) {
  if (loop == NULL) {
    return;
  }
  while (loop->count > 0) {
    entry_destroy(loop, loop->entries[0]);
  }
  free(loop->entries);
  close(loop->epfd);
  free(loop);
}

int td_loop_add(td_loop *loop, int fd, uint32_t events, td_loop_cb cb,
                void *user) {
  return entry_register(loop, fd, events, cb, user, TD_FD_GENERIC);
}

int td_loop_remove(td_loop *loop, int fd) {
  if (loop == NULL) {
    return TD_ERR_INVALID;
  }
  struct td_entry *e = entry_find(loop, fd);
  if (e == NULL) {
    return TD_ERR_NOTFOUND;
  }
  entry_destroy(loop, e);
  return TD_OK;
}

int td_loop_add_timer(td_loop *loop, uint64_t initial_ms, uint64_t interval_ms,
                      td_loop_cb cb, void *user) {
  int tfd = timerfd_create(CLOCK_MONOTONIC, TFD_NONBLOCK | TFD_CLOEXEC);
  if (tfd < 0) {
    return TD_ERR_IO;
  }
  struct itimerspec its;
  memset(&its, 0, sizeof(its));
  its.it_value.tv_sec = (time_t)(initial_ms / 1000);
  its.it_value.tv_nsec = (long)((initial_ms % 1000) * 1000000);
  if (initial_ms == 0) {
    its.it_value.tv_nsec = 1; /* fire immediately */
  }
  its.it_interval.tv_sec = (time_t)(interval_ms / 1000);
  its.it_interval.tv_nsec = (long)((interval_ms % 1000) * 1000000);
  if (timerfd_settime(tfd, 0, &its, NULL) != 0) {
    close(tfd);
    return TD_ERR_IO;
  }
  int rc = entry_register(loop, tfd, EPOLLIN, cb, user, TD_FD_TIMER);
  if (rc != TD_OK) {
    close(tfd);
  }
  return rc;
}

int td_loop_add_signal(td_loop *loop, int signo, td_loop_cb cb, void *user) {
  sigset_t mask;
  sigemptyset(&mask);
  sigaddset(&mask, signo);
  if (sigprocmask(SIG_BLOCK, &mask, NULL) != 0) {
    return TD_ERR_IO;
  }
  int sfd = signalfd(-1, &mask, SFD_NONBLOCK | SFD_CLOEXEC);
  if (sfd < 0) {
    return TD_ERR_IO;
  }
  int rc = entry_register(loop, sfd, EPOLLIN, cb, user, TD_FD_SIGNAL);
  if (rc != TD_OK) {
    close(sfd);
  }
  return rc;
}

int td_loop_add_wakeup(td_loop *loop, td_loop_cb cb, void *user) {
  int efd = eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
  if (efd < 0) {
    return TD_ERR_IO;
  }
  if (loop->wake_fd >= 0) {
    close(efd);
    return TD_ERR_INVALID;
  }
  loop->wake_fd = efd;
  int rc = entry_register(loop, efd, EPOLLIN, cb, user, TD_FD_WAKEUP);
  if (rc != TD_OK) {
    loop->wake_fd = -1;
    close(efd);
  }
  return rc;
}

static void drain_kind(struct td_entry *e) {
  unsigned char buf[256];
  if (e->kind == TD_FD_TIMER || e->kind == TD_FD_WAKEUP) {
    (void)read(e->fd, buf, sizeof(uint64_t));
  } else if (e->kind == TD_FD_SIGNAL) {
    (void)read(e->fd, buf, sizeof(struct signalfd_siginfo));
  }
}

int td_loop_run_once(td_loop *loop, int timeout_ms) {
  struct epoll_event evs[32];
  int n;
  do {
    n = epoll_wait(loop->epfd, evs, 32, timeout_ms);
  } while (n < 0 && errno == EINTR);

  if (n < 0) {
    return TD_ERR_IO;
  }
  for (int i = 0; i < n && !loop->quit; i++) {
    struct td_entry *e = evs[i].data.ptr;
    uint32_t events = evs[i].events;
    drain_kind(e);
    e->cb(loop, e->fd, events, e->user);
  }
  return n;
}

int td_loop_run(td_loop *loop) {
  while (!loop->quit) {
    int rc = td_loop_run_once(loop, -1);
    if (rc < 0) {
      return rc;
    }
  }
  return TD_OK;
}

void td_loop_quit(td_loop *loop) {
  if (loop != NULL) {
    loop->quit = 1;
  }
}

int td_loop_is_quitting(const td_loop *loop) {
  return loop != NULL && loop->quit;
}

int td_loop_wakeup(td_loop *loop) {
  if (loop == NULL || loop->wake_fd < 0) {
    return TD_ERR_INVALID;
  }
  uint64_t one = 1;
  if (write(loop->wake_fd, &one, sizeof(one)) != (ssize_t)sizeof(one)) {
    return TD_ERR_IO;
  }
  return TD_OK;
}
