#include <cairo.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>

static void rounded_rect(cairo_t *cr, double x, double y, double w, double h, double r) {
  const double pi = 3.14159265358979323846;
  cairo_new_sub_path(cr);
  cairo_arc(cr, x + w - r, y + r, r, -pi / 2.0, 0.0);
  cairo_arc(cr, x + w - r, y + h - r, r, 0.0, pi / 2.0);
  cairo_arc(cr, x + r, y + h - r, r, pi / 2.0, pi);
  cairo_arc(cr, x + r, y + r, r, pi, 3.0 * pi / 2.0);
  cairo_close_path(cr);
}

static void fill_rounded(cairo_t *cr, double x, double y, double w, double h, double r,
                         double cr_r, double cr_g, double cr_b) {
  rounded_rect(cr, x, y, w, h, r);
  cairo_set_source_rgba(cr, cr_r / 255.0, cr_g / 255.0, cr_b / 255.0, 1.0);
  cairo_fill(cr);
}

int main(int argc, char **argv) {
  if (argc != 2) {
    fprintf(stderr, "Usage: %s <output.png>\n", argc > 0 ? argv[0] : "generate_icon");
    return 1;
  }

  const int size = 512;
  cairo_surface_t *surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, size, size);
  cairo_t *cr = cairo_create(surface);
  cairo_set_antialias(cr, CAIRO_ANTIALIAS_BEST);

  cairo_set_operator(cr, CAIRO_OPERATOR_CLEAR);
  cairo_paint(cr);
  cairo_set_operator(cr, CAIRO_OPERATOR_OVER);

  fill_rounded(cr, 16, 16, 480, 480, 122, 101, 85, 143);
  fill_rounded(cr, 126, 92, 270, 330, 28, 250, 248, 252);
  fill_rounded(cr, 126, 334, 270, 88, 28, 229, 219, 247);
  fill_rounded(cr, 155, 360, 241, 62, 24, 250, 248, 252);
  fill_rounded(cr, 180, 170, 160, 18, 9, 189, 175, 219);
  fill_rounded(cr, 180, 214, 122, 18, 9, 211, 200, 232);
  fill_rounded(cr, 180, 258, 146, 18, 9, 211, 200, 232);

  cairo_status_t st = cairo_surface_write_to_png(surface, argv[1]);
  cairo_destroy(cr);
  cairo_surface_destroy(surface);

  if (st != CAIRO_STATUS_SUCCESS) {
    fprintf(stderr, "Failed to write icon PNG %s: %s\n", argv[1], cairo_status_to_string(st));
    return 1;
  }
  return 0;
}
