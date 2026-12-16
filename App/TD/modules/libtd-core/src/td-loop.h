/* td-loop.h — epoll based event loop with timerfd/signalfd/eventfd support. */
#ifndef TD_LOOP_H
#define TD_LOOP_H

#include <stdint.h>

typedef struct td_loop td_loop;

/* Callback receives the loop, the fd, the ready epoll events, and user data. */
typedef void (*td_loop_cb)(td_loop *loop, int fd, uint32_t events, void *user);

td_loop *td_loop_new(void);
void td_loop_free(td_loop *loop);

/* Register an already-open fd. */
int td_loop_add(td_loop *loop, int fd, uint32_t events, td_loop_cb cb,
                void *user);
int td_loop_remove(td_loop *loop, int fd);

/* Create a timerfd. interval_ms == 0 -> one shot. */
int td_loop_add_timer(td_loop *loop, uint64_t initial_ms, uint64_t interval_ms,
                      td_loop_cb cb, void *user);

/* Create a signalfd for one signal (blocked in the calling thread). */
int td_loop_add_signal(td_loop *loop, int signo, td_loop_cb cb, void *user);

/* Create an eventfd used for cross-thread wakeups. */
int td_loop_add_wakeup(td_loop *loop, td_loop_cb cb, void *user);

/* Run until td_loop_quit() (or a callback quits). */
int td_loop_run(td_loop *loop);
/* Single iteration with timeout (ms, -1 = block). */
int td_loop_run_once(td_loop *loop, int timeout_ms);

void td_loop_quit(td_loop *loop);
int td_loop_is_quitting(const td_loop *loop);

/* Wake the loop from another thread. */
int td_loop_wakeup(td_loop *loop);

#endif /* TD_LOOP_H */
