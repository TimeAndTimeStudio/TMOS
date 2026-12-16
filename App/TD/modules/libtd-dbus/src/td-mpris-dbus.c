/* td-mpris-dbus.c — org.mpris.MediaPlayer2.Player property codec (phase M7).
 *
 * Decodes the a{sv} dictionaries that Properties.GetAll / Get / PropertiesChanged
 * carry and builds the small call bodies the panel sends (GetAll, Get,
 * SetVolume, empty Play/Pause/..., Seek).  Pure codec: no socket, no libdbus.
 */
#include "td-mpris-dbus.h"

#include <stdio.h>
#include <string.h>

#include "td-error.h"

void td_mpris_dbus_state_init(td_mpris_dbus_state *out) {
  if (out == NULL) {
    return;
  }
  memset(out, 0, sizeof(*out));
  out->playback_status = -1;
  out->loop_status = -1;
  out->shuffle = -1;
  out->volume_pct = -1;
  out->position_us = -1;
  out->length_us = -1;
  out->can_play = -1;
  out->can_pause = -1;
  out->can_go_next = -1;
  out->can_go_previous = -1;
  out->can_seek = -1;
}

static int skip_value(td_dbus_reader *r, const char *sig) {
  if (sig[0] == 's' || sig[0] == 'o') {
    char scratch[TD_MPRIS_DBUS_STR_MAX];
    return td_dbus_r_string(r, scratch, sizeof(scratch)) == TD_OK
               ? TD_OK
               : TD_ERR_IO;
  }
  if (sig[0] == 'b') {
    int v = 0;
    return td_dbus_r_bool(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'y') {
    uint8_t v = 0;
    return td_dbus_r_byte(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'q') {
    uint16_t v = 0;
    return td_dbus_r_u16(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'u' || sig[0] == 'i' || sig[0] == 'h') {
    uint32_t v = 0;
    return td_dbus_r_u32(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'x' || sig[0] == 't') {
    uint64_t v = 0;
    return td_dbus_r_u64(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'd') {
    double v = 0;
    return td_dbus_r_double(r, &v) == TD_OK ? TD_OK : TD_ERR_IO;
  }
  if (sig[0] == 'a' && sig[1] == 's' && sig[2] == '\0') {
    size_t end = 0;
    if (td_dbus_r_array_open(r, 's', &end) != TD_OK) {
      return TD_ERR_IO;
    }
    while (r->pos < end) {
      char scratch[TD_MPRIS_DBUS_STR_MAX];
      if (td_dbus_r_string(r, scratch, sizeof(scratch)) != TD_OK) {
        return TD_ERR_IO;
      }
    }
    return r->pos == end ? TD_OK : TD_ERR_IO;
  }
  return TD_ERR_IO; /* unsupported variant type */
}

static int parse_metadata(td_dbus_reader *r, td_mpris_dbus_state *out) {
  size_t end = 0;
  if (td_dbus_r_array_open(r, '{', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r->pos < end) {
    if (td_dbus_r_dict_entry_begin(r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_MPRIS_DBUS_STR_MAX];
    char sig[8];
    if (td_dbus_r_string(r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }
    if (strcmp(key, "xesam:title") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(r, out->title, sizeof(out->title)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "xesam:album") == 0 && strcmp(sig, "s") == 0) {
      if (td_dbus_r_string(r, out->album, sizeof(out->album)) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "xesam:artist") == 0 && strcmp(sig, "as") == 0) {
      size_t aend = 0;
      if (td_dbus_r_array_open(r, 's', &aend) != TD_OK) {
        return TD_ERR_IO;
      }
      out->artist_count = 0;
      while (r->pos < aend) {
        char artist[TD_MPRIS_DBUS_STR_MAX];
        if (td_dbus_r_string(r, artist, sizeof(artist)) != TD_OK) {
          return TD_ERR_IO;
        }
        if (out->artist_count < TD_MPRIS_DBUS_MAX_ARTISTS) {
          snprintf(out->artists[out->artist_count],
                   sizeof(out->artists[out->artist_count]), "%s", artist);
          out->artist_count++;
        }
      }
      if (r->pos != aend) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "mpris:length") == 0 && strcmp(sig, "x") == 0) {
      uint64_t v = 0;
      if (td_dbus_r_u64(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      out->length_us = (int64_t)v;
    } else if (skip_value(r, sig) != TD_OK) {
      return TD_ERR_IO;
    }
  }
  return r->pos == end ? TD_OK : TD_ERR_IO;
}

static int parse_playback_status(const char *s) {
  if (strcmp(s, "Playing") == 0) {
    return 2;
  }
  if (strcmp(s, "Paused") == 0) {
    return 1;
  }
  if (strcmp(s, "Stopped") == 0) {
    return 0;
  }
  return -1;
}

static int parse_loop_status(const char *s) {
  if (strcmp(s, "None") == 0) {
    return 0;
  }
  if (strcmp(s, "Track") == 0) {
    return 1;
  }
  if (strcmp(s, "Playlist") == 0) {
    return 2;
  }
  return -1;
}

static int parse_bool_field(td_dbus_reader *r, int *out) {
  int v = 0;
  if (td_dbus_r_bool(r, &v) != TD_OK) {
    return TD_ERR_IO;
  }
  *out = v ? 1 : 0;
  return TD_OK;
}

/* Parse an a{sv} of player properties with the reader positioned at the array
 * length prefix.  Shared by the GetAll return and PropertiesChanged. */
static int parse_properties_array(td_dbus_reader *r,
                                  td_mpris_dbus_state *out) {
  size_t end = 0;
  if (td_dbus_r_array_open(r, '{', &end) != TD_OK) {
    return TD_ERR_IO;
  }
  while (r->pos < end) {
    if (td_dbus_r_dict_entry_begin(r) != TD_OK) {
      return TD_ERR_IO;
    }
    char key[TD_MPRIS_DBUS_STR_MAX];
    char sig[8];
    if (td_dbus_r_string(r, key, sizeof(key)) != TD_OK ||
        td_dbus_r_variant_header(r, sig, sizeof(sig)) != TD_OK) {
      return TD_ERR_IO;
    }

    if (strcmp(key, "PlaybackStatus") == 0 && strcmp(sig, "s") == 0) {
      char status[64];
      if (td_dbus_r_string(r, status, sizeof(status)) != TD_OK) {
        return TD_ERR_IO;
      }
      out->playback_status = parse_playback_status(status);
    } else if (strcmp(key, "LoopStatus") == 0 && strcmp(sig, "s") == 0) {
      char loop[64];
      if (td_dbus_r_string(r, loop, sizeof(loop)) != TD_OK) {
        return TD_ERR_IO;
      }
      out->loop_status = parse_loop_status(loop);
    } else if (strcmp(key, "Shuffle") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->shuffle) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Volume") == 0 && strcmp(sig, "d") == 0) {
      double v = 0;
      if (td_dbus_r_double(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      if (v < 0) {
        v = 0;
      }
      if (v > 1) {
        v = 1;
      }
      out->volume_pct = (int)(v * 100.0 + 0.5);
    } else if (strcmp(key, "Position") == 0 && strcmp(sig, "x") == 0) {
      uint64_t v = 0;
      if (td_dbus_r_u64(r, &v) != TD_OK) {
        return TD_ERR_IO;
      }
      out->position_us = (int64_t)v;
    } else if (strcmp(key, "CanPlay") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->can_play) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "CanPause") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->can_pause) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "CanGoNext") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->can_go_next) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "CanGoPrevious") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->can_go_previous) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "CanSeek") == 0 && strcmp(sig, "b") == 0) {
      if (parse_bool_field(r, &out->can_seek) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (strcmp(key, "Metadata") == 0 && strcmp(sig, "a{sv}") == 0) {
      if (parse_metadata(r, out) != TD_OK) {
        return TD_ERR_IO;
      }
    } else if (skip_value(r, sig) != TD_OK) {
      return TD_ERR_IO;
    }
  }
  if (r->pos != end) {
    return TD_ERR_IO;
  }
  return TD_OK;
}

int td_mpris_dbus_parse_properties(const void *body, size_t body_len,
                                   td_mpris_dbus_state *out) {
  if (body == NULL || out == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);
  return parse_properties_array(&r, out);
}

int td_mpris_dbus_parse_properties_changed(const void *body, size_t body_len,
                                           char *interface, size_t icap,
                                           td_mpris_dbus_state *out) {
  if (body == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_reader r;
  td_dbus_reader_init(&r, body, body_len);

  char iface[TD_MPRIS_DBUS_STR_MAX];
  if (td_dbus_r_string(&r, iface, sizeof(iface)) != TD_OK) {
    return TD_ERR_IO;
  }
  if (out != NULL) {
    if (parse_properties_array(&r, out) != TD_OK) {
      return TD_ERR_IO;
    }
  }
  if (interface != NULL && icap > 0) {
    snprintf(interface, icap, "%s", iface);
  }
  return TD_OK;
}

int td_mpris_dbus_build_get_all(const char *interface, void *out, size_t cap,
                                size_t *out_len) {
  if (interface == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, interface);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_mpris_dbus_build_get(const char *interface, const char *property,
                            void *out, size_t cap, size_t *out_len) {
  if (interface == NULL || property == NULL || out == NULL ||
      out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, interface);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, property);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_mpris_dbus_build_set_volume(int pct, void *out, size_t cap,
                                   size_t *out_len) {
  if (pct < 0 || pct > 100 || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, TD_MPRIS_DBUS_PLAYER_IFACE);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, "Volume");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "d");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_double(&w, (double)pct / 100.0);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_mpris_dbus_build_set_shuffle(int on, void *out, size_t cap,
                                    size_t *out_len) {
  if ((on != 0 && on != 1) || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, TD_MPRIS_DBUS_PLAYER_IFACE);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, "Shuffle");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "b");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_bool(&w, on);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_mpris_dbus_build_set_loop_status(const char *status, void *out,
                                        size_t cap, size_t *out_len) {
  if (status == NULL || out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  if (strcmp(status, "None") != 0 && strcmp(status, "Track") != 0 &&
      strcmp(status, "Playlist") != 0) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_string(&w, TD_MPRIS_DBUS_PLAYER_IFACE);
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, "LoopStatus");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_variant_header(&w, "s");
  }
  if (rc == TD_OK) {
    rc = td_dbus_w_string(&w, status);
  }
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}

int td_mpris_dbus_build_empty(void *out, size_t cap, size_t *out_len) {
  if (out_len == NULL) {
    return TD_ERR_INVALID;
  }
  (void)out;
  (void)cap;
  *out_len = 0;
  return TD_OK;
}

int td_mpris_dbus_build_seek(int64_t offset_us, void *out, size_t cap,
                             size_t *out_len) {
  if (out == NULL || out_len == NULL) {
    return TD_ERR_INVALID;
  }
  td_dbus_writer w;
  td_dbus_writer_init(&w, out, cap);
  int rc = td_dbus_w_u64(&w, (uint64_t)offset_us);
  if (rc != TD_OK) {
    return rc;
  }
  *out_len = w.len;
  return TD_OK;
}
