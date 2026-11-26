#include "ui/gtk4/wander_view.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/util.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/icons.h"
#include "ui/gtk4/image_loader.h"
#include "ui/gtk4/markdown_view.h"
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct SgWanderView {
  SgAppWindow *app_win;
  GtkWidget *scrolled;
  GtkWidget *outer;

  /* Section 1: Random Wander */
  GtkWidget *rand_count_lbl;
  GtkWidget *rand_card_box;
  size_t *rand_order;
  size_t rand_count;
  size_t rand_pos;
  GCancellable *rand_img_cancel;

  /* Section 2: Whole-month echoes */
  GtkWidget *echo_count_lbl;
  GtkWidget *echo_card_box;
  size_t *echo_indices;
  size_t echo_count;
  size_t echo_pos;
  GCancellable *echo_img_cancel;

  const SgUiEntry *entries;
  size_t entry_count;
  double drag_start_x;
  bool alive;
};

static void clear_box(GtkWidget *box) {
  GtkWidget *c = gtk_widget_get_first_child(box);
  while (c) {
    GtkWidget *n = gtk_widget_get_next_sibling(c);
    gtk_box_remove(GTK_BOX(box), c);
    c = n;
  }
}

typedef struct WanderThumbCtx {
  GtkWidget *pic;
} WanderThumbCtx;

static void on_wander_thumb_loaded(GdkTexture *tex, const SgError *err, gpointer ud) {
  (void)err;
  WanderThumbCtx *ctx = ud;
  if (tex && GTK_IS_PICTURE(ctx->pic)) {
    gtk_picture_set_paintable(GTK_PICTURE(ctx->pic), GDK_PAINTABLE(tex));
  }
  g_object_unref(ctx->pic);
  g_free(ctx);
}

static void on_open_timeline_clicked(GtkButton *btn, gpointer ud) {
  SgWanderView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) sg_app_window_open_timeline_date(view->app_win, date);
}

static void on_open_compose_clicked(GtkButton *btn, gpointer ud) {
  SgWanderView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) sg_app_window_open_compose(view->app_win, date);
}

static void on_wander_thumb_clicked(GtkButton *btn, gpointer ud) {
  SgWanderView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  gsize idx = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(btn), "sg-img-idx"));
  if (date) sg_app_window_open_image_preview(view->app_win, date, (size_t)idx);
}

static void on_wander_loc_clicked(GtkButton *btn, gpointer ud) {
  SgWanderView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) sg_app_window_open_saved_location(view->app_win, date);
}

typedef struct WanderLoadCtx {
  SgWanderView *view;
  char date[11];
} WanderLoadCtx;

