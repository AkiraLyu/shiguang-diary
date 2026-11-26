#include "ui/gtk4/math_paintable.h"
#include "shiguang/core/latex_math.h"
#include "shiguang/core/util.h"
#include <math.h>
#include <pango/pangocairo.h>
#include <stdlib.h>
#include <string.h>

typedef struct MathBox {
  double w;
  double asc;
  double desc;
  const SgLatexNode *node;
  struct MathBox *children;
  size_t child_count;
  struct MathBox *sub;
  struct MathBox *sup;
  struct MathBox *num;
  struct MathBox *den;
  struct MathBox *base;
  double *row_asc;
  double *row_desc;
  double *col_w;
} MathBox;

struct _SgMathPaintable {
  GObject parent_instance;
  SgLatexNode *root;
  double font_size_px;
  GdkRGBA color;
  bool display_mode;
  MathBox *layout;
  double total_w;
  double total_h;
};

static void sg_math_paintable_iface_init(GdkPaintableInterface *iface);

G_DEFINE_TYPE_WITH_CODE(SgMathPaintable, sg_math_paintable, G_TYPE_OBJECT,
                        G_IMPLEMENT_INTERFACE(GDK_TYPE_PAINTABLE, sg_math_paintable_iface_init))

static void math_box_free(MathBox *b) {
  if (!b) return;
  for (size_t i = 0; i < b->child_count; i++) math_box_free(&b->children[i]);
  free(b->children);
  if (b->sub) { math_box_free(b->sub); free(b->sub); }
  if (b->sup) { math_box_free(b->sup); free(b->sup); }
  if (b->num) { math_box_free(b->num); free(b->num); }
  if (b->den) { math_box_free(b->den); free(b->den); }
  if (b->base) { math_box_free(b->base); free(b->base); }
  free(b->row_asc);
  free(b->row_desc);
  free(b->col_w);
}

static PangoLayout *create_styled_layout(cairo_t *cr, const char *text, double size_px,
                                         bool italic, bool bold, bool monospace,
                                         bool serif) {
  PangoLayout *lo = pango_cairo_create_layout(cr);
  PangoFontDescription *desc = pango_font_description_new();
  pango_font_description_set_family(desc, monospace ? "monospace"
                                    : serif ? "serif" : "Noto Sans SC, sans-serif");
  pango_font_description_set_absolute_size(desc, size_px * PANGO_SCALE);
  pango_font_description_set_style(desc, italic ? PANGO_STYLE_ITALIC : PANGO_STYLE_NORMAL);
  pango_font_description_set_weight(desc, bold ? PANGO_WEIGHT_BOLD : PANGO_WEIGHT_NORMAL);
  pango_layout_set_font_description(lo, desc);
  pango_font_description_free(desc);
  pango_layout_set_text(lo, text ? text : "", -1);
  return lo;
}

static void measure_text(cairo_t *cr, const char *text, double size_px,
                         bool italic, bool bold, bool monospace, bool serif,
                         double *w, double *asc, double *desc) {
  PangoLayout *lo = create_styled_layout(cr, text, size_px, italic, bold, monospace, serif);
  PangoRectangle ink, log;
  pango_layout_get_pixel_extents(lo, &ink, &log);
  int baseline = pango_layout_get_baseline(lo) / PANGO_SCALE;
  *w = (double)log.width;
  *asc = (double)baseline;
  *desc = (double)log.height - (double)baseline;
  if (*asc < size_px * 0.7) *asc = size_px * 0.7;
  if (*desc < size_px * 0.2) *desc = size_px * 0.2;
  g_object_unref(lo);
}

static void draw_text_at(cairo_t *cr, const char *text, double x, double baseline_y,
                         double size_px, bool italic, bool bold, bool monospace, bool serif) {
  PangoLayout *lo = create_styled_layout(cr, text, size_px, italic, bold, monospace, serif);
  int baseline = pango_layout_get_baseline(lo) / PANGO_SCALE;
  cairo_move_to(cr, x, baseline_y - (double)baseline);
  pango_cairo_show_layout(cr, lo);
  g_object_unref(lo);
}

