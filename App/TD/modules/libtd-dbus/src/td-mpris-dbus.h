/* td-mpris-dbus.h — org.mpris.MediaPlayer2.Player D-Bus property codec
 * (phase M7; no libdbus dependency).
 *
 * The panel learns a player's state by calling org.freedesktop.DBus.Properties
 * (GetAll / Get on org.mpris.MediaPlayer2.Player) and by watching
 * PropertiesChanged.  Both carry an a{sv} dictionary; this file decodes it into
 * a plain state struct (kept free of libtd-widget types) and builds the small
 * method-call bodies the panel sends back.  The wire codec is pure.
 */
#ifndef TD_MPRIS_DBUS_H
#define TD_MPRIS_DBUS_H

#include <stddef.h>
#include <stdint.h>

#include "td-msg.h"

#define TD_MPRIS_DBUS_NAME "org.mpris.MediaPlayer2"
#define TD_MPRIS_DBUS_PATH "/org/mpris/MediaPlayer2"
#define TD_MPRIS_DBUS_PLAYER_IFACE "org.mpris.MediaPlayer2.Player"
#define TD_MPRIS_DBUS_PROPS_IFACE "org.freedesktop.DBus.Properties"

#define TD_MPRIS_DBUS_STR_MAX 256
#define TD_MPRIS_DBUS_MAX_ARTISTS 4

typedef struct {
  int playback_status; /* -1 unknown; 0 stopped, 1 paused, 2 playing */
  int loop_status;     /* -1 unknown; 0 none, 1 track, 2 playlist */
  int shuffle;         /* -1 unknown */
  int volume_pct;      /* -1 unknown; otherwise 0..100 */
  int64_t position_us; /* -1 unknown */
  int64_t length_us;   /* -1 unknown */
  int can_play;        /* -1 unknown, else 0/1 */
  int can_pause;
  int can_go_next;
  int can_go_previous;
  int can_seek;
  char title[TD_MPRIS_DBUS_STR_MAX];
  char album[TD_MPRIS_DBUS_STR_MAX];
  size_t artist_count;
  char artists[TD_MPRIS_DBUS_MAX_ARTISTS][TD_MPRIS_DBUS_STR_MAX];
} td_mpris_dbus_state;

/* Reset every field to "unknown" / empty.  `out` may be NULL. */
void td_mpris_dbus_state_init(td_mpris_dbus_state *out);

/* Decode an a{sv} of player properties (the GetAll return body or the
 * PropertiesChanged `changed` dictionary).  Keys understood: PlaybackStatus,
 * LoopStatus, Shuffle, Volume, Position, CanPlay/CanPause/CanGoNext/
 * CanGoPrevious/CanSeek and Metadata (xesam:title, xesam:album, xesam:artist,
 * mpris:length).  Unknown keys are skipped by type.  Fields not present keep
 * their previous value, so a partial PropertiesChanged can be merged.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO (malformed or unsupported variant type). */
int td_mpris_dbus_parse_properties(const void *body, size_t body_len,
                                   td_mpris_dbus_state *out);

/* Decode the body of org.freedesktop.DBus.Properties.PropertiesChanged:
 * (s interface_name, a{sv} changed, as invalidated).  Only `changed` is
 * merged into `out`; `interface` receives the interface name (may be NULL).
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO. */
int td_mpris_dbus_parse_properties_changed(const void *body, size_t body_len,
                                           char *interface, size_t icap,
                                           td_mpris_dbus_state *out);

/* --- method-call bodies --- */

/* Properties.GetAll(s) */
int td_mpris_dbus_build_get_all(const char *interface, void *out, size_t cap,
                                size_t *out_len);

/* Properties.Get(ss) */
int td_mpris_dbus_build_get(const char *interface, const char *property,
                            void *out, size_t cap, size_t *out_len);

/* Properties.Set(ssv) with Variant<double> Volume in 0..100 percent. */
int td_mpris_dbus_build_set_volume(int pct, void *out, size_t cap,
                                   size_t *out_len);

/* Properties.Set(ssv) with Variant<s> LoopStatus ("None"/"Track"/"Playlist").
 * An unknown status is TD_ERR_INVALID. */
int td_mpris_dbus_build_set_loop_status(const char *status, void *out,
                                        size_t cap, size_t *out_len);

/* Properties.Set(ssv) with Variant<bool> Shuffle. */
int td_mpris_dbus_build_set_shuffle(int on, void *out, size_t cap,
                                    size_t *out_len);

/* Empty body for Play / Pause / PlayPause / Next / Previous / Stop. */
int td_mpris_dbus_build_empty(void *out, size_t cap, size_t *out_len);

/* Player.Seek(x) with a relative offset in microseconds. */
int td_mpris_dbus_build_seek(int64_t offset_us, void *out, size_t cap,
                             size_t *out_len);

#endif /* TD_MPRIS_DBUS_H */
