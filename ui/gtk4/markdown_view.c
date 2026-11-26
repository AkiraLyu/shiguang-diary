#include "ui/gtk4/markdown_view.h"
#include "shiguang/core/markdown.h"
#include "shiguang/core/util.h"
#include "shiguang/platform/linux_desktop.h"
#include "ui/gtk4/math_paintable.h"
#include "ui/gtk4/theme_md3.h"
#include <stdio.h>
#include <stdlib.h>

typedef struct LinkClickData {
  GtkWindow *parent_window;
} LinkClickData;

static void free_link_click_data(gpointer data, GClosure *closure) {
  (void)closure;
  g_free(data);
}

static const char *link_uri_at_widget_xy(GtkTextView *tv, double x, double y) {
  int bx = 0, by = 0;
  gtk_text_view_window_to_buffer_coords(tv, GTK_TEXT_WINDOW_WIDGET, (int)x, (int)y, &bx, &by);
  GtkTextIter iter;
  if (!gtk_text_view_get_iter_at_location(tv, &iter, bx, by)) return NULL;

  GSList *tags = gtk_text_iter_get_tags(&iter);
  const char *uri = NULL;
  for (GSList *l = tags; l; l = l->next) {
    const char *u = g_object_get_data(G_OBJECT(l->data), "sg-href");
    if (u) {
      uri = u;
      break;
    }
  }
  g_slist_free(tags);
  return uri;
}

static void on_tv_click(GtkGestureClick *gesture, int n_press, double x, double y, gpointer ud) {
  (void)n_press;
  LinkClickData *d = ud;
  GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
  const char *uri = link_uri_at_widget_xy(GTK_TEXT_VIEW(w), x, y);
  if (uri) sg_linux_open_uri(d->parent_window, uri);
}

static void on_tv_motion(GtkEventControllerMotion *ctrl, double x, double y, gpointer ud) {
  (void)ud;
  GtkWidget *w = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(ctrl));
  const char *uri = link_uri_at_widget_xy(GTK_TEXT_VIEW(w), x, y);
  gtk_widget_set_cursor_from_name(w, uri ? "pointer" : "text");
}

static gboolean on_label_activate_link(GtkLabel *label, const char *uri, gpointer ud) {
  (void)label;
  GtkWindow *parent_window = GTK_WINDOW(ud);
  if (uri && *uri) sg_linux_open_uri(parent_window, uri);
  return TRUE;
}

static bool inlines_have_math(const SgMdInline *inlines, size_t count) {
  for (size_t i = 0; i < count; i++) {
    if (inlines[i].type == SG_INL_MATH) return true;
  }
  return false;
}

static GtkWidget *build_inline_label(const SgMdInline *inlines, size_t count,
                                     GtkWindow *parent_window,
                                     const SgMd3Palette *pal,
                                     const char *extra_class) {
  GString *markup = g_string_new(NULL);
  bool has_links = false;

  for (size_t i = 0; i < count; i++) {
    const SgMdInline *inl = &inlines[i];
    if (inl->type == SG_INL_LINEBREAK) {
      g_string_append_c(markup, '\n');
      continue;
    }

    gchar *esc = g_markup_escape_text(inl->text ? inl->text : "", -1);
    if (inl->type == SG_INL_LINK) {
      has_links = true;
      gchar *href_esc = g_markup_escape_text(inl->href ? inl->href : "", -1);
      g_string_append_printf(markup, "<a href=\"%s\"><span foreground=\"%s\">%s</span></a>",
                             href_esc, pal->primary, esc);
      g_free(href_esc);
    } else if (inl->type == SG_INL_BOLD) {
      g_string_append_printf(markup, "<b>%s</b>", esc);
    } else if (inl->type == SG_INL_ITALIC) {
      g_string_append_printf(markup, "<i>%s</i>", esc);
    } else if (inl->type == SG_INL_STRIKE) {
      g_string_append_printf(markup, "<s>%s</s>", esc);
    } else if (inl->type == SG_INL_CODE) {
      g_string_append_printf(markup, "<tt><span background=\"%s\" foreground=\"%s\">%s</span></tt>",
                             pal->code_inline_bg, pal->text, esc);
    } else {
      g_string_append(markup, esc);
    }
    g_free(esc);
  }

  GtkWidget *lbl = gtk_label_new(NULL);
  gtk_label_set_markup(GTK_LABEL(lbl), markup->str);
  g_string_free(markup, TRUE);
  gtk_label_set_wrap(GTK_LABEL(lbl), TRUE);
  gtk_label_set_wrap_mode(GTK_LABEL(lbl), PANGO_WRAP_WORD_CHAR);
  gtk_label_set_xalign(GTK_LABEL(lbl), 0.0f);
  gtk_label_set_selectable(GTK_LABEL(lbl), TRUE);
  gtk_widget_add_css_class(lbl, "sg-md-text");
  if (extra_class) gtk_widget_add_css_class(lbl, extra_class);
  gtk_widget_set_hexpand(lbl, TRUE);
  gtk_widget_set_halign(lbl, GTK_ALIGN_FILL);

  if (has_links) {
    g_signal_connect(lbl, "activate-link", G_CALLBACK(on_label_activate_link), parent_window);
  }
  return lbl;
}

