/* td-theme.c — the "apps" theme tokens (phase M4, plan 4.6.1).
 *
 * The shell/desktop UI is flat and square: border-radius 0, 1px borders, no
 * shadows, animations disabled.  This file holds the palette and the scalar
 * tokens every widget draws from, so the look stays consistent and is testable
 * without a display.  Colours are canonical 0xRRGGBBAA.
 */
#include "td-widget.h"

#include "td-error.h"

static const char *const k_theme_names[TD_THEME_COLOR_COUNT] = {
    "panel",
    "menu",
    "elevated",
    "hover",
    "hover2",
    "cc-bg",
    "cc-surface",
    "border",
    "border2",
    "text",
    "text-strong",
    "muted",
    "muted2",
    "error",
    "accent",
    "accent-selection",
    "accent-hover",
    "accent-active",
    "on-accent",
};

td_theme td_theme_default(void) {
  td_theme t;
  for (int i = 0; i < TD_THEME_COLOR_COUNT; i++) {
    t.color[i] = 0;
  }
  t.color[TD_THEME_PANEL] = 0x101010FFu;            /* #101010 */
  t.color[TD_THEME_MENU] = 0x171717FFu;             /* #171717 */
  t.color[TD_THEME_ELEVATED] = 0x1A1A1EFFu;         /* #1a1a1e */
  t.color[TD_THEME_HOVER] = 0x26262CFFu;            /* #26262c */
  t.color[TD_THEME_HOVER2] = 0x292929FFu;           /* #292929 */
  t.color[TD_THEME_CC_BG] = 0x0E0E11FFu;            /* #0e0e11 */
  t.color[TD_THEME_CC_SURFACE] = 0x1A1A1EFFu;       /* #1a1a1e */
  t.color[TD_THEME_BORDER] = 0x2C2C32FFu;           /* #2c2c32 */
  t.color[TD_THEME_BORDER2] = 0x303030FFu;          /* #303030 */
  t.color[TD_THEME_TEXT] = 0xF1F1F4FFu;             /* #f1f1f4 */
  t.color[TD_THEME_TEXT_STRONG] = 0xEEEEEEFFu;      /* #eeeeee */
  t.color[TD_THEME_MUTED] = 0x9C9CA6FFu;            /* #9c9ca6 */
  t.color[TD_THEME_MUTED2] = 0xAAAAAAFFu;           /* #aaaaaa */
  t.color[TD_THEME_ERROR] = 0xFF8B72FFu;            /* #ff8b72 */
  t.color[TD_THEME_ACCENT] = 0xFF8A1EFFu;           /* #ff8a1e */
  t.color[TD_THEME_ACCENT_SELECTION] = 0xFF7900FFu; /* #ff7900 */
  t.color[TD_THEME_ACCENT_HOVER] = 0xFF9F3FFFu;     /* #ff9f3f */
  t.color[TD_THEME_ACCENT_ACTIVE] = 0xE26E00FFu;    /* #e26e00 */
  t.color[TD_THEME_ON_ACCENT] = 0x000000FFu;        /* #000000 */
  t.radius = 0;                                     /* square everywhere */
  t.border_width = 1;
  t.shadows = 0;
  t.animations = 0;
  return t;
}

int td_theme_color_valid(td_theme_color tok) {
  return tok >= 0 && tok < TD_THEME_COLOR_COUNT ? TD_OK : TD_ERR_INVALID;
}

const char *td_theme_color_name(td_theme_color tok) {
  if (td_theme_color_valid(tok) != TD_OK) {
    return NULL;
  }
  return k_theme_names[tok];
}

int td_theme_is_flat(const td_theme *t) {
  return t != NULL && t->radius == 0 && t->shadows == 0 && t->animations == 0;
}

/* ------------------------------------------------- control colour resolver */

static void set_colors(td_ui_colors *out, uint32_t fill, uint32_t border,
                       uint32_t text) {
  out->fill = fill;
  out->border = border;
  out->text = text;
}

