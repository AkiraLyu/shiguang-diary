#include "ui/gtk4/timeline_view.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/util.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/icons.h"
#include "ui/gtk4/image_loader.h"
#include "ui/gtk4/markdown_view.h"
#include "ui/gtk4/theme_md3.h"
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Custom GObject item stored in GListStore so GtkListView virtualizes rows cleanly */
#define SG_TYPE_TIMELINE_ROW_ITEM (sg_timeline_row_item_get_type())
G_DECLARE_FINAL_TYPE(SgTimelineRowItem, sg_timeline_row_item, SG, TIMELINE_ROW_ITEM, GObject)

struct _SgTimelineRowItem {
  GObject parent_instance;
  char date[11];
  char month_key[8];
  char year[5];
  bool is_year_boundary;
  bool is_month_header;
  guint generation;
};

G_DEFINE_TYPE(SgTimelineRowItem, sg_timeline_row_item, G_TYPE_OBJECT)

static void sg_timeline_row_item_init(SgTimelineRowItem *self) {
  (void)self;
}

static void sg_timeline_row_item_class_init(SgTimelineRowItemClass *klass) {
  (void)klass;
}

static SgTimelineRowItem *sg_timeline_row_item_new(const char *date,
                                                   const char *month_key,
                                                   const char *year,
                                                   bool is_year_boundary,
                                                   bool is_month_header,
                                                   guint generation) {
  SgTimelineRowItem *item = g_object_new(SG_TYPE_TIMELINE_ROW_ITEM, NULL);
  if (date) snprintf(item->date, sizeof(item->date), "%s", date);
  if (month_key) snprintf(item->month_key, sizeof(item->month_key), "%s", month_key);
  if (year) snprintf(item->year, sizeof(item->year), "%s", year);
  item->is_year_boundary = is_year_boundary;
  item->is_month_header = is_month_header;
  item->generation = generation;
  return item;
}

struct SgTimelineView {
  SgAppWindow *app_win;
  GtkWidget *root_box;
  GtkWidget *status_banner;
  GtkWidget *status_label;
  GtkWidget *clear_search_btn;
  GtkWidget *scrolled;
  GtkWidget *list_view;
  GtkWidget *empty_box;
  GtkWidget *empty_title;
  GtkWidget *empty_desc;
  GListStore *store;
  GtkNoSelection *selection;

  bool gallery_mode;
  bool alive;
  guint rebuild_gen;

  const SgUiEntry *all_entries;
  size_t all_count;

  char *search_query;
  SgStringList search_dates;
  bool has_search_filter;
  guint search_seq;

  SgTimelineMonthGroup *month_groups;
  size_t month_group_count;

  char jump_month[8];
  char highlight_date[11];
  guint highlight_timer_id;

  /* Lazy entry content loading (max 6 concurrent) */
  GQueue *load_queue;
  GHashTable *inflight_loads;
  guint active_loads;
  guint64 backend_gen;

  /* Inline editor state (one entry inline at a time) */
  char editing_date[11];
  GtkTextBuffer *editing_buffer;
  guint autosave_timer_id;
  bool editing_dirty;

  SgTimelineVisibleMonthFn visible_month_cb;
  void *visible_month_ud;
  char last_reported_month[8];
};

static void pump_load_queue(SgTimelineView *view);
static void rebuild_store(SgTimelineView *view);

static const SgUiEntry *find_ui_entry(const SgTimelineView *view, const char *date) {
  return sg_app_window_find_entry(view->app_win, date);
}

static bool entry_matches_view(const SgTimelineView *view, const SgUiEntry *entry) {
  if (!entry) return false;
  if (view->has_search_filter && !sg_string_list_contains(&view->search_dates, entry->date)) {
    return false;
  }
  if (view->gallery_mode) {
    if (!entry->loaded) return false;
    return entry->parsed.image_count > 0;
  }
  return true;
}

typedef struct LoadEntryTaskData {
  SgBackend *backend;
  char date[11];
  uint64_t expected_gen;
} LoadEntryTaskData;

static void load_entry_task_data_free(gpointer p) {
  g_free(p);
}

