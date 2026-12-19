/* td-web-layout.c — computed style, block layout and painting (phase P2).
 *
 * The engine owns geometry and paint order; the caller supplies the glyph
 * rasteriser through td_web_painter, so the same layout drives the TD
 * compositor (bitmap font) and the recording backend used by the tests.
 */
#include "td-web.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* ---- CSS value parsing ------------------------------------------------- */

static int parse_px(const char *v, int font_px, int *out) {
  if (v == NULL) {
    return 0;
  }
  while (*v == ' ') {
    v++;
  }
  char *end = NULL;
  double n = strtod(v, &end);
  if (end == v) {
    return 0;
  }
  while (*end == ' ') {
    end++;
  }
  if (strncmp(end, "px", 2) == 0) {
    *out = (int)(n + (n < 0 ? -0.5 : 0.5));
  } else if (strncmp(end, "em", 2) == 0) {
    *out = (int)(n * font_px);
  } else if (strncmp(end, "rem", 3) == 0) {
    *out = (int)(n * 16);
  } else if (strncmp(end, "pt", 2) == 0) {
    *out = (int)(n * 96.0 / 72.0);
  } else if (*end == '\0') {
    *out = (int)n;
  } else {
    return 0;
  }
  return 1;
}

static int hex_val(char c) {
  if (c >= '0' && c <= '9') {
    return c - '0';
  }
  if (c >= 'a' && c <= 'f') {
    return c - 'a' + 10;
  }
  if (c >= 'A' && c <= 'F') {
    return c - 'A' + 10;
  }
  return -1;
}

static uint32_t parse_color(const char *v) {
  if (v == NULL) {
    return 0;
  }
  while (*v == ' ') {
    v++;
  }
  if (v[0] == '#') {
    size_t n = strlen(v + 1);
    while (n > 0 && isspace((unsigned char)v[1 + n - 1])) {
      n--;
    }
    if (n == 3 || n == 4) {
      int r = hex_val(v[1]);
      int g = hex_val(v[2]);
      int b = hex_val(v[3]);
      if (r < 0 || g < 0 || b < 0) {
        return 0;
      }
      unsigned a = 255;
      if (n == 4) {
        int al = hex_val(v[4]);
        if (al < 0) {
          return 0;
        }
        a = (unsigned)(al * 17);
      }
      return (a << 24) | (unsigned)(r * 17) << 16 | (unsigned)(g * 17) << 8 |
             (unsigned)(b * 17);
    }
    if (n == 6 || n == 8) {
      unsigned rgba[4] = {0, 0, 0, 255};
      size_t used = n / 2;
      for (size_t i = 0; i < used; i++) {
        int hi = hex_val(v[1 + i * 2]);
        int lo = hex_val(v[2 + i * 2]);
        if (hi < 0 || lo < 0) {
          return 0;
        }
        rgba[i] = (unsigned)(hi * 16 + lo);
      }
      return (rgba[3] << 24) | (rgba[0] << 16) | (rgba[1] << 8) | rgba[2];
    }
    return 0;
  }
  if (strncmp(v, "rgb(", 4) == 0 || strncmp(v, "rgba(", 5) == 0) {
    const char *p = strchr(v, '(');
    int parts[4] = {0, 0, 0, 255};
    int idx = 0;
    p++;
    while (*p != '\0' && *p != ')' && idx < 4) {
      while (*p == ' ' || *p == ',') {
        p++;
      }
      char *end = NULL;
      double d = strtod(p, &end);
      if (end == p) {
        break;
      }
      if (idx == 3) {
        parts[3] = d <= 1.0 ? (int)(d * 255.0 + 0.5) : (int)d;
      } else {
        parts[idx] = (int)(d + 0.5);
      }
      idx++;
      p = end;
    }
    return ((unsigned)parts[3] << 24) | ((unsigned)parts[0] << 16) |
           ((unsigned)parts[1] << 8) | (unsigned)parts[2];
  }
  struct {
    const char *name;
    uint32_t argb;
  } const NAMED[] = {
      {"black", 0xFF000000u},       {"white", 0xFFFFFFFFu},
      {"red", 0xFFFF0000u},         {"green", 0xFF008000u},
      {"lime", 0xFF00FF00u},        {"blue", 0xFF0000FFu},
      {"gray", 0xFF808080u},        {"grey", 0xFF808080u},
      {"silver", 0xFFC0C0C0u},      {"yellow", 0xFFFFFF00u},
      {"orange", 0xFFFFA500u},      {"purple", 0xFF800080u},
      {"navy", 0xFF000080u},        {"teal", 0xFF008080u},
      {"transparent", 0x00000000u}, {"currentcolor", 0xFF000000u},
  };
  for (size_t i = 0; i < sizeof(NAMED) / sizeof(NAMED[0]); i++) {
    size_t n = strlen(NAMED[i].name);
    if (strncmp(v, NAMED[i].name, n) == 0 &&
        (v[n] == '\0' || isspace((unsigned char)v[n]))) {
      return NAMED[i].argb;
    }
  }
  return 0;
}

