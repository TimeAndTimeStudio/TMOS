/* td-config.h — TD config store (client + schema glue).
 *
 * A minimal key/value store that parses/serializes the per-module
 * `td-<module>.conf` format (line oriented `key = value`, `#` comments),
 * with get/set and change notification.
 */
#ifndef TD_CONFIG_H
#define TD_CONFIG_H

#include <stddef.h>

#include "td-module.h"

#define TD_CONFIG_ABI_VERSION 1u

typedef struct td_config td_config;

/* Disposition of a store: name is the module namespace (e.g. "td-shell"). */
td_config *td_config_new(const char *namespace);
void td_config_free(td_config *cfg);

/* Parse a file into the store (replacing current contents). Missing file is an
 * error; use td_config_load_or_empty for optional configs. */
int td_config_load(td_config *cfg, const char *path);
int td_config_load_or_empty(td_config *cfg, const char *path);

/* Re-read `path` into `cfg` and apply only the differences: added or changed
 * keys go through td_config_set, removed keys through td_config_unset, so the
 * watchers registered on `cfg` fire once per changed key (external editors and
 * td-settings write the file; a shell reloads it live).  A load error leaves
 * `cfg` untouched.  `changed` (optional) receives the number of keys touched.
 * TD_OK / TD_ERR_INVALID / TD_ERR_IO / TD_ERR_NOMEM. */
int td_config_reload(td_config *cfg, const char *path, int *changed);

/* Serialize the store deterministically (sorted keys) to a file. */
int td_config_save(const td_config *cfg, const char *path);

/* get: returns value pointer or NULL when unset. */
const char *td_config_get(const td_config *cfg, const char *key);
/* get with fallback: returns 0 and sets *out (never NULL) always. */
int td_config_get_str(const td_config *cfg, const char *key, const char *fallback,
                      const char **out);

int td_config_set(td_config *cfg, const char *key, const char *value);
int td_config_unset(td_config *cfg, const char *key);
size_t td_config_count(const td_config *cfg);
const char *td_config_namespace(const td_config *cfg);

/* Change notification. key == NULL watches every key. */
typedef void (*td_config_changed_cb)(const char *key, const char *value,
                                     void *user);
int td_config_watch(td_config *cfg, const char *key, td_config_changed_cb cb,
                    void *user);
int td_config_unwatch(td_config *cfg, int handle);

/* --- typed values + per-module schema (plan §7 M5) --- */

typedef enum {
  TD_CFG_STR = 0,
  TD_CFG_INT,
  TD_CFG_BOOL,
} td_config_type;

/* Parse an integer (base 10, optional sign, surrounding blanks ignored) into
 * *out; TD_OK or TD_ERR_INVALID (also on overflow / trailing junk). */
int td_config_parse_int(const char *s, int *out);
/* Parse a boolean: true/false, yes/no, on/off, 1/0 (case-insensitive). */
int td_config_parse_bool(const char *s, int *out);

/* Typed reads: the fallback is used when the key is unset or unparsable. */
int td_config_get_int(const td_config *cfg, const char *key, int fallback,
                      int *out);
int td_config_get_bool(const td_config *cfg, const char *key, int fallback,
                       int *out);

/* Typed writes (canonical: base-10 ints, "true"/"false" bools). */
int td_config_set_int(td_config *cfg, const char *key, int value);
int td_config_set_bool(td_config *cfg, const char *key, int value);

/* A per-module schema: the known keys, their type, and default text. */
typedef struct {
  const char *key;
  td_config_type type;
  const char *def; /* default value as text (NULL for strings == "") */
} td_config_field;

typedef struct {
  const td_config_field *fields;
  size_t count;
} td_config_schema;

/* Set every unset schema key to its default; reports how many were applied. */
int td_config_schema_defaults(td_config *cfg, const td_config_schema *schema,
                              size_t *out_applied);
/* Check the set values match their declared type; on mismatch returns
 * TD_ERR_INVALID and, when non-NULL, sets *bad_key to the first offender. */
int td_config_schema_validate(const td_config *cfg,
                              const td_config_schema *schema,
                              const char **bad_key);