static void wander_read_worker(GTask *task, gpointer src, gpointer td, GCancellable *c) {
  (void)src;
  (void)c;
  WanderLoadCtx *ctx = td;
  SgReadEntryResult *res = g_new0(SgReadEntryResult, 1);
  SgError err = {0};
  if (!sg_backend_read_entry(sg_app_window_get_backend(ctx->view->app_win), ctx->date, res, &err)) {
    sg_read_entry_result_free(res);
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

static void on_wander_read_done(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  WanderLoadCtx *ctx = ud;
  GError *gerr = NULL;
  SgReadEntryResult *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  if (res) {
    if (ctx->view && ctx->view->alive) {
      SgDiaryEntryData parsed = sg_parse_diary_entry(res->date, res->content);
      sg_app_window_on_entry_updated(ctx->view->app_win, res->date, &parsed,
                                     res->has_saved_location, &res->saved_location);
      sg_diary_entry_data_free(&parsed);
      sg_wander_view_notify_entry_changed(ctx->view, res->date);
    }
    sg_read_entry_result_free(res);
    g_free(res);
  }
  g_clear_error(&gerr);
  g_free(ctx);
}

static void populate_wander_card(SgWanderView *view, GtkWidget *container,
                                 const SgUiEntry *entry, const char *badge_text,
                                 GCancellable **cancel_slot) {
  clear_box(container);
  if (*cancel_slot) {
    g_cancellable_cancel(*cancel_slot);
    g_object_unref(*cancel_slot);
    *cancel_slot = NULL;
  }

  if (!entry) {
    GtkWidget *empty = gtk_label_new("暂无可漫步的日记条目");
    gtk_widget_add_css_class(empty, "sg-muted");
    gtk_widget_set_halign(empty, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(container), empty);
    return;
  }

  /* Header row */
  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  char full_date[64];
  sg_app_window_format_full_date(entry->date, full_date, sizeof(full_date));
  GtkWidget *date_lbl = gtk_label_new(full_date);
  gtk_widget_add_css_class(date_lbl, "sg-view-title");
  gtk_box_append(GTK_BOX(hdr), date_lbl);

  if (badge_text && badge_text[0]) {
    GtkWidget *badge = gtk_label_new(badge_text);
    gtk_widget_add_css_class(badge, "sg-gallery-badge");
    gtk_widget_add_css_class(badge, "sg-tertiary-badge");
    gtk_widget_set_valign(badge, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(hdr), badge);
  }

  GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand(spacer, TRUE);
  gtk_box_append(GTK_BOX(hdr), spacer);

  GtkWidget *edit_btn = gtk_button_new_with_label("编辑");
  gtk_widget_add_css_class(edit_btn, "sg-text-btn");
  gtk_widget_set_valign(edit_btn, GTK_ALIGN_CENTER);
  g_object_set_data_full(G_OBJECT(edit_btn), "sg-date", g_strdup(entry->date), g_free);
  g_signal_connect(edit_btn, "clicked", G_CALLBACK(on_open_compose_clicked), view);
  gtk_box_append(GTK_BOX(hdr), edit_btn);

  GtkWidget *jump_btn = gtk_button_new_with_label("定位到时间轴");
  gtk_widget_add_css_class(jump_btn, "sg-tonal-btn");
  gtk_widget_set_valign(jump_btn, GTK_ALIGN_CENTER);
  g_object_set_data_full(G_OBJECT(jump_btn), "sg-date", g_strdup(entry->date), g_free);
  g_signal_connect(jump_btn, "clicked", G_CALLBACK(on_open_timeline_clicked), view);
  gtk_box_append(GTK_BOX(hdr), jump_btn);

  gtk_box_append(GTK_BOX(container), hdr);

  if (!entry->loaded) {
    GtkWidget *loading = gtk_label_new("正在读取记忆片段…");
    gtk_widget_add_css_class(loading, "sg-muted");
    gtk_box_append(GTK_BOX(container), loading);

    WanderLoadCtx *ctx = g_new0(WanderLoadCtx, 1);
    ctx->view = view;
    snprintf(ctx->date, sizeof(ctx->date), "%s", entry->date);
    GTask *task = g_task_new(NULL, NULL, on_wander_read_done, ctx);
    g_task_set_task_data(task, ctx, NULL);
    g_task_run_in_thread(task, wander_read_worker);
    g_object_unref(task);
    return;
  }

  /* Metadata row */
  if ((entry->parsed.fields.weather && entry->parsed.fields.weather[0]) ||
      (entry->parsed.fields.location && entry->parsed.fields.location[0])) {
    GtkWidget *meta = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    if (entry->parsed.fields.weather && entry->parsed.fields.weather[0]) {
      GtkWidget *w = gtk_label_new(entry->parsed.fields.weather);
      gtk_widget_add_css_class(w, "sg-bubble-meta");
      gtk_box_append(GTK_BOX(meta), w);
    }
    if (entry->parsed.fields.location && entry->parsed.fields.location[0]) {
      if (entry->has_saved_location) {
        GtkWidget *lb = gtk_button_new_with_label(entry->parsed.fields.location);
        gtk_widget_add_css_class(lb, "sg-meta-loc-btn");
        g_object_set_data_full(G_OBJECT(lb), "sg-date", g_strdup(entry->date), g_free);
        g_signal_connect(lb, "clicked", G_CALLBACK(on_wander_loc_clicked), view);
        gtk_box_append(GTK_BOX(meta), lb);
      } else {
        GtkWidget *l = gtk_label_new(entry->parsed.fields.location);
        gtk_widget_add_css_class(l, "sg-bubble-meta");
        gtk_box_append(GTK_BOX(meta), l);
      }
    }
    gtk_box_append(GTK_BOX(container), meta);
  }

  SgPublicConfig cfg = sg_app_window_get_config(view->app_win);
  if (entry->parsed.body && entry->parsed.body[0]) {
    GtkWidget *md = sg_markdown_view_new(entry->parsed.body,
                                         sg_app_window_get_gtk_window(view->app_win),
                                         cfg.dark_mode, cfg.zoom, 720.0);
    gtk_box_append(GTK_BOX(container), md);
  }
  sg_public_config_free(&cfg);

  if (entry->parsed.image_count > 0) {
    *cancel_slot = g_cancellable_new();
    const char *root = sg_app_window_get_directory(view->app_win);
    SgImageLoader *loader = sg_app_window_get_image_loader(view->app_win);
    GtkWidget *strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    size_t show_n = entry->parsed.image_count > 4 ? 4 : entry->parsed.image_count;
    for (size_t i = 0; i < show_n; i++) {
      GtkWidget *btn = gtk_button_new();
      gtk_widget_add_css_class(btn, "sg-thumb-btn");
      gtk_widget_set_size_request(btn, 148, 112);
      gtk_widget_set_overflow(btn, GTK_OVERFLOW_HIDDEN);
      GtkWidget *pic = gtk_picture_new();
      gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_COVER);
      gtk_button_set_child(GTK_BUTTON(btn), pic);
      g_object_set_data_full(G_OBJECT(btn), "sg-date", g_strdup(entry->date), g_free);
      g_object_set_data(G_OBJECT(btn), "sg-img-idx", GSIZE_TO_POINTER((gsize)i));
      g_signal_connect(btn, "clicked", G_CALLBACK(on_wander_thumb_clicked), view);
      gtk_box_append(GTK_BOX(strip), btn);
      if (root && entry->parsed.images[i].source) {
        WanderThumbCtx *tcb = g_new0(WanderThumbCtx, 1);
        tcb->pic = g_object_ref(pic);
        sg_image_loader_load_async(loader, root, entry->date, entry->parsed.images[i].source,
                                   480, *cancel_slot, on_wander_thumb_loaded, tcb);
      }
    }
    GtkWidget *ssw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(ssw),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(ssw), FALSE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(ssw), TRUE);
    gtk_widget_set_hexpand(ssw, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(ssw), strip);
    gtk_box_append(GTK_BOX(container), ssw);
  }
}

