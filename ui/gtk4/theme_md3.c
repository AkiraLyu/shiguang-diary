#include "shiguang/core/util.h"
#include "shiguang/platform/linux_wayland_blur.h"
#include "ui/gtk4/theme_md3.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const SgMd3Palette k_light_palette = {
  .primary = "#5b4397",
  .primary_hover = "#4e3786",
  .primary_soft = "#ede3ff",
  .on_primary = "#ffffff",
  .secondary = "#5f5b71",
  .on_secondary = "#ffffff",
  .secondary_container = "#e5dff9",
  .on_secondary_container = "#1c192b",
  .tertiary = "#874b62",
  .on_tertiary = "#ffffff",
  .tertiary_container = "#ffd8e4",
  .on_tertiary_container = "#370b1e",
  .surface = "#fcf8ff",
  .surface_card = "#f6f1fa",
  .surface_muted = "#eae4ee",
  .surface_container_lowest = "#ffffff",
  .surface_container_low = "#f6f1fa",
  .surface_container = "#f0ecf4",
  .surface_container_high = "#eae4ee",
  .surface_container_highest = "#e4dee9",
  .sidebar_surface = "#f0ecf4",
  .primary_container = "#e7deff",
  .on_primary_container = "#190254",
  .on_surface_variant = "#48454f",
  .outline_variant = "#cac4cf",
  .text = "#1c1b20",
  .text_muted = "#65606e",
  .outline = "#79757f",
  .success = "#386a4f",
  .danger = "#ba1a1a",
  .danger_container = "#ffdad6",
  .on_danger = "#ffffff",
  .on_danger_container = "#410002",
  .blockquote_bg = "#efe9f8",
  .blockquote_border = "#874b62",
  .code_inline_bg = "#eae4ee",
  .code_block_bg = "#211e27",
  .code_block_fg = "#f2ecf8",
  .input_bg = "#eae4ee",
  .scrim_bg = "rgba(24, 20, 31, 0.44)",
  .dialog_backdrop = "rgba(24, 20, 31, 0.48)",
  .snackbar_bg = "#312f36",
  .snackbar_fg = "#f4eff7",
  .timeline_rail = "#dfd8ec",
  .timeline_month_dot = "#874b62",
};

static const SgMd3Palette k_dark_palette = {
  .primary = "#cfbcff",
  .primary_hover = "#dfd0ff",
  .primary_soft = "#35294f",
  .on_primary = "#2e1168",
  .secondary = "#c9c3dc",
  .on_secondary = "#312e41",
  .secondary_container = "#484459",
  .on_secondary_container = "#e5dff9",
  .tertiary = "#ffb0c9",
  .on_tertiary = "#511d33",
  .tertiary_container = "#6c334a",
  .on_tertiary_container = "#ffd8e4",
  .surface = "#131218",
  .surface_card = "#1c1a22",
  .surface_muted = "#2b2931",
  .surface_container_lowest = "#0e0d12",
  .surface_container_low = "#1c1a22",
  .surface_container = "#201e26",
  .surface_container_high = "#2b2931",
  .surface_container_highest = "#36343c",
  .sidebar_surface = "#201e26",
  .primary_container = "#442b7e",
  .on_primary_container = "#e7deff",
  .on_surface_variant = "#cac4d0",
  .outline_variant = "#48454f",
  .text = "#e6e0e9",
  .text_muted = "#b5afc0",
  .outline = "#938f99",
  .success = "#8bd5a6",
  .danger = "#ffb4ab",
  .danger_container = "#93000a",
  .on_danger = "#690005",
  .on_danger_container = "#ffdad6",
  .blockquote_bg = "#25212e",
  .blockquote_border = "#ffb0c9",
  .code_inline_bg = "#2f2c37",
  .code_block_bg = "#0e0d12",
  .code_block_fg = "#ede7f4",
  .input_bg = "#2b2931",
  .scrim_bg = "rgba(7, 6, 10, 0.58)",
  .dialog_backdrop = "rgba(7, 6, 10, 0.62)",
  .snackbar_bg = "#e6e0e9",
  .snackbar_fg = "#312f36",
  .timeline_rail = "#3e384b",
  .timeline_month_dot = "#ffb0c9",
};

const SgMd3Palette *sg_md3_palette_get(bool dark_mode) {
  return dark_mode ? &k_dark_palette : &k_light_palette;
}

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return 0;
}

static void hex_to_rgb(const char *hex, int *r, int *g, int *b) {
  if (!hex || hex[0] != '#' || strlen(hex) < 7) {
    *r = *g = *b = 0;
    return;
  }
  *r = (hex_nibble(hex[1]) << 4) | hex_nibble(hex[2]);
  *g = (hex_nibble(hex[3]) << 4) | hex_nibble(hex[4]);
  *b = (hex_nibble(hex[5]) << 4) | hex_nibble(hex[6]);
}

void sg_md3_parse_hex_rgba(const char *hex, double alpha, GdkRGBA *out_rgba) {
  int r = 0, g = 0, b = 0;
  hex_to_rgb(hex, &r, &g, &b);
  out_rgba->red = (float)r / 255.0f;
  out_rgba->green = (float)g / 255.0f;
  out_rgba->blue = (float)b / 255.0f;
  out_rgba->alpha = (float)alpha;
}