/* --- schema version + migration (plan §7 M5) --- */

/* The store tracks its schema version in the reserved key `config-version`. */
#define TD_CONFIG_KEY_VERSION "config-version"
#define TD_CONFIG_VERSION_CURRENT 1

int td_config_get_version(const td_config *cfg); /* 0 when unset/unparsable */
int td_config_set_version(td_config *cfg, int version);

/* One migration step: rewrite the store from `from_version` to `from_version+1`
 * (return TD_OK / an error).  `user` is the caller's context. */
typedef struct {
  int from_version;
  int (*apply)(td_config *cfg, void *user);
  void *user;
} td_config_migration;

/* Apply migrations in order until the store reaches `target_version`.  Each step
 * must exist; the version is bumped only after a step succeeds.  A store already
 * at (or above) the target is a no-op / error respectively. */
int td_config_migrate(td_config *cfg, int target_version,
                      const td_config_migration *migs, size_t count);

/* A reusable migration body: rename keys (user points at a td_config_rename_set).
 * A missing source key is skipped; the value is preserved under the new key. */
typedef struct {
  const char *from_key;
  const char *to_key;
} td_config_rename;

typedef struct {
  const td_config_rename *renames;
  size_t count;
} td_config_rename_set;

int td_config_apply_renames(td_config *cfg, void *user);

/* --- power / idle / blank / lock policy (plan §7 M5, td-settingsd) --- */

typedef enum {
  TD_POWER_NONE = 0,
  TD_POWER_DIM,
  TD_POWER_BLANK,
  TD_POWER_LOCK,
  TD_POWER_SUSPEND,
} td_power_action;

/* Idle thresholds in seconds; 0 disables that stage.  `lock_on_blank` locks the
 * screen as soon as it blanks (instead of at a later lock threshold). */
typedef struct {
  int dim_sec;
  int blank_sec;
  int lock_sec;
  int suspend_sec;
  int lock_on_blank;
} td_power_policy;

/* The "apps" defaults: dim 300s, blank 600s, no lock/suspend, no lock-on-blank. */
void td_power_policy_default(td_power_policy *p);

/* Read the policy from config keys `idle-dim`/`idle-blank`/`idle-lock`/
 * `idle-suspend`/`idle-lock-on-blank`, falling back to the defaults for unset
 * or negative values. */
int td_power_policy_from_config(const td_config *cfg, td_power_policy *p);

/* The action due after `idle_sec` seconds idle (the most advanced stage whose
 * threshold is reached); TD_POWER_NONE when nothing is due. */
td_power_action td_power_at(const td_power_policy *p, int idle_sec);

/* Canonical action name ("none"/"dim"/"blank"/"lock"/"suspend"); NULL if bad. */
const char *td_power_action_name(td_power_action a);

/* --- keyboard layout en/th + toggle (plan §7 M5, td-settingsd) --- */

typedef enum {
  TD_KBD_EN = 0,
  TD_KBD_TH,
} td_kbd_layout;

/* Names: `td_kbd_layout_name` -> "en"/"th"; `td_kbd_layout_xkb` -> "us"/"th"
 * (the XKB layout names).  NULL for an out-of-range layout. */
const char *td_kbd_layout_name(td_kbd_layout l);
const char *td_kbd_layout_xkb(td_kbd_layout l);
/* Parse a layout ("en"/"us"/"th", or a locale's primary subtag) -> TD_OK or
 * TD_ERR_INVALID. */
int td_kbd_layout_parse(const char *s, td_kbd_layout *out);

typedef struct td_kbd td_kbd;

td_kbd *td_kbd_create(void); /* starts on English */
void td_kbd_destroy(td_kbd *k);

td_kbd_layout td_kbd_active(const td_kbd *k); /* EN when k is NULL */
int td_kbd_select(td_kbd *k, td_kbd_layout l); /* TD_OK / TD_ERR_INVALID */
int td_kbd_toggle(td_kbd *k);  /* switch, return the new layout (or TD_ERR_INVALID) */
int td_kbd_other(td_kbd_layout l); /* the other layout, or TD_ERR_INVALID */