static void render_random_section(SgWanderView *view) {
  if (!view) return;
  if (view->rand_count == 0 || !view->entries) {
    gtk_label_set_text(GTK_LABEL(view->rand_count_lbl), "0 / 0");
    populate_wander_card(view, view->rand_card_box, NULL, NULL, &view->rand_img_cancel);
    return;
  }
  view->rand_pos = sg_wrapped_index((long)view->rand_pos, view->rand_count);
  char *c = g_strdup_printf("%zu / %zu", view->rand_pos + 1, view->rand_count);
  gtk_label_set_text(GTK_LABEL(view->rand_count_lbl), c);
  g_free(c);

  size_t idx = view->rand_order[view->rand_pos];
  populate_wander_card(view, view->rand_card_box, &view->entries[idx], NULL, &view->rand_img_cancel);
}

static void render_echo_section(SgWanderView *view) {
  if (!view) return;
  if (view->echo_count == 0 || !view->entries) {
    gtk_label_set_text(GTK_LABEL(view->echo_count_lbl), "今日暂无整月回忆");
    populate_wander_card(view, view->echo_card_box, NULL, NULL, &view->echo_img_cancel);
    return;
  }
  view->echo_pos = sg_wrapped_index((long)view->echo_pos, view->echo_count);
  char *c = g_strdup_printf("%zu / %zu", view->echo_pos + 1, view->echo_count);
  gtk_label_set_text(GTK_LABEL(view->echo_count_lbl), c);
  g_free(c);

  size_t idx = view->echo_indices[view->echo_pos];
  char today[11];
  sg_today_local_date(today);
  int months = 0;
  char badge[64] = {0};
  if (sg_whole_month_distance(view->entries[idx].date, today, &months)) {
    if (months >= 12 && months % 12 == 0) {
      snprintf(badge, sizeof(badge), "%d 年前", months / 12);
    } else if (months >= 12) {
      snprintf(badge, sizeof(badge), "%d 年 %d 个月前", months / 12, months % 12);
    } else {
      snprintf(badge, sizeof(badge), "%d 个月前", months);
    }
  }
  populate_wander_card(view, view->echo_card_box, &view->entries[idx], badge, &view->echo_img_cancel);
}

