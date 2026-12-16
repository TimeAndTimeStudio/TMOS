/* test-loop.c — epoll loop drives timerfd/signalfd/eventfd events. */
#include <signal.h>
#include <unistd.h>

#include "test.h"
#include "td-loop.h"

static int g_oneshot = 0;
static int g_repeat = 0;
static int g_signal = 0;
static int g_wake = 0;

static void on_signal(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)fd;
  (void)events;
  (void)user;
  g_signal++;
  td_loop_quit(loop);
}

static void on_wake(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)fd;
  (void)events;
  (void)user;
  g_wake++;
  td_loop_quit(loop);
}

static void on_oneshot(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)fd;
  (void)user;
  CHECK(events & 0x1u /* EPOLLIN */);
  g_oneshot++;
  td_loop_quit(loop); /* one-shot: quit on the first tick */
}

static void on_repeat(td_loop *loop, int fd, uint32_t events, void *user) {
  (void)fd;
  (void)events;
  (void)user;
  g_repeat++;
  if (g_repeat >= 3) {
    td_loop_quit(loop);
  }
}

int main(void) {
  /* one-shot timer fires exactly once and quits the loop */
  td_loop *loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK(!td_loop_is_quitting(loop));
  CHECK_EQ_INT(td_loop_add_timer(loop, 1, 0, on_oneshot, NULL), 0);
  CHECK_EQ_INT(td_loop_run(loop), 0);
  CHECK_EQ_INT(g_oneshot, 1);
  td_loop_free(loop);

  /* repeating timer: 3 ticks then quit */
  loop = td_loop_new();
  CHECK(loop != NULL);
  CHECK_EQ_INT(td_loop_add_timer(loop, 1, 1, on_repeat, NULL), 0);
  CHECK(td_loop_run_once(loop, 50) >= 0);
  CHECK_EQ_INT(td_loop_run(loop), 0);
  CHECK(g_repeat >= 3);
  td_loop_free(loop);

  /* signalfd: raise a blocked signal, loop observes it */
  loop = td_loop_new();
  CHECK_EQ_INT(td_loop_add_signal(loop, SIGUSR1, on_signal, NULL), 0);
  CHECK(raise(SIGUSR1) == 0);
  CHECK_EQ_INT(td_loop_run(loop), 0);
  CHECK_EQ_INT(g_signal, 1);
  td_loop_free(loop);

  /* eventfd wakeup: the loop wakes and quits */
  loop = td_loop_new();
  CHECK_EQ_INT(td_loop_add_wakeup(loop, on_wake, NULL), 0);
  CHECK_EQ_INT(td_loop_wakeup(loop), 0);
  CHECK_EQ_INT(td_loop_run(loop), 0);
  CHECK_EQ_INT(g_wake, 1);
  td_loop_free(loop);

  /* removing an unknown fd is reported */
  loop = td_loop_new();
  CHECK(td_loop_remove(loop, -1) != 0);
  td_loop_free(loop);

  if (g_failures != 0) {
    fprintf(stderr, "test-loop: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-loop: ok (oneshot=%d repeat=%d signal=%d wake=%d)\n", g_oneshot,
         g_repeat, g_signal, g_wake);
  return 0;
}
