#ifndef SHIGUANG_UI_MATH_PAINTABLE_H
#define SHIGUANG_UI_MATH_PAINTABLE_H

#include <gtk/gtk.h>
#include <stdbool.h>

#define SG_TYPE_MATH_PAINTABLE (sg_math_paintable_get_type())
G_DECLARE_FINAL_TYPE(SgMathPaintable, sg_math_paintable, SG, MATH_PAINTABLE, GObject)

SgMathPaintable *sg_math_paintable_new(const char *latex_source, double font_size_px,
                                       const GdkRGBA *color, bool display_mode);

double sg_math_paintable_get_width(SgMathPaintable *self);
double sg_math_paintable_get_height(SgMathPaintable *self);
void sg_math_paintable_draw_to_cairo(SgMathPaintable *self, cairo_t *cr, double width, double height);

#endif