static void load_entry_worker(GTask *task, gpointer source_object, gpointer task_data,
                              GCancellable *cancellable) {
  (void)source_object;
  (void)cancellable;
  LoadEntryTaskData *td = task_data;
  SgReadEntryResult *res = g_new0(SgReadEntryResult, 1);
  SgError err = {0};
  if (!sg_backend_read_entry(td->backend, td->date, res, &err)) {
    sg_read_entry_result_free(res);
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

typedef struct LoadEntryCbCtx {
  SgTimelineView *view;
  char date[11];
  uint64_t expected_gen;
} LoadEntryCbCtx;

static void on_entry_loaded(GObject *source, GAsyncResult *result, gpointer ud) {
  (void)source;
  LoadEntryCbCtx *ctx = ud;
  SgTimelineView *view = ctx->view;
  if (!view || !view->alive) {
    GError *gerr = NULL;
    SgReadEntryResult *res = g_task_propagate_pointer(G_TASK(result), &gerr);
    if (res) {
      sg_read_entry_result_free(res);
      g_free(res);
    }
    g_clear_error(&gerr);
    g_free(ctx);
    return;
  }

  if (view->active_loads > 0) view->active_loads--;
  g_hash_table_remove(view->inflight_loads, ctx->date);

  GError *gerr = NULL;
  SgReadEntryResult *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  if (res) {
    if (ctx->expected_gen == sg_backend_diary_generation(sg_app_window_get_backend(view->app_win))) {
      SgDiaryEntryData parsed = sg_parse_diary_entry(res->date, res->content);
      sg_app_window_on_entry_updated(view->app_win, res->date, &parsed,
                                     res->has_saved_location, &res->saved_location);
      sg_diary_entry_data_free(&parsed);
      sg_timeline_view_notify_entry_changed(view, ctx->date);
    }
    sg_read_entry_result_free(res);
    g_free(res);
  }
  g_clear_error(&gerr);
  g_free(ctx);
  pump_load_queue(view);
}

static void enqueue_entry_load(SgTimelineView *view, const char *date) {
  if (!view || !view->alive || !date || !date[0]) return;
  const SgUiEntry *entry = find_ui_entry(view, date);
  if (!entry || entry->loaded) return;
  if (g_hash_table_contains(view->inflight_loads, date)) return;

  for (GList *l = view->load_queue->head; l; l = l->next) {
    if (strcmp((const char *)l->data, date) == 0) return;
  }
  g_queue_push_tail(view->load_queue, g_strdup(date));
  pump_load_queue(view);
}

static void pump_load_queue(SgTimelineView *view) {
  if (!view || !view->alive) return;
  SgBackend *backend = sg_app_window_get_backend(view->app_win);
  if (!backend) return;

  while (view->active_loads < 6 && !g_queue_is_empty(view->load_queue)) {
    char *date = g_queue_pop_head(view->load_queue);
    const SgUiEntry *entry = find_ui_entry(view, date);
    if (!entry || entry->loaded || g_hash_table_contains(view->inflight_loads, date)) {
      g_free(date);
      continue;
    }

    g_hash_table_add(view->inflight_loads, g_strdup(date));
    view->active_loads++;

    LoadEntryTaskData *td = g_new0(LoadEntryTaskData, 1);
    td->backend = backend;
    snprintf(td->date, sizeof(td->date), "%s", date);
    td->expected_gen = sg_backend_diary_generation(backend);

    LoadEntryCbCtx *cb = g_new0(LoadEntryCbCtx, 1);
    cb->view = view;
    snprintf(cb->date, sizeof(cb->date), "%s", date);
    cb->expected_gen = td->expected_gen;

    GTask *task = g_task_new(NULL, NULL, on_entry_loaded, cb);
    g_task_set_task_data(task, td, load_entry_task_data_free);
    g_task_run_in_thread(task, load_entry_worker);
    g_object_unref(task);
    g_free(date);
  }
}

static bool perform_inline_save_sync(SgTimelineView *view, bool mark_status) {
  if (!view || !view->editing_date[0] || !view->editing_buffer || !view->editing_dirty) return false;

  GtkTextIter start, end;
  gtk_text_buffer_get_bounds(view->editing_buffer, &start, &end);
  char *text = gtk_text_buffer_get_text(view->editing_buffer, &start, &end, FALSE);

  if (mark_status) sg_app_window_set_save_status(view->app_win, "saving", "保存中…");

  const SgUiEntry *cur = find_ui_entry(view, view->editing_date);
  SgError err = {0};
  SgWriteEntryResult wres = {0};
  bool ok = sg_backend_write_entry(
    sg_app_window_get_backend(view->app_win),
    view->editing_date,
    text ? text : "",
    cur ? cur->has_saved_location : false,
    (cur && cur->has_saved_location) ? &cur->saved_location : NULL,
    &wres,
    &err);

  if (ok) {
    view->editing_dirty = false;
    SgDiaryEntryData parsed = sg_parse_diary_entry(view->editing_date, text ? text : "");
    sg_app_window_on_entry_updated(view->app_win, view->editing_date, &parsed,
                                   wres.has_saved_location, &wres.saved_location);
    sg_diary_entry_data_free(&parsed);
    sg_image_loader_invalidate_date(sg_app_window_get_image_loader(view->app_win), view->editing_date);
    if (mark_status) sg_app_window_set_save_status(view->app_win, "saved", "已自动保存");
  } else {
    if (mark_status) sg_app_window_set_save_status(view->app_win, "error", "保存失败");
    sg_app_window_show_snackbar(view->app_win, err.message[0] ? err.message : "保存日记失败");
  }

  g_free(text);
  return ok;
}

static gboolean on_autosave_timeout(gpointer ud) {
  SgTimelineView *view = ud;
  view->autosave_timer_id = 0;
  if (view->alive) {
    perform_inline_save_sync(view, true);
  }
  return G_SOURCE_REMOVE;
}

static void on_inline_buffer_changed(GtkTextBuffer *buf, gpointer ud) {
  (void)buf;
  SgTimelineView *view = ud;
  if (!view || !view->alive) return;
  view->editing_dirty = true;
  if (view->autosave_timer_id) {
    g_source_remove(view->autosave_timer_id);
    view->autosave_timer_id = 0;
  }
  sg_app_window_set_save_status(view->app_win, "saving", "正在编辑…");
  view->autosave_timer_id = g_timeout_add(600, on_autosave_timeout, view);
}

void sg_timeline_view_flush_pending_edit(SgTimelineView *view) {
  if (!view) return;
  if (view->autosave_timer_id) {
    g_source_remove(view->autosave_timer_id);
    view->autosave_timer_id = 0;
  }
  if (view->editing_date[0] && view->editing_dirty) {
    perform_inline_save_sync(view, true);
  }
}

static void finish_inline_edit(SgTimelineView *view, bool save_changes) {
  if (!view || !view->editing_date[0]) return;
  char old_date[11];
  snprintf(old_date, sizeof(old_date), "%s", view->editing_date);

  if (view->autosave_timer_id) {
    g_source_remove(view->autosave_timer_id);
    view->autosave_timer_id = 0;
  }
  if (save_changes && view->editing_dirty) {
    perform_inline_save_sync(view, true);
  } else {
    sg_app_window_set_save_status(view->app_win, "", "准备就绪");
  }

  view->editing_date[0] = '\0';
  view->editing_dirty = false;
  if (view->editing_buffer) {
    g_object_unref(view->editing_buffer);
    view->editing_buffer = NULL;
  }
  sg_timeline_view_notify_entry_changed(view, old_date);
}

static void start_inline_edit(SgTimelineView *view, const char *date) {
  if (!view || !date || !date[0]) return;
  if (strcmp(view->editing_date, date) == 0) return;

  sg_timeline_view_flush_pending_edit(view);
  char prev_date[11];
  snprintf(prev_date, sizeof(prev_date), "%s", view->editing_date);

  const SgUiEntry *entry = find_ui_entry(view, date);
  if (!entry) return;

  char *initial_content = NULL;
  if (entry->loaded && entry->parsed.content) {
    initial_content = sg_strdup(entry->parsed.content);
  } else {
    SgReadEntryResult res = {0};
    SgError err = {0};
    if (sg_backend_read_entry(sg_app_window_get_backend(view->app_win), date, &res, &err)) {
      initial_content = sg_strdup(res.content ? res.content : "");
      SgDiaryEntryData parsed = sg_parse_diary_entry(date, initial_content);
      sg_app_window_on_entry_updated(view->app_win, date, &parsed,
                                     res.has_saved_location, &res.saved_location);
      sg_diary_entry_data_free(&parsed);
      sg_read_entry_result_free(&res);
    } else {
      initial_content = sg_create_diary_template();
    }
  }

  if (view->editing_buffer) {
    g_object_unref(view->editing_buffer);
    view->editing_buffer = NULL;
  }

  snprintf(view->editing_date, sizeof(view->editing_date), "%s", date);
  view->editing_dirty = false;
  view->editing_buffer = gtk_text_buffer_new(NULL);
  gtk_text_buffer_set_text(view->editing_buffer, initial_content ? initial_content : "", -1);
  g_signal_connect(view->editing_buffer, "changed", G_CALLBACK(on_inline_buffer_changed), view);
  free(initial_content);

  if (prev_date[0]) sg_timeline_view_notify_entry_changed(view, prev_date);
  sg_timeline_view_notify_entry_changed(view, date);
}

/* Row widget holder stored via g_object_set_data on GtkListItem child */
typedef struct RowWidgetHolder {
  SgTimelineView *view;
  GtkWidget *outer;
  GtkWidget *year_box;
  GtkWidget *year_pill;
  GtkWidget *month_box;
  GtkWidget *month_label;
  GtkWidget *row_hbox;
  GtkWidget *date_col;
  GtkWidget *day_lbl;
  GtkWidget *mon_lbl;
  GtkWidget *bubble;
  GtkWidget *content_box;
  GCancellable *img_cancel;
} RowWidgetHolder;

static void row_holder_free(gpointer p) {
  RowWidgetHolder *h = p;
  if (!h) return;
  if (h->img_cancel) {
    g_cancellable_cancel(h->img_cancel);
    g_object_unref(h->img_cancel);
  }
  g_free(h);
}

typedef struct ThumbCbCtx {
  GtkWidget *picture;
  char date[11];
} ThumbCbCtx;

static void on_thumb_loaded(GdkTexture *tex, const SgError *err, gpointer ud) {
  (void)err;
  ThumbCbCtx *ctx = ud;
  if (tex && GTK_IS_PICTURE(ctx->picture)) {
    gtk_picture_set_paintable(GTK_PICTURE(ctx->picture), GDK_PAINTABLE(tex));
  }
  g_object_unref(ctx->picture);
  g_free(ctx);
}

static void on_row_edit_clicked(GtkButton *btn, gpointer ud) {
  SgTimelineView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) start_inline_edit(view, date);
}

static void on_row_compose_clicked(GtkButton *btn, gpointer ud) {
  SgTimelineView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) {
    sg_timeline_view_flush_pending_edit(view);
    sg_app_window_open_compose(view->app_win, date);
  }
}

