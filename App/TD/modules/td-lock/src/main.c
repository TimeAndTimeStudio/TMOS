/* main.c — td-lock entry point (phase M6: lock screen bring-up).
 *
 * Modes:
 *   --version                       print the module version
 *   --dump [--width W] [--height H] build the lock/login layout, walk the lock
 *                                   state (lock -> type -> wrong/right submit)
 *                                   and print the resolved boxes + state (this
 *                                   is what the real lock UI draws)
 *   (default)                       stub, prints a line (no display required)
 */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "td-config.h"
#include "td-core.h"
#include "td-input.h"
#include "td-widget.h"

static void print_rect(const char *label, const td_rect *r) {
  printf("%s %d,%d %dx%d\n", label, r->x, r->y, r->w, r->h);
}

static int dump(int32_t w, int32_t h) {
  td_lock_boxes b;
  if (td_lock_layout(w, h, &b) != TD_OK) {
    fprintf(stderr, "td-lock: bad size %dx%d\n", w, h);
    return 1;
  }
  printf("td-lock: layout %dx%d\n", w, h);
  print_rect("entry", &b.entry);
  print_rect("button", &b.button);
  print_rect("user-row", &b.user_row);
  print_rect("chip", &b.chip);
  printf("glyph-advance %d\n", td_lock_glyph_advance());

  td_lock *l = td_lock_create();
  if (l == NULL) {
    fprintf(stderr, "td-lock: cannot create lock state\n");
    return 1;
  }
  td_lock_lock(l);
  printf("state %s\n", td_lock_is_locked(l) ? "locked" : "unlocked");
  td_lock_type(l, 'a');
  td_lock_type(l, 'b');
  td_lock_type(l, 'c');
  printf("entered %d\n", td_lock_length(l)); /* glyphs, never the text */

  int wrong = td_lock_submit(l, "nope");
  printf("auth wrong=%s attempts=%d\n",
         wrong == TD_LOCK_AUTH_FAIL ? "fail" : "?", td_lock_attempts(l));

  /* The entry was cleared; type the right password and unlock. */
  td_lock_type(l, 'a');
  td_lock_type(l, 'b');
  td_lock_type(l, 'c');
  int right = td_lock_submit(l, "abc");
  printf("auth right=%s attempts=%d\n", right == TD_LOCK_AUTH_OK ? "ok" : "?",
         td_lock_attempts(l));
  printf("state %s\n", td_lock_is_locked(l) ? "locked" : "unlocked");

  td_lock_destroy(l);
  return 0;
}

int main(int argc, char **argv) {
  int32_t w = 1920;
  int32_t h = 1080;
  int want_dump = 0;
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0) {
      printf("%s %s\n", TD_MODULE_NAME, TD_MODULE_VERSION);
      return 0;
    }
    if (strcmp(argv[i], "--dump") == 0) {
      want_dump = 1;
    } else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
      w = (int32_t)atoi(argv[++i]);
    } else if (strcmp(argv[i], "--height") == 0 && i + 1 < argc) {
      h = (int32_t)atoi(argv[++i]);
    }
  }

  /* Force-link every declared dependency (proves the dep chain links). */
  (void)td_core_module_info();
  (void)td_widget_module_info();
  (void)td_config_module_info();
  (void)td_input_module_info();

  if (want_dump) {
    return dump(w, h);
  }
  printf("%s: stub (phase M6)\n", TD_MODULE_NAME);
  return 0;
}