static void measure_node(cairo_t *cr, const SgLatexNode *n, double sz,
                         SgLatexStyleKind style, bool display, MathBox *b) {
  memset(b, 0, sizeof(*b));
  b->node = n;
  if (!n) {
    b->asc = sz * 0.7;
    b->desc = sz * 0.2;
    return;
  }

  switch (n->type) {
    case SG_TEX_ROW: {
      b->child_count = n->child_count;
      if (n->child_count > 0) b->children = sg_calloc(n->child_count, sizeof(MathBox));
      double max_a = sz * 0.7, max_d = sz * 0.2;
      for (size_t i = 0; i < n->child_count; i++) {
        measure_node(cr, n->children[i], sz, style, display, &b->children[i]);
        b->w += b->children[i].w;
        if (i + 1 < n->child_count) b->w += sz * 0.06;
        if (b->children[i].asc > max_a) max_a = b->children[i].asc;
        if (b->children[i].desc > max_d) max_d = b->children[i].desc;
      }
      b->asc = max_a;
      b->desc = max_d;
      break;
    }
    case SG_TEX_SYMBOL: {
      bool italic = (style == SG_TEX_STYLE_ITALIC) || (style == SG_TEX_STYLE_NORMAL && n->italic_var);
      bool bold = (style == SG_TEX_STYLE_BOLD || style == SG_TEX_STYLE_BLACKBOARD);
      bool mono = (style == SG_TEX_STYLE_MONOSPACE);
      measure_text(cr, n->text, sz, italic, bold, mono, true, &b->w, &b->asc, &b->desc);
      break;
    }
    case SG_TEX_OPERATOR: {
      double op_sz = n->big_op ? sz * (display ? 1.45 : 1.15) : sz;
      measure_text(cr, n->text, op_sz, false, false, false, true, &b->w, &b->asc, &b->desc);
      b->w += sz * 0.24;
      break;
    }
    case SG_TEX_TEXT: {
      measure_text(cr, n->text, sz, false, false, false, false, &b->w, &b->asc, &b->desc);
      break;
    }
    case SG_TEX_SPACE: {
      b->w = fmax(0.0, n->space_em * sz);
      b->asc = sz * 0.6;
      b->desc = sz * 0.1;
      break;
    }
    case SG_TEX_STYLE: {
      b->base = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->base, sz, n->style, display, b->base);
      b->w = b->base->w;
      b->asc = b->base->asc;
      b->desc = b->base->desc;
      break;
    }
    case SG_TEX_FRAC: {
      double csz = sz * (display ? 0.88 : 0.78);
      if (csz < 8.0) csz = 8.0;
      b->num = sg_calloc(1, sizeof(MathBox));
      b->den = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->num, csz, style, false, b->num);
      measure_node(cr, n->den, csz, style, false, b->den);
      b->w = fmax(b->num->w, b->den->w) + sz * 0.35;
      double mid = sz * 0.28;
      double gap = sz * 0.16;
      b->asc = mid + gap + b->num->asc + b->num->desc;
      b->desc = fmax(sz * 0.25, gap + b->den->asc + b->den->desc - mid);
      break;
    }
    case SG_TEX_SQRT: {
      b->base = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->base, sz, style, display, b->base);
      double deg_w = 0.0;
      if (n->sup) {
        b->sup = sg_calloc(1, sizeof(MathBox));
        measure_node(cr, n->sup, sz * 0.58, style, false, b->sup);
        deg_w = b->sup->w * 0.8;
      }
      double hook_w = sz * 0.6 + deg_w;
      b->w = hook_w + b->base->w + sz * 0.2;
      b->asc = b->base->asc + sz * 0.28;
      if (b->sup && b->sup->asc + b->sup->desc + sz * 0.1 > b->asc) {
        b->asc = b->sup->asc + b->sup->desc + sz * 0.1;
      }
      b->desc = b->base->desc + sz * 0.08;
      break;
    }
    case SG_TEX_SCRIPTS: {
      b->base = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->base, sz, style, display, b->base);
      double ssz = sz * 0.70;
      if (ssz < 7.5) ssz = 7.5;
      if (n->sub) {
        b->sub = sg_calloc(1, sizeof(MathBox));
        measure_node(cr, n->sub, ssz, style, false, b->sub);
      }
      if (n->sup) {
        b->sup = sg_calloc(1, sizeof(MathBox));
        measure_node(cr, n->sup, ssz, style, false, b->sup);
      }
      if (n->limits_above_below && display) {
        double maxw = b->base->w;
        if (b->sub && b->sub->w > maxw) maxw = b->sub->w;
        if (b->sup && b->sup->w > maxw) maxw = b->sup->w;
        b->w = maxw + sz * 0.15;
        b->asc = b->base->asc + (b->sup ? b->sup->asc + b->sup->desc + sz * 0.12 : 0.0);
        b->desc = b->base->desc + (b->sub ? b->sub->asc + b->sub->desc + sz * 0.12 : 0.0);
      } else {
        double sw = fmax(b->sub ? b->sub->w : 0.0, b->sup ? b->sup->w : 0.0);
        b->w = b->base->w + sw + (sw > 0 ? sz * 0.04 : 0.0);
        double sup_top = b->sup ? b->base->asc * 0.55 + b->sup->asc + b->sup->desc : b->base->asc;
        double sub_bot = b->sub ? b->base->desc + (b->sub->asc + b->sub->desc) * 0.45 : b->base->desc;
        b->asc = fmax(b->base->asc, sup_top);
        b->desc = fmax(b->base->desc, sub_bot);
      }
      break;
    }
    case SG_TEX_DELIM: {
      b->base = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->base, sz, style, display, b->base);
      double lw = (n->left_delim && n->left_delim[0]) ? sz * 0.42 : 0.0;
      double rw = (n->right_delim && n->right_delim[0]) ? sz * 0.42 : 0.0;
      b->w = lw + b->base->w + rw + sz * 0.12;
      b->asc = b->base->asc + sz * 0.12;
      b->desc = b->base->desc + sz * 0.12;
      break;
    }
    case SG_TEX_ACCENT: {
      b->base = sg_calloc(1, sizeof(MathBox));
      measure_node(cr, n->base, sz, style, display, b->base);
      b->w = b->base->w + sz * 0.08;
      b->asc = b->base->asc + sz * 0.28;
      b->desc = b->base->desc + sz * 0.14;
      break;
    }
    case SG_TEX_MATRIX: {
      size_t rcount = n->rows, ccount = n->cols;
      if (rcount == 0 || ccount == 0) {
        b->asc = sz * 0.7;
        b->desc = sz * 0.2;
        break;
      }
      b->child_count = rcount * ccount;
      b->children = sg_calloc(b->child_count, sizeof(MathBox));
      b->row_asc = sg_calloc(rcount, sizeof(double));
      b->row_desc = sg_calloc(rcount, sizeof(double));
      b->col_w = sg_calloc(ccount, sizeof(double));
      double csz = sz * 0.90;
      for (size_t r = 0; r < rcount; r++) {
        b->row_asc[r] = csz * 0.7;
        b->row_desc[r] = csz * 0.25;
        for (size_t c = 0; c < ccount; c++) {
          size_t idx = r * ccount + c;
          measure_node(cr, n->children[idx], csz, style, false, &b->children[idx]);
          if (b->children[idx].w > b->col_w[c]) b->col_w[c] = b->children[idx].w;
          if (b->children[idx].asc > b->row_asc[r]) b->row_asc[r] = b->children[idx].asc;
          if (b->children[idx].desc > b->row_desc[r]) b->row_desc[r] = b->children[idx].desc;
        }
      }
      double tot_w = 0, tot_h = 0;
      for (size_t c = 0; c < ccount; c++) tot_w += b->col_w[c] + (c + 1 < ccount ? sz * 0.55 : 0.0);
      for (size_t r = 0; r < rcount; r++) tot_h += b->row_asc[r] + b->row_desc[r] + (r + 1 < rcount ? sz * 0.3 : 0.0);
      double pad_delim = (n->matrix_kind == SG_TEX_MATRIX_PLAIN) ? sz * 0.2 : sz * 0.9;
      b->w = tot_w + pad_delim;
      double mid = sz * 0.28;
      b->asc = tot_h / 2.0 + mid;
      b->desc = tot_h / 2.0 - mid;
      if (b->desc < sz * 0.25) b->desc = sz * 0.25;
      break;
    }
  }
}

