/* td-cc.c — Control Center state (phase M4, plan 4.6.3).
 *
 * The Control Center is a Super+A popup: quick toggles, a volume and a
 * brightness slider, and a separate power modal (a second page).  This file is
 * pure state on top of the theme tokens; the shell draws it.  M4 uses temporary
 * defaults — M5 will wire it to the config store.
 */
#include "td-widget.h"

#include <stdlib.h>

#include "td-error.h"

#define CC_DEFAULT_VOLUME 50
#define CC_DEFAULT_BRIGHTNESS 70

static const char *const k_toggle_names[TD_CC_TOGGLE_COUNT] = {
    "wifi", "bluetooth", "dark-mode", "do-not-disturb", "airplane",
};

static const char *const k_slider_names[TD_CC_SLIDER_COUNT] = {
    "volume",
    "brightness",
};

struct td_cc {
  int open;
  td_cc_page page;
  int toggle[TD_CC_TOGGLE_COUNT];
  int slider[TD_CC_SLIDER_COUNT];
};

td_cc *td_cc_create(void) {
  td_cc *cc = calloc(1, sizeof(*cc));
  if (cc == NULL) {
    return NULL;
  }
  cc->open = 0;
  cc->page = TD_CC_PAGE_MAIN;
  cc->slider[TD_CC_SLIDER_VOLUME] = CC_DEFAULT_VOLUME;
  cc->slider[TD_CC_SLIDER_BRIGHTNESS] = CC_DEFAULT_BRIGHTNESS;
  return cc;
}

void td_cc_destroy(td_cc *cc) { free(cc); }

int td_cc_toggle_open(td_cc *cc) {
  if (cc == NULL) {
    return TD_ERR_INVALID;
  }
  if (cc->open) {
    cc->open = 0;
    cc->page = TD_CC_PAGE_MAIN;
  } else {
    cc->open = 1;
    cc->page = TD_CC_PAGE_MAIN;
  }
  return TD_OK;
}

int td_cc_open(td_cc *cc) {
  if (cc == NULL) {
    return TD_ERR_INVALID;
  }
  cc->open = 1;
  cc->page = TD_CC_PAGE_MAIN;
  return TD_OK;
}

int td_cc_close(td_cc *cc) {
  if (cc == NULL) {
    return TD_ERR_INVALID;
  }
  cc->open = 0;
  cc->page = TD_CC_PAGE_MAIN;
  return TD_OK;
}

int td_cc_is_open(const td_cc *cc) { return cc != NULL && cc->open; }

td_cc_page td_cc_page_of(const td_cc *cc) {
  return cc != NULL ? cc->page : TD_CC_PAGE_MAIN;
}

int td_cc_open_power(td_cc *cc) {
  if (cc == NULL) {
    return TD_ERR_INVALID;
  }
  cc->open = 1;
  cc->page = TD_CC_PAGE_POWER;
  return TD_OK;
}

int td_cc_close_power(td_cc *cc) {
  if (cc == NULL) {
    return TD_ERR_INVALID;
  }
  cc->page = TD_CC_PAGE_MAIN;
  return TD_OK;
}

int td_cc_set_toggle(td_cc *cc, td_cc_toggle tok, int on) {
  if (cc == NULL || tok < 0 || tok >= TD_CC_TOGGLE_COUNT) {
    return TD_ERR_INVALID;
  }
  cc->toggle[tok] = on != 0;
  return TD_OK;
}

int td_cc_toggle_state(const td_cc *cc, td_cc_toggle tok) {
  if (cc == NULL || tok < 0 || tok >= TD_CC_TOGGLE_COUNT) {
    return 0;
  }
  return cc->toggle[tok];
}

int td_cc_set_slider(td_cc *cc, td_cc_slider which, int value) {
  if (cc == NULL || which < 0 || which >= TD_CC_SLIDER_COUNT) {
    return TD_ERR_INVALID;
  }
  if (value < 0) {
    value = 0;
  } else if (value > 100) {
    value = 100;
  }
  cc->slider[which] = value;
  return TD_OK;
}

int td_cc_slider_value(const td_cc *cc, td_cc_slider which) {
  if (cc == NULL || which < 0 || which >= TD_CC_SLIDER_COUNT) {
    return -1;
  }
  return cc->slider[which];
}

const char *td_cc_toggle_name(td_cc_toggle tok) {
  if (tok < 0 || tok >= TD_CC_TOGGLE_COUNT) {
    return NULL;
  }
  return k_toggle_names[tok];
}

const char *td_cc_slider_name(td_cc_slider which) {
  if (which < 0 || which >= TD_CC_SLIDER_COUNT) {
    return NULL;
  }
  return k_slider_names[which];
}