static int is_block_tag(const char *name) {
  static const char *const BLOCK[] = {
      "html", "body", "div", "p", "h1", "h2", "h3", "h4", "h5", "h6",
      "ul", "ol", "li", "section", "header", "footer", "nav", "main",
      "article", "aside", "figure", "figcaption", "blockquote", "pre",
      "form", "table", "thead", "tbody", "tr", "td", "th", "hr",
      "fieldset", "details", "summary", "dialog", "dl", "dt", "dd",
  };
  for (size_t i = 0; i < sizeof(BLOCK) / sizeof(BLOCK[0]); i++) {
    if (strcmp(BLOCK[i], name) == 0) {
      return 1;
    }
  }
  return 0;
}

static int is_hidden_tag(const char *name) {
  static const char *const HIDDEN[] = {"head", "script", "style", "title",
                                       "meta", "link", "template", "noscript"};
  for (size_t i = 0; i < sizeof(HIDDEN) / sizeof(HIDDEN[0]); i++) {
    if (strcmp(HIDDEN[i], name) == 0) {
      return 1;
    }
  }
  return 0;
}

static int default_font_px(const char *name) {
  if (name == NULL) {
    return 16;
  }
  if (strcmp(name, "h1") == 0) {
    return 32;
  }
  if (strcmp(name, "h2") == 0) {
    return 24;
  }
  if (strcmp(name, "h3") == 0) {
    return 19;
  }
  if (strcmp(name, "small") == 0) {
    return 13;
  }
  return 16;
}

void td_web_style_init(td_web_style *st, const td_web_node *node) {
  memset(st, 0, sizeof(*st));
  st->color = 0xFF000000u;
  st->background = 0x00000000u;
  st->width = -1;
  st->height = -1;
  st->width_pct = 0;
  st->height_pct = 0;
  st->overflow_hidden = 0;
  st->position = 0;
  st->left = -1;
  st->top = -1;
  if (node == NULL || node->name == NULL) {
    st->display = TD_WEB_DISPLAY_BLOCK;
    st->font_px = 16;
  } else {
    st->display = is_block_tag(node->name) ? TD_WEB_DISPLAY_BLOCK
                                           : TD_WEB_DISPLAY_INLINE;
    if (td_web_node_attr(node, "hidden") != NULL) {
      st->display = TD_WEB_DISPLAY_NONE;
    }
    st->font_px = default_font_px(node->name);
    if (is_hidden_tag(node->name)) {
      st->display = TD_WEB_DISPLAY_NONE;
    }
  }
  st->line_height = 0;
}