static void on_row_delete_clicked(GtkButton *btn, gpointer ud) {
  SgTimelineView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) {
    finish_inline_edit(view, false);
    sg_app_window_request_delete_entry(view->app_win, date);
  }
}

static void on_row_loc_clicked(GtkButton *btn, gpointer ud) {
  SgTimelineView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  if (date) sg_app_window_open_saved_location(view->app_win, date);
}

static void on_thumb_clicked(GtkButton *btn, gpointer ud) {
  SgTimelineView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  gsize idx = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(btn), "sg-img-idx"));
  if (date) sg_app_window_open_image_preview(view->app_win, date, (size_t)idx);
}

static void on_inline_done_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  finish_inline_edit((SgTimelineView *)ud, true);
}

static void on_inline_cancel_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  finish_inline_edit((SgTimelineView *)ud, false);
}

static void clear_box_children(GtkWidget *box) {
  GtkWidget *child = gtk_widget_get_first_child(box);
  while (child) {
    GtkWidget *next = gtk_widget_get_next_sibling(child);
    gtk_box_remove(GTK_BOX(box), child);
    child = next;
  }
}

static GtkWidget *make_meta_pill(SgIconId icon, const char *text) {
  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_add_css_class(box, "sg-meta-chip");
  gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
  GtkWidget *ic = sg_icon_widget_new(icon, 13);
  gtk_widget_add_css_class(ic, "sg-muted");
  gtk_box_append(GTK_BOX(box), ic);
  GtkWidget *lbl = gtk_label_new(text);
  gtk_widget_add_css_class(lbl, "sg-bubble-meta");
  gtk_label_set_ellipsize(GTK_LABEL(lbl), PANGO_ELLIPSIZE_END);
  gtk_label_set_max_width_chars(GTK_LABEL(lbl), 28);
  gtk_box_append(GTK_BOX(box), lbl);
  return box;
}