static void draw_delim_glyph(cairo_t *cr, const char *d, double x, double top,
                             double height, double sz, bool is_left) {
  if (!d || !d[0]) return;
  if (height <= sz * 1.45) {
    draw_text_at(cr, d, x, top + height * 0.75, sz, false, false, false, true);
    return;
  }
  cairo_save(cr);
  cairo_set_line_width(cr, fmax(1.1, sz * 0.075));
  double mid_x = x + sz * 0.20;
  double bot = top + height;
  if (strcmp(d, "(") == 0) {
    cairo_move_to(cr, mid_x + sz * 0.14, top + 1);
    cairo_curve_to(cr, mid_x - sz * 0.14, top + height * 0.25,
                   mid_x - sz * 0.14, top + height * 0.75,
                   mid_x + sz * 0.14, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, ")") == 0) {
    cairo_move_to(cr, mid_x - sz * 0.14, top + 1);
    cairo_curve_to(cr, mid_x + sz * 0.14, top + height * 0.25,
                   mid_x + sz * 0.14, top + height * 0.75,
                   mid_x - sz * 0.14, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, "[") == 0) {
    cairo_move_to(cr, mid_x + sz * 0.12, top + 1);
    cairo_line_to(cr, mid_x - sz * 0.08, top + 1);
    cairo_line_to(cr, mid_x - sz * 0.08, bot - 1);
    cairo_line_to(cr, mid_x + sz * 0.12, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, "]") == 0) {
    cairo_move_to(cr, mid_x - sz * 0.12, top + 1);
    cairo_line_to(cr, mid_x + sz * 0.08, top + 1);
    cairo_line_to(cr, mid_x + sz * 0.08, bot - 1);
    cairo_line_to(cr, mid_x - sz * 0.12, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, "|") == 0) {
    cairo_move_to(cr, mid_x, top + 1);
    cairo_line_to(cr, mid_x, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, "{") == 0 || (is_left && strcmp(d, "cases") == 0)) {
    double my = (top + bot) / 2.0;
    cairo_move_to(cr, mid_x + sz * 0.14, top + 1);
    cairo_curve_to(cr, mid_x - sz * 0.05, top + 2, mid_x, my - 3, mid_x - sz * 0.14, my);
    cairo_curve_to(cr, mid_x, my + 3, mid_x - sz * 0.05, bot - 2, mid_x + sz * 0.14, bot - 1);
    cairo_stroke(cr);
  } else if (strcmp(d, "}") == 0) {
    double my = (top + bot) / 2.0;
    cairo_move_to(cr, mid_x - sz * 0.14, top + 1);
    cairo_curve_to(cr, mid_x + sz * 0.05, top + 2, mid_x, my - 3, mid_x + sz * 0.14, my);
    cairo_curve_to(cr, mid_x, my + 3, mid_x + sz * 0.05, bot - 2, mid_x - sz * 0.14, bot - 1);
    cairo_stroke(cr);
  } else {
    draw_text_at(cr, d, x, top + height * 0.72, sz * 1.15, false, false, false, true);
  }
  cairo_restore(cr);
}

