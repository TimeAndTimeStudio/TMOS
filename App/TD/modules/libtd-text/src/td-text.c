/* td-text.c — libtd-text stub (phase M0).  Real functionality lands in a later phase. */
#include "td-text.h"

#include "td-core.h"

TD_MODULE_DEFINE(td_text_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_TEXT_ABI_VERSION)

int td_text_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  return 0;
}