static void populate_row_holder(RowWidgetHolder *h, SgTimelineRowItem *item) {
  SgTimelineView *view = h->view;
  if (h->img_cancel) {
    g_cancellable_cancel(h->img_cancel);
    g_object_unref(h->img_cancel);
    h->img_cancel = NULL;
  }

  /* Header dividers */
  gtk_widget_set_visible(h->year_box, item->is_year_boundary);
  if (item->is_year_boundary) {
    char *yt = g_strdup_printf("%s 年", item->year);
    gtk_label_set_text(GTK_LABEL(h->year_pill), yt);
    g_free(yt);
  }

  gtk_widget_set_visible(h->month_box, item->is_month_header);
  if (item->is_month_header) {
    char mtext[32];
    sg_app_window_format_short_month(item->date, mtext, sizeof(mtext));
    gtk_label_set_text(GTK_LABEL(h->month_label), mtext);
    if (strcmp(view->jump_month, item->month_key) == 0) {
      gtk_widget_add_css_class(h->month_label, "jump-target");
    } else {
      gtk_widget_remove_css_class(h->month_label, "jump-target");
    }
  }

  /* Left date block */
  const char *day_str = (strlen(item->date) >= 10) ? item->date + 8 : "";
  gtk_label_set_text(GTK_LABEL(h->day_lbl), day_str);
  char short_mon[32];
  sg_app_window_format_short_month(item->date, short_mon, sizeof(short_mon));
  gtk_label_set_text(GTK_LABEL(h->mon_lbl), short_mon);

  bool is_editing = (strcmp(view->editing_date, item->date) == 0);
  bool is_highlighted = (strcmp(view->highlight_date, item->date) == 0);
  if (is_editing) gtk_widget_add_css_class(h->bubble, "editing");
  else gtk_widget_remove_css_class(h->bubble, "editing");

  if (is_highlighted) gtk_widget_add_css_class(h->bubble, "jump-highlight");
  else gtk_widget_remove_css_class(h->bubble, "jump-highlight");

  clear_box_children(h->content_box);

  const SgUiEntry *entry = find_ui_entry(view, item->date);
  if (entry && !entry->loaded && !is_editing) {
    enqueue_entry_load(view, item->date);
  }

  /* Bubble top bar: Weekday + meta + actions */
  GtkWidget *top_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_valign(top_row, GTK_ALIGN_CENTER);

  char wd[32];
  sg_app_window_format_weekday(item->date, wd, sizeof(wd));
  GtkWidget *wd_lbl = gtk_label_new(wd);
  gtk_widget_add_css_class(wd_lbl, "sg-bubble-weekday");
  gtk_box_append(GTK_BOX(top_row), wd_lbl);

  GtkWidget *msw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(msw), GTK_POLICY_EXTERNAL, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(msw), FALSE);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(msw), TRUE);
  gtk_widget_set_hexpand(msw, TRUE);
  gtk_widget_set_valign(msw, GTK_ALIGN_CENTER);

  GtkWidget *meta_wrap = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_valign(meta_wrap, GTK_ALIGN_CENTER);

  if (entry && entry->loaded) {
    if (entry->parsed.fields.time && entry->parsed.fields.time[0]) {
      gtk_box_append(GTK_BOX(meta_wrap), make_meta_pill(SG_ICON_CLOCK, entry->parsed.fields.time));
    }
    if (entry->parsed.fields.weather && entry->parsed.fields.weather[0]) {
      gtk_box_append(GTK_BOX(meta_wrap), make_meta_pill(SG_ICON_WEATHER, entry->parsed.fields.weather));
    }
    if (entry->parsed.fields.location && entry->parsed.fields.location[0]) {
      if (entry->has_saved_location) {
        GtkWidget *loc_btn = gtk_button_new();
        gtk_widget_add_css_class(loc_btn, "sg-meta-loc-btn");
        gtk_widget_set_tooltip_text(loc_btn, "在高德地图中查看已保存地点");
        char *loc_wname = g_strdup_printf("row-loc-%s", item->date);
        gtk_widget_set_name(loc_btn, loc_wname);
        g_free(loc_wname);
        GtkWidget *loc_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
        gtk_box_append(GTK_BOX(loc_box), sg_icon_widget_new(SG_ICON_PIN, 13));
        GtkWidget *loc_lbl = gtk_label_new(entry->parsed.fields.location);
        gtk_label_set_ellipsize(GTK_LABEL(loc_lbl), PANGO_ELLIPSIZE_END);
        gtk_label_set_max_width_chars(GTK_LABEL(loc_lbl), 24);
        gtk_box_append(GTK_BOX(loc_box), loc_lbl);
        gtk_button_set_child(GTK_BUTTON(loc_btn), loc_box);
        g_object_set_data_full(G_OBJECT(loc_btn), "sg-date", g_strdup(item->date), g_free);
        g_signal_connect(loc_btn, "clicked", G_CALLBACK(on_row_loc_clicked), view);
        gtk_box_append(GTK_BOX(meta_wrap), loc_btn);
      } else {
        gtk_box_append(GTK_BOX(meta_wrap), make_meta_pill(SG_ICON_PIN, entry->parsed.fields.location));
      }
    }
    if (view->gallery_mode && entry->parsed.image_count > 0) {
      char *bc = g_strdup_printf("%zu 图", entry->parsed.image_count);
      GtkWidget *badge = gtk_label_new(bc);
      gtk_widget_add_css_class(badge, "sg-gallery-badge");
      gtk_widget_add_css_class(badge, "sg-tertiary-badge");
      gtk_box_append(GTK_BOX(meta_wrap), badge);
      g_free(bc);
    }
  }
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(msw), meta_wrap);
  gtk_box_append(GTK_BOX(top_row), msw);

  GtkWidget *actions = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  if (!is_editing) {
    GtkWidget *edit_btn = gtk_button_new();
    gtk_widget_add_css_class(edit_btn, "sg-bubble-action");
    gtk_widget_set_tooltip_text(edit_btn, "行内编辑");
    char *en = g_strdup_printf("row-edit-%s", item->date);
    gtk_widget_set_name(edit_btn, en);
    g_free(en);
    gtk_button_set_child(GTK_BUTTON(edit_btn), sg_icon_widget_new(SG_ICON_EDIT, 15));
    g_object_set_data_full(G_OBJECT(edit_btn), "sg-date", g_strdup(item->date), g_free);
    g_signal_connect(edit_btn, "clicked", G_CALLBACK(on_row_edit_clicked), view);
    gtk_box_append(GTK_BOX(actions), edit_btn);

    GtkWidget *comp_btn = gtk_button_new();
    gtk_widget_add_css_class(comp_btn, "sg-bubble-action");
    gtk_widget_set_tooltip_text(comp_btn, "完整撰写视图");
    char *cn = g_strdup_printf("row-compose-%s", item->date);
    gtk_widget_set_name(comp_btn, cn);
    g_free(cn);
    gtk_button_set_child(GTK_BUTTON(comp_btn), sg_icon_widget_new(SG_ICON_EXTERNAL, 15));
    g_object_set_data_full(G_OBJECT(comp_btn), "sg-date", g_strdup(item->date), g_free);
    g_signal_connect(comp_btn, "clicked", G_CALLBACK(on_row_compose_clicked), view);
    gtk_box_append(GTK_BOX(actions), comp_btn);
  }

  GtkWidget *del_btn = gtk_button_new();
  gtk_widget_add_css_class(del_btn, "sg-bubble-action");
  gtk_widget_add_css_class(del_btn, "danger");
  gtk_widget_set_tooltip_text(del_btn, "移入回收站");
  char *dn = g_strdup_printf("row-delete-%s", item->date);
  gtk_widget_set_name(del_btn, dn);
  g_free(dn);
  gtk_button_set_child(GTK_BUTTON(del_btn), sg_icon_widget_new(SG_ICON_TRASH, 15));
  g_object_set_data_full(G_OBJECT(del_btn), "sg-date", g_strdup(item->date), g_free);
  g_signal_connect(del_btn, "clicked", G_CALLBACK(on_row_delete_clicked), view);
  gtk_box_append(GTK_BOX(actions), del_btn);

  gtk_box_append(GTK_BOX(top_row), actions);
  gtk_box_append(GTK_BOX(h->content_box), top_row);

  /* Body or inline editor */
  if (is_editing && view->editing_buffer) {
    GtkWidget *tv = gtk_text_view_new_with_buffer(view->editing_buffer);
    gtk_widget_set_name(tv, "inline-editor");
    gtk_widget_add_css_class(tv, "sg-compose-editor");
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(tv), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_left_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_right_margin(GTK_TEXT_VIEW(tv), 10);
    gtk_text_view_set_top_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(tv), 8);
    gtk_widget_set_hexpand(tv, TRUE);
    gtk_widget_set_vexpand(tv, TRUE);

    GtkWidget *esw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(esw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(esw), 200);
    gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(esw), 360);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(esw), TRUE);
    gtk_widget_set_hexpand(esw, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(esw), tv);
    gtk_box_append(GTK_BOX(h->content_box), esw);

    GtkWidget *edit_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_widget_set_halign(edit_bar, GTK_ALIGN_END);
    GtkWidget *cancel_btn = gtk_button_new_with_label("放弃修改");
    gtk_widget_set_name(cancel_btn, "inline-cancel");
    gtk_widget_add_css_class(cancel_btn, "sg-text-btn");
    g_signal_connect(cancel_btn, "clicked", G_CALLBACK(on_inline_cancel_clicked), view);

    GtkWidget *comp_btn = gtk_button_new_with_label("完整编辑");
    gtk_widget_add_css_class(comp_btn, "sg-tonal-btn");
    g_object_set_data_full(G_OBJECT(comp_btn), "sg-date", g_strdup(item->date), g_free);
    g_signal_connect(comp_btn, "clicked", G_CALLBACK(on_row_compose_clicked), view);

    GtkWidget *done_btn = gtk_button_new_with_label("完成");
    gtk_widget_set_name(done_btn, "inline-done");
    gtk_widget_add_css_class(done_btn, "sg-primary-btn");
    g_signal_connect(done_btn, "clicked", G_CALLBACK(on_inline_done_clicked), view);

    gtk_box_append(GTK_BOX(edit_bar), cancel_btn);
    gtk_box_append(GTK_BOX(edit_bar), comp_btn);
    gtk_box_append(GTK_BOX(edit_bar), done_btn);
    gtk_box_append(GTK_BOX(h->content_box), edit_bar);
    return;
  }

  if (!entry || !entry->loaded) {
    GtkWidget *loading = gtk_label_new("正在读取日记内容…");
    gtk_widget_add_css_class(loading, "sg-muted");
    gtk_widget_set_halign(loading, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(h->content_box), loading);
    return;
  }

  SgPublicConfig cfg = sg_app_window_get_config(view->app_win);
  const char *body = entry->parsed.body ? entry->parsed.body : "";
  if (body[0]) {
    GtkWidget *md = sg_markdown_view_new(body, sg_app_window_get_gtk_window(view->app_win),
                                         cfg.dark_mode, cfg.zoom, 680.0);
    gtk_box_append(GTK_BOX(h->content_box), md);
  } else if (entry->parsed.image_count == 0) {
    GtkWidget *empty_lbl = gtk_label_new("（空白日记，点击右上角编辑开始书写）");
    gtk_widget_add_css_class(empty_lbl, "sg-muted");
    gtk_widget_set_halign(empty_lbl, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(h->content_box), empty_lbl);
  }
  sg_public_config_free(&cfg);

  /* Up to 3 image thumbnails + "+N" overlay badge */
  if (entry->parsed.image_count > 0) {
    const char *root = sg_app_window_get_directory(view->app_win);
    SgImageLoader *loader = sg_app_window_get_image_loader(view->app_win);
    h->img_cancel = g_cancellable_new();

    GtkWidget *tsw = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tsw), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(tsw), FALSE);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(tsw), TRUE);
    gtk_widget_set_hexpand(tsw, TRUE);
    gtk_widget_set_margin_top(tsw, 6);

    GtkWidget *strip = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    size_t show_n = entry->parsed.image_count > 3 ? 3 : entry->parsed.image_count;
    for (size_t i = 0; i < show_n; i++) {
      GtkWidget *btn = gtk_button_new();
      gtk_widget_add_css_class(btn, "sg-thumb-btn");
      char *tn = g_strdup_printf("row-thumb-%s-%zu", item->date, i);
      gtk_widget_set_name(btn, tn);
      g_free(tn);
      gtk_widget_set_size_request(btn, 140, 108);
      gtk_widget_set_overflow(btn, GTK_OVERFLOW_HIDDEN);

      GtkWidget *ov = gtk_overlay_new();
      GtkWidget *pic = gtk_picture_new();
      gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_COVER);
      gtk_widget_set_size_request(pic, 140, 108);
      gtk_overlay_set_child(GTK_OVERLAY(ov), pic);

      if (i == 2 && entry->parsed.image_count > 3) {
        char *more = g_strdup_printf("+%zu", entry->parsed.image_count - 3);
        GtkWidget *more_lbl = gtk_label_new(more);
        gtk_widget_add_css_class(more_lbl, "sg-thumb-more");
        gtk_widget_set_halign(more_lbl, GTK_ALIGN_FILL);
        gtk_widget_set_valign(more_lbl, GTK_ALIGN_FILL);
        gtk_overlay_add_overlay(GTK_OVERLAY(ov), more_lbl);
        g_free(more);
      }

      gtk_button_set_child(GTK_BUTTON(btn), ov);
      g_object_set_data_full(G_OBJECT(btn), "sg-date", g_strdup(item->date), g_free);
      g_object_set_data(G_OBJECT(btn), "sg-img-idx", GSIZE_TO_POINTER((gsize)i));
      g_signal_connect(btn, "clicked", G_CALLBACK(on_thumb_clicked), view);
      gtk_box_append(GTK_BOX(strip), btn);

      if (root && entry->parsed.images[i].source) {
        ThumbCbCtx *tcb = g_new0(ThumbCbCtx, 1);
        tcb->picture = g_object_ref(pic);
        snprintf(tcb->date, sizeof(tcb->date), "%s", item->date);
        sg_image_loader_load_async(loader, root, item->date, entry->parsed.images[i].source,
                                   420, h->img_cancel, on_thumb_loaded, tcb);
      }
    }
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tsw), strip);
    gtk_box_append(GTK_BOX(h->content_box), tsw);
  }
}