static GtkWidget *build_inline_textview(const SgMdInline *inlines, size_t count,
                                        GtkWindow *parent_window,
                                        const SgMd3Palette *pal, double font_px,
                                        double max_width_hint,
                                        const char *extra_class) {
  GtkWidget *tv = gtk_text_view_new();
  gtk_text_view_set_editable(GTK_TEXT_VIEW(tv), FALSE);
  gtk_text_view_set_cursor_visible(GTK_TEXT_VIEW(tv), FALSE);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_pixels_above_lines(GTK_TEXT_VIEW(tv), 2);
  gtk_text_view_set_pixels_below_lines(GTK_TEXT_VIEW(tv), 2);
  gtk_widget_add_css_class(tv, "sg-md-text");
  if (extra_class) gtk_widget_add_css_class(tv, extra_class);
  gtk_widget_set_hexpand(tv, TRUE);

  GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(tv));
  GtkTextTag *tag_bold = gtk_text_buffer_create_tag(buf, NULL, "weight", PANGO_WEIGHT_BOLD, NULL);
  GtkTextTag *tag_italic = gtk_text_buffer_create_tag(buf, NULL, "style", PANGO_STYLE_ITALIC, NULL);
  GtkTextTag *tag_strike = gtk_text_buffer_create_tag(buf, NULL, "strikethrough", TRUE, NULL);
  GtkTextTag *tag_code = gtk_text_buffer_create_tag(
    buf, NULL, "family", "monospace", "background", pal->code_inline_bg,
    "foreground", pal->text, "scale", 0.9, NULL);

  GdkRGBA math_rgba;
  sg_md3_parse_hex_rgba(pal->text, 1.0, &math_rgba);

  GtkTextIter end;
  gtk_text_buffer_get_end_iter(buf, &end);
  bool has_links = false;
  GString *plain = g_string_new(NULL);
  int max_math_h = 0;

  for (size_t i = 0; i < count; i++) {
    const SgMdInline *inl = &inlines[i];
    if (inl->type == SG_INL_LINEBREAK) {
      gtk_text_buffer_insert(buf, &end, "\n", 1);
      g_string_append_c(plain, '\n');
      continue;
    }
    if (inl->type == SG_INL_MATH) {
      SgMathPaintable *mp = sg_math_paintable_new(inl->text, font_px, &math_rgba, false);
      int mh = gdk_paintable_get_intrinsic_height(GDK_PAINTABLE(mp));
      if (mh > max_math_h) max_math_h = mh;
      gtk_text_buffer_insert_paintable(buf, &end, GDK_PAINTABLE(mp));
      g_object_unref(mp);
      g_string_append(plain, " ____ ");
      continue;
    }
    g_string_append(plain, inl->text ? inl->text : "");
    if (inl->type == SG_INL_LINK) {
      has_links = true;
      GtkTextTag *ltag = gtk_text_buffer_create_tag(
        buf, NULL, "foreground", pal->primary, "underline", PANGO_UNDERLINE_SINGLE, NULL);
      g_object_set_data_full(G_OBJECT(ltag), "sg-href", g_strdup(inl->href ? inl->href : ""), g_free);
      gtk_text_buffer_insert_with_tags(buf, &end, inl->text, -1, ltag, NULL);
      continue;
    }

    GtkTextTag *tag = NULL;
    if (inl->type == SG_INL_BOLD) tag = tag_bold;
    else if (inl->type == SG_INL_ITALIC) tag = tag_italic;
    else if (inl->type == SG_INL_STRIKE) tag = tag_strike;
    else if (inl->type == SG_INL_CODE) tag = tag_code;

    if (tag) {
      gtk_text_buffer_insert_with_tags(buf, &end, inl->text, -1, tag, NULL);
    } else {
      gtk_text_buffer_insert(buf, &end, inl->text, -1);
    }
  }

  /* GtkListView rows allocate initial height before async BTree line validation;
     reserve wrapped Pango height upfront so inline-math blocks do not collapse. */
  PangoLayout *layout = gtk_widget_create_pango_layout(tv, plain->str);
  PangoFontDescription *desc = pango_font_description_new();
  pango_font_description_set_absolute_size(desc, font_px * PANGO_SCALE);
  pango_layout_set_font_description(layout, desc);
  pango_layout_set_wrap(layout, PANGO_WRAP_WORD_CHAR);
  double hint_w = max_width_hint > 140.0 ? max_width_hint : 680.0;
  pango_layout_set_width(layout, (int)(hint_w * PANGO_SCALE));
  int text_h = 0;
  pango_layout_get_pixel_size(layout, NULL, &text_h);
  pango_font_description_free(desc);
  g_object_unref(layout);
  g_string_free(plain, TRUE);

  int min_h = text_h + 8;
  if (max_math_h + 6 > min_h) min_h = max_math_h + 6;
  if (min_h < (int)(font_px * 1.45) + 4) min_h = (int)(font_px * 1.45) + 4;
  gtk_widget_set_size_request(tv, -1, min_h);

  if (has_links) {
    GtkGesture *click = gtk_gesture_click_new();
    LinkClickData *cd = g_new0(LinkClickData, 1);
    cd->parent_window = parent_window;
    g_signal_connect_data(click, "released", G_CALLBACK(on_tv_click), cd,
                          free_link_click_data, 0);
    gtk_widget_add_controller(tv, GTK_EVENT_CONTROLLER(click));

    GtkEventController *motion = gtk_event_controller_motion_new();
    g_signal_connect(motion, "motion", G_CALLBACK(on_tv_motion), NULL);
    gtk_widget_add_controller(tv, motion);
  }
  return tv;
}