void td_web_style_apply(td_web_style *st, const td_web_decl *decls,
                        size_t count) {
  for (size_t i = 0; i < count; i++) {
    const char *prop = decls[i].property;
    const char *val = decls[i].value;
    if (strcmp(prop, "display") == 0) {
      if (strcmp(val, "none") == 0) {
        st->display = TD_WEB_DISPLAY_NONE;
      } else if (strcmp(val, "block") == 0) {
        st->display = TD_WEB_DISPLAY_BLOCK;
      } else if (strcmp(val, "inline") == 0) {
        st->display = TD_WEB_DISPLAY_INLINE;
      } else if (strcmp(val, "inline-block") == 0) {
        st->display = TD_WEB_DISPLAY_BLOCK;
      } else if (strcmp(val, "flex") == 0 || strcmp(val, "inline-flex") == 0) {
        st->display = TD_WEB_DISPLAY_FLEX;
      }
    } else if (strcmp(prop, "color") == 0) {
      uint32_t c = parse_color(val);
      if ((c >> 24) != 0) {
        st->color = c;
      }
    } else if (strcmp(prop, "background-color") == 0 ||
               strcmp(prop, "background") == 0) {
      st->background = parse_color(val);
    } else if (strcmp(prop, "font-size") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px) && px > 0) {
        st->font_px = px;
      }
    } else if (strcmp(prop, "line-height") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px) && px > 0) {
        st->line_height = px;
      }
    } else if (strcmp(prop, "margin") == 0) {
      int px[4] = {0, 0, 0, 0};
      if (parse_px(val, st->font_px, &px[0])) {
        st->margin[0] = st->margin[1] = st->margin[2] = st->margin[3] = px[0];
      }
    } else if (strcmp(prop, "padding") == 0) {
      int px[4] = {0, 0, 0, 0};
      if (parse_px(val, st->font_px, &px[0])) {
        st->padding[0] = st->padding[1] = st->padding[2] = st->padding[3] =
            px[0];
      }
    } else if (strcmp(prop, "border-width") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px)) {
        st->border[0] = st->border[1] = st->border[2] = st->border[3] = px;
      }
    } else if (strcmp(prop, "border") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px)) {
        st->border[0] = st->border[1] = st->border[2] = st->border[3] =
            px > 0 ? px : 1;
      }
    } else if (strcmp(prop, "width") == 0) {
      int px = 0;
      size_t len = strlen(val);
      if (len > 1 && val[len - 1] == '%') {
        int pct = atoi(val);
        if (pct > 0 && pct <= 100) { st->width_pct = pct; st->width = -1; }
      } else if (parse_px(val, st->font_px, &px)) {
        st->width = px; st->width_pct = 0;
      }
    } else if (strcmp(prop, "height") == 0) {
      int px = 0;
      size_t len = strlen(val);
      if (len > 1 && val[len - 1] == '%') {
        int pct = atoi(val);
        if (pct > 0 && pct <= 100) { st->height_pct = pct; st->height = -1; }
      } else if (parse_px(val, st->font_px, &px)) {
        st->height = px; st->height_pct = 0;
      }
    } else if (strcmp(prop, "position") == 0) {
      if (strcmp(val, "relative") == 0) st->position = 1;
      else if (strcmp(val, "absolute") == 0) st->position = 2;
      else if (strcmp(val, "fixed") == 0) st->position = 3;
      else st->position = 0;
    } else if (strcmp(prop, "left") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px)) st->left = px;
    } else if (strcmp(prop, "top") == 0) {
      int px = 0;
      if (parse_px(val, st->font_px, &px)) st->top = px;
    } else if (strcmp(prop, "overflow") == 0) {
      st->overflow_hidden = (strcmp(val, "hidden") == 0 ||
                             strcmp(val, "clip") == 0);
    }
  }
}

/* ---- layout ------------------------------------------------------------ */

struct paint_ctx {
  const td_web_stylesheet *sheet;
  const td_web_painter *painter;
  void *user;
  int width;
  int has_clip;
  td_web_rect clip;
};

static int clip_rect(struct paint_ctx *ctx, int x, int y, int w, int h,
                     td_web_rect *out) {
  if (w <= 0 || h <= 0) return 0;
  if (!ctx->has_clip) { *out = (td_web_rect){x, y, w, h}; return 1; }
  int x0 = x > ctx->clip.x ? x : ctx->clip.x;
  int y0 = y > ctx->clip.y ? y : ctx->clip.y;
  int x1 = x + w; int y1 = y + h;
  int cx1 = ctx->clip.x + ctx->clip.w; int cy1 = ctx->clip.y + ctx->clip.h;
  if (x1 > cx1) x1 = cx1;
  if (y1 > cy1) y1 = cy1;
  if (x1 <= x0 || y1 <= y0) return 0;
  *out = (td_web_rect){x0, y0, x1 - x0, y1 - y0};
  return 1;
}

static void paint_fill(struct paint_ctx *ctx, int x, int y, int w, int h,
                       uint32_t argb) {
  td_web_rect rr;
  if (ctx->painter != NULL && ctx->painter->fill_rect != NULL &&
      clip_rect(ctx, x, y, w, h, &rr)) {
    ctx->painter->fill_rect(ctx->user, rr, argb);
  }
}

static int line_height(const td_web_style *st) {
  return st->line_height > 0 ? st->line_height : st->font_px + 4;
}

static int text_width_guess(const char *text, size_t len, int font_px) {
  /* Rough advance until the font metrics callback exists; keeps wrapping
   * decisions deterministic and independent of the glyph rasteriser. */
  int w = 0;
  for (size_t i = 0; i < len; i++) {
    w += text[i] == ' ' ? font_px / 3 : (font_px * 3) / 5;
  }
  return w;
}

static int layout_node(const td_web_node *node, struct paint_ctx *ctx, int x,
                       int y, int avail_w, td_web_style *st);