static void on_factory_setup(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer ud) {
  (void)factory;
  SgTimelineView *view = ud;
  RowWidgetHolder *h = g_new0(RowWidgetHolder, 1);
  h->view = view;

  h->outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
  gtk_widget_set_margin_start(h->outer, 20);
  gtk_widget_set_margin_end(h->outer, 28);
  gtk_widget_set_margin_top(h->outer, 4);
  gtk_widget_set_margin_bottom(h->outer, 10);

  h->year_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_margin_top(h->year_box, 10);
  h->year_pill = gtk_label_new("");
  gtk_widget_add_css_class(h->year_pill, "sg-year-pill");
  gtk_box_append(GTK_BOX(h->year_box), h->year_pill);
  gtk_box_append(GTK_BOX(h->outer), h->year_box);

  h->month_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  h->month_label = gtk_label_new("");
  gtk_widget_add_css_class(h->month_label, "sg-month-label");
  gtk_box_append(GTK_BOX(h->month_box), h->month_label);
  gtk_box_append(GTK_BOX(h->outer), h->month_box);

  h->row_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);

  h->date_col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_size_request(h->date_col, 58, -1);
  gtk_widget_set_valign(h->date_col, GTK_ALIGN_START);
  gtk_widget_set_margin_top(h->date_col, 6);

  h->day_lbl = gtk_label_new("");
  gtk_widget_add_css_class(h->day_lbl, "sg-date-day");
  gtk_widget_set_halign(h->day_lbl, GTK_ALIGN_END);
  h->mon_lbl = gtk_label_new("");
  gtk_widget_add_css_class(h->mon_lbl, "sg-date-month");
  gtk_widget_set_halign(h->mon_lbl, GTK_ALIGN_END);
  gtk_box_append(GTK_BOX(h->date_col), h->day_lbl);
  gtk_box_append(GTK_BOX(h->date_col), h->mon_lbl);
  GtkWidget *dot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class(dot, "sg-timeline-dot");
  gtk_widget_set_size_request(dot, 6, 6);
  gtk_widget_set_halign(dot, GTK_ALIGN_END);
  gtk_widget_set_margin_top(dot, 6);
  gtk_box_append(GTK_BOX(h->date_col), dot);
  gtk_box_append(GTK_BOX(h->row_hbox), h->date_col);

  h->bubble = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(h->bubble, "sg-bubble");
  gtk_widget_set_hexpand(h->bubble, TRUE);

  h->content_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_box_append(GTK_BOX(h->bubble), h->content_box);
  gtk_box_append(GTK_BOX(h->row_hbox), h->bubble);

  gtk_box_append(GTK_BOX(h->outer), h->row_hbox);

  g_object_set_data_full(G_OBJECT(h->outer), "sg-holder", h, row_holder_free);
  gtk_list_item_set_focusable(list_item, FALSE);
  gtk_list_item_set_activatable(list_item, FALSE);
  gtk_list_item_set_child(list_item, h->outer);
}

