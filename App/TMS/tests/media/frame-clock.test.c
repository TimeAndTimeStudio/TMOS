#define _POSIX_C_SOURCE 200809L
#include "../../src/media/frame-clock.h"
#include <assert.h>
#include <poll.h>
#include <stdio.h>
#include <time.h>
#include <unistd.h>

static uint64_t now_ns(void) {
  struct timespec now; assert(!clock_gettime(CLOCK_MONOTONIC, &now));
  return (uint64_t)now.tv_sec * 1000000000u + (uint64_t)now.tv_nsec;
}
int main(void) {
  for (unsigned fps = 30; fps <= 60; fps += 30) {
    struct tms_frame_clock clock;
    assert(!tms_frame_clock_init(&clock, fps, 0));
    /* Fake 120 frames, including work nearly as long as a vblank: preserve
     * the target period instead of waiting a second period after each draw. */
    for (unsigned i = 0; i < 120; i++) {
      assert(clock.next_ns == (uint64_t)i * clock.interval_ns);
      tms_frame_clock_advance(&clock, clock.next_ns + clock.interval_ns - 1000);
    }
    const uint64_t late = clock.next_ns + 10000000000u;
    tms_frame_clock_advance(&clock, late);
    assert(clock.next_ns == late + clock.interval_ns);
    assert(tms_frame_clock_wait_ms(&clock, late) > 0);
    assert(tms_frame_clock_wait_ms(&clock, clock.next_ns) == 0);
  }
  struct tms_frame_clock clock;
  assert(tms_frame_clock_init(&clock, 0, 0) < 0);
  /* An open, silent scrcpy input pipe must still wake for frame/privacy
   * checks. No producer thread or packets are necessary to advance time. */
  int pipe_fds[2]; assert(!pipe(pipe_fds));
  assert(!tms_frame_clock_init(&clock, 60, now_ns()));
  unsigned ticks = 0;
  const uint64_t limit = now_ns() + 2000000000u;
  while (ticks < 3 && now_ns() < limit) {
    uint64_t now = now_ns();
    if (now >= clock.next_ns) { ticks++; tms_frame_clock_advance(&clock, now); }
    struct pollfd input = {.fd = pipe_fds[0], .events = POLLIN};
    assert(poll(&input, 1, tms_frame_clock_wait_ms(&clock, now_ns())) == 0);
  }
  assert(ticks == 3);
  close(pipe_fds[0]); close(pipe_fds[1]);
  puts("Frame clock: 30/60 pacing, no catch-up burst and silent-input wakeups passed");
}