static void on_rand_prev(GtkButton *b, gpointer ud) {
  (void)b;
  sg_wander_view_step_random((SgWanderView *)ud, -1);
}
static void on_rand_next(GtkButton *b, gpointer ud) {
  (void)b;
  sg_wander_view_step_random((SgWanderView *)ud, 1);
}
static void on_rand_shuffle(GtkButton *b, gpointer ud) {
  (void)b;
  SgWanderView *view = ud;
  if (view->rand_count > 1) {
    sg_shuffle_indices(view->rand_order, view->rand_count);
    view->rand_pos = 0;
    render_random_section(view);
  }
}

static void on_echo_prev(GtkButton *b, gpointer ud) {
  (void)b;
  sg_wander_view_step_echo((SgWanderView *)ud, -1);
}
static void on_echo_next(GtkButton *b, gpointer ud) {
  (void)b;
  sg_wander_view_step_echo((SgWanderView *)ud, 1);
}

static gboolean on_rand_scroll(GtkEventControllerScroll *ctrl, double dx, double dy, gpointer ud) {
  (void)ctrl;
  (void)dy;
  if (dx > 0.4) {
    sg_wander_view_step_random((SgWanderView *)ud, 1);
    return TRUE;
  }
  if (dx < -0.4) {
    sg_wander_view_step_random((SgWanderView *)ud, -1);
    return TRUE;
  }
  return FALSE;
}

static void on_drag_begin(GtkGestureDrag *g, double x, double y, gpointer ud) {
  (void)g;
  (void)y;
  ((SgWanderView *)ud)->drag_start_x = x;
}

static void on_drag_end(GtkGestureDrag *g, double offset_x, double offset_y, gpointer ud) {
  (void)g;
  (void)offset_y;
  SgWanderView *view = ud;
  if (offset_x <= -48.0) sg_wander_view_step_random(view, 1);
  else if (offset_x >= 48.0) sg_wander_view_step_random(view, -1);
}

