/* td-dbus.c — libtd-dbus stub (phase M0).  Real functionality lands in a later phase. */
#include "td-dbus.h"

#include "td-core.h"

TD_MODULE_DEFINE(td_dbus_module_info, TD_MODULE_NAME, TD_MODULE_VERSION,
                 TD_DBUS_ABI_VERSION)

int td_dbus_selftest(void) {
  if (td_module_guard(td_core_module_info(), TD_MODULE_ABI_MAGIC,
                      TD_CORE_ABI_VERSION) != TD_MODULE_OK) {
    return -1;
  }
  return 0;
}
