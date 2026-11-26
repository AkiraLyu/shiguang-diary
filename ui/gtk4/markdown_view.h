#ifndef SHIGUANG_UI_MARKDOWN_VIEW_H
#define SHIGUANG_UI_MARKDOWN_VIEW_H

#include <gtk/gtk.h>
#include <stdbool.h>

GtkWidget *sg_markdown_view_new(const char *markdown_body, GtkWindow *parent_window,
                                bool dark_mode, int zoom, double max_width_hint);

#endif