static int sc_px(double base, double scale, int min_px) {
  int v = (int)llround(base * scale);
  return v < min_px ? min_px : v;
}

char *sg_md3_build_css(bool dark_mode, int zoom, int background_transparency) {
  const SgMd3Palette *p = sg_md3_palette_get(dark_mode);
  double scale = (double)(zoom > 0 ? zoom : 110) / 100.0;
  if (scale < 0.8) scale = 0.8;
  if (scale > 1.5) scale = 1.5;

  int trans = background_transparency;
  if (trans < 0) trans = 0;
  if (trans > 100) trans = 100;
  double bg_alpha = (double)(100 - trans) / 100.0;

  int sb_r, sb_g, sb_b;
  int sh_r, sh_g, sh_b;
  int pr_r, pr_g, pr_b;
  int dn_r, dn_g, dn_b;
  hex_to_rgb(p->sidebar_surface, &sb_r, &sb_g, &sb_b);
  hex_to_rgb(dark_mode ? p->surface : p->surface_container_lowest, &sh_r, &sh_g, &sh_b);
  hex_to_rgb(p->primary, &pr_r, &pr_g, &pr_b);
  hex_to_rgb(p->danger, &dn_r, &dn_g, &dn_b);

  char chrome_bg[64], sheet_bg[64], primary_tint[64], danger_tint[64], focus_ring[64];
  snprintf(chrome_bg, sizeof(chrome_bg), "rgba(%d, %d, %d, %.3f)", sb_r, sb_g, sb_b, bg_alpha);
  snprintf(sheet_bg, sizeof(sheet_bg), "rgba(%d, %d, %d, %.3f)", sh_r, sh_g, sh_b, bg_alpha);
  snprintf(primary_tint, sizeof(primary_tint), "rgba(%d, %d, %d, 0.14)", pr_r, pr_g, pr_b);
  snprintf(danger_tint, sizeof(danger_tint), "rgba(%d, %d, %d, 0.14)", dn_r, dn_g, dn_b);
  snprintf(focus_ring, sizeof(focus_ring), "rgba(%d, %d, %d, 0.34)", pr_r, pr_g, pr_b);

  const char *shadow_card = dark_mode
    ? "0 8px 24px rgba(0, 0, 0, 0.28)"
    : "0 4px 18px rgba(34, 24, 56, 0.06)";
  const char *shadow_modal = dark_mode
    ? "0 22px 56px rgba(0, 0, 0, 0.56)"
    : "0 18px 50px rgba(28, 20, 48, 0.20)";

  const char *frame_blur_css =
    (trans > 0 && sg_gtk_wayland_blur_uses_css_backdrop()) ? " backdrop-filter: blur(24px);" : "";
  const char *nav_hover_bg =
    dark_mode ? "rgba(230, 224, 237, 0.06)" : "rgba(32, 26, 43, 0.05)";
  const char *nav_press_bg =
    dark_mode ? "rgba(230, 224, 237, 0.10)" : "rgba(32, 26, 43, 0.08)";

  SgBuffer css;
  sg_buffer_init(&css);

  /* 1. Shell, Canonical Rounded Sheet & Shape-Morphing Buttons */
  char *part1 = sg_sprintf(
    "window.sg-window {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  font-family: \"Noto Sans SC\", \"Noto Sans\", sans-serif;\n"
    "  font-size: %dpx;\n"
    "}\n"
    "window.sg-window button {\n"
    "  background-image: none;\n"
    "  box-shadow: none;\n"
    "  transition: background-color 150ms ease, border-radius 180ms cubic-bezier(0.2, 0.0, 0.0, 1.0), color 140ms ease;\n"
    "}\n"
    ".sg-window-frame { background-color: transparent;%s }\n"
    ".sg-sidebar {\n"
    "  background-color: %s;\n"
    "  border-right: none;\n"
    "  padding: %dpx %dpx %dpx %dpx;\n"
    "}\n"
    ".sg-sidebar.sg-drawer {\n"
    "  background-color: %s;\n"
    "  border-radius: 0 28px 28px 0;\n"
    "  box-shadow: %s;\n"
    "}\n"
    ".sg-main-panel { background-color: %s; }\n"
    ".sg-workspace-sheet {\n"
    "  background-color: %s;\n"
    "  border-radius: 28px;\n"
    "  margin: 0 12px 12px 0;\n"
    "}\n"
    ".sg-workspace-sheet.narrow {\n"
    "  border-radius: 24px 24px 0 0;\n"
    "  margin: 0;\n"
    "}\n"
    ".sg-brand-title {\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  color: %s;\n"
    "}\n"
    ".sg-shape-fill-brand { color: %s; }\n"
    ".sg-shape-fg-brand { color: %s; }\n"
    ".sg-shape-fill-primary { color: %s; }\n"
    ".sg-shape-fg-primary { color: %s; }\n"
    ".sg-shape-fill-tertiary { color: %s; }\n"
    ".sg-shape-fg-tertiary { color: %s; }\n"
    ".sg-shape-fill-danger { color: %s; }\n"
    ".sg-shape-fg-danger { color: %s; }\n",
    p->text, sc_px(14, scale, 11),
    frame_blur_css,
    chrome_bg, sc_px(16, scale, 12), sc_px(14, scale, 10), sc_px(14, scale, 10), sc_px(14, scale, 10),
    p->surface_container_high, shadow_modal,
    chrome_bg,
    sheet_bg,
    sc_px(17, scale, 14), p->text,
    p->primary, p->on_primary,
    p->primary_container, p->on_primary_container,
    p->tertiary_container, p->on_tertiary_container,
    p->danger_container, p->on_danger_container
  );
  sg_buffer_append_str(&css, part1);
  free(part1);

  /* 2. Buttons, Split Button & Icon Controls */
  char *part2 = sg_sprintf(
    ".sg-primary-btn {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  border: none;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-primary-btn:hover { background-color: %s; }\n"
    ".sg-primary-btn:active { border-radius: 12px; }\n"
    ".sg-primary-btn:disabled { opacity: 0.42; }\n"
    ".sg-split-leading {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px 6px 6px 999px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-split-leading:hover { background-color: %s; border-radius: 999px 12px 12px 999px; }\n"
    ".sg-split-leading:active { border-radius: 16px; }\n"
    ".sg-split-trailing {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 6px 999px 999px 6px;\n"
    "  min-height: %dpx;\n"
    "  min-width: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-split-trailing:hover { background-color: %s; border-radius: 12px 999px 999px 12px; }\n"
    ".sg-split-trailing:active { border-radius: 16px; }\n"
    ".sg-tonal-btn {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  border: none;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-tonal-btn:hover { background-color: %s; color: %s; }\n"
    ".sg-tonal-btn:active { border-radius: 12px; }\n"
    ".sg-text-btn {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  border: none;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-text-btn:hover { background-color: %s; }\n"
    ".sg-text-btn:active { border-radius: 12px; }\n"
    ".sg-danger-btn {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  border: none;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-danger-btn:active { border-radius: 12px; }\n"
    ".sg-danger-btn:disabled { opacity: 0.42; }\n"
    ".sg-danger-text-btn {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  border: none;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-danger-text-btn:hover { background-color: %s; }\n"
    ".sg-icon-btn {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  min-width: %dpx;\n"
    "  min-height: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-icon-btn:hover { background-color: %s; }\n"
    ".sg-icon-btn:active { border-radius: 12px; }\n"
    ".sg-icon-btn.active { background-color: %s; color: %s; border-radius: 12px; }\n",
    p->primary, p->on_primary, sc_px(16, scale, 12), sc_px(34, scale, 28), sc_px(14, scale, 11),
    p->primary_hover,
    p->primary, p->on_primary, sc_px(40, scale, 34), sc_px(16, scale, 12), sc_px(14, scale, 12), p->primary_hover,
    p->primary, p->on_primary, sc_px(40, scale, 34), sc_px(40, scale, 34), p->primary_hover,
    p->secondary_container, p->on_secondary_container, sc_px(14, scale, 10), sc_px(32, scale, 26), sc_px(13, scale, 11),
    p->primary_container, p->on_primary_container,
    p->primary, sc_px(12, scale, 8), sc_px(32, scale, 26), sc_px(13, scale, 11), primary_tint,
    p->danger, p->on_danger, sc_px(16, scale, 12), sc_px(34, scale, 28), sc_px(14, scale, 11),
    p->danger, sc_px(10, scale, 8), sc_px(32, scale, 26), sc_px(13, scale, 11), danger_tint,
    p->on_surface_variant, sc_px(34, scale, 28), sc_px(34, scale, 28), p->surface_container_highest, p->secondary_container, p->on_secondary_container
  );
  sg_buffer_append_str(&css, part2);
  free(part2);

  /* 3. Expanded Navigation Rail, Search Pill, Topbar & Editorial Type */
  char *part3 = sg_sprintf(
    ".sg-search-box {\n"
    "  background-color: %s;\n"
    "  border: 2px solid transparent;\n"
    "  border-radius: 999px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "}\n"
    ".sg-search-box:focus-within {\n"
    "  background-color: %s;\n"
    "  border-color: %s;\n"
    "}\n"
    ".sg-search-entry {\n"
    "  background-color: transparent;\n"
    "  border: none;\n"
    "  box-shadow: none;\n"
    "  outline: none;\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  min-height: %dpx;\n"
    "}\n"
    ".sg-search-entry:focus,\n"
    ".sg-search-entry:focus-within,\n"
    ".sg-search-entry text,\n"
    ".sg-search-entry text:focus {\n"
    "  background-color: transparent;\n"
    "  border: none;\n"
    "  box-shadow: none;\n"
    "  outline: none;\n"
    "}\n"
    ".sg-kbd {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 2px 8px;\n"
    "  font-size: %dpx;\n"
    "}\n"
    ".sg-nav-btn {\n"
    "  background-color: transparent;\n"
    "  background-image: none;\n"
    "  box-shadow: none;\n"
    "  border: none;\n"
    "  outline: none;\n"
    "  border-radius: 999px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "  color: %s;\n"
    "  transition: background-color 90ms ease-out, color 90ms ease-out;\n"
    "}\n"
    ".sg-nav-btn:hover:not(:disabled) {\n"
    "  background-color: %s;\n"
    "  background-image: none;\n"
    "  box-shadow: none;\n"
    "}\n"
    ".sg-nav-btn:active:not(:disabled) {\n"
    "  background-color: %s;\n"
    "  background-image: none;\n"
    "  box-shadow: none;\n"
    "  border-radius: 999px;\n"
    "}\n"
    ".sg-nav-btn.active,\n"
    ".sg-nav-btn.active:hover,\n"
    ".sg-nav-btn.active:active {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  background-image: none;\n"
    "  box-shadow: none;\n"
    "  border-radius: 999px;\n"
    "}\n"
    ".sg-nav-label { font-size: %dpx; font-weight: 600; }\n"
    ".sg-rail-utility-bar {\n"
    "  background-color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 4px 8px;\n"
    "}\n"
    ".sg-topbar {\n"
    "  min-height: %dpx;\n"
    "  padding: %dpx %dpx;\n"
    "  border-bottom: none;\n"
    "  background-color: transparent;\n"
    "}\n"
    ".sg-section-kicker {\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  letter-spacing: 0.8px;\n"
    "}\n"
    ".sg-display-title {\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  color: %s;\n"
    "}\n"
    ".sg-view-title {\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  color: %s;\n"
    "}\n"
    ".sg-kpi-value {\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  color: %s;\n"
    "  font-feature-settings: \"tnum\";\n"
    "}\n"
    ".sg-entry-count { font-size: %dpx; color: %s; }\n"
    ".sg-count-pill {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 3px 10px;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "  font-feature-settings: \"tnum\";\n"
    "}\n"
    ".sg-save-status {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 4px 12px;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 500;\n"
    "}\n"
    ".sg-save-status.saving { background-color: %s; color: %s; }\n"
    ".sg-save-status.saved { background-color: %s; color: %s; }\n"
    ".sg-save-status.error { background-color: %s; color: %s; }\n"
    ".sg-save-dot {\n"
    "  min-width: 7px;\n"
    "  min-height: 7px;\n"
    "  border-radius: 999px;\n"
    "  background-color: %s;\n"
    "}\n"
    ".sg-save-status.saving .sg-save-dot { background-color: %s; }\n"
    ".sg-save-status.saved .sg-save-dot { background-color: %s; }\n"
    ".sg-save-status.error .sg-save-dot { background-color: %s; }\n",
    p->surface_container_high, sc_px(44, scale, 34), sc_px(14, scale, 10),
    p->surface_container_lowest, p->primary,
    p->text, sc_px(13, scale, 10), sc_px(36, scale, 28),
    p->surface_container, p->on_surface_variant, sc_px(9, scale, 8),
    sc_px(40, scale, 34), sc_px(16, scale, 12), p->on_surface_variant,
    nav_hover_bg,
    nav_press_bg,
    p->secondary_container, p->on_secondary_container,
    sc_px(14, scale, 11),
    p->surface_container_high,
    sc_px(58, scale, 48), sc_px(8, scale, 6), sc_px(20, scale, 14),
    p->primary, sc_px(11, scale, 9),
    sc_px(26, scale, 20), p->text,
    sc_px(21, scale, 17), p->text,
    sc_px(28, scale, 22), p->text,
    sc_px(11, scale, 9), p->text_muted,
    p->secondary_container, p->on_secondary_container, sc_px(12, scale, 10),
    p->surface_container_high, p->on_surface_variant, sc_px(12, scale, 10),
    p->tertiary_container, p->on_tertiary_container,
    p->primary_soft, p->primary,
    p->danger_container, p->on_danger_container,
    p->text_muted, p->tertiary, p->success, p->danger
  );
  sg_buffer_append_str(&css, part3);
  free(part3);

  /* 4. Welcome, Timeline Editorial Column, Bubbles & Markdown */
  char *part4 = sg_sprintf(
    ".sg-welcome-title { color: %s; font-size: %dpx; font-weight: 700; }\n"
    ".sg-welcome-desc { color: %s; font-size: %dpx; }\n"
    ".sg-listview { background-color: transparent; }\n"
    ".sg-listview > row { background-color: transparent; padding: 0; border: none; }\n"
    ".sg-listview > row:hover { background-color: transparent; }\n"
    ".sg-listview > row:selected { background-color: transparent; }\n"
    ".sg-year-pill {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: %dpx %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "  font-feature-settings: \"tnum\";\n"
    "}\n"
    ".sg-month-label {\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "  padding: %dpx %dpx;\n"
    "  border-radius: 999px;\n"
    "}\n"
    ".sg-month-label.jump-target { background-color: %s; color: %s; }\n"
    ".sg-timeline-dot {\n"
    "  background-color: %s;\n"
    "  border-radius: 999px;\n"
    "  min-width: 7px;\n"
    "  min-height: 7px;\n"
    "}\n"
    ".sg-date-day { font-size: %dpx; font-weight: 700; color: %s; font-feature-settings: \"tnum\"; }\n"
    ".sg-date-month { font-size: %dpx; font-weight: 500; color: %s; }\n"
    ".sg-bubble {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: 8px %dpx %dpx %dpx;\n"
    "  padding: %dpx %dpx;\n"
    "}\n"
    ".sg-bubble:hover { background-color: %s; }\n"
    ".sg-bubble.editing { background-color: %s; outline: 2px solid %s; }\n"
    ".sg-bubble.jump-highlight { outline: 2px solid %s; background-color: %s; }\n"
    ".sg-bubble-weekday { font-size: %dpx; font-weight: 700; color: %s; }\n"
    ".sg-bubble-meta { font-size: %dpx; color: %s; }\n"
    ".sg-meta-chip {\n"
    "  background-color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 2px 9px;\n"
    "}\n"
    ".sg-meta-loc-btn {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  padding: 2px 10px;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-meta-loc-btn:hover { border-radius: 10px; }\n"
    ".sg-bubble-action {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  min-width: %dpx;\n"
    "  min-height: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-bubble-action:hover { background-color: %s; color: %s; border-radius: 10px; }\n"
    ".sg-bubble-action.danger:hover { background-color: %s; color: %s; }\n",
    p->text, sc_px(25, scale, 20),
    p->text_muted, sc_px(14, scale, 11),
    p->primary_container, p->on_primary_container, sc_px(5, scale, 4), sc_px(14, scale, 10), sc_px(12, scale, 10),
    p->text_muted, sc_px(12, scale, 10), sc_px(4, scale, 3), sc_px(10, scale, 8),
    p->tertiary_container, p->on_tertiary_container,
    p->timeline_month_dot,
    sc_px(20, scale, 15), p->text,
    sc_px(10, scale, 9), p->text_muted,
    p->surface_container_low, sc_px(26, scale, 18), sc_px(26, scale, 18), sc_px(26, scale, 18),
    sc_px(18, scale, 12), sc_px(22, scale, 14),
    p->surface_container,
    p->surface_container_lowest, p->primary,
    p->primary, p->primary_soft,
    sc_px(14, scale, 11), p->text,
    sc_px(11, scale, 9), p->on_surface_variant,
    p->surface_container_high,
    p->tertiary_container, p->on_tertiary_container, sc_px(12, scale, 10),
    p->surface_container_high, p->on_surface_variant, sc_px(32, scale, 26), sc_px(32, scale, 26),
    p->secondary_container, p->on_secondary_container, p->danger_container, p->on_danger_container
  );
  sg_buffer_append_str(&css, part4);
  free(part4);

  /* 5. Markdown, Thumbnails, Tonal Cards, Badges & Wander / Calendar */
  char *part5 = sg_sprintf(
    ".sg-md-text, .sg-md-text text {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "}\n"
    ".sg-md-heading, .sg-md-heading text {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  font-weight: 700;\n"
    "}\n"
    ".sg-md-h1, .sg-md-h1 text { font-size: %dpx; }\n"
    ".sg-md-h2, .sg-md-h2 text { font-size: %dpx; }\n"
    ".sg-md-h3, .sg-md-h3 text { font-size: %dpx; }\n"
    ".sg-md-h4, .sg-md-h4 text { font-size: %dpx; }\n"
    ".sg-blockquote {\n"
    "  background-color: %s;\n"
    "  border-left: 4px solid %s;\n"
    "  padding: %dpx %dpx;\n"
    "  border-radius: 6px 14px 14px 6px;\n"
    "}\n"
    ".sg-code-block {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 16px;\n"
    "  padding: %dpx;\n"
    "}\n"
    ".sg-code-block text,\n"
    ".sg-code-block label {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  font-family: monospace;\n"
    "  font-size: %dpx;\n"
    "}\n"
    ".sg-hr { background-color: %s; min-height: 1px; margin: %dpx 0; opacity: 0.35; }\n"
    ".sg-thumb-btn {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-thumb-more {\n"
    "  background-color: rgba(24, 18, 34, 0.62);\n"
    "  color: #ffffff;\n"
    "  border-radius: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 700;\n"
    "}\n"
    ".sg-gallery-badge {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 3px 10px;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-tertiary-badge {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 999px;\n"
    "  padding: 3px 10px;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-card {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: %dpx;\n"
    "  padding: %dpx;\n"
    "}\n"
    ".sg-card-low {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: %dpx;\n"
    "  padding: %dpx;\n"
    "}\n"
    ".sg-card-accent {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: %dpx;\n"
    "  padding: %dpx;\n"
    "}\n"
    ".sg-assoc-row {\n"
    "  background-color: %s;\n"
    "  border-radius: 14px;\n"
    "  padding: 8px 14px;\n"
    "}\n"
    ".sg-wander-card {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: %dpx;\n"
    "  padding: %dpx;\n"
    "}\n"
    ".sg-echo-card { background-color: %s; }\n"
    ".sg-calendar-toolbar {\n"
    "  background-color: %s;\n"
    "  border-radius: %dpx;\n"
    "  padding: %dpx %dpx;\n"
    "}\n"
    ".sg-calendar-day {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  min-width: %dpx;\n"
    "  min-height: %dpx;\n"
    "  padding: 0;\n"
    "  font-size: %dpx;\n"
    "  font-feature-settings: \"tnum\";\n"
    "}\n"
    ".sg-calendar-day:hover { background-color: %s; }\n"
    ".sg-calendar-day.recorded {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: %dpx;\n"
    "  font-weight: 700;\n"
    "}\n"
    ".sg-calendar-day.recorded:hover { background-color: %s; border-radius: 999px; }\n"
    ".sg-calendar-day.today { outline: 2px solid %s; outline-offset: -2px; }\n",
    p->text, sc_px(15, scale, 12),
    p->text,
    sc_px(22, scale, 16), sc_px(19, scale, 14), sc_px(17, scale, 13), sc_px(15, scale, 12),
    p->blockquote_bg, p->blockquote_border, sc_px(8, scale, 5), sc_px(14, scale, 10),
    p->code_block_bg, p->code_block_fg, sc_px(14, scale, 10),
    p->code_block_fg, sc_px(13, scale, 10),
    p->outline_variant, sc_px(8, scale, 4),
    p->surface_muted, sc_px(18, scale, 12),
    sc_px(18, scale, 12), sc_px(18, scale, 14),
    p->primary_container, p->on_primary_container, sc_px(12, scale, 10),
    p->tertiary_container, p->on_tertiary_container, sc_px(12, scale, 10),
    p->surface_container_low, sc_px(26, scale, 18), sc_px(20, scale, 14),
    p->surface_container, sc_px(20, scale, 14), sc_px(16, scale, 12),
    p->primary_soft, sc_px(20, scale, 14), sc_px(16, scale, 12),
    p->surface_container,
    p->surface_container_low, sc_px(28, scale, 20), sc_px(22, scale, 15),
    p->surface_container,
    p->surface_container_low, sc_px(26, scale, 18), sc_px(12, scale, 8), sc_px(18, scale, 12),
    p->surface_container, p->text, sc_px(32, scale, 26), sc_px(32, scale, 26), sc_px(12, scale, 9),
    p->surface_container_highest,
    p->primary, p->on_primary, sc_px(11, scale, 8),
    p->primary_hover, p->tertiary
  );
  sg_buffer_append_str(&css, part5);
  free(part5);

  /* 6. Chips, Quick Nav, Modals, Compose Sheet, Form Inputs & Snackbar */
  char *part6 = sg_sprintf(
    ".sg-chip-btn {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  padding: 0 %dpx;\n"
    "  min-height: %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 500;\n"
    "}\n"
    ".sg-chip-btn:hover { background-color: %s; color: %s; border-radius: 12px; }\n"
    ".sg-chip-btn:active { border-radius: 10px; }\n"
    ".sg-btn-group-start, .sg-btn-group-mid, .sg-btn-group-end {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  min-height: %dpx;\n"
    "  min-width: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-btn-group-start { border-radius: 999px 6px 6px 999px; }\n"
    ".sg-btn-group-mid { border-radius: 6px; }\n"
    ".sg-btn-group-end { border-radius: 6px 999px 999px 6px; }\n"
    ".sg-btn-group-start:hover { background-color: %s; border-radius: 999px 12px 12px 999px; }\n"
    ".sg-btn-group-mid:hover { background-color: %s; border-radius: 12px; }\n"
    ".sg-btn-group-end:hover { background-color: %s; border-radius: 12px 999px 999px 12px; }\n"
    ".sg-btn-group-start.active, .sg-btn-group-mid.active, .sg-btn-group-end.active {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "}\n"
    ".sg-btn-group-start:active, .sg-btn-group-mid:active, .sg-btn-group-end:active { border-radius: 12px; }\n"
    ".sg-quick-nav {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: 26px;\n"
    "  padding: 2px;\n"
    "}\n"
    ".sg-quick-year { color: %s; font-size: %dpx; font-weight: 700; font-feature-settings: \"tnum\"; }\n"
    ".sg-quick-month {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-feature-settings: \"tnum\";\n"
    "}\n"
    ".sg-quick-month:hover { background-color: %s; }\n"
    ".sg-quick-month.active { background-color: %s; color: %s; font-weight: 700; }\n"
    ".sg-scrim { background-color: %s; }\n"
    ".sg-modal-backdrop { background-color: %s; }\n"
    ".sg-modal-card {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 28px;\n"
    "  box-shadow: %s;\n"
    "}\n"
    ".sg-modal-card.sg-modal-padded { padding: 24px 28px; }\n"
    ".sg-compose-header {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-bottom: none;\n"
    "  border-radius: 28px 28px 0 0;\n"
    "  padding: %dpx %dpx;\n"
    "  min-height: %dpx;\n"
    "}\n"
    ".sg-compose-title { font-size: %dpx; font-weight: 700; color: %s; }\n"
    ".sg-compose-sheet {\n"
    "  background-color: %s;\n"
    "  border-radius: 0 0 28px 28px;\n"
    "}\n"
    ".sg-compose-field-row {\n"
    "  border-bottom: 1px solid %s;\n"
    "  min-height: %dpx;\n"
    "  padding: 2px 0;\n"
    "}\n"
    ".sg-compose-field-label {\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 500;\n"
    "}\n"
    ".sg-compose-flat-entry,\n"
    ".sg-compose-flat-entry:focus,\n"
    ".sg-compose-flat-entry:focus-within,\n"
    ".sg-compose-flat-entry text,\n"
    ".sg-compose-flat-entry text:focus {\n"
    "  background-color: transparent;\n"
    "  border: none;\n"
    "  box-shadow: none;\n"
    "  outline: none;\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 4px;\n"
    "}\n"
    ".sg-compose-vsep {\n"
    "  background-color: %s;\n"
    "  min-width: 1px;\n"
    "  min-height: 16px;\n"
    "  margin: 0 4px;\n"
    "  opacity: 0.55;\n"
    "}\n"
    ".sg-editor-sheet {\n"
    "  background-color: %s;\n"
    "  border-radius: 20px;\n"
    "  padding: 6px;\n"
    "}\n"
    ".sg-compose-editor, .sg-compose-editor text {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  font-size: %dpx;\n"
    "  caret-color: %s;\n"
    "}\n"
    ".sg-compose-bottom-bar {\n"
    "  background-color: transparent;\n"
    "  padding: %dpx %dpx %dpx %dpx;\n"
    "}\n"
    ".sg-compose-send-leading {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px 4px 4px 999px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 600;\n"
    "}\n"
    ".sg-compose-send-leading:hover { background-color: %s; border-radius: 999px 10px 10px 999px; }\n"
    ".sg-compose-send-trailing {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 4px 999px 999px 4px;\n"
    "  min-height: %dpx;\n"
    "  min-width: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-compose-send-trailing:hover { background-color: %s; border-radius: 10px 999px 999px 10px; }\n"
    ".sg-compose-tool-btn {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 999px;\n"
    "  min-width: %dpx;\n"
    "  min-height: %dpx;\n"
    "  padding: 0;\n"
    "}\n"
    ".sg-compose-tool-btn:hover { background-color: %s; color: %s; }\n"
    ".sg-compose-tool-btn.active { background-color: %s; color: %s; border-radius: 8px; }\n"
    ".sg-compose-tool-btn.danger:hover { background-color: %s; color: %s; }\n"
    ".sg-suggestion-popup {\n"
    "  background-color: %s;\n"
    "  border: none;\n"
    "  border-radius: 20px;\n"
    "  padding: 6px;\n"
    "  box-shadow: %s;\n"
    "}\n"
    ".sg-suggestion-btn {\n"
    "  background-color: transparent;\n"
    "  color: %s;\n"
    "  border: none;\n"
    "  border-radius: 14px;\n"
    "  padding: 8px 12px;\n"
    "}\n"
    ".sg-suggestion-btn:hover, .sg-suggestion-btn.active { background-color: %s; color: %s; }\n"
    ".sg-snackbar {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border-radius: 16px;\n"
    "  padding: %dpx %dpx;\n"
    "  font-size: %dpx;\n"
    "  font-weight: 500;\n"
    "  box-shadow: %s;\n"
    "}\n"
    ".sg-image-stage { background-color: rgba(14, 12, 18, 0.94); color: #ffffff; }\n"
    ".sg-image-stage .sg-icon-btn, .sg-image-stage .sg-text-btn {\n"
    "  color: #f3eff6;\n"
    "  background-color: rgba(255, 255, 255, 0.14);\n"
    "  border-radius: 999px;\n"
    "}\n"
    ".sg-image-stage .sg-icon-btn:hover, .sg-image-stage .sg-text-btn:hover {\n"
    "  background-color: rgba(255, 255, 255, 0.26);\n"
    "  color: #ffffff;\n"
    "}\n"
    "window.sg-window entry:not(.sg-search-entry):not(.sg-compose-flat-entry),\n"
    "window.sg-window passwordentry {\n"
    "  background-color: %s;\n"
    "  color: %s;\n"
    "  border: 1px solid %s;\n"
    "  border-radius: 14px;\n"
    "  min-height: %dpx;\n"
    "  padding: 0 12px;\n"
    "}\n"
    "window.sg-window entry:not(.sg-search-entry):not(.sg-compose-flat-entry):focus-within,\n"
    "window.sg-window passwordentry:focus-within {\n"
    "  border-color: %s;\n"
    "  outline: 1px solid %s;\n"
    "}\n"
    ".sg-muted { color: %s; }\n"
    ".sg-primary-text { color: %s; }\n"
    ".sg-tertiary-text { color: %s; }\n"
    ".sg-danger-text { color: %s; }\n"
    "progressbar trough { min-height: 10px; border-radius: 999px; background-color: %s; }\n"
    "progressbar progress { min-height: 10px; border-radius: 999px; background-color: %s; }\n"
    "scale trough { min-height: 8px; border-radius: 999px; background-color: %s; }\n"
    "scale highlight { min-height: 8px; border-radius: 999px; background-color: %s; }\n"
    "scale slider { min-width: 20px; min-height: 20px; border-radius: 999px; background-color: %s; }\n"
    "switch:checked { background-color: %s; }\n"
    "button:not(.sg-nav-btn):focus-visible { outline: 2px solid %s; outline-offset: -2px; }\n"
    ".sg-nav-btn:focus-visible { outline: 1px solid %s; outline-offset: -2px; }\n",
    p->surface_container_high, p->text, sc_px(12, scale, 9), sc_px(30, scale, 24), sc_px(13, scale, 11),
    p->secondary_container, p->on_secondary_container,
    p->surface_container_high, p->on_surface_variant, sc_px(32, scale, 26), sc_px(32, scale, 26), sc_px(12, scale, 9), sc_px(13, scale, 11),
    p->surface_container_highest, p->surface_container_highest, p->surface_container_highest,
    p->secondary_container, p->on_secondary_container,
    p->surface_container,
    p->primary, sc_px(11, scale, 9),
    p->on_surface_variant, sc_px(36, scale, 28), sc_px(12, scale, 8), sc_px(12, scale, 10),
    p->surface_container_highest,
    p->secondary_container, p->on_secondary_container,
    p->scrim_bg, p->dialog_backdrop,
    p->surface_container_high, p->text, shadow_modal,
    p->surface_container_high, p->text, sc_px(10, scale, 8), sc_px(18, scale, 14), sc_px(30, scale, 26),
    sc_px(15, scale, 13), p->text,
    dark_mode ? p->surface : p->surface_container_lowest,
    p->outline_variant, sc_px(38, scale, 32),
    p->text_muted, sc_px(13, scale, 11),
    p->text, sc_px(13, scale, 11), sc_px(32, scale, 26),
    p->outline_variant,
    p->surface_container_lowest,
    p->text, sc_px(16, scale, 13), p->primary,
    sc_px(8, scale, 6), sc_px(18, scale, 12), sc_px(14, scale, 10), sc_px(18, scale, 12),
    p->primary, p->on_primary, sc_px(36, scale, 30), sc_px(20, scale, 14), sc_px(14, scale, 12), p->primary_hover,
    p->primary, p->on_primary, sc_px(36, scale, 30), sc_px(30, scale, 26), p->primary_hover,
    p->on_surface_variant, sc_px(32, scale, 28), sc_px(32, scale, 28),
    nav_hover_bg, p->text, p->surface_container_high, p->text, p->danger_container, p->on_danger_container,
    p->surface_container_lowest, shadow_modal,
    p->text, p->secondary_container, p->on_secondary_container,
    p->snackbar_bg, p->snackbar_fg, sc_px(12, scale, 8), sc_px(18, scale, 12), sc_px(12, scale, 10), shadow_card,
    p->surface_container_lowest, p->text, p->outline_variant, sc_px(38, scale, 32),
    p->primary, p->primary,
    p->text_muted, p->primary, p->tertiary, p->danger,
    p->primary_container, p->primary,
    p->surface_container_highest, p->primary, p->primary, p->primary, focus_ring, focus_ring
  );
  sg_buffer_append_str(&css, part6);
  free(part6);

  return (char *)css.data;
}

