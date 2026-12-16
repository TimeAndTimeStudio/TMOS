/* td-input.c — libtd-input module identity + self test. */
#include "td-input.h"

#include "td-core.h"

TD_MODULE_DEFINE(td_input_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_INPUT_ABI_VERSION)

int td_input_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  /* decoder on an empty buffer is a clean no-op */
  td_input_event ev;
  if (td_evdev_parse("", 0, &ev, 1) != 0) {
    return -2;
  }
  /* scanning a missing directory yields zero devices, not a crash */
  char paths[1][TD_EVDEV_PATH_MAX];
  if (td_evdev_scan("/nonexistent/input", paths, 1) != 0) {
    return -3;
  }
  return 0;
}