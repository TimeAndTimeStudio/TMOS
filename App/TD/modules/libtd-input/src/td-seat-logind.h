/* td-seat-logind.h — logind glue for the pure seat state machine.
 *
 * `td-seat` owns only the state transitions.  These helpers drive the real
 * logind Manager calls over an already-authenticated libtd-dbus connection and
 * fold the result into the state machine:
 *
 *   TakeControl -> td_seat_acquire (the returned fd is kept in seat->control_fd)
 *   ReleaseControl (fd close) -> td_seat_release
 *   Inhibit -> caller-owned inhibitor fd
 *
 * On a RELEASED/PAUSED seat, `td_seat_logind_acquire` is the logind-backed
 * equivalent of `td_seat_acquire`.
 */
#ifndef TD_SEAT_LOGIND_H
#define TD_SEAT_LOGIND_H

#include "td-dbus.h"
#include "td-seat.h"

/* TakeControl(seat->seat) then mark the seat ACTIVE.  `force` is forwarded to
 * logind.  Returns TD_OK, TD_ERR_BUSY if already ACTIVE, or a negative TD
 * error from the D-Bus call. */
int td_seat_logind_acquire(td_seat *seat, td_dbus_conn *conn, int force);

/* Close the control fd (releasing logind control) then mark the seat RELEASED.
 * Safe to call on a seat that was never acquired logind-side. */
int td_seat_logind_release(td_seat *seat);

/* Manager.Inhibit("sleep", "tmos", <why>, "block") -> inhibitor fd. */
int td_seat_logind_inhibit(td_dbus_conn *conn, const char *what,
                           const char *why, int *out_fd);

/* Wait for one logind signal and apply it to the seat:
 *   PrepareForSleep(true)  -> pause
 *   PrepareForSleep(false) -> resume
 *   Session.Lock           -> pause
 *   Session.Unlock         -> resume
 * Unknown signals are ignored.  *handled is 1 when a known signal was applied
 * (even if the seat was already in the requested state).  Returns TD_OK or a
 * negative TD error from the transport. */
int td_seat_logind_pump(td_seat *seat, td_dbus_conn *conn, int timeout_ms,
                        int *handled);

#endif /* TD_SEAT_LOGIND_H */