#include "ui/gtk4/icons.h"
#include <math.h>
#include <stdlib.h>

typedef struct IconDrawData {
  SgIconId id;
} IconDrawData;

static void draw_circle_pt(cairo_t *cr, double cx, double cy, double r, bool fill) {
  cairo_new_sub_path(cr);
  cairo_arc(cr, cx, cy, r, 0, 2.0 * M_PI);
  if (fill) cairo_fill(cr);
  else cairo_stroke(cr);
}

static void draw_icon_cb(GtkDrawingArea *area, cairo_t *cr, int width, int height, gpointer ud) {
  IconDrawData *data = ud;
  GdkRGBA fg = {0.2f, 0.2f, 0.2f, 1.0f};
  gtk_widget_get_color(GTK_WIDGET(area), &fg);
  cairo_set_source_rgba(cr, fg.red, fg.green, fg.blue, fg.alpha);

  double side = width < height ? (double)width : (double)height;
  cairo_translate(cr, ((double)width - side) / 2.0, ((double)height - side) / 2.0);
  cairo_scale(cr, side / 24.0, side / 24.0);

  cairo_set_line_width(cr, 2.0);
  cairo_set_line_cap(cr, CAIRO_LINE_CAP_ROUND);
  cairo_set_line_join(cr, CAIRO_LINE_JOIN_ROUND);

  switch (data->id) {
    case SG_ICON_BOOK:
      cairo_move_to(cr, 6, 3.5);
      cairo_line_to(cr, 15.5, 3.5);
      cairo_arc(cr, 15.5, 6.0, 2.5, -M_PI / 2.0, 0);
      cairo_line_to(cr, 18, 20);
      cairo_line_to(cr, 7.5, 20);
      cairo_arc(cr, 7.5, 16.5, 3.5, M_PI / 2.0, M_PI);
      cairo_line_to(cr, 4, 5.5);
      cairo_arc(cr, 6.0, 5.5, 2.0, M_PI, 3.0 * M_PI / 2.0);
      cairo_stroke(cr);
      cairo_move_to(cr, 7.5, 20);
      cairo_arc(cr, 7.5, 17.5, 2.5, M_PI / 2.0, 3.0 * M_PI / 2.0);
      cairo_line_to(cr, 18, 15);
      cairo_stroke(cr);
      break;
    case SG_ICON_PLUS:
      cairo_move_to(cr, 12, 5); cairo_line_to(cr, 12, 19);
      cairo_move_to(cr, 5, 12); cairo_line_to(cr, 19, 12);
      cairo_stroke(cr);
      break;
    case SG_ICON_SEARCH:
      draw_circle_pt(cr, 11, 11, 6.5, false);
      cairo_move_to(cr, 16, 16); cairo_line_to(cr, 20, 20);
      cairo_stroke(cr);
      break;
    case SG_ICON_CALENDAR:
    case SG_ICON_CALENDAR_GRID:
      cairo_move_to(cr, 7, 3); cairo_line_to(cr, 7, 6);
      cairo_move_to(cr, 17, 3); cairo_line_to(cr, 17, 6);
      cairo_move_to(cr, 4, 9); cairo_line_to(cr, 20, 9);
      cairo_rectangle(cr, 4, 5, 16, 14);
      cairo_stroke(cr);
      if (data->id == SG_ICON_CALENDAR_GRID) {
        cairo_move_to(cr, 8, 13); cairo_line_to(cr, 10, 13);
        cairo_move_to(cr, 14, 13); cairo_line_to(cr, 16, 13);
        cairo_move_to(cr, 8, 16.5); cairo_line_to(cr, 10, 16.5);
        cairo_move_to(cr, 14, 16.5); cairo_line_to(cr, 16, 16.5);
        cairo_stroke(cr);
      }
      break;
    case SG_ICON_GALLERY:
      cairo_rectangle(cr, 3, 4, 18, 16);
      cairo_stroke(cr);
      draw_circle_pt(cr, 8.5, 9, 1.5, false);
      cairo_move_to(cr, 5, 18); cairo_line_to(cr, 10, 13); cairo_line_to(cr, 13, 16);
      cairo_line_to(cr, 15, 14); cairo_line_to(cr, 19, 18);
      cairo_stroke(cr);
      break;
    case SG_ICON_COMPASS:
      draw_circle_pt(cr, 12, 12, 8.5, false);
      cairo_move_to(cr, 15.5, 8.5); cairo_line_to(cr, 13.3, 13.3);
      cairo_line_to(cr, 8.5, 15.5); cairo_line_to(cr, 10.7, 10.7);
      cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    case SG_ICON_CHART:
      cairo_move_to(cr, 4, 19); cairo_line_to(cr, 4, 11);
      cairo_move_to(cr, 10, 19); cairo_line_to(cr, 10, 8);
      cairo_move_to(cr, 16, 19); cairo_line_to(cr, 16, 12);
      cairo_move_to(cr, 2, 19); cairo_line_to(cr, 22, 19);
      cairo_move_to(cr, 4, 8); cairo_line_to(cr, 10, 4); cairo_line_to(cr, 16, 9); cairo_line_to(cr, 21, 5);
      cairo_stroke(cr);
      break;
    case SG_ICON_TRASH:
      cairo_move_to(cr, 5, 7); cairo_line_to(cr, 19, 7);
      cairo_move_to(cr, 9, 7); cairo_line_to(cr, 9, 4); cairo_line_to(cr, 15, 4); cairo_line_to(cr, 15, 7);
      cairo_move_to(cr, 7, 7); cairo_line_to(cr, 8, 20); cairo_line_to(cr, 16, 20); cairo_line_to(cr, 17, 7);
      cairo_move_to(cr, 10, 11); cairo_line_to(cr, 10, 16);
      cairo_move_to(cr, 14, 11); cairo_line_to(cr, 14, 16);
      cairo_stroke(cr);
      break;
    case SG_ICON_SETTINGS:
      draw_circle_pt(cr, 12, 12, 3.2, false);
      for (int i = 0; i < 8; i++) {
        double a = (double)i * M_PI / 4.0;
        cairo_move_to(cr, 12 + cos(a) * 6.5, 12 + sin(a) * 6.5);
        cairo_line_to(cr, 12 + cos(a) * 9.0, 12 + sin(a) * 9.0);
      }
      cairo_stroke(cr);
      break;
    case SG_ICON_MENU:
      cairo_move_to(cr, 4, 7); cairo_line_to(cr, 20, 7);
      cairo_move_to(cr, 4, 12); cairo_line_to(cr, 20, 12);
      cairo_move_to(cr, 4, 17); cairo_line_to(cr, 20, 17);
      cairo_stroke(cr);
      break;
    case SG_ICON_NAV_LIST:
      cairo_move_to(cr, 4, 6); cairo_line_to(cr, 10, 6);
      cairo_move_to(cr, 4, 12); cairo_line_to(cr, 10, 12);
      cairo_move_to(cr, 4, 18); cairo_line_to(cr, 10, 18);
      cairo_move_to(cr, 14, 6); cairo_line_to(cr, 20, 6);
      cairo_move_to(cr, 14, 12); cairo_line_to(cr, 20, 12);
      cairo_move_to(cr, 14, 18); cairo_line_to(cr, 20, 18);
      cairo_stroke(cr);
      break;
    case SG_ICON_CLOSE:
      cairo_move_to(cr, 6, 6); cairo_line_to(cr, 18, 18);
      cairo_move_to(cr, 18, 6); cairo_line_to(cr, 6, 18);
      cairo_stroke(cr);
      break;
    case SG_ICON_CHEVRON_LEFT:
      cairo_move_to(cr, 15, 6); cairo_line_to(cr, 9, 12); cairo_line_to(cr, 15, 18);
      cairo_stroke(cr);
      break;
    case SG_ICON_CHEVRON_RIGHT:
      cairo_move_to(cr, 9, 6); cairo_line_to(cr, 15, 12); cairo_line_to(cr, 9, 18);
      cairo_stroke(cr);
      break;
    case SG_ICON_CHEVRON_DOWN:
      cairo_move_to(cr, 6, 9); cairo_line_to(cr, 12, 15); cairo_line_to(cr, 18, 9);
      cairo_stroke(cr);
      break;
    case SG_ICON_FOLDER_PLUS:
      cairo_move_to(cr, 3, 6); cairo_line_to(cr, 10, 6); cairo_line_to(cr, 12, 8);
      cairo_line_to(cr, 21, 8); cairo_line_to(cr, 21, 19); cairo_line_to(cr, 3, 19);
      cairo_close_path(cr);
      cairo_stroke(cr);
      cairo_move_to(cr, 9, 13.5); cairo_line_to(cr, 15, 13.5);
      cairo_move_to(cr, 12, 10.5); cairo_line_to(cr, 12, 16.5);
      cairo_stroke(cr);
      break;
    case SG_ICON_EDIT:
      cairo_move_to(cr, 4, 20); cairo_line_to(cr, 8, 19); cairo_line_to(cr, 19, 8);
      cairo_line_to(cr, 16, 5); cairo_line_to(cr, 5, 16); cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    case SG_ICON_CLOCK:
      draw_circle_pt(cr, 12, 12, 8, false);
      cairo_move_to(cr, 12, 7); cairo_line_to(cr, 12, 12); cairo_line_to(cr, 15, 14);
      cairo_stroke(cr);
      break;
    case SG_ICON_WEATHER:
      draw_circle_pt(cr, 8, 9, 3.5, false);
      cairo_move_to(cr, 10, 14); cairo_line_to(cr, 18, 14);
      cairo_arc_negative(cr, 18, 11, 3, M_PI / 2.0, -M_PI / 2.0);
      cairo_arc_negative(cr, 14, 9.5, 4, 0, M_PI);
      cairo_stroke(cr);
      break;
    case SG_ICON_PIN:
      cairo_move_to(cr, 12, 20);
      cairo_curve_to(cr, 12, 20, 6, 14.5, 6, 10);
      cairo_arc(cr, 12, 10, 6, M_PI, 0);
      cairo_curve_to(cr, 18, 14.5, 12, 20, 12, 20);
      cairo_stroke(cr);
      draw_circle_pt(cr, 12, 10, 2, false);
      break;
    case SG_ICON_MAP:
      cairo_move_to(cr, 3, 6); cairo_line_to(cr, 9, 3); cairo_line_to(cr, 15, 6);
      cairo_line_to(cr, 21, 3); cairo_line_to(cr, 21, 18); cairo_line_to(cr, 15, 21);
      cairo_line_to(cr, 9, 18); cairo_line_to(cr, 3, 21); cairo_close_path(cr);
      cairo_move_to(cr, 9, 3); cairo_line_to(cr, 9, 18);
      cairo_move_to(cr, 15, 6); cairo_line_to(cr, 15, 21);
      cairo_stroke(cr);
      break;
    case SG_ICON_EXTERNAL:
      cairo_move_to(cr, 14, 5); cairo_line_to(cr, 19, 5); cairo_line_to(cr, 19, 10);
      cairo_move_to(cr, 19, 5); cairo_line_to(cr, 12, 12);
      cairo_move_to(cr, 18, 13); cairo_line_to(cr, 18, 19); cairo_line_to(cr, 5, 19);
      cairo_line_to(cr, 5, 6); cairo_line_to(cr, 11, 6);
      cairo_stroke(cr);
      break;
    case SG_ICON_SHUFFLE:
      cairo_move_to(cr, 4, 7); cairo_curve_to(cr, 10, 7, 13, 17, 20, 17);
      cairo_move_to(cr, 17, 4); cairo_line_to(cr, 20, 7); cairo_line_to(cr, 17, 10);
      cairo_move_to(cr, 4, 17); cairo_curve_to(cr, 10, 17, 13, 7, 20, 7);
      cairo_move_to(cr, 17, 14); cairo_line_to(cr, 20, 17); cairo_line_to(cr, 17, 20);
      cairo_stroke(cr);
      break;
    case SG_ICON_RESTORE:
      cairo_arc(cr, 12, 12, 7.5, -2.4, 2.8);
      cairo_stroke(cr);
      cairo_move_to(cr, 4, 4.5); cairo_line_to(cr, 4, 9); cairo_line_to(cr, 8.5, 9);
      cairo_stroke(cr);
      break;
    case SG_ICON_REFRESH:
      cairo_arc(cr, 12, 12, 7, 0.3, 2.8);
      cairo_stroke(cr);
      cairo_new_sub_path(cr);
      cairo_arc(cr, 12, 12, 7, M_PI + 0.3, M_PI + 2.8);
      cairo_stroke(cr);
      cairo_move_to(cr, 20, 6); cairo_line_to(cr, 20, 11); cairo_line_to(cr, 15, 11);
      cairo_move_to(cr, 4, 18); cairo_line_to(cr, 4, 13); cairo_line_to(cr, 9, 13);
      cairo_stroke(cr);
      break;
    case SG_ICON_WARNING:
      cairo_move_to(cr, 12, 4); cairo_line_to(cr, 21, 19); cairo_line_to(cr, 3, 19); cairo_close_path(cr);
      cairo_move_to(cr, 12, 9); cairo_line_to(cr, 12, 13.5);
      cairo_stroke(cr);
      draw_circle_pt(cr, 12, 16.5, 0.9, true);
      break;
    case SG_ICON_CHECK:
      cairo_move_to(cr, 5, 12); cairo_line_to(cr, 9, 16); cairo_line_to(cr, 19, 6);
      cairo_stroke(cr);
      break;
    case SG_ICON_LINK:
      cairo_move_to(cr, 10, 13); cairo_line_to(cr, 14, 9);
      cairo_move_to(cr, 11, 7); cairo_line_to(cr, 14, 4); cairo_line_to(cr, 20, 10); cairo_line_to(cr, 17, 13);
      cairo_move_to(cr, 7, 11); cairo_line_to(cr, 4, 14); cairo_line_to(cr, 10, 20); cairo_line_to(cr, 13, 17);
      cairo_stroke(cr);
      break;
    case SG_ICON_LIST_BULLET:
      cairo_move_to(cr, 9, 6); cairo_line_to(cr, 20, 6);
      cairo_move_to(cr, 9, 12); cairo_line_to(cr, 20, 12);
      cairo_move_to(cr, 9, 18); cairo_line_to(cr, 20, 18);
      cairo_stroke(cr);
      draw_circle_pt(cr, 4.5, 6, 1.1, true);
      draw_circle_pt(cr, 4.5, 12, 1.1, true);
      draw_circle_pt(cr, 4.5, 18, 1.1, true);
      break;
    case SG_ICON_LIST_NUMBERED:
      cairo_move_to(cr, 10, 6); cairo_line_to(cr, 20, 6);
      cairo_move_to(cr, 10, 12); cairo_line_to(cr, 20, 12);
      cairo_move_to(cr, 10, 18); cairo_line_to(cr, 20, 18);
      cairo_move_to(cr, 4, 5); cairo_line_to(cr, 5.5, 4); cairo_line_to(cr, 5.5, 8);
      cairo_move_to(cr, 3.5, 11); cairo_line_to(cr, 6, 11); cairo_line_to(cr, 3.5, 14); cairo_line_to(cr, 6, 14);
      cairo_move_to(cr, 3.5, 17); cairo_line_to(cr, 6, 17); cairo_line_to(cr, 4.5, 19); cairo_line_to(cr, 6, 20);
      cairo_stroke(cr);
      break;
    case SG_ICON_QUOTE:
      cairo_rectangle(cr, 5, 12, 5, 5);
      cairo_rectangle(cr, 14, 12, 5, 5);
      cairo_move_to(cr, 6, 12); cairo_curve_to(cr, 6, 8, 8, 6.5, 10, 6);
      cairo_move_to(cr, 15, 12); cairo_curve_to(cr, 15, 8, 17, 6.5, 19, 6);
      cairo_stroke(cr);
      break;
    case SG_ICON_IMPORT_IMAGE:
      cairo_rectangle(cr, 3, 6, 14, 14);
      cairo_stroke(cr);
      draw_circle_pt(cr, 7.5, 10.5, 1.5, false);
      cairo_move_to(cr, 5, 18); cairo_line_to(cr, 9, 14); cairo_line_to(cr, 11.5, 16.5);
      cairo_line_to(cr, 14, 14); cairo_line_to(cr, 16, 16);
      cairo_move_to(cr, 19, 2); cairo_line_to(cr, 19, 8);
      cairo_move_to(cr, 16, 5); cairo_line_to(cr, 22, 5);
      cairo_stroke(cr);
      break;
    case SG_ICON_SPARKLE:
      cairo_move_to(cr, 12, 3);
      cairo_curve_to(cr, 12.6, 8.8, 15.2, 11.4, 21, 12);
      cairo_curve_to(cr, 15.2, 12.6, 12.6, 15.2, 12, 21);
      cairo_curve_to(cr, 11.4, 15.2, 8.8, 12.6, 3, 12);
      cairo_curve_to(cr, 8.8, 11.4, 11.4, 8.8, 12, 3);
      cairo_close_path(cr);
      cairo_stroke(cr);
      break;
    case SG_ICON_FORMAT_AA:
      cairo_move_to(cr, 3.0, 18.5); cairo_line_to(cr, 7.2, 5.5); cairo_line_to(cr, 11.4, 18.5);
      cairo_move_to(cr, 4.6, 14.2); cairo_line_to(cr, 9.8, 14.2);
      cairo_move_to(cr, 14.6, 11.8);
      cairo_curve_to(cr, 15.8, 10.2, 19.6, 10.2, 19.6, 12.5);
      cairo_line_to(cr, 19.6, 18.5);
      cairo_new_sub_path(cr);
      cairo_arc(cr, 16.9, 15.9, 2.7, 0.0, 2.0 * M_PI);
      cairo_stroke(cr);
      break;
    case SG_ICON_BOLD:
      cairo_save(cr);
      cairo_set_line_width(cr, 2.35);
      cairo_move_to(cr, 7.0, 5.0); cairo_line_to(cr, 7.0, 19.0);
      cairo_move_to(cr, 7.0, 5.0); cairo_line_to(cr, 13.0, 5.0);
      cairo_arc(cr, 13.0, 8.4, 3.4, -M_PI / 2.0, M_PI / 2.0);
      cairo_line_to(cr, 7.0, 11.8);
      cairo_line_to(cr, 14.0, 11.8);
      cairo_arc(cr, 14.0, 15.4, 3.6, -M_PI / 2.0, M_PI / 2.0);
      cairo_line_to(cr, 7.0, 19.0);
      cairo_stroke(cr);
      cairo_restore(cr);
      break;
    case SG_ICON_ITALIC:
      cairo_move_to(cr, 10.5, 5.5); cairo_line_to(cr, 17.5, 5.5);
      cairo_move_to(cr, 6.5, 18.5); cairo_line_to(cr, 13.5, 18.5);
      cairo_move_to(cr, 14.0, 5.5); cairo_line_to(cr, 10.0, 18.5);
      cairo_stroke(cr);
      break;
    case SG_ICON_HEADING:
      cairo_move_to(cr, 3.5, 6.0); cairo_line_to(cr, 3.5, 18.0);
      cairo_move_to(cr, 11.0, 6.0); cairo_line_to(cr, 11.0, 18.0);
      cairo_move_to(cr, 3.5, 12.0); cairo_line_to(cr, 11.0, 12.0);
      cairo_move_to(cr, 15.0, 12.0);
      cairo_curve_to(cr, 15.0, 9.5, 20.0, 9.5, 20.0, 12.2);
      cairo_curve_to(cr, 20.0, 14.5, 15.0, 16.0, 15.0, 18.0);
      cairo_line_to(cr, 20.5, 18.0);
      cairo_stroke(cr);
      break;
    case SG_ICON_MATH:
      cairo_move_to(cr, 18.0, 6.5); cairo_line_to(cr, 18.0, 5.0);
      cairo_line_to(cr, 6.5, 5.0); cairo_line_to(cr, 13.0, 12.0);
      cairo_line_to(cr, 6.5, 19.0); cairo_line_to(cr, 18.0, 19.0);
      cairo_line_to(cr, 18.0, 17.5);
      cairo_stroke(cr);
      break;
  }
}