int td_theme_control(const td_theme *t, td_control control, td_ui_state state,
                     td_ui_colors *out) {
  if (t == NULL || out == NULL || control < 0 || control >= TD_CONTROL_COUNT ||
      state < 0 || state > TD_UI_SELECTED) {
    return TD_ERR_INVALID;
  }
  const uint32_t *c = t->color;
  uint32_t accent = c[TD_THEME_ACCENT];
  uint32_t on_accent = c[TD_THEME_ON_ACCENT];

  switch (control) {
  case TD_CONTROL_BUTTON:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_HOVER2], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_MENU], c[TD_THEME_BORDER], c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED:
      set_colors(out, accent, accent, on_accent);
      break;
    default:
      set_colors(out, c[TD_THEME_MENU], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    }
    break;

  case TD_CONTROL_TOGGLE:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_ACCENT_ACTIVE], c[TD_THEME_ACCENT_ACTIVE],
                 on_accent);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_ELEVATED], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED: /* on */
      set_colors(out, accent, accent, on_accent);
      break;
    default: /* off */
      set_colors(out, c[TD_THEME_ELEVATED], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    }
    break;

  case TD_CONTROL_SLIDER:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_ELEVATED], accent, c[TD_THEME_TEXT]);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_ELEVATED], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED: /* the filled (value) part */
      set_colors(out, accent, accent, on_accent);
      break;
    default:
      set_colors(out, c[TD_THEME_ELEVATED], c[TD_THEME_BORDER],
                 c[TD_THEME_TEXT]);
      break;
    }
    break;

  case TD_CONTROL_LIST_ROW:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_HOVER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_HOVER2], c[TD_THEME_HOVER2],
                 c[TD_THEME_TEXT]);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_MENU], c[TD_THEME_MENU], c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED:
      set_colors(out, c[TD_THEME_ACCENT_SELECTION], c[TD_THEME_ACCENT_SELECTION],
                 on_accent);
      break;
    default:
      set_colors(out, c[TD_THEME_MENU], c[TD_THEME_MENU], c[TD_THEME_TEXT]);
      break;
    }
    break;

  case TD_CONTROL_CC_TILE:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_ACCENT_ACTIVE], c[TD_THEME_ACCENT_ACTIVE],
                 on_accent);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_CC_SURFACE], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED:
      set_colors(out, accent, accent, on_accent);
      break;
    default:
      set_colors(out, c[TD_THEME_CC_SURFACE], c[TD_THEME_BORDER],
                 c[TD_THEME_TEXT]);
      break;
    }
    break;

  case TD_CONTROL_CC_SLIDER:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_BORDER], c[TD_THEME_TEXT]);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_CC_SURFACE], accent, c[TD_THEME_TEXT]);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_CC_SURFACE], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    case TD_UI_SELECTED:
      set_colors(out, accent, accent, on_accent);
      break;
    default:
      set_colors(out, c[TD_THEME_CC_SURFACE], c[TD_THEME_BORDER],
                 c[TD_THEME_TEXT]);
      break;
    }
    break;

  case TD_CONTROL_POWER_ROW: /* full-width orange action row (4.6.3) */
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_ACCENT_HOVER], c[TD_THEME_ACCENT_HOVER],
                 on_accent);
      break;
    case TD_UI_PRESSED:
      set_colors(out, c[TD_THEME_ACCENT_ACTIVE], c[TD_THEME_ACCENT_ACTIVE],
                 on_accent);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_ELEVATED], c[TD_THEME_BORDER],
                 c[TD_THEME_MUTED]);
      break;
    default: /* normal / selected */
      set_colors(out, accent, accent, on_accent);
      break;
    }
    break;

  case TD_CONTROL_PANEL:
    switch (state) {
    case TD_UI_HOVER:
      set_colors(out, c[TD_THEME_HOVER], c[TD_THEME_PANEL], c[TD_THEME_TEXT]);
      break;
    case TD_UI_DISABLED:
      set_colors(out, c[TD_THEME_PANEL], c[TD_THEME_PANEL], c[TD_THEME_MUTED]);
      break;
    default:
      set_colors(out, c[TD_THEME_PANEL], c[TD_THEME_PANEL], c[TD_THEME_TEXT]);
      break;
    }
    break;

  default:
    return TD_ERR_INVALID;
  }
  return TD_OK;
}