SgWanderView *sg_wander_view_new(SgAppWindow *app_win) {
  SgWanderView *view = g_new0(SgWanderView, 1);
  view->app_win = app_win;
  view->alive = true;

  view->outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 20);
  gtk_widget_set_margin_start(view->outer, 24);
  gtk_widget_set_margin_end(view->outer, 24);
  gtk_widget_set_margin_top(view->outer, 18);
  gtk_widget_set_margin_bottom(view->outer, 28);

  /* Section 1: Random Wander */
  GtkWidget *rand_header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *rt = gtk_label_new("随机漫步");
  gtk_widget_add_css_class(rt, "sg-view-title");
  gtk_box_append(GTK_BOX(rand_header), rt);

  view->rand_count_lbl = gtk_label_new("0 / 0");
  gtk_widget_add_css_class(view->rand_count_lbl, "sg-muted");
  gtk_widget_add_css_class(view->rand_count_lbl, "sg-count-pill");
  gtk_widget_set_valign(view->rand_count_lbl, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(view->rand_count_lbl, TRUE);
  gtk_widget_set_halign(view->rand_count_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(rand_header), view->rand_count_lbl);

  GtkWidget *shuf_btn = gtk_button_new();
  gtk_widget_set_name(shuf_btn, "wander-shuffle");
  gtk_widget_add_css_class(shuf_btn, "sg-tonal-btn");
  gtk_widget_set_valign(shuf_btn, GTK_ALIGN_CENTER);
  GtkWidget *sh_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_box_append(GTK_BOX(sh_box), sg_icon_widget_new(SG_ICON_SHUFFLE, 15));
  gtk_box_append(GTK_BOX(sh_box), gtk_label_new("换一批"));
  gtk_button_set_child(GTK_BUTTON(shuf_btn), sh_box);
  g_signal_connect(shuf_btn, "clicked", G_CALLBACK(on_rand_shuffle), view);

  GtkWidget *rp_btn = gtk_button_new();
  gtk_widget_set_name(rp_btn, "wander-prev");
  gtk_widget_add_css_class(rp_btn, "sg-icon-btn");
  gtk_widget_add_css_class(rp_btn, "sg-btn-group-start");
  gtk_button_set_child(GTK_BUTTON(rp_btn), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 16));
  g_signal_connect(rp_btn, "clicked", G_CALLBACK(on_rand_prev), view);

  GtkWidget *rn_btn = gtk_button_new();
  gtk_widget_set_name(rn_btn, "wander-next");
  gtk_widget_add_css_class(rn_btn, "sg-icon-btn");
  gtk_widget_add_css_class(rn_btn, "sg-btn-group-end");
  gtk_button_set_child(GTK_BUTTON(rn_btn), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 16));
  g_signal_connect(rn_btn, "clicked", G_CALLBACK(on_rand_next), view);

  GtkWidget *r_nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(r_nav, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(r_nav), rp_btn);
  gtk_box_append(GTK_BOX(r_nav), rn_btn);
  gtk_box_append(GTK_BOX(rand_header), shuf_btn);
  gtk_box_append(GTK_BOX(rand_header), r_nav);
  gtk_box_append(GTK_BOX(view->outer), rand_header);

  view->rand_card_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_set_name(view->rand_card_box, "wander-rand-card");
  gtk_widget_add_css_class(view->rand_card_box, "sg-wander-card");
  GtkEventController *scroll_ctrl = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_HORIZONTAL);
  g_signal_connect(scroll_ctrl, "scroll", G_CALLBACK(on_rand_scroll), view);
  gtk_widget_add_controller(view->rand_card_box, scroll_ctrl);
  GtkGesture *drag = gtk_gesture_drag_new();
  g_signal_connect(drag, "drag-begin", G_CALLBACK(on_drag_begin), view);
  g_signal_connect(drag, "drag-end", G_CALLBACK(on_drag_end), view);
  gtk_widget_add_controller(view->rand_card_box, GTK_EVENT_CONTROLLER(drag));
  gtk_box_append(GTK_BOX(view->outer), view->rand_card_box);

  /* Section 2: Whole-month echoes */
  GtkWidget *echo_header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_margin_top(echo_header, 10);
  GtkWidget *et = gtk_label_new("整月回忆（几年前 / 几个月前的今天）");
  gtk_widget_add_css_class(et, "sg-view-title");
  gtk_box_append(GTK_BOX(echo_header), et);

  view->echo_count_lbl = gtk_label_new("");
  gtk_widget_add_css_class(view->echo_count_lbl, "sg-muted");
  gtk_widget_add_css_class(view->echo_count_lbl, "sg-count-pill");
  gtk_widget_set_valign(view->echo_count_lbl, GTK_ALIGN_CENTER);
  gtk_widget_set_hexpand(view->echo_count_lbl, TRUE);
  gtk_widget_set_halign(view->echo_count_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(echo_header), view->echo_count_lbl);

  GtkWidget *ep_btn = gtk_button_new();
  gtk_widget_set_name(ep_btn, "echo-prev");
  gtk_widget_add_css_class(ep_btn, "sg-icon-btn");
  gtk_widget_add_css_class(ep_btn, "sg-btn-group-start");
  gtk_button_set_child(GTK_BUTTON(ep_btn), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 16));
  g_signal_connect(ep_btn, "clicked", G_CALLBACK(on_echo_prev), view);

  GtkWidget *en_btn = gtk_button_new();
  gtk_widget_set_name(en_btn, "echo-next");
  gtk_widget_add_css_class(en_btn, "sg-icon-btn");
  gtk_widget_add_css_class(en_btn, "sg-btn-group-end");
  gtk_button_set_child(GTK_BUTTON(en_btn), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 16));
  g_signal_connect(en_btn, "clicked", G_CALLBACK(on_echo_next), view);

  GtkWidget *e_nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(e_nav, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(e_nav), ep_btn);
  gtk_box_append(GTK_BOX(e_nav), en_btn);
  gtk_box_append(GTK_BOX(echo_header), e_nav);
  gtk_box_append(GTK_BOX(view->outer), echo_header);

  view->echo_card_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_add_css_class(view->echo_card_box, "sg-wander-card");
  gtk_widget_add_css_class(view->echo_card_box, "sg-echo-card");
  gtk_box_append(GTK_BOX(view->outer), view->echo_card_box);

  view->scrolled = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(view->scrolled),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(view->scrolled, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(view->scrolled), view->outer);

  return view;
}