static void on_css_parse_error(GtkCssProvider *provider, GtkCssSection *section,
                               GError *error, gpointer user_data) {
  (void)provider;
  (void)section;
  int *err_count = user_data;
  if (err_count) (*err_count)++;
  fprintf(stderr, "[shiguang-css-error] %s\n", error ? error->message : "unknown");
}

void sg_md3_apply_theme(GtkCssProvider *provider, bool dark_mode, int zoom,
                        int background_transparency, int *out_parse_errors) {
  int err_count = 0;
  gulong hid = g_signal_connect(provider, "parsing-error",
                                G_CALLBACK(on_css_parse_error), &err_count);
  char *css = sg_md3_build_css(dark_mode, zoom, background_transparency);
  gtk_css_provider_load_from_string(provider, css);
  free(css);
  g_signal_handler_disconnect(provider, hid);
  if (out_parse_errors) *out_parse_errors = err_count;

  GtkSettings *settings = gtk_settings_get_default();
  if (settings) {
    GParamSpec *cs_spec = g_object_class_find_property(
      G_OBJECT_GET_CLASS(settings), "gtk-interface-color-scheme");
    if (cs_spec && G_IS_PARAM_SPEC_ENUM(cs_spec)) {
      GEnumValue *ev = g_enum_get_value_by_nick(
        G_PARAM_SPEC_ENUM(cs_spec)->enum_class, dark_mode ? "dark" : "light");
      if (ev) {
        g_object_set(settings, "gtk-interface-color-scheme", ev->value, NULL);
      }
    } else if (g_object_class_find_property(G_OBJECT_GET_CLASS(settings),
                                            "gtk-application-prefer-dark-theme")) {
      g_object_set(settings, "gtk-application-prefer-dark-theme", dark_mode ? TRUE : FALSE, NULL);
    }
  }
}
