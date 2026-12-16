/* td-vt.h — virtual terminal / KD ioctls for taking over a TTY (no libinput).
 *
 * When TD runs on bare metal it takes over a VT: set KD_GRAPHICS so the kernel
 * text console stops drawing, and request VT switches.  `td_vt_parse_number` is
 * the only pure part and is unit tested; the rest is the hardware path.
 */
#ifndef TD_VT_H
#define TD_VT_H

/* KD modes (mirror K_KD_TEXT / K_KD_GRAPHICS) */
#define TD_VT_MODE_TEXT 0x00
#define TD_VT_MODE_GRAPHICS 0x01

/* Pure: parse "/dev/tty3" (or "tty3") into the VT number.  Returns the VT
 * number (>= 1) or 0 when `path` is not a numbered tty. */
int td_vt_parse_number(const char *path);

/* Hardware: open a VT device read/write non-blocking; fd or negative error. */
int td_vt_open(const char *path);
int td_vt_close(int fd);

/* Set the console drawing mode (KD_GRAPHICS / KD_TEXT). */
int td_vt_set_mode(int fd, int mode);
/* Query the current mode (TD_VT_MODE_* or negative error). */
int td_vt_get_mode(int fd);

/* Ask the kernel to switch to `vt` and block until it is active (timeout_ms
 * >= 0 uses the fd's O_NONBLOCK + a poll loop; < 0 blocks in the ioctl). */
int td_vt_activate(int fd, int vt);
int td_vt_wait_active(int fd, int vt, int timeout_ms);

/* Find a free VT number (VT_OPENQRY); returns vt number or negative error. */
int td_vt_open_query(int fd);

#endif /* TD_VT_H */
