/* test-wayland-input-latency.c — input timestamps + latency math.
 *
 * The compositor timestamps injected seat input and compares it with the KMS
 * vblank of the frame that carried it.  This fixture checks the pure microsecond
 * conversion (rounding, invalid/older timestamps) and that a real
 * td_wl_server_seat_key()/pointer motion records a CLOCK_MONOTONIC input time.
 */
#include <time.h>

#include "test.h"
#include "td-error.h"
#include "td-wayland.h"

static uint64_t now_ns(void) {
  struct timespec ts;
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

int main(void) {
  /* Pure conversion: ns -> us, floor. */
  CHECK_EQ_INT(td_wl_input_latency_us(2000000, 1000000), 1000);
  CHECK_EQ_INT(td_wl_input_latency_us(1123400, 1000000), 123); /* 0.123 ms */
  CHECK_EQ_INT(td_wl_input_latency_us(1000000, 1000000), 0);
  CHECK_EQ_INT(td_wl_input_latency_us(999999, 1000000), 0); /* older */
  CHECK_EQ_INT(td_wl_input_latency_us(0, 1000000), 0);
  CHECK_EQ_INT(td_wl_input_latency_us(2000000, 0), 0);

  td_wl_server *srv = td_wl_server_create();
  CHECK(srv != NULL);
  CHECK_EQ_INT(td_wl_server_install_seat(srv), TD_OK);
  CHECK_EQ_INT(td_wl_server_last_input_time_ns(NULL), 0);
  CHECK_EQ_INT(td_wl_server_last_input_time_ns(srv), 0);

  uint64_t before = now_ns();
  CHECK_EQ_INT(td_wl_server_seat_key(srv, 1, 30, 1), 0); /* no client */
  uint64_t key_time = td_wl_server_last_input_time_ns(srv);
  uint64_t after = now_ns();
  CHECK(key_time > 0);
  CHECK(key_time >= before && key_time <= after);

  /* Pointer motion updates the timestamp too. */
  (void)td_wl_server_seat_pointer_motion(srv, 2, 10.0, 20.0);
  uint64_t motion_time = td_wl_server_last_input_time_ns(srv);
  CHECK(motion_time >= key_time);

  /* A frame presented 7.5 ms after the input measures ~7.5 ms. */
  CHECK_EQ_INT(td_wl_input_latency_us(key_time + 7500000ull, key_time), 7500);

  td_wl_server_destroy(srv);

  if (g_failures != 0) {
    fprintf(stderr, "test-wayland-input-latency: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-wayland-input-latency: ok\n");
  return 0;
}