static void draw_box(cairo_t *cr, const MathBox *b, double x, double baseline_y,
                     double sz, SgLatexStyleKind style, bool display) {
  if (!b || !b->node) return;
  const SgLatexNode *n = b->node;

  switch (n->type) {
    case SG_TEX_ROW: {
      double cx = x;
      for (size_t i = 0; i < b->child_count; i++) {
        draw_box(cr, &b->children[i], cx, baseline_y, sz, style, display);
        cx += b->children[i].w + (i + 1 < b->child_count ? sz * 0.06 : 0.0);
      }
      break;
    }
    case SG_TEX_SYMBOL: {
      bool italic = (style == SG_TEX_STYLE_ITALIC) || (style == SG_TEX_STYLE_NORMAL && n->italic_var);
      bool bold = (style == SG_TEX_STYLE_BOLD || style == SG_TEX_STYLE_BLACKBOARD);
      bool mono = (style == SG_TEX_STYLE_MONOSPACE);
      draw_text_at(cr, n->text, x, baseline_y, sz, italic, bold, mono, true);
      break;
    }
    case SG_TEX_OPERATOR: {
      double op_sz = n->big_op ? sz * (display ? 1.45 : 1.15) : sz;
      draw_text_at(cr, n->text, x + sz * 0.12, baseline_y, op_sz, false, false, false, true);
      break;
    }
    case SG_TEX_TEXT:
      draw_text_at(cr, n->text, x, baseline_y, sz, false, false, false, false);
      break;
    case SG_TEX_SPACE:
      break;
    case SG_TEX_STYLE:
      draw_box(cr, b->base, x, baseline_y, sz, n->style, display);
      break;
    case SG_TEX_FRAC: {
      double csz = sz * (display ? 0.88 : 0.78);
      if (csz < 8.0) csz = 8.0;
      double bar_y = baseline_y - sz * 0.28;
      double gap = sz * 0.14;
      double num_x = x + (b->w - b->num->w) / 2.0;
      double den_x = x + (b->w - b->den->w) / 2.0;
      draw_box(cr, b->num, num_x, bar_y - gap - b->num->desc, csz, style, false);
      draw_box(cr, b->den, den_x, bar_y + gap + b->den->asc, csz, style, false);
      cairo_save(cr);
      cairo_set_line_width(cr, fmax(1.0, sz * 0.065));
      cairo_move_to(cr, x + sz * 0.08, bar_y);
      cairo_line_to(cr, x + b->w - sz * 0.08, bar_y);
      cairo_stroke(cr);
      cairo_restore(cr);
      break;
    }
    case SG_TEX_SQRT: {
      double deg_w = b->sup ? b->sup->w * 0.8 : 0.0;
      double hook_w = sz * 0.6 + deg_w;
      double top_y = baseline_y - b->base->asc - sz * 0.18;
      double bot_y = baseline_y + b->base->desc;
      if (b->sup) {
        draw_box(cr, b->sup, x, top_y + b->sup->asc * 0.7, sz * 0.58, style, false);
      }
      cairo_save(cr);
      cairo_set_line_width(cr, fmax(1.1, sz * 0.068));
      cairo_move_to(cr, x + deg_w + sz * 0.06, baseline_y - sz * 0.15);
      cairo_line_to(cr, x + deg_w + sz * 0.22, bot_y);
      cairo_line_to(cr, x + hook_w - sz * 0.08, top_y);
      cairo_line_to(cr, x + b->w - sz * 0.06, top_y);
      cairo_stroke(cr);
      cairo_restore(cr);
      draw_box(cr, b->base, x + hook_w, baseline_y, sz, style, display);
      break;
    }
    case SG_TEX_SCRIPTS: {
      double ssz = sz * 0.70;
      if (ssz < 7.5) ssz = 7.5;
      if (n->limits_above_below && display) {
        double bx = x + (b->w - b->base->w) / 2.0;
        draw_box(cr, b->base, bx, baseline_y, sz, style, display);
        if (b->sup) {
          double sx = x + (b->w - b->sup->w) / 2.0;
          double sby = baseline_y - b->base->asc - sz * 0.12 - b->sup->desc;
          draw_box(cr, b->sup, sx, sby, ssz, style, false);
        }
        if (b->sub) {
          double sx = x + (b->w - b->sub->w) / 2.0;
          double sby = baseline_y + b->base->desc + sz * 0.12 + b->sub->asc;
          draw_box(cr, b->sub, sx, sby, ssz, style, false);
        }
      } else {
        draw_box(cr, b->base, x, baseline_y, sz, style, display);
        double sx = x + b->base->w + sz * 0.04;
        if (b->sup) {
          double sby = baseline_y - b->base->asc * 0.52 - b->sup->desc * 0.5;
          draw_box(cr, b->sup, sx, sby, ssz, style, false);
        }
        if (b->sub) {
          double sby = baseline_y + b->base->desc * 0.65 + b->sub->asc * 0.45;
          draw_box(cr, b->sub, sx, sby, ssz, style, false);
        }
      }
      break;
    }
    case SG_TEX_DELIM: {
      double lw = (n->left_delim && n->left_delim[0]) ? sz * 0.42 : 0.0;
      double top = baseline_y - b->asc;
      double h = b->asc + b->desc;
      if (lw > 0) draw_delim_glyph(cr, n->left_delim, x, top, h, sz, true);
      draw_box(cr, b->base, x + lw + sz * 0.06, baseline_y, sz, style, display);
      if (n->right_delim && n->right_delim[0]) {
        draw_delim_glyph(cr, n->right_delim, x + lw + sz * 0.06 + b->base->w + sz * 0.06,
                         top, h, sz, false);
      }
      break;
    }
    case SG_TEX_ACCENT: {
      draw_box(cr, b->base, x + sz * 0.04, baseline_y, sz, style, display);
      double top_y = baseline_y - b->base->asc - sz * 0.10;
      double bot_y = baseline_y + b->base->desc + sz * 0.08;
      cairo_save(cr);
      cairo_set_line_width(cr, fmax(1.0, sz * 0.06));
      if (strcmp(n->text, "underline") == 0) {
        cairo_move_to(cr, x + 1, bot_y);
        cairo_line_to(cr, x + b->w - 1, bot_y);
        cairo_stroke(cr);
      } else if (strcmp(n->text, "bar") == 0 || strcmp(n->text, "overline") == 0) {
        cairo_move_to(cr, x + 1, top_y);
        cairo_line_to(cr, x + b->w - 1, top_y);
        cairo_stroke(cr);
      } else if (strcmp(n->text, "vec") == 0) {
        cairo_move_to(cr, x + 1, top_y);
        cairo_line_to(cr, x + b->w - 1, top_y);
        cairo_line_to(cr, x + b->w - 4, top_y - 2.5);
        cairo_stroke(cr);
      } else if (strcmp(n->text, "hat") == 0) {
        double mid = x + b->w / 2.0;
        cairo_move_to(cr, mid - sz * 0.2, top_y + 2);
        cairo_line_to(cr, mid, top_y - 2.5);
        cairo_line_to(cr, mid + sz * 0.2, top_y + 2);
        cairo_stroke(cr);
      } else if (strcmp(n->text, "dot") == 0 || strcmp(n->text, "ddot") == 0) {
        double mid = x + b->w / 2.0;
        cairo_arc(cr, mid, top_y, 1.2, 0, 2 * M_PI);
        cairo_fill(cr);
      } else {
        draw_text_at(cr, "~", x + b->w * 0.25, top_y + 4, sz * 0.8, false, false, false, true);
      }
      cairo_restore(cr);
      break;
    }
    case SG_TEX_MATRIX: {
      if (n->rows == 0 || n->cols == 0) break;
      double csz = sz * 0.90;
      double top = baseline_y - b->asc;
      double h = b->asc + b->desc;
      double lx = x + ((n->matrix_kind == SG_TEX_MATRIX_PLAIN) ? sz * 0.1 : sz * 0.45);
      if (n->matrix_kind == SG_TEX_MATRIX_PAREN) draw_delim_glyph(cr, "(", x, top, h, sz, true);
      else if (n->matrix_kind == SG_TEX_MATRIX_BRACKET) draw_delim_glyph(cr, "[", x, top, h, sz, true);
      else if (n->matrix_kind == SG_TEX_MATRIX_VBAR) draw_delim_glyph(cr, "|", x, top, h, sz, true);
      else if (n->matrix_kind == SG_TEX_MATRIX_CASES) draw_delim_glyph(cr, "{", x, top, h, sz, true);

      double ry = top;
      for (size_t r = 0; r < n->rows; r++) {
        double row_by = ry + b->row_asc[r];
        double cx = lx;
        for (size_t c = 0; c < n->cols; c++) {
          size_t idx = r * n->cols + c;
          double cell_x = (n->matrix_kind == SG_TEX_MATRIX_CASES)
            ? cx
            : cx + (b->col_w[c] - b->children[idx].w) / 2.0;
          draw_box(cr, &b->children[idx], cell_x, row_by, csz, style, false);
          cx += b->col_w[c] + sz * 0.55;
        }
        ry += b->row_asc[r] + b->row_desc[r] + sz * 0.3;
      }

      double rx = x + b->w - sz * 0.42;
      if (n->matrix_kind == SG_TEX_MATRIX_PAREN) draw_delim_glyph(cr, ")", rx, top, h, sz, false);
      else if (n->matrix_kind == SG_TEX_MATRIX_BRACKET) draw_delim_glyph(cr, "]", rx, top, h, sz, false);
      else if (n->matrix_kind == SG_TEX_MATRIX_VBAR) draw_delim_glyph(cr, "|", rx, top, h, sz, false);
      break;
    }
  }
}

