/* test-decor.c — libtd-widget client-side decoration geometry (phase M3).
 *
 * Pure geometry: frame<->content mapping, title-bar button placement, and
 * hit testing the parts (title drag, edge resize, buttons, content).
 */
#include "test.h"
#include "td-error.h"
#include "td-widget-render.h"
#include "td-widget.h"

int main(void) {
  td_decor_style st = td_decor_default_style();
  CHECK_EQ_INT(td_decor_style_valid(&st), TD_OK);
  CHECK_EQ_INT(st.border, 1);
  CHECK_EQ_INT(st.title_height, 28);
  CHECK_EQ_INT(st.button, 20);

  /* A frame at (100, 200), 400x300. */
  td_rect frame = {100, 200, 400, 300};
  td_rect content;
  CHECK_EQ_INT(td_decor_content_rect(&st, frame, &content), TD_OK);
  CHECK_EQ_INT(content.x, 101);          /* x + border */
  CHECK_EQ_INT(content.y, 228);          /* y + title_height */
  CHECK_EQ_INT(content.w, 398);          /* w - 2*border */
  CHECK_EQ_INT(content.h, 271);          /* h - title - border */

  /* content -> frame is the inverse. */
  td_rect back;
  CHECK_EQ_INT(td_decor_frame_rect(&st, content, &back), TD_OK);
  CHECK_EQ_INT(back.x, frame.x);
  CHECK_EQ_INT(back.y, frame.y);
  CHECK_EQ_INT(back.w, frame.w);
  CHECK_EQ_INT(back.h, frame.h);

  /* Buttons are right-aligned: minimize, maximize, close (close rightmost). */
  td_rect rmin, rmax, rclose;
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_MINIMIZE, &rmin),
               TD_OK);
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_MAXIMIZE, &rmax),
               TD_OK);
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_CLOSE, &rclose),
               TD_OK);
  CHECK_EQ_INT(rclose.w, 20);
  CHECK_EQ_INT(rclose.h, 20);
  CHECK_EQ_INT(rclose.x + rclose.w, frame.x + frame.w - st.border);
  CHECK_EQ_INT(rmax.x, rclose.x - st.button);
  CHECK_EQ_INT(rmin.x, rmax.x - st.button);
  /* Vertically centred in the title bar: y + (28-20)/2 = y + 4. */
  CHECK_EQ_INT(rclose.y, frame.y + 4);

  /* Hit testing: a point in the middle is content. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x + frame.w / 2,
                            frame.y + frame.h / 2),
               TD_DECOR_CONTENT);
  /* Title-bar background left of the buttons. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x + 5, frame.y + 5),
               TD_DECOR_TITLE);
  /* Each button centre hits its own part. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, rclose.x + 10, rclose.y + 10),
               TD_DECOR_CLOSE);
  CHECK_EQ_INT(td_decor_hit(&st, frame, rmax.x + 10, rmax.y + 10),
               TD_DECOR_MAXIMIZE);
  CHECK_EQ_INT(td_decor_hit(&st, frame, rmin.x + 10, rmin.y + 10),
               TD_DECOR_MINIMIZE);
  /* Bottom edge -> border (resize), just above the bottom is still content. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x + 5, frame.y + frame.h - 1),
               TD_DECOR_BORDER);
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x + 5, frame.y + frame.h - 2),
               TD_DECOR_CONTENT);
  /* Left border at content height. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x, frame.y + 100),
               TD_DECOR_BORDER);
  /* Outside the frame. */
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x - 1, frame.y + 5),
               TD_DECOR_NONE);
  CHECK_EQ_INT(td_decor_hit(&st, frame, frame.x + frame.w,
                            frame.y + 5),
               TD_DECOR_NONE);

  /* Undecorated: content == frame, no title/border, everything is content. */
  td_decor_style bare = {0, 0, 0};
  CHECK_EQ_INT(td_decor_style_valid(&bare), TD_OK);
  td_rect bc;
  CHECK_EQ_INT(td_decor_content_rect(&bare, frame, &bc), TD_OK);
  CHECK_EQ_INT(bc.x, frame.x);
  CHECK_EQ_INT(bc.y, frame.y);
  CHECK_EQ_INT(bc.w, frame.w);
  CHECK_EQ_INT(bc.h, frame.h);
  td_rect dummy;
  CHECK_EQ_INT(td_decor_button_rect(&bare, frame, TD_DECOR_CLOSE, &dummy),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_decor_hit(&bare, frame, frame.x, frame.y), TD_DECOR_CONTENT);
  CHECK_EQ_INT(td_decor_hit(&bare, frame, frame.x + frame.w - 1,
                            frame.y + frame.h - 1),
               TD_DECOR_CONTENT);

  /* Border only (no title, no buttons). */
  td_decor_style edge = {4, 0, 0};
  CHECK_EQ_INT(td_decor_style_valid(&edge), TD_OK);
  CHECK_EQ_INT(td_decor_hit(&edge, frame, frame.x + 1, frame.y + 1),
               TD_DECOR_BORDER); /* top edge is a border when no title */
  CHECK_EQ_INT(td_decor_hit(&edge, frame, frame.x + 50, frame.y + 50),
               TD_DECOR_CONTENT);

  /* A frame too narrow for the buttons hides them; the row is title. */
  td_rect narrow = {0, 0, 40, 100}; /* need = 3*20 + 1 = 61 > 40 */
  CHECK_EQ_INT(td_decor_button_rect(&st, narrow, TD_DECOR_CLOSE, &dummy),
               TD_ERR_NOTFOUND);
  CHECK_EQ_INT(td_decor_hit(&st, narrow, 30, 5), TD_DECOR_TITLE);

  /* A tiny frame clamps content w/h to 0 rather than going negative. */
  td_rect tiny = {0, 0, 2, 2};
  CHECK_EQ_INT(td_decor_content_rect(&st, tiny, &content), TD_OK);
  CHECK_EQ_INT(content.w, 0);
  CHECK_EQ_INT(content.h, 0);

  /* Decoration colours + layer building. */
  td_decor_colors cols = td_decor_default_colors();
  CHECK_EQ_INT(td_decor_colors_valid(&cols), TD_OK);
  CHECK_EQ_INT(td_decor_colors_valid(NULL), TD_ERR_INVALID);
  /* Opaque defaults. */
  CHECK_EQ_INT(cols.border[3], 0xFF);
  CHECK_EQ_INT(cols.title_active[3], 0xFF);

  td_vkcomp_layer dl[8];
  /* border(4 edges) + title + 3 buttons = 8 layers for a wide frame. */
  uint32_t dn = td_decor_build_layers(&st, frame, &cols, 1, dl, 8);
  CHECK_EQ_INT(dn, 8);
  /* First four are the border strips. */
  for (uint32_t i = 0; i < 4; i++) {
    CHECK_EQ_INT(dl[i].kind, TD_VKCOMP_LAYER_SOLID);
    CHECK_EQ_INT(dl[i].rgba[0], cols.border[0]);
  }
  /* The top strip is the frame width minus the two corner posts. */
  CHECK_EQ_INT(dl[0].dst.x, frame.x + st.border);
  CHECK_EQ_INT(dl[0].dst.y, frame.y);
  CHECK_EQ_INT(dl[0].dst.width, frame.w - 2 * st.border);
  CHECK_EQ_INT(dl[0].dst.height, st.border);
  /* Layer 4 is the title bar (active colour), inset by the border. */
  CHECK_EQ_INT(dl[4].rgba[0], cols.title_active[0]);
  CHECK_EQ_INT(dl[4].dst.x, frame.x + st.border);
  CHECK_EQ_INT(dl[4].dst.y, frame.y + st.border);
  CHECK_EQ_INT(dl[4].dst.width, frame.w - 2 * st.border);
  CHECK_EQ_INT(dl[4].dst.height, st.title_height - st.border);
  /* Layers 5..7 are the three buttons (min, max, close order via button_rect). */
  CHECK_EQ_INT(dl[5].dst.width, st.button);
  CHECK_EQ_INT(dl[5].dst.height, st.button);
  /* Inactive uses the inactive title colour. */
  uint32_t dn2 = td_decor_build_layers(&st, frame, &cols, 0, dl, 8);
  CHECK_EQ_INT(dn2, 8);
  CHECK_EQ_INT(dl[4].rgba[0], cols.title[0]);
  /* `max` caps the count (border strips only). */
  CHECK_EQ_INT(td_decor_build_layers(&st, frame, &cols, 1, dl, 2), 2);
  /* Undecorated: no layers at all. */
  CHECK_EQ_INT(td_decor_build_layers(&bare, frame, &cols, 1, dl, 8), 0);
  /* Bad args. */
  CHECK_EQ_INT(td_decor_build_layers(NULL, frame, &cols, 1, dl, 8), 0);
  CHECK_EQ_INT(td_decor_build_layers(&st, frame, NULL, 1, dl, 8), 0);
  CHECK_EQ_INT(td_decor_build_layers(&st, frame, &cols, 1, NULL, 8), 0);
  CHECK_EQ_INT(td_decor_build_layers(&st, frame, &cols, 1, dl, 0), 0);

  /* Validation. */
  td_decor_style bad;
  bad = st;
  bad.border = -1;
  CHECK_EQ_INT(td_decor_style_valid(&bad), TD_ERR_INVALID);
  bad = st;
  bad.title_height = -1;
  CHECK_EQ_INT(td_decor_style_valid(&bad), TD_ERR_INVALID);
  bad = st;
  bad.button = -1;
  CHECK_EQ_INT(td_decor_style_valid(&bad), TD_ERR_INVALID);
  bad = st;
  bad.button = 40; /* does not fit a 28px title bar */
  CHECK_EQ_INT(td_decor_style_valid(&bad), TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_style_valid(NULL), TD_ERR_INVALID);

  CHECK_EQ_INT(td_decor_content_rect(NULL, frame, &content), TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_content_rect(&st, frame, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_frame_rect(NULL, content, &back), TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_frame_rect(&st, content, NULL), TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_TITLE, &dummy),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_CONTENT, &dummy),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_button_rect(NULL, frame, TD_DECOR_CLOSE, &dummy),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_button_rect(&st, frame, TD_DECOR_CLOSE, NULL),
               TD_ERR_INVALID);
  CHECK_EQ_INT(td_decor_hit(NULL, frame, 0, 0), TD_DECOR_NONE);

  if (g_failures != 0) {
    fprintf(stderr, "test-decor: %d failure(s)\n", g_failures);
    return 1;
  }
  printf("test-decor: ok\n");
  return 0;
}
