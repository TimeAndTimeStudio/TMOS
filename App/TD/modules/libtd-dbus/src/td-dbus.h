/* td-dbus.h — public header for libtd-dbus (phase M0 stub). */
#ifndef TD_DBUS_H
#define TD_DBUS_H

#include "td-module.h"
#include "td-msg.h"
#include "td-transport.h"
#include "td-logind.h"
#include "td-polkit.h"
#include "td-portal.h"

#define TD_DBUS_ABI_VERSION 1u

TD_MODULE_DECLARE(td_dbus_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_dbus_selftest(void);

#endif /* TD_DBUS_H */