/* Toggle chord (`grp:ctrl_space_toggle`): Ctrl held + Space (evdev KEY_SPACE). */
#define TD_KBD_TOGGLE_KEYCODE 57
int td_kbd_is_toggle(int ctrl_down, uint16_t keycode);

/* Read the initial layout from the config key `keyboard-layout` (default EN). */
int td_kbd_layout_from_config(const td_config *cfg, td_kbd_layout *out);

/* --- media keys (plan §7 M5; fed to the OSD (M4) + libtd-audio (M7)) --- */

typedef enum {
  TD_MEDIA_NONE = 0,
  TD_MEDIA_VOLUME_UP,
  TD_MEDIA_VOLUME_DOWN,
  TD_MEDIA_VOLUME_MUTE,
  TD_MEDIA_BRIGHTNESS_UP,
  TD_MEDIA_BRIGHTNESS_DOWN,
} td_media;

/* Media key evdev codes (linux/input-event-codes.h). */
enum {
  TD_MEDIA_KEY_MUTE = 113,           /* KEY_MUTE */
  TD_MEDIA_KEY_VOLUMEDOWN = 114,     /* KEY_VOLUMEDOWN */
  TD_MEDIA_KEY_VOLUMEUP = 115,       /* KEY_VOLUMEUP */
  TD_MEDIA_KEY_BRIGHTNESSDOWN = 224, /* KEY_BRIGHTNESSDOWN */
  TD_MEDIA_KEY_BRIGHTNESSUP = 225,   /* KEY_BRIGHTNESSUP */
};

/* Map an evdev keycode to a media action, or TD_MEDIA_NONE. */
td_media td_media_from_key(uint16_t keycode);
const char *td_media_name(td_media m); /* NULL when out of range */

/* What the action changes: volume or brightness.  The caller maps this to its
 * OSD kind (volume -> TD_OSD_VOLUME, brightness -> TD_OSD_BRIGHTNESS). */
typedef enum {
  TD_MEDIA_TARGET_NONE = 0,
  TD_MEDIA_TARGET_VOLUME,
  TD_MEDIA_TARGET_BRIGHTNESS,
} td_media_target;

td_media_target td_media_target_of(td_media m);
/* Step to apply to the level (+1 up, -1 down, 0 for mute/none). */
int td_media_delta(td_media m);
/* Non-zero when the action toggles mute. */
int td_media_is_mute(td_media m);

/* --- settings panels (plan 4.6.6) --- */

/* Only Wi-Fi/Network and Mouse are shown by default; the rest are hidden. */
typedef enum {
  TD_PANEL_WIFI_NETWORK = 0,
  TD_PANEL_MOUSE,
  TD_PANEL_APPLICATIONS,
  TD_PANEL_APPEARANCE,
  TD_PANEL_NOTIFICATIONS,
  TD_PANEL_SOUND,
  TD_PANEL_PRIVACY,
  TD_PANEL_PRINTERS,
  TD_PANEL_ONLINE_ACCOUNTS,
  TD_PANEL_ACCESSIBILITY,
  TD_PANEL_SEARCH,
  TD_PANEL_DATETIME,
  TD_PANEL_REGION_LANGUAGE,
  TD_PANEL_WELLBEING,
  TD_PANEL_COUNT,
} td_panel;

/* Stable id ("wifi-network", "mouse", ...); NULL for an out-of-range panel. */
const char *td_panel_id(td_panel p);
/* The built-in visibility (1 for Wi-Fi/Network and Mouse, 0 otherwise). */
int td_panel_default_visible(td_panel p);

typedef struct td_panels td_panels;

td_panels *td_panels_create(void); /* starts at the built-in visibility */
void td_panels_destroy(td_panels *ps);

int td_panels_set(td_panels *ps, td_panel p, int visible); /* TD_OK/INVALID */
int td_panels_visible(const td_panels *ps, td_panel p);    /* 1/0, -1 if bad */

/* Visible panels in enum (display) order; writes up to `max` indices and the
 * total count.  `out` may be NULL only when max is 0. */
int td_panels_list(const td_panels *ps, int *out, size_t max,
                   size_t *out_count);

/* Apply config overrides: key `panel-<id>` = true/false. */
int td_panels_from_config(td_panels *ps, const td_config *cfg);