typedef struct ShapeDrawData {
  SgExpressiveShape shape;
} ShapeDrawData;

static void draw_expressive_shape_cb(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer ud) {
  ShapeDrawData *d = ud;
  GdkRGBA fill = {0.4f, 0.3f, 0.6f, 1.0f};
  gtk_widget_get_color(GTK_WIDGET(area), &fill);
  cairo_set_source_rgba(cr, fill.red, fill.green, fill.blue, fill.alpha);

  double cx = (double)w * 0.5;
  double cy = (double)h * 0.5;
  double max_r = (w < h ? (double)w : (double)h) * 0.48;
  int lobes = 4;
  double amp = 0.11;
  double phase = M_PI;
  if (d->shape == SG_SHAPE_COOKIE_8) {
    lobes = 8;
    amp = 0.068;
    phase = 0.0;
  } else if (d->shape == SG_SHAPE_SOFT_BURST) {
    lobes = 12;
    amp = 0.052;
    phase = 0.0;
  }

  const int steps = 120;
  for (int i = 0; i <= steps; i++) {
    double theta = (2.0 * M_PI * (double)i) / (double)steps;
    double r = max_r * (1.0 - amp + amp * cos((double)lobes * theta + phase));
    double px = cx + r * cos(theta);
    double py = cy + r * sin(theta);
    if (i == 0) cairo_move_to(cr, px, py);
    else cairo_line_to(cr, px, py);
  }
  cairo_close_path(cr);
  cairo_fill(cr);
}