void sg_wander_view_free(SgWanderView *view) {
  if (!view) return;
  view->alive = false;
  if (view->rand_img_cancel) {
    g_cancellable_cancel(view->rand_img_cancel);
    g_object_unref(view->rand_img_cancel);
  }
  if (view->echo_img_cancel) {
    g_cancellable_cancel(view->echo_img_cancel);
    g_object_unref(view->echo_img_cancel);
  }
  free(view->rand_order);
  free(view->echo_indices);
  g_free(view);
}

GtkWidget *sg_wander_view_get_widget(SgWanderView *view) {
  return view->scrolled;
}

void sg_wander_view_set_entries(SgWanderView *view, const SgUiEntry *entries, size_t count) {
  if (!view) return;
  view->entries = entries;
  view->entry_count = count;

  free(view->rand_order);
  view->rand_order = NULL;
  view->rand_count = count;
  view->rand_pos = 0;

  free(view->echo_indices);
  view->echo_indices = NULL;
  view->echo_count = 0;
  view->echo_pos = 0;

  if (count > 0) {
    view->rand_order = malloc(count * sizeof(size_t));
    const char **dates = calloc(count, sizeof(char *));
    for (size_t i = 0; i < count; i++) {
      view->rand_order[i] = i;
      dates[i] = entries[i].date;
    }
    sg_shuffle_indices(view->rand_order, count);

    char today[11];
    sg_today_local_date(today);
    view->echo_count = sg_entries_at_whole_month_intervals(dates, count, today, &view->echo_indices);
    free(dates);
  }

  render_random_section(view);
  render_echo_section(view);
}

void sg_wander_view_notify_entry_changed(SgWanderView *view, const char *date) {
  if (!view || !date || !view->entries) return;
  if (view->rand_count > 0) {
    size_t idx = view->rand_order[sg_wrapped_index((long)view->rand_pos, view->rand_count)];
    if (strcmp(view->entries[idx].date, date) == 0) render_random_section(view);
  }
  if (view->echo_count > 0) {
    size_t idx = view->echo_indices[sg_wrapped_index((long)view->echo_pos, view->echo_count)];
    if (strcmp(view->entries[idx].date, date) == 0) render_echo_section(view);
  }
}

void sg_wander_view_step_random(SgWanderView *view, int delta) {
  if (!view || view->rand_count == 0) return;
  view->rand_pos = sg_wrapped_index((long)view->rand_pos + delta, view->rand_count);
  render_random_section(view);
}

void sg_wander_view_step_echo(SgWanderView *view, int delta) {
  if (!view || view->echo_count == 0) return;
  view->echo_pos = sg_wrapped_index((long)view->echo_pos + delta, view->echo_count);
  render_echo_section(view);
}