static void on_factory_bind(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer ud) {
  (void)factory;
  (void)ud;
  GtkWidget *child = gtk_list_item_get_child(list_item);
  RowWidgetHolder *h = g_object_get_data(G_OBJECT(child), "sg-holder");
  SgTimelineRowItem *item = SG_TIMELINE_ROW_ITEM(gtk_list_item_get_item(list_item));
  if (!h || !item) return;
  populate_row_holder(h, item);
}

static void on_factory_unbind(GtkSignalListItemFactory *factory, GtkListItem *list_item, gpointer ud) {
  (void)factory;
  (void)ud;
  GtkWidget *child = gtk_list_item_get_child(list_item);
  RowWidgetHolder *h = g_object_get_data(G_OBJECT(child), "sg-holder");
  if (h && h->img_cancel) {
    g_cancellable_cancel(h->img_cancel);
    g_object_unref(h->img_cancel);
    h->img_cancel = NULL;
  }
}

static void on_clear_search_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  sg_app_window_search_from_insight(((SgTimelineView *)ud)->app_win, "");
}

static void on_scroll_vadj_changed(GtkAdjustment *adj, gpointer ud) {
  SgTimelineView *view = ud;
  if (!view || !view->alive || !view->visible_month_cb || view->month_group_count == 0) return;
  guint total = g_list_model_get_n_items(G_LIST_MODEL(view->store));
  if (total == 0) return;

  double val = gtk_adjustment_get_value(adj);
  double upper = gtk_adjustment_get_upper(adj) - gtk_adjustment_get_page_size(adj);
  double frac = (upper > 1.0) ? (val / upper) : 0.0;
  if (frac < 0.0) frac = 0.0;
  if (frac > 1.0) frac = 1.0;

  guint approx_idx = (guint)(frac * (double)(total - 1));
  if (approx_idx >= total) approx_idx = total - 1;
  SgTimelineRowItem *item = g_list_model_get_item(G_LIST_MODEL(view->store), approx_idx);
  if (item) {
    if (strcmp(view->last_reported_month, item->month_key) != 0) {
      snprintf(view->last_reported_month, sizeof(view->last_reported_month), "%s", item->month_key);
      view->visible_month_cb(view->last_reported_month, view->visible_month_ud);
    }
    g_object_unref(item);
  }
}

static void notify_row_item_refresh(SgTimelineView *view, const char *date) {
  guint n = g_list_model_get_n_items(G_LIST_MODEL(view->store));
  for (guint i = 0; i < n; i++) {
    SgTimelineRowItem *item = g_list_model_get_item(G_LIST_MODEL(view->store), i);
    if (!item) continue;
    bool match = (strcmp(item->date, date) == 0);
    if (match) {
      SgTimelineRowItem *replacement = sg_timeline_row_item_new(
        item->date, item->month_key, item->year,
        item->is_year_boundary, item->is_month_header, ++view->rebuild_gen);
      g_object_unref(item);
      g_list_store_splice(view->store, i, 1, (gpointer *)&replacement, 1);
      g_object_unref(replacement);
      return;
    }
    g_object_unref(item);
  }
}

static void rebuild_store(SgTimelineView *view) {
  if (!view || !view->alive) return;
  g_list_store_remove_all(view->store);
  free(view->month_groups);
  view->month_groups = NULL;
  view->month_group_count = 0;

  if (!view->all_entries || view->all_count == 0) {
    gtk_widget_set_visible(view->scrolled, FALSE);
    gtk_widget_set_visible(view->empty_box, TRUE);
    gtk_widget_set_visible(view->status_banner, FALSE);
    gtk_label_set_text(GTK_LABEL(view->empty_title),
                       view->gallery_mode ? "暂无包含图片的日记" : "还没有记录任何日记");
    gtk_label_set_text(GTK_LABEL(view->empty_desc),
                       view->gallery_mode ? "在日记中插入本地图片即可在画廊中浏览。"
                                          : "点击左上角“写日记”开始记录你的第一篇时光。");
    return;
  }

  /* If gallery mode, preload entries that haven't been loaded so image detection works smoothly */
  if (view->gallery_mode) {
    for (size_t i = 0; i < view->all_count; i++) {
      if (!view->all_entries[i].loaded) {
        enqueue_entry_load(view, view->all_entries[i].date);
      }
    }
  }

  GPtrArray *filtered = g_ptr_array_new();
  const char **dates = calloc(view->all_count, sizeof(char *));
  size_t d_count = 0;
  for (size_t i = 0; i < view->all_count; i++) {
    if (entry_matches_view(view, &view->all_entries[i])) {
      g_ptr_array_add(filtered, (gpointer)&view->all_entries[i]);
      dates[d_count++] = view->all_entries[i].date;
    }
  }

  if (view->has_search_filter) {
    char *msg = g_strdup_printf("搜索“%s”：找到 %zu 篇匹配日记",
                                view->search_query ? view->search_query : "", d_count);
    gtk_label_set_text(GTK_LABEL(view->status_label), msg);
    gtk_widget_set_visible(view->status_banner, TRUE);
    g_free(msg);
  } else {
    gtk_widget_set_visible(view->status_banner, FALSE);
  }

  if (d_count == 0) {
    free(dates);
    g_ptr_array_free(filtered, TRUE);
    gtk_widget_set_visible(view->scrolled, FALSE);
    gtk_widget_set_visible(view->empty_box, TRUE);
    gtk_label_set_text(GTK_LABEL(view->empty_title),
                       view->has_search_filter ? "没有找到匹配的日记"
                                               : (view->gallery_mode ? "暂无图片日记" : "暂无日记"));
    gtk_label_set_text(GTK_LABEL(view->empty_desc),
                       view->has_search_filter ? "换个关键词试试，或清除搜索筛选。"
                                               : "写入第一篇含图或文字日记后将在此展示。");
    return;
  }

  view->month_group_count = sg_group_dates_by_month(dates, d_count, &view->month_groups);

  GPtrArray *items = g_ptr_array_new_with_free_func(g_object_unref);
  char prev_year[5] = {0};
  char prev_month[8] = {0};
  for (size_t i = 0; i < filtered->len; i++) {
    const SgUiEntry *e = g_ptr_array_index(filtered, i);
    char y[5] = {0}, mk[8] = {0};
    memcpy(y, e->date, 4);
    memcpy(mk, e->date, 7);
    bool yb = (strcmp(prev_year, y) != 0);
    bool mh = (strcmp(prev_month, mk) != 0);
    snprintf(prev_year, sizeof(prev_year), "%s", y);
    snprintf(prev_month, sizeof(prev_month), "%s", mk);

    SgTimelineRowItem *ri = sg_timeline_row_item_new(
      e->date, mk, y, yb, mh, ++view->rebuild_gen);
    g_ptr_array_add(items, ri);
  }

  g_list_store_splice(view->store, 0, 0, items->pdata, items->len);
  g_ptr_array_free(items, TRUE);
  g_ptr_array_free(filtered, TRUE);
  free(dates);

  gtk_widget_set_visible(view->empty_box, FALSE);
  gtk_widget_set_visible(view->scrolled, TRUE);

  if (view->visible_month_cb && view->month_group_count > 0) {
    snprintf(view->last_reported_month, sizeof(view->last_reported_month),
             "%s", view->month_groups[0].key);
    view->visible_month_cb(view->last_reported_month, view->visible_month_ud);
  }
}

