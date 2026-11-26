#ifndef SHIGUANG_UI_THEME_MD3_H
#define SHIGUANG_UI_THEME_MD3_H

#include <gtk/gtk.h>
#include <stdbool.h>

typedef struct SgMd3Palette {
  const char *primary;
  const char *primary_hover;
  const char *primary_soft;
  const char *on_primary;
  const char *secondary;
  const char *on_secondary;
  const char *secondary_container;
  const char *on_secondary_container;
  const char *tertiary;
  const char *on_tertiary;
  const char *tertiary_container;
  const char *on_tertiary_container;
  const char *surface;
  const char *surface_card;
  const char *surface_muted;
  const char *surface_container_lowest;
  const char *surface_container_low;
  const char *surface_container;
  const char *surface_container_high;
  const char *surface_container_highest;
  const char *sidebar_surface;
  const char *primary_container;
  const char *on_primary_container;
  const char *on_surface_variant;
  const char *outline_variant;
  const char *text;
  const char *text_muted;
  const char *outline;
  const char *success;
  const char *danger;
  const char *danger_container;
  const char *on_danger;
  const char *on_danger_container;
  const char *blockquote_bg;
  const char *blockquote_border;
  const char *code_inline_bg;
  const char *code_block_bg;
  const char *code_block_fg;
  const char *input_bg;
  const char *scrim_bg;
  const char *dialog_backdrop;
  const char *snackbar_bg;
  const char *snackbar_fg;
  const char *timeline_rail;
  const char *timeline_month_dot;
} SgMd3Palette;

const SgMd3Palette *sg_md3_palette_get(bool dark_mode);
char *sg_md3_build_css(bool dark_mode, int zoom, int background_transparency);
void sg_md3_apply_theme(GtkCssProvider *provider, bool dark_mode, int zoom,
                        int background_transparency, int *out_parse_errors);
void sg_md3_parse_hex_rgba(const char *hex, double alpha, GdkRGBA *out_rgba);

#endif