static GtkWidget *build_inline_widget(const SgMdInline *inlines, size_t count,
                                      GtkWindow *parent_window,
                                      const SgMd3Palette *pal, double font_px,
                                      double max_width_hint,
                                      const char *extra_class) {
  if (inlines_have_math(inlines, count)) {
    return build_inline_textview(inlines, count, parent_window, pal, font_px,
                                 max_width_hint, extra_class);
  }
  return build_inline_label(inlines, count, parent_window, pal, extra_class);
}

GtkWidget *sg_markdown_view_new(const char *markdown_body, GtkWindow *parent_window,
                                bool dark_mode, int zoom, double max_width_hint) {
  const SgMd3Palette *pal = sg_md3_palette_get(dark_mode);
  double scale = (double)(zoom > 0 ? zoom : 110) / 100.0;
  double base_font_px = 15.0 * scale;

  GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, (int)(8 * scale));
  gtk_widget_set_hexpand(vbox, TRUE);

  SgMdDocument doc = sg_markdown_parse(markdown_body ? markdown_body : "");
  if (doc.block_count == 0) {
    GtkWidget *empty = gtk_label_new("这一天还没有写下正文。");
    gtk_widget_add_css_class(empty, "sg-muted");
    gtk_widget_set_halign(empty, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(vbox), empty);
    sg_markdown_document_free(&doc);
    return vbox;
  }

  GdkRGBA math_rgba;
  sg_md3_parse_hex_rgba(pal->text, 1.0, &math_rgba);

  for (size_t i = 0; i < doc.block_count; i++) {
    const SgMdBlock *b = &doc.blocks[i];
    switch (b->type) {
      case SG_MD_PARAGRAPH:
        gtk_box_append(GTK_BOX(vbox), build_inline_widget(
          b->inlines, b->inline_count, parent_window, pal, base_font_px, max_width_hint, NULL));
        break;
      case SG_MD_HEADING: {
        char cls[16];
        snprintf(cls, sizeof(cls), "sg-md-h%d", b->heading_level);
        double hsz = base_font_px * (b->heading_level == 1 ? 1.45 : 1.22);
        GtkWidget *hw = build_inline_widget(
          b->inlines, b->inline_count, parent_window, pal, hsz, max_width_hint, "sg-md-heading");
        gtk_widget_add_css_class(hw, cls);
        gtk_box_append(GTK_BOX(vbox), hw);
        break;
      }
      case SG_MD_BLOCKQUOTE: {
        GtkWidget *qb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_add_css_class(qb, "sg-blockquote");
        gtk_box_append(GTK_BOX(qb), build_inline_widget(
          b->inlines, b->inline_count, parent_window, pal, base_font_px, max_width_hint, "sg-muted"));
        gtk_box_append(GTK_BOX(vbox), qb);
        break;
      }
      case SG_MD_CODE_BLOCK: {
        GtkWidget *cb = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
        gtk_widget_add_css_class(cb, "sg-code-block");
        GtkWidget *clab = gtk_label_new(b->raw_text ? b->raw_text : "");
        gtk_label_set_wrap(GTK_LABEL(clab), TRUE);
        gtk_label_set_wrap_mode(GTK_LABEL(clab), PANGO_WRAP_WORD_CHAR);
        gtk_label_set_xalign(GTK_LABEL(clab), 0.0f);
        gtk_label_set_selectable(GTK_LABEL(clab), TRUE);
        gtk_widget_set_hexpand(clab, TRUE);
        gtk_widget_set_halign(clab, GTK_ALIGN_FILL);
        gtk_box_append(GTK_BOX(cb), clab);
        gtk_box_append(GTK_BOX(vbox), cb);
        break;
      }
      case SG_MD_MATH_BLOCK: {
        SgMathPaintable *mp = sg_math_paintable_new(
          b->raw_text ? b->raw_text : "", base_font_px * 1.15, &math_rgba, true);
        int mh = gdk_paintable_get_intrinsic_height(GDK_PAINTABLE(mp));
        GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(mp));
        gtk_picture_set_can_shrink(GTK_PICTURE(pic), TRUE);
        gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_SCALE_DOWN);
        if (mh > 0) gtk_widget_set_size_request(pic, -1, mh);
        gtk_widget_set_halign(pic, GTK_ALIGN_CENTER);
        gtk_widget_set_margin_top(pic, 4);
        gtk_widget_set_margin_bottom(pic, 4);
        g_object_unref(mp);
        gtk_box_append(GTK_BOX(vbox), pic);
        break;
      }
      case SG_MD_LIST: {
        GtkWidget *lbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
        for (size_t j = 0; j < b->item_count; j++) {
          GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
          char marker[32];
          if (b->ordered) snprintf(marker, sizeof(marker), "%zu.", j + 1);
          else snprintf(marker, sizeof(marker), "•");
          GtkWidget *mlab = gtk_label_new(marker);
          gtk_widget_set_valign(mlab, GTK_ALIGN_START);
          gtk_widget_set_margin_top(mlab, 2);
          gtk_widget_add_css_class(mlab, "sg-muted");
          gtk_box_append(GTK_BOX(row), mlab);
          gtk_box_append(GTK_BOX(row), build_inline_widget(
            b->items[j].inlines, b->items[j].inline_count, parent_window, pal,
            base_font_px, max_width_hint, NULL));
          gtk_box_append(GTK_BOX(lbox), row);
        }
        gtk_box_append(GTK_BOX(vbox), lbox);
        break;
      }
      case SG_MD_HR: {
        GtkWidget *hr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_add_css_class(hr, "sg-hr");
        gtk_box_append(GTK_BOX(vbox), hr);
        break;
      }
    }
  }

  sg_markdown_document_free(&doc);
  return vbox;
}