typedef struct SearchTaskData {
  SgBackend *backend;
  char *query;
} SearchTaskData;

static void search_task_data_free(gpointer p) {
  SearchTaskData *td = p;
  if (!td) return;
  g_free(td->query);
  g_free(td);
}

static void search_worker(GTask *task, gpointer src, gpointer task_data, GCancellable *cancel) {
  (void)src;
  (void)cancel;
  SearchTaskData *td = task_data;
  SgStringList *res = g_new0(SgStringList, 1);
  sg_string_list_init(res);
  SgError err = {0};
  if (!sg_backend_search_entries(td->backend, td->query, res, &err)) {
    sg_string_list_free(res);
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

typedef struct SearchCbCtx {
  SgTimelineView *view;
  guint seq;
} SearchCbCtx;

static void on_search_done(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  SearchCbCtx *ctx = ud;
  GError *gerr = NULL;
  SgStringList *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  SgTimelineView *view = ctx->view;

  if (view && view->alive && ctx->seq == view->search_seq && res) {
    sg_string_list_free(&view->search_dates);
    sg_string_list_init(&view->search_dates);
    view->search_dates = *res;
    view->has_search_filter = true;
    g_free(res);
    rebuild_store(view);
  } else if (res) {
    sg_string_list_free(res);
    g_free(res);
  }
  g_clear_error(&gerr);
  g_free(ctx);
}

static gboolean on_highlight_clear_timeout(gpointer ud) {
  SgTimelineView *view = ud;
  view->highlight_timer_id = 0;
  if (!view->alive) return G_SOURCE_REMOVE;
  char prev_d[11];
  snprintf(prev_d, sizeof(prev_d), "%s", view->highlight_date);
  view->highlight_date[0] = '\0';
  view->jump_month[0] = '\0';
  if (prev_d[0]) notify_row_item_refresh(view, prev_d);
  return G_SOURCE_REMOVE;
}

SgTimelineView *sg_timeline_view_new(SgAppWindow *app_win) {
  SgTimelineView *view = g_new0(SgTimelineView, 1);
  view->app_win = app_win;
  view->alive = true;
  view->load_queue = g_queue_new();
  view->inflight_loads = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);
  sg_string_list_init(&view->search_dates);

  view->root_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_hexpand(view->root_box, TRUE);
  gtk_widget_set_vexpand(view->root_box, TRUE);

  /* Search status banner */
  view->status_banner = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(view->status_banner, "sg-card-low");
  gtk_widget_set_margin_start(view->status_banner, 20);
  gtk_widget_set_margin_end(view->status_banner, 20);
  gtk_widget_set_margin_top(view->status_banner, 12);
  gtk_widget_set_visible(view->status_banner, FALSE);

  view->status_label = gtk_label_new("");
  gtk_widget_set_hexpand(view->status_label, TRUE);
  gtk_widget_set_halign(view->status_label, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(view->status_banner), view->status_label);

  view->clear_search_btn = gtk_button_new_with_label("清除搜索");
  gtk_widget_add_css_class(view->clear_search_btn, "sg-text-btn");
  gtk_widget_set_valign(view->clear_search_btn, GTK_ALIGN_CENTER);
  g_signal_connect(view->clear_search_btn, "clicked", G_CALLBACK(on_clear_search_clicked), view);
  gtk_box_append(GTK_BOX(view->status_banner), view->clear_search_btn);
  gtk_box_append(GTK_BOX(view->root_box), view->status_banner);

  /* Virtualized ListView */
  view->store = g_list_store_new(SG_TYPE_TIMELINE_ROW_ITEM);
  view->selection = gtk_no_selection_new(G_LIST_MODEL(g_object_ref(view->store)));

  GtkListItemFactory *factory = gtk_signal_list_item_factory_new();
  g_signal_connect(factory, "setup", G_CALLBACK(on_factory_setup), view);
  g_signal_connect(factory, "bind", G_CALLBACK(on_factory_bind), view);
  g_signal_connect(factory, "unbind", G_CALLBACK(on_factory_unbind), view);

  view->list_view = gtk_list_view_new(GTK_SELECTION_MODEL(g_object_ref(view->selection)), factory);
  gtk_widget_add_css_class(view->list_view, "sg-listview");
  gtk_list_view_set_single_click_activate(GTK_LIST_VIEW(view->list_view), FALSE);

  view->scrolled = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(view->scrolled),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(view->scrolled, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(view->scrolled), view->list_view);
  GtkAdjustment *vadj = gtk_scrolled_window_get_vadjustment(GTK_SCROLLED_WINDOW(view->scrolled));
  g_signal_connect(vadj, "value-changed", G_CALLBACK(on_scroll_vadj_changed), view);
  gtk_box_append(GTK_BOX(view->root_box), view->scrolled);

  /* Empty state */
  view->empty_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_set_halign(view->empty_box, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(view->empty_box, GTK_ALIGN_CENTER);
  gtk_widget_set_vexpand(view->empty_box, TRUE);

  GtkWidget *icon_wrap = sg_expressive_badge_new(
      SG_SHAPE_COOKIE_8, SG_ICON_BOOK, 80, 32,
      "sg-shape-fill-primary", "sg-shape-fg-primary");
  gtk_widget_set_halign(icon_wrap, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(view->empty_box), icon_wrap);

  view->empty_title = gtk_label_new("还没有记录任何日记");
  gtk_widget_add_css_class(view->empty_title, "sg-welcome-title");
  gtk_label_set_wrap(GTK_LABEL(view->empty_title), TRUE);
  gtk_label_set_justify(GTK_LABEL(view->empty_title), GTK_JUSTIFY_CENTER);
  gtk_box_append(GTK_BOX(view->empty_box), view->empty_title);

  view->empty_desc = gtk_label_new("");
  gtk_widget_add_css_class(view->empty_desc, "sg-welcome-desc");
  gtk_label_set_wrap(GTK_LABEL(view->empty_desc), TRUE);
  gtk_label_set_justify(GTK_LABEL(view->empty_desc), GTK_JUSTIFY_CENTER);
  gtk_box_append(GTK_BOX(view->empty_box), view->empty_desc);
  gtk_widget_set_visible(view->empty_box, FALSE);
  gtk_box_append(GTK_BOX(view->root_box), view->empty_box);

  return view;
}

void sg_timeline_view_free(SgTimelineView *view) {
  if (!view) return;
  view->alive = false;
  if (view->autosave_timer_id) g_source_remove(view->autosave_timer_id);
  if (view->highlight_timer_id) g_source_remove(view->highlight_timer_id);
  if (view->editing_buffer) g_object_unref(view->editing_buffer);
  g_queue_free_full(view->load_queue, g_free);
  g_hash_table_destroy(view->inflight_loads);
  sg_string_list_free(&view->search_dates);
  g_free(view->search_query);
  free(view->month_groups);
  g_object_unref(view->selection);
  g_object_unref(view->store);
  g_free(view);
}

GtkWidget *sg_timeline_view_get_widget(SgTimelineView *view) {
  return view->root_box;
}

void sg_timeline_view_set_gallery_mode(SgTimelineView *view, bool gallery_mode) {
  if (!view || view->gallery_mode == gallery_mode) return;
  view->gallery_mode = gallery_mode;
  rebuild_store(view);
}

void sg_timeline_view_set_entries(SgTimelineView *view, const SgUiEntry *entries, size_t count) {
  if (!view) return;
  view->all_entries = entries;
  view->all_count = count;
  rebuild_store(view);
}

void sg_timeline_view_set_search_query(SgTimelineView *view, const char *query) {
  if (!view) return;
  g_free(view->search_query);
  view->search_query = query ? g_strdup(query) : NULL;
  view->search_seq++;

  char *trimmed = view->search_query ? sg_strdup(view->search_query) : sg_strdup("");
  sg_trim_inplace(trimmed);
  if (!trimmed[0]) {
    free(trimmed);
    view->has_search_filter = false;
    sg_string_list_free(&view->search_dates);
    sg_string_list_init(&view->search_dates);
    rebuild_store(view);
    return;
  }

  SearchTaskData *td = g_new0(SearchTaskData, 1);
  td->backend = sg_app_window_get_backend(view->app_win);
  td->query = g_strdup(trimmed);
  free(trimmed);

  SearchCbCtx *cb = g_new0(SearchCbCtx, 1);
  cb->view = view;
  cb->seq = view->search_seq;

  GTask *task = g_task_new(NULL, NULL, on_search_done, cb);
  g_task_set_task_data(task, td, search_task_data_free);
  g_task_run_in_thread(task, search_worker);
  g_object_unref(task);
}

void sg_timeline_view_notify_entry_changed(SgTimelineView *view, const char *date) {
  if (!view || !view->alive || !date || !date[0]) return;
  if (view->gallery_mode) {
    /* Gallery membership might change once loaded or edited */
    rebuild_store(view);
    return;
  }
  notify_row_item_refresh(view, date);
}

void sg_timeline_view_scroll_to_month(SgTimelineView *view, const char *month_key) {
  if (!view || !month_key || !month_key[0]) return;
  snprintf(view->jump_month, sizeof(view->jump_month), "%s", month_key);
  guint n = g_list_model_get_n_items(G_LIST_MODEL(view->store));
  for (guint i = 0; i < n; i++) {
    SgTimelineRowItem *item = g_list_model_get_item(G_LIST_MODEL(view->store), i);
    bool match = item && strcmp(item->month_key, month_key) == 0;
    if (item) g_object_unref(item);
    if (match) {
      gtk_list_view_scroll_to(GTK_LIST_VIEW(view->list_view), i, GTK_LIST_SCROLL_NONE, NULL);
      if (view->highlight_timer_id) g_source_remove(view->highlight_timer_id);
      view->highlight_timer_id = g_timeout_add(1600, on_highlight_clear_timeout, view);
      if (view->visible_month_cb) view->visible_month_cb(month_key, view->visible_month_ud);
      return;
    }
  }
}

void sg_timeline_view_scroll_to_date(SgTimelineView *view, const char *date, bool open_edit) {
  if (!view || !date || !date[0]) return;
  if (open_edit) start_inline_edit(view, date);

  snprintf(view->highlight_date, sizeof(view->highlight_date), "%s", date);
  guint n = g_list_model_get_n_items(G_LIST_MODEL(view->store));
  for (guint i = 0; i < n; i++) {
    SgTimelineRowItem *item = g_list_model_get_item(G_LIST_MODEL(view->store), i);
    bool match = item && strcmp(item->date, date) == 0;
    if (item) g_object_unref(item);
    if (match) {
      notify_row_item_refresh(view, date);
      gtk_list_view_scroll_to(GTK_LIST_VIEW(view->list_view), i, GTK_LIST_SCROLL_NONE, NULL);
      if (view->highlight_timer_id) g_source_remove(view->highlight_timer_id);
      view->highlight_timer_id = g_timeout_add(1800, on_highlight_clear_timeout, view);
      return;
    }
  }
}

void sg_timeline_view_set_visible_month_callback(SgTimelineView *view,
                                                 SgTimelineVisibleMonthFn cb,
                                                 void *user_data) {
  if (!view) return;
  view->visible_month_cb = cb;
  view->visible_month_ud = user_data;
}

const SgTimelineMonthGroup *sg_timeline_view_get_month_groups(SgTimelineView *view,
                                                              size_t *out_count) {
  if (out_count) *out_count = view ? view->month_group_count : 0;
  return view ? view->month_groups : NULL;
}