GtkWidget *sg_icon_widget_new(SgIconId id, int size_px) {
  GtkWidget *area = gtk_drawing_area_new();
  gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(area), size_px);
  gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(area), size_px);
  gtk_widget_set_halign(area, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(area, GTK_ALIGN_CENTER);
  IconDrawData *data = g_new0(IconDrawData, 1);
  data->id = id;
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(area), draw_icon_cb, data, g_free);
  return area;
}

GtkWidget *sg_expressive_badge_new(SgExpressiveShape shape, SgIconId icon,
                                   int badge_px, int icon_px,
                                   const char *bg_css_class, const char *fg_css_class) {
  GtkWidget *ov = gtk_overlay_new();
  gtk_widget_set_size_request(ov, badge_px, badge_px);
  gtk_widget_set_halign(ov, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(ov, GTK_ALIGN_CENTER);

  GtkWidget *bg = gtk_drawing_area_new();
  gtk_drawing_area_set_content_width(GTK_DRAWING_AREA(bg), badge_px);
  gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(bg), badge_px);
  if (bg_css_class && bg_css_class[0]) gtk_widget_add_css_class(bg, bg_css_class);
  ShapeDrawData *sd = g_new0(ShapeDrawData, 1);
  sd->shape = shape;
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(bg), draw_expressive_shape_cb, sd, g_free);
  gtk_overlay_set_child(GTK_OVERLAY(ov), bg);

  GtkWidget *ic = sg_icon_widget_new(icon, icon_px);
  if (fg_css_class && fg_css_class[0]) gtk_widget_add_css_class(ic, fg_css_class);
  gtk_overlay_add_overlay(GTK_OVERLAY(ov), ic);
  return ov;
}
