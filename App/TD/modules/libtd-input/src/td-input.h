/* td-input.h — public header for libtd-input (evdev + seat, no libinput).
 *
 * M1 slice: evdev decode/enumeration, the US keymap, and the pure seat/session
 * state machine.  The logind D-Bus transport is wired in when libtd-dbus lands.
 */
#ifndef TD_INPUT_H
#define TD_INPUT_H

#include "td-evdev.h"
#include "td-module.h"
#include "td-seat.h"
#include "td-vt.h"

#define TD_INPUT_ABI_VERSION 1u

TD_MODULE_DECLARE(td_input_module_info);

/* Returns 0 when this module's libtd-core dependency satisfies its ABI guard. */
int td_input_selftest(void);

#endif /* TD_INPUT_H */