static void sg_math_paintable_snapshot(GdkPaintable *paintable, GdkSnapshot *snapshot,
                                       double width, double height) {
  SgMathPaintable *self = SG_MATH_PAINTABLE(paintable);
  if (width <= 0 || height <= 0) return;
  cairo_t *cr = gtk_snapshot_append_cairo(snapshot, &GRAPHENE_RECT_INIT(0, 0, (float)width, (float)height));
  sg_math_paintable_draw_to_cairo(self, cr, width, height);
  cairo_destroy(cr);
}

static int sg_math_paintable_get_intrinsic_width(GdkPaintable *paintable) {
  SgMathPaintable *self = SG_MATH_PAINTABLE(paintable);
  return (int)ceil(self->total_w);
}

static int sg_math_paintable_get_intrinsic_height(GdkPaintable *paintable) {
  SgMathPaintable *self = SG_MATH_PAINTABLE(paintable);
  return (int)ceil(self->total_h);
}

static GdkPaintableFlags sg_math_paintable_get_flags(GdkPaintable *paintable) {
  (void)paintable;
  return GDK_PAINTABLE_STATIC_SIZE | GDK_PAINTABLE_STATIC_CONTENTS;
}

static void sg_math_paintable_iface_init(GdkPaintableInterface *iface) {
  iface->snapshot = sg_math_paintable_snapshot;
  iface->get_intrinsic_width = sg_math_paintable_get_intrinsic_width;
  iface->get_intrinsic_height = sg_math_paintable_get_intrinsic_height;
  iface->get_flags = sg_math_paintable_get_flags;
}