/* --- configurable shortcuts (plan §7 M5; feeds the libtd-widget keymap) --- */

/* The six built-in shell shortcuts.  This model owns the chord strings and the
 * `shortcut-<action>` config keys; the shell turns them into a real keymap via
 * `td_keymap_parse` (libtd-widget). */
typedef enum {
  TD_SHORTCUT_CONTROL_CENTER = 0, /* Super+A */
  TD_SHORTCUT_LAUNCH_TMC,         /* Super+C */
  TD_SHORTCUT_LOCK,               /* Super+L */
  TD_SHORTCUT_SCREENSHOT,         /* Print */
  TD_SHORTCUT_WORKSPACE_PREV,     /* Super+PgUp */
  TD_SHORTCUT_WORKSPACE_NEXT,     /* Super+PgDn */
  TD_SHORTCUT_COUNT,
} td_shortcut;

/* Canonical action name ("control-center", ...); NULL for an out-of-range
 * shortcut. */
const char *td_shortcut_action(td_shortcut s);
/* The built-in chord text ("Super+A", ...); NULL for an out-of-range shortcut. */
const char *td_shortcut_default_chord(td_shortcut s);
/* Parse an action name back into a shortcut (TD_OK / TD_ERR_INVALID). */
int td_shortcut_parse(const char *action, td_shortcut *out);

typedef struct td_shortcuts td_shortcuts;

td_shortcuts *td_shortcuts_create(void); /* starts at the built-in defaults */
void td_shortcuts_destroy(td_shortcuts *sc);

/* Set `s`'s chord; a NULL/empty chord resets it to the built-in default.  A
 * chord that is too long (or contains '=' / a newline) is rejected. */
int td_shortcuts_set(td_shortcuts *sc, td_shortcut s, const char *chord);
/* The effective chord text for `s`, or NULL when sc/s are bad. */
const char *td_shortcuts_chord(const td_shortcuts *sc, td_shortcut s);

/* Apply config overrides: key `shortcut-<action>` = <chord>. */
int td_shortcuts_from_config(td_shortcuts *sc, const td_config *cfg);

/* Serialize as `chord = action\n` lines (for `td_keymap_parse`).  Always sets
 * *len to the full length; returns TD_ERR_IO when it does not fit in `cap`
 * (including the NUL), else TD_OK. */
int td_shortcuts_to_text(const td_shortcuts *sc, char *out, size_t cap,
                         size_t *len);

/* --- feature toggles (plan §7 M5: "เปิด/ปิดฟีเจอร์ตามค่าที่บันทึก") --- */

/* The stored toggles the shell/compositor read at start-up.  Defaults follow the
 * plan: animations off, Overview blur on, top bar hidden, notifications off
 * (MOD2 ships no notifications). */
typedef enum {
  TD_FEATURE_ANIMATIONS = 0,
  TD_FEATURE_OVERVIEW_BLUR,
  TD_FEATURE_TOPBAR_HIDDEN,
  TD_FEATURE_NOTIFICATIONS,
  TD_FEATURE_COUNT,
} td_feature;

/* The config key for a feature ("animations", "overview-blur", "topbar-hidden",
 * "notifications"); NULL for an out-of-range feature. */
const char *td_feature_key(td_feature f);
/* The built-in default (1/0); -1 for an out-of-range feature. */
int td_feature_default(td_feature f);

typedef struct td_features td_features;

td_features *td_features_create(void); /* starts at the built-in defaults */
void td_features_destroy(td_features *fs);

int td_features_set(td_features *fs, td_feature f, int enabled); /* OK/INVALID */
int td_features_enabled(const td_features *fs, td_feature f);    /* 1/0, -1 bad */

/* Apply config overrides: key `td_feature_key(f)` = true/false (unparsable
 * values keep the current/default). */
int td_features_from_config(td_features *fs, const td_config *cfg);

/* Cross-module ABI guard: non-zero when libtd-core's ABI is compatible. */
int td_config_core_abi_ok(void);

TD_MODULE_DECLARE(td_config_module_info);

#endif /* TD_CONFIG_H */