/* Paint one text node wrapped to avail_w. Returns the height used. */
static int layout_text(const td_web_node *node, struct paint_ctx *ctx, int x,
                       int y, int avail_w, const td_web_style *st) {
  const char *text = node->text;
  if (text == NULL) {
    return 0;
  }
  int lh = line_height(st);
  int font = st->font_px;
  int cursor_x = x;
  int cursor_y = y;
  const char *p = text;
  while (*p != '\0') {
    while (*p == '\n') {
      cursor_x = x;
      cursor_y += lh;
      p++;
    }
    const char *start = p;
    while (*p != '\0' && *p != '\n') {
      p++;
    }
    size_t len = (size_t)(p - start);
    if (len == 0) {
      continue;
    }
    /* Break the line into words that fit. */
    size_t seg_start = 0;
    while (seg_start < len) {
      size_t seg_end = seg_start;
      int w = 0;
      while (seg_end < len) {
        size_t word_end = seg_end;
        while (word_end < len && start[word_end] != ' ') {
          word_end++;
        }
        int word_w = text_width_guess(start + seg_end, word_end - seg_end, font);
        if (w > 0 && cursor_x + w + word_w > x + avail_w) {
          break;
        }
        w += word_w + (word_end < len ? font / 3 : 0);
        seg_end = word_end;
        while (seg_end < len && start[seg_end] == ' ') {
          seg_end++;
        }
      }
      if (seg_end == seg_start) {
        seg_end = seg_start + 1;
      }
      int draw = ctx->painter != NULL && ctx->painter->draw_text != NULL;
      if (draw && ctx->has_clip) {
        int right = ctx->clip.x + ctx->clip.w;
        if (cursor_x >= right || cursor_y + lh <= ctx->clip.y ||
            cursor_y >= ctx->clip.y + ctx->clip.h) {
          draw = 0;
        }
      }
      if (draw) {
        ctx->painter->draw_text(ctx->user, cursor_x, cursor_y + font,
                                start + seg_start, seg_end - seg_start, font,
                                st->color);
      }
      cursor_y += lh;
      cursor_x = x;
      seg_start = seg_end;
    }
  }
  return cursor_y - y;
}

static int style_box_width(const td_web_style *st, int avail_w) {
  int cw = st->width >= 0
               ? st->width
               : st->width_pct > 0
                     ? avail_w * st->width_pct / 100
                     : avail_w - st->margin[1] - st->margin[3] -
                           st->border[1] - st->border[3] - st->padding[1] -
                           st->padding[3];
  if (cw < 0) cw = 0;
  return cw + st->padding[1] + st->padding[3] + st->border[1] +
         st->border[3] + st->margin[1] + st->margin[3];
}

/* Lay out children of a block. Returns the used height. */
static int layout_children(const td_web_node *node, struct paint_ctx *ctx,
                           int x, int y, int avail_w, td_web_style *parent_st) {
  if (parent_st != NULL && parent_st->display == TD_WEB_DISPLAY_FLEX) {
    int cursor_x = x;
    int max_h = 0;
    for (const td_web_node *child = node->first_child; child != NULL;
         child = child->next_sibling) {
      if (child->text != NULL) continue;
      td_web_style st;
      td_web_decl decls[64];
      size_t n = td_web_css_cascade(ctx->sheet, child, decls, 64);
      td_web_style_init(&st, child);
      td_web_style_apply(&st, decls, n);
      if (st.display == TD_WEB_DISPLAY_NONE) continue;
      int h = layout_node(child, ctx, cursor_x, y, avail_w, &st);
      if (h > max_h) max_h = h;
      cursor_x += style_box_width(&st, avail_w);
    }
    return max_h;
  }
  int cursor = y;
  for (const td_web_node *child = node->first_child; child != NULL;
       child = child->next_sibling) {
    if (child->text != NULL) {
      cursor += layout_text(child, ctx, x, cursor, avail_w, parent_st);
      continue;
    }
    td_web_style st;
    td_web_decl decls[64];
    size_t n = td_web_css_cascade(ctx->sheet, child, decls, 64);
    td_web_style_init(&st, child);
    td_web_style_apply(&st, decls, n);
    if (st.display == TD_WEB_DISPLAY_NONE) {
      continue;
    }
    int dx = st.left >= 0 ? st.left : 0;
    int dy = st.top >= 0 ? st.top : 0;
    if (st.position == 2 || st.position == 3) {
      (void)layout_node(child, ctx, x + dx, y + dy, avail_w, &st);
      continue;
    }
    if (st.position == 1) {
      cursor += layout_node(child, ctx, x + dx, cursor + dy, avail_w, &st);
    } else {
      cursor += layout_node(child, ctx, x, cursor, avail_w, &st);
    }
  }
  return cursor - y;
}

