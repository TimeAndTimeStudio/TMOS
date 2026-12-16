#ifndef TMS_FRAME_CLOCK_H
#define TMS_FRAME_CLOCK_H

#include <limits.h>
#include <stdint.h>

struct tms_frame_clock { uint64_t interval_ns, next_ns; };
static inline int tms_frame_clock_init(struct tms_frame_clock *clock,
                                      unsigned fps, uint64_t now) {
  if (!clock || (fps != 30 && fps != 60)) return -1;
  clock->interval_ns = 1000000000u / fps;
  clock->next_ns = now;
  return 0;
}
static inline int tms_frame_clock_wait_ms(const struct tms_frame_clock *clock,
                                         uint64_t now) {
  if (now >= clock->next_ns) return 0;
  const uint64_t remaining = clock->next_ns - now;
  const uint64_t millis = remaining / 1000000u + (remaining % 1000000u != 0);
  return millis > INT_MAX ? INT_MAX : (int)millis;
}
static inline void tms_frame_clock_advance(struct tms_frame_clock *clock,
                                           uint64_t work_finished_ns) {
  const uint64_t next = clock->next_ns + clock->interval_ns;
  if (work_finished_ns > next && work_finished_ns - next >= clock->interval_ns)
    clock->next_ns = work_finished_ns + clock->interval_ns;
  else
    clock->next_ns = work_finished_ns > next ? work_finished_ns : next;
}
#endif