static void sg_math_paintable_finalize(GObject *obj) {
  SgMathPaintable *self = SG_MATH_PAINTABLE(obj);
  if (self->layout) {
    math_box_free(self->layout);
    free(self->layout);
  }
  sg_latex_node_free(self->root);
  G_OBJECT_CLASS(sg_math_paintable_parent_class)->finalize(obj);
}

static void sg_math_paintable_class_init(SgMathPaintableClass *klass) {
  GObjectClass *oc = G_OBJECT_CLASS(klass);
  oc->finalize = sg_math_paintable_finalize;
}

static void sg_math_paintable_init(SgMathPaintable *self) {
  (void)self;
}

SgMathPaintable *sg_math_paintable_new(const char *latex_source, double font_size_px,
                                       const GdkRGBA *color, bool display_mode) {
  SgMathPaintable *self = g_object_new(SG_TYPE_MATH_PAINTABLE, NULL);
  self->font_size_px = font_size_px > 4.0 ? font_size_px : 15.0;
  self->display_mode = display_mode;
  if (color) {
    self->color = *color;
  } else {
    self->color = (GdkRGBA){0.14f, 0.13f, 0.16f, 1.0f};
  }
  self->root = sg_latex_parse(latex_source ? latex_source : "");
  self->layout = sg_calloc(1, sizeof(MathBox));

  cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, 1, 1);
  cairo_t *cr = cairo_create(surf);
  measure_node(cr, self->root, self->font_size_px, SG_TEX_STYLE_NORMAL, display_mode, self->layout);
  cairo_destroy(cr);
  cairo_surface_destroy(surf);

  self->total_w = fmax(4.0, self->layout->w + 6.0);
  self->total_h = fmax(self->font_size_px, self->layout->asc + self->layout->desc + 4.0);
  return self;
}

double sg_math_paintable_get_width(SgMathPaintable *self) {
  return self ? self->total_w : 0.0;
}

double sg_math_paintable_get_height(SgMathPaintable *self) {
  return self ? self->total_h : 0.0;
}

void sg_math_paintable_draw_to_cairo(SgMathPaintable *self, cairo_t *cr, double width, double height) {
  if (!self || !cr || !self->layout) return;
  cairo_save(cr);
  cairo_set_source_rgba(cr, self->color.red, self->color.green, self->color.blue, self->color.alpha);
  double sx = width / fmax(1.0, self->total_w);
  double sy = height / fmax(1.0, self->total_h);
  double sc = fmin(sx, sy);
  if (sc > 0.0 && fabs(sc - 1.0) > 0.01) cairo_scale(cr, sc, sc);
  draw_box(cr, self->layout, 3.0, self->layout->asc + 2.0,
           self->font_size_px, SG_TEX_STYLE_NORMAL, self->display_mode);
  cairo_restore(cr);
}