static int layout_node(const td_web_node *node, struct paint_ctx *ctx, int x,
                       int y, int avail_w, td_web_style *st) {
  int outer_x = x + st->margin[3];
  int outer_y = y + st->margin[0];
  int inner_x = outer_x + st->border[3] + st->padding[3];
  int inner_y = outer_y + st->border[0] + st->padding[0];
  int content_w = st->width >= 0
                      ? st->width
                      : st->width_pct > 0
                            ? avail_w * st->width_pct / 100
                            : avail_w - st->margin[1] -
                                                       st->margin[3] -
                                                       st->border[1] -
                                                       st->border[3] -
                                                       st->padding[1] -
                                                       st->padding[3];
  if (content_w < 0) {
    content_w = 0;
  }
  if (st->display == TD_WEB_DISPLAY_INLINE ||
      st->display == TD_WEB_DISPLAY_FLEX) {
    /* Flex containers are treated as blocks (documented limitation). */
    if (st->display == TD_WEB_DISPLAY_INLINE && node->name != NULL &&
        !is_block_tag(node->name)) {
      /* Inline containers hold their text in children (span, b, small, …). */
      int h = layout_children(node, ctx, inner_x, inner_y, content_w, st);
      return st->margin[0] + h + st->margin[2];
    }
  }

  int box_w = content_w + st->padding[1] + st->padding[3] + st->border[1] +
              st->border[3];
  int had_clip = ctx->has_clip;
  td_web_rect saved_clip = ctx->clip;
  if (st->overflow_hidden) {
    int limit_h = st->height >= 0 ? st->height + st->padding[0] +
                                        st->padding[2] + st->border[0] +
                                        st->border[2] : 10000;
    td_web_rect rr;
    if (clip_rect(ctx, outer_x, outer_y, box_w, limit_h, &rr)) {
      ctx->clip = rr;
      ctx->has_clip = 1;
    }
  }
  int content_h = layout_children(node, ctx, inner_x, inner_y, content_w, st);
  ctx->has_clip = had_clip;
  ctx->clip = saved_clip;
  if (st->height >= 0) {
    content_h = st->height;
  }
  int box_h = content_h + st->padding[0] + st->padding[2] + st->border[0] +
              st->border[2];

  if (ctx->painter != NULL && ctx->painter->fill_rect != NULL) {
    if (st->background != 0) {
      paint_fill(ctx, outer_x, outer_y, box_w, box_h, st->background);
    }
    if (st->border[0] > 0 || st->border[1] > 0 || st->border[2] > 0 ||
        st->border[3] > 0) {
      uint32_t c = st->color | 0xFF000000u;
      if (st->border[0] > 0) {
        paint_fill(ctx, outer_x, outer_y, box_w, st->border[0], c);
      }
      if (st->border[2] > 0) {
        paint_fill(ctx, outer_x, outer_y + box_h - st->border[2], box_w,
                   st->border[2], c);
      }
      if (st->border[1] > 0) {
        paint_fill(ctx, outer_x + box_w - st->border[1], outer_y,
                   st->border[1], box_h, c);
      }
      if (st->border[3] > 0) {
        paint_fill(ctx, outer_x, outer_y, st->border[3], box_h, c);
      }
    }
  }
  return st->margin[0] + box_h + st->margin[2];
}

int td_web_paint(const td_web_node *root, const td_web_stylesheet *sheet,
                 int viewport_w, const td_web_painter *painter, void *user,
                 int *height_out) {
  if (root == NULL || viewport_w <= 0) {
    return -1;
  }
  struct paint_ctx ctx;
  ctx.sheet = sheet;
  ctx.painter = painter;
  ctx.user = user;
  ctx.width = viewport_w;
  ctx.has_clip = 0;
  ctx.clip = (td_web_rect){0, 0, 0, 0};

  int y = 0;
  for (const td_web_node *child = root->first_child; child != NULL;
       child = child->next_sibling) {
    td_web_style st;
    td_web_decl decls[64];
    size_t n = td_web_css_cascade(sheet, child, decls, 64);
    td_web_style_init(&st, child);
    td_web_style_apply(&st, decls, n);
    if (st.display == TD_WEB_DISPLAY_NONE) {
      continue;
    }
    y += layout_node(child, &ctx, 0, y, viewport_w, &st);
  }
  if (height_out != NULL) {
    *height_out = y;
  }
  return 0;
}