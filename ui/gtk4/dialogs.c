#include "ui/gtk4/dialogs.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/location_service.h"
#include "shiguang/core/util.h"
#include "shiguang/platform/linux_desktop.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/icons.h"
#include "ui/gtk4/image_loader.h"
#include "ui/gtk4/theme_md3.h"
#include <gio/gio.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ModalFrame {
  GtkWidget *backdrop;
  GtkWidget *card;
  void (*on_close)(gpointer data);
  gboolean (*on_key)(gpointer data, guint keyval, GdkModifierType state);
  gpointer data;
} ModalFrame;

struct SgDialogHost {
  SgAppWindow *app_win;
  GtkWidget *stack_overlay;
  GPtrArray *frames; /* array of ModalFrame* */
  bool alive;
};

static void clear_box_children(GtkWidget *box) {
  GtkWidget *c = gtk_widget_get_first_child(box);
  while (c) {
    GtkWidget *n = gtk_widget_get_next_sibling(c);
    gtk_box_remove(GTK_BOX(box), c);
    c = n;
  }
}

static void pop_top_frame(SgDialogHost *host) {
  if (!host || host->frames->len == 0) return;
  ModalFrame *f = g_ptr_array_index(host->frames, host->frames->len - 1);
  g_ptr_array_remove_index(host->frames, host->frames->len - 1);
  if (f->on_close) f->on_close(f->data);
  if (gtk_widget_get_parent(f->backdrop) == host->stack_overlay) {
    gtk_overlay_remove_overlay(GTK_OVERLAY(host->stack_overlay), f->backdrop);
  }
  g_free(f);
  gtk_widget_set_visible(host->stack_overlay, host->frames->len > 0);
}

static void on_backdrop_pressed(GtkGestureClick *g, int n_press, double x, double y, gpointer ud) {
  (void)g;
  (void)n_press;
  SgDialogHost *host = ud;
  if (!host || host->frames->len == 0) return;
  ModalFrame *top = g_ptr_array_index(host->frames, host->frames->len - 1);
  GtkWidget *picked = gtk_widget_pick(top->backdrop, x, y, GTK_PICK_DEFAULT);
  if (picked == top->backdrop) pop_top_frame(host);
}

static void push_modal_frame(SgDialogHost *host, GtkWidget *card, int max_w, int max_h,
                             void (*on_close)(gpointer),
                             gboolean (*on_key)(gpointer, guint, GdkModifierType),
                             gpointer data, bool dark_stage) {
  ModalFrame *f = g_new0(ModalFrame, 1);
  f->backdrop = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(f->backdrop, dark_stage ? "sg-image-stage" : "sg-modal-backdrop");
  gtk_widget_set_hexpand(f->backdrop, TRUE);
  gtk_widget_set_vexpand(f->backdrop, TRUE);
  gtk_widget_set_halign(f->backdrop, GTK_ALIGN_FILL);
  gtk_widget_set_valign(f->backdrop, GTK_ALIGN_FILL);

  GtkGesture *click = gtk_gesture_click_new();
  g_signal_connect(click, "pressed", G_CALLBACK(on_backdrop_pressed), host);
  gtk_widget_add_controller(f->backdrop, GTK_EVENT_CONTROLLER(click));

  f->card = card;
  if (dark_stage) {
    gtk_widget_set_hexpand(card, TRUE);
    gtk_widget_set_vexpand(card, TRUE);
    gtk_widget_set_halign(card, GTK_ALIGN_FILL);
    gtk_widget_set_valign(card, GTK_ALIGN_FILL);
  } else {
    GtkWindow *win = sg_app_window_get_gtk_window(host->app_win);
    int win_w = win ? gtk_widget_get_width(GTK_WIDGET(win)) : 0;
    int win_h = win ? gtk_widget_get_height(GTK_WIDGET(win)) : 0;
    if (win_w <= 0) win_w = 1180;
    if (win_h <= 0) win_h = 780;
    int avail_w = win_w - 48;
    if (avail_w < 320) avail_w = 320;
    int req_w = (max_w > 0 && max_w < avail_w) ? max_w : (max_w > 0 ? avail_w : -1);
    int req_h = -1;
    if (max_h > 0) {
      int avail_h = win_h - 48;
      if (avail_h < 260) avail_h = 260;
      req_h = max_h < avail_h ? max_h : avail_h;
    }

    gtk_widget_add_css_class(card, "sg-modal-card");
    gtk_widget_set_halign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_valign(card, GTK_ALIGN_CENTER);
    gtk_widget_set_hexpand(card, FALSE);
    gtk_widget_set_vexpand(card, FALSE);
    if (req_w > 0 || req_h > 0) gtk_widget_set_size_request(card, req_w, req_h);
  }
  gtk_box_append(GTK_BOX(f->backdrop), card);

  f->on_close = on_close;
  f->on_key = on_key;
  f->data = data;

  g_ptr_array_add(host->frames, f);
  gtk_overlay_add_overlay(GTK_OVERLAY(host->stack_overlay), f->backdrop);
  gtk_widget_set_visible(host->stack_overlay, TRUE);
  if (!gtk_widget_child_focus(card, GTK_DIR_TAB_FORWARD)) {
    gtk_widget_set_can_focus(f->backdrop, TRUE);
    gtk_widget_grab_focus(f->backdrop);
  }
}

static void on_close_top_btn(GtkButton *b, gpointer ud) {
  (void)b;
  pop_top_frame((SgDialogHost *)ud);
}

SgDialogHost *sg_dialog_host_new(SgAppWindow *app_win) {
  SgDialogHost *host = g_new0(SgDialogHost, 1);
  host->app_win = app_win;
  host->frames = g_ptr_array_new();
  host->alive = true;
  host->stack_overlay = gtk_overlay_new();
  gtk_widget_set_hexpand(host->stack_overlay, TRUE);
  gtk_widget_set_vexpand(host->stack_overlay, TRUE);
  gtk_widget_set_visible(host->stack_overlay, FALSE);
  return host;
}

void sg_dialog_host_free(SgDialogHost *host) {
  if (!host) return;
  host->alive = false;
  while (host->frames->len > 0) pop_top_frame(host);
  g_ptr_array_free(host->frames, TRUE);
  g_free(host);
}

GtkWidget *sg_dialog_host_get_widget(SgDialogHost *host) {
  return host->stack_overlay;
}

bool sg_dialog_host_is_open(const SgDialogHost *host) {
  return host && host->frames->len > 0;
}

bool sg_dialog_host_handle_escape(SgDialogHost *host) {
  if (!host || host->frames->len == 0) return false;
  pop_top_frame(host);
  return true;
}

bool sg_dialog_host_handle_key(SgDialogHost *host, guint keyval, GdkModifierType state) {
  if (!host || host->frames->len == 0) return false;
  ModalFrame *top = g_ptr_array_index(host->frames, host->frames->len - 1);
  if (top->on_key && top->on_key(top->data, keyval, state)) return true;
  if (keyval == GDK_KEY_Escape) {
    pop_top_frame(host);
    return true;
  }
  return false;
}

void sg_dialog_host_close_top(SgDialogHost *host) {
  pop_top_frame(host);
}

void sg_dialogs_confirm(SgAppWindow *app_win, const char *title, const char *message,
                        const char *confirm_label, bool danger,
                        SgConfirmFn cb, void *user_data) {
  sg_app_window_present_confirm(app_win, title, message, confirm_label, danger, cb, user_data);
}

void sg_dialogs_select_year(SgAppWindow *app_win, int current_year,
                            SgYearSelectedFn cb, void *user_data) {
  sg_app_window_present_year_picker(app_win, current_year, cb, user_data);
}

/* ==================== 1. Confirm Modal ==================== */
typedef struct ConfirmData {
  SgDialogHost *host;
  SgConfirmFn cb;
  void *ud;
  bool resolved;
} ConfirmData;

static void on_confirm_close(gpointer p) {
  ConfirmData *d = p;
  if (!d->resolved && d->cb) d->cb(false, d->ud);
  g_free(d);
}

static void on_confirm_yes(GtkButton *b, gpointer ud) {
  (void)b;
  ConfirmData *d = ud;
  d->resolved = true;
  SgConfirmFn cb = d->cb;
  void *cbd = d->ud;
  SgDialogHost *host = d->host;
  pop_top_frame(host);
  if (cb) cb(true, cbd);
}

void sg_dialog_host_show_confirm_internal(SgDialogHost *host, const char *title, const char *msg,
                                          const char *confirm_label, bool danger,
                                          SgConfirmFn cb, void *ud);

/* Expose via app_window bridge */
void sg_dialog_host_open_confirm(SgDialogHost *host, const char *title, const char *message,
                                 const char *confirm_label, bool danger,
                                 SgConfirmFn cb, void *ud) {
  if (!host) return;
  ConfirmData *d = g_new0(ConfirmData, 1);
  d->host = host;
  d->cb = cb;
  d->ud = ud;

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
  gtk_widget_add_css_class(card, "sg-modal-padded");

  GtkWidget *t = gtk_label_new(title ? title : "确认操作");
  gtk_widget_add_css_class(t, "sg-view-title");
  gtk_widget_set_halign(t, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), t);

  GtkWidget *m = gtk_label_new(message ? message : "");
  gtk_label_set_wrap(GTK_LABEL(m), TRUE);
  gtk_label_set_xalign(GTK_LABEL(m), 0.0f);
  gtk_box_append(GTK_BOX(card), m);

  GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_halign(btns, GTK_ALIGN_END);
  GtkWidget *cancel_btn = gtk_button_new_with_label("取消");
  gtk_widget_set_name(cancel_btn, "confirm-cancel");
  gtk_widget_add_css_class(cancel_btn, "sg-text-btn");
  g_signal_connect(cancel_btn, "clicked", G_CALLBACK(on_close_top_btn), host);

  GtkWidget *ok_btn = gtk_button_new_with_label(confirm_label ? confirm_label : "确定");
  gtk_widget_set_name(ok_btn, "confirm-ok");
  gtk_widget_add_css_class(ok_btn, danger ? "sg-danger-btn" : "sg-primary-btn");
  g_signal_connect(ok_btn, "clicked", G_CALLBACK(on_confirm_yes), d);

  gtk_box_append(GTK_BOX(btns), cancel_btn);
  gtk_box_append(GTK_BOX(btns), ok_btn);
  gtk_box_append(GTK_BOX(card), btns);

  push_modal_frame(host, card, 420, -1, on_confirm_close, NULL, d, false);
}

/* ==================== 2. Date Picker Modal ==================== */
typedef struct DatePickerData {
  SgDialogHost *host;
  GtkWidget *entry;
  GtkWidget *hint_lbl;
  GtkWidget *ok_btn;
} DatePickerData;

static void date_picker_update_state(DatePickerData *d) {
  const char *txt = gtk_editable_get_text(GTK_EDITABLE(d->entry));
  if (!sg_is_valid_diary_date(txt)) {
    gtk_label_set_text(GTK_LABEL(d->hint_lbl), "请输入有效的 YYYY-MM-DD 日期");
    gtk_widget_set_sensitive(d->ok_btn, FALSE);
    return;
  }
  const SgUiEntry *existing = sg_app_window_find_entry(d->host->app_win, txt);
  if (existing) {
    gtk_label_set_text(GTK_LABEL(d->hint_lbl), "该日期已有日记记录，点击确定将打开编辑");
    gtk_button_set_label(GTK_BUTTON(d->ok_btn), "打开该日日记");
  } else {
    gtk_label_set_text(GTK_LABEL(d->hint_lbl), "该日期尚未记录，将创建新日记");
    gtk_button_set_label(GTK_BUTTON(d->ok_btn), "新建日记");
  }
  gtk_widget_set_sensitive(d->ok_btn, TRUE);
}

static void on_date_entry_changed(GtkEditable *e, gpointer ud) {
  (void)e;
  date_picker_update_state((DatePickerData *)ud);
}

static void on_date_today_btn(GtkButton *b, gpointer ud) {
  (void)b;
  char today[11];
  sg_today_local_date(today);
  gtk_editable_set_text(GTK_EDITABLE(((DatePickerData *)ud)->entry), today);
}

static void on_date_ok_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  DatePickerData *d = ud;
  char date[11];
  snprintf(date, sizeof(date), "%s", gtk_editable_get_text(GTK_EDITABLE(d->entry)));
  SgDialogHost *host = d->host;
  if (!sg_is_valid_diary_date(date)) return;
  pop_top_frame(host);
  sg_app_window_create_entry(host->app_win, date);
}

void sg_dialogs_open_date_picker(SgDialogHost *host) {
  if (!host) return;
  DatePickerData *d = g_new0(DatePickerData, 1);
  d->host = host;

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
  gtk_widget_add_css_class(card, "sg-modal-padded");

  GtkWidget *title = gtk_label_new("选择或新建日记日期");
  gtk_widget_add_css_class(title, "sg-view-title");
  gtk_widget_set_halign(title, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), title);

  GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  d->entry = gtk_entry_new();
  gtk_widget_set_name(d->entry, "date-picker-entry");
  gtk_widget_set_hexpand(d->entry, TRUE);
  char today[11];
  sg_today_local_date(today);
  gtk_editable_set_text(GTK_EDITABLE(d->entry), today);
  g_signal_connect(d->entry, "changed", G_CALLBACK(on_date_entry_changed), d);

  GtkWidget *tbtn = gtk_button_new_with_label("今天");
  gtk_widget_add_css_class(tbtn, "sg-tonal-btn");
  gtk_widget_set_valign(tbtn, GTK_ALIGN_CENTER);
  g_signal_connect(tbtn, "clicked", G_CALLBACK(on_date_today_btn), d);

  gtk_box_append(GTK_BOX(row), d->entry);
  gtk_box_append(GTK_BOX(row), tbtn);
  gtk_box_append(GTK_BOX(card), row);

  d->hint_lbl = gtk_label_new("");
  gtk_widget_add_css_class(d->hint_lbl, "sg-muted");
  gtk_widget_set_halign(d->hint_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), d->hint_lbl);

  GtkWidget *btns = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign(btns, GTK_ALIGN_END);
  GtkWidget *cancel = gtk_button_new_with_label("取消");
  gtk_widget_add_css_class(cancel, "sg-text-btn");
  g_signal_connect(cancel, "clicked", G_CALLBACK(on_close_top_btn), host);

  d->ok_btn = gtk_button_new_with_label("确定");
  gtk_widget_set_name(d->ok_btn, "date-picker-ok");
  gtk_widget_add_css_class(d->ok_btn, "sg-primary-btn");
  g_signal_connect(d->ok_btn, "clicked", G_CALLBACK(on_date_ok_clicked), d);

  gtk_box_append(GTK_BOX(btns), cancel);
  gtk_box_append(GTK_BOX(btns), d->ok_btn);
  gtk_box_append(GTK_BOX(card), btns);

  date_picker_update_state(d);
  push_modal_frame(host, card, 400, -1, g_free, NULL, d, false);
}

/* ==================== 3. Year Picker Modal ==================== */
typedef struct YearPickerData {
  SgDialogHost *host;
  SgYearSelectedFn cb;
  void *ud;
  int base_year;
  GtkWidget *grid;
} YearPickerData;

static void render_year_grid(YearPickerData *d);

static void on_year_pick_btn(GtkButton *b, gpointer ud) {
  YearPickerData *d = ud;
  int y = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "sg-year"));
  SgYearSelectedFn cb = d->cb;
  void *cbd = d->ud;
  pop_top_frame(d->host);
  if (cb) cb(y, cbd);
}

static void on_year_decade_prev(GtkButton *b, gpointer ud) {
  (void)b;
  YearPickerData *d = ud;
  d->base_year -= 12;
  render_year_grid(d);
}

static void on_year_decade_next(GtkButton *b, gpointer ud) {
  (void)b;
  YearPickerData *d = ud;
  d->base_year += 12;
  render_year_grid(d);
}

static void render_year_grid(YearPickerData *d) {
  GtkWidget *c = gtk_widget_get_first_child(d->grid);
  while (c) {
    GtkWidget *n = gtk_widget_get_next_sibling(c);
    gtk_grid_remove(GTK_GRID(d->grid), c);
    c = n;
  }
  int start_y = d->base_year - 5;
  for (int i = 0; i < 12; i++) {
    int y = start_y + i;
    char lbl[16];
    snprintf(lbl, sizeof(lbl), "%d", y);
    GtkWidget *btn = gtk_button_new_with_label(lbl);
    gtk_widget_add_css_class(btn, y == d->base_year ? "sg-primary-btn" : "sg-tonal-btn");
    g_object_set_data(G_OBJECT(btn), "sg-year", GINT_TO_POINTER(y));
    g_signal_connect(btn, "clicked", G_CALLBACK(on_year_pick_btn), d);
    gtk_grid_attach(GTK_GRID(d->grid), btn, i % 4, i / 4, 1, 1);
  }
}

void sg_dialogs_open_year_picker(SgDialogHost *host, int current_year,
                                 SgYearSelectedFn cb, void *ud) {
  if (!host) return;
  YearPickerData *d = g_new0(YearPickerData, 1);
  d->host = host;
  d->cb = cb;
  d->ud = ud;
  d->base_year = current_year > 1900 ? current_year : 2025;

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
  gtk_widget_add_css_class(card, "sg-modal-padded");

  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *t = gtk_label_new("选择年份");
  gtk_widget_add_css_class(t, "sg-view-title");
  gtk_widget_set_hexpand(t, TRUE);
  gtk_widget_set_halign(t, GTK_ALIGN_START);
  GtkWidget *pb = gtk_button_new();
  gtk_widget_add_css_class(pb, "sg-icon-btn");
  gtk_widget_add_css_class(pb, "sg-btn-group-start");
  gtk_button_set_child(GTK_BUTTON(pb), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 16));
  g_signal_connect(pb, "clicked", G_CALLBACK(on_year_decade_prev), d);
  GtkWidget *nb = gtk_button_new();
  gtk_widget_add_css_class(nb, "sg-icon-btn");
  gtk_widget_add_css_class(nb, "sg-btn-group-end");
  gtk_button_set_child(GTK_BUTTON(nb), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 16));
  g_signal_connect(nb, "clicked", G_CALLBACK(on_year_decade_next), d);
  GtkWidget *ynav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(ynav, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(ynav), pb);
  gtk_box_append(GTK_BOX(ynav), nb);
  gtk_box_append(GTK_BOX(hdr), t);
  gtk_box_append(GTK_BOX(hdr), ynav);
  gtk_box_append(GTK_BOX(card), hdr);

  d->grid = gtk_grid_new();
  gtk_grid_set_row_spacing(GTK_GRID(d->grid), 8);
  gtk_grid_set_column_spacing(GTK_GRID(d->grid), 8);
  gtk_grid_set_column_homogeneous(GTK_GRID(d->grid), TRUE);
  gtk_box_append(GTK_BOX(card), d->grid);
  render_year_grid(d);

  GtkWidget *close_b = gtk_button_new_with_label("取消");
  gtk_widget_add_css_class(close_b, "sg-text-btn");
  gtk_widget_set_halign(close_b, GTK_ALIGN_END);
  g_signal_connect(close_b, "clicked", G_CALLBACK(on_close_top_btn), host);
  gtk_box_append(GTK_BOX(card), close_b);

  push_modal_frame(host, card, 380, -1, g_free, NULL, d, false);
}

/* ==================== 4. Compose Editor Modal ==================== */
typedef struct ComposeData {
  SgDialogHost *host;
  char date[11];
  bool alive;
  bool dirty;
  guint autosave_timer;
  guint loc_timer;
  guint loc_seq;
  SgCancelToken *loc_cancel;

  SgExtraField *preserved_extras;
  size_t preserved_extra_count;

  bool has_saved_location;
  SgSavedLocation saved_location;
  SgSavedLocation *candidates;
  size_t candidate_count;
  bool suppress_loc_change;

  GtkWidget *status_lbl;
  GtkWidget *time_entry;
  GtkWidget *weather_entry;
  GtkWidget *loc_entry;
  GtkWidget *loc_badge;
  GtkWidget *sug_popup;
  GtkWidget *fmt_revealer;
  GtkWidget *fmt_toggle_btn;
  GtkWidget *text_view;
  GtkTextBuffer *buf;
} ComposeData;

static bool compose_save_now(ComposeData *d, bool quiet) {
  if (!d || !d->alive) return false;
  SgDiaryFields fields = {0};
  fields.time = sg_strdup(gtk_editable_get_text(GTK_EDITABLE(d->time_entry)));
  fields.weather = sg_strdup(gtk_editable_get_text(GTK_EDITABLE(d->weather_entry)));
  fields.location = sg_strdup(gtk_editable_get_text(GTK_EDITABLE(d->loc_entry)));
  fields.extras = d->preserved_extras;
  fields.extra_count = d->preserved_extra_count;

  GtkTextIter s, e;
  gtk_text_buffer_get_bounds(d->buf, &s, &e);
  char *body = gtk_text_buffer_get_text(d->buf, &s, &e, FALSE);
  char *serialized = sg_serialize_diary_draft(&fields, body ? body : "");
  g_free(body);
  free(fields.time);
  free(fields.weather);
  free(fields.location);

  bool update_loc = true;
  const SgSavedLocation *loc_ptr = d->has_saved_location ? &d->saved_location : NULL;
  if (d->has_saved_location) {
    SgLocationMetadata meta = sg_extract_location_metadata(serialized);
    if (!meta.present || !sg_location_matches_source(&d->saved_location, &meta)) {
      loc_ptr = NULL;
      d->has_saved_location = false;
    }
    sg_location_metadata_free(&meta);
  }

  gtk_label_set_text(GTK_LABEL(d->status_lbl), "保存中…");
  SgWriteEntryResult wres = {0};
  SgError err = {0};
  bool ok = sg_backend_write_entry(sg_app_window_get_backend(d->host->app_win),
                                   d->date, serialized, update_loc, loc_ptr, &wres, &err);
  if (ok) {
    d->dirty = false;
    d->has_saved_location = wres.has_saved_location;
    if (wres.has_saved_location) d->saved_location = wres.saved_location;
    SgDiaryEntryData parsed = sg_parse_diary_entry(d->date, serialized);
    sg_app_window_on_entry_updated(d->host->app_win, d->date, &parsed,
                                   wres.has_saved_location, &wres.saved_location);
    sg_diary_entry_data_free(&parsed);
    sg_image_loader_invalidate_date(sg_app_window_get_image_loader(d->host->app_win), d->date);
    gtk_label_set_text(GTK_LABEL(d->status_lbl), "已自动保存");
  } else {
    gtk_label_set_text(GTK_LABEL(d->status_lbl), "保存失败");
    if (!quiet) {
      sg_app_window_show_snackbar(d->host->app_win, err.message[0] ? err.message : "保存日记失败");
    }
  }
  free(serialized);
  return ok;
}

static gboolean on_compose_autosave_cb(gpointer ud) {
  ComposeData *d = ud;
  d->autosave_timer = 0;
  if (d->alive && d->dirty) compose_save_now(d, false);
  return G_SOURCE_REMOVE;
}

static void compose_schedule_save(ComposeData *d) {
  if (!d || !d->alive) return;
  d->dirty = true;
  gtk_label_set_text(GTK_LABEL(d->status_lbl), "未保存修改…");
  if (d->autosave_timer) g_source_remove(d->autosave_timer);
  d->autosave_timer = g_timeout_add(600, on_compose_autosave_cb, d);
}

static void on_compose_field_changed(GtkEditable *e, gpointer ud) {
  (void)e;
  compose_schedule_save((ComposeData *)ud);
}

static void on_compose_buf_changed(GtkTextBuffer *b, gpointer ud) {
  (void)b;
  compose_schedule_save((ComposeData *)ud);
}

static void compose_update_loc_badge(ComposeData *d) {
  if (d->has_saved_location) {
    char *txt = g_strdup_printf("已定位：%s", d->saved_location.display_name);
    gtk_label_set_text(GTK_LABEL(d->loc_badge), txt);
    gtk_widget_set_visible(d->loc_badge, TRUE);
    g_free(txt);
  } else {
    gtk_widget_set_visible(d->loc_badge, FALSE);
  }
}

static void on_loc_candidate_clicked(GtkButton *b, gpointer ud) {
  ComposeData *d = ud;
  gsize idx = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "sg-cand-idx"));
  if (idx >= d->candidate_count) return;
  d->saved_location = d->candidates[idx];
  char *skey = sg_normalize_location_key(d->saved_location.display_name);
  snprintf(d->saved_location.source_label, sizeof(d->saved_location.source_label),
           "%s", d->saved_location.display_name);
  snprintf(d->saved_location.source_key, sizeof(d->saved_location.source_key),
           "%s", skey ? skey : "");
  snprintf(d->saved_location.binding_mode, sizeof(d->saved_location.binding_mode),
           "%s", "frontmatter");
  snprintf(d->saved_location.resolution_method, sizeof(d->saved_location.resolution_method),
           "%s", "editor");
  free(skey);
  d->has_saved_location = true;

  d->suppress_loc_change = true;
  gtk_editable_set_text(GTK_EDITABLE(d->loc_entry), d->saved_location.display_name);
  d->suppress_loc_change = false;

  gtk_widget_set_visible(d->sug_popup, FALSE);
  compose_update_loc_badge(d);
  compose_schedule_save(d);
}

typedef struct LocSearchRes {
  SgSavedLocation *cands;
  size_t count;
} LocSearchRes;

typedef struct LocSearchTask {
  SgBackend *backend;
  char *query;
  SgCancelToken *cancel;
} LocSearchTask;

static void loc_task_free(gpointer p) {
  LocSearchTask *t = p;
  if (!t) return;
  g_free(t->query);
  if (t->cancel) sg_cancel_token_unref(t->cancel);
  g_free(t);
}

static void loc_search_worker(GTask *task, gpointer src, gpointer td, GCancellable *c) {
  (void)src;
  (void)c;
  LocSearchTask *t = td;
  LocSearchRes *res = g_new0(LocSearchRes, 1);
  SgError err = {0};
  if (!sg_backend_search_locations(t->backend, t->query, NULL, false, true, t->cancel,
                                   &res->cands, &res->count, &err)) {
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

typedef struct LocCbCtx {
  ComposeData *d;
  guint seq;
} LocCbCtx;

static void on_loc_search_done(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  LocCbCtx *cb = ud;
  GError *gerr = NULL;
  LocSearchRes *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  ComposeData *d = cb->d;

  if (d && d->alive && cb->seq == d->loc_seq && res) {
    free(d->candidates);
    d->candidates = res->cands;
    d->candidate_count = res->count;
    g_free(res);

    clear_box_children(d->sug_popup);
    if (d->candidate_count > 0) {
      size_t n = d->candidate_count > 6 ? 6 : d->candidate_count;
      for (size_t i = 0; i < n; i++) {
        const SgSavedLocation *c = &d->candidates[i];
        char *lbl = g_strdup_printf("%s  —  %s", c->display_name, c->address[0] ? c->address : c->district);
        GtkWidget *btn = gtk_button_new_with_label(lbl);
        gtk_widget_add_css_class(btn, "sg-suggestion-btn");
        GtkWidget *child_lbl = gtk_button_get_child(GTK_BUTTON(btn));
        if (GTK_IS_LABEL(child_lbl)) {
          gtk_label_set_xalign(GTK_LABEL(child_lbl), 0.0f);
          gtk_label_set_ellipsize(GTK_LABEL(child_lbl), PANGO_ELLIPSIZE_END);
        }
        g_object_set_data(G_OBJECT(btn), "sg-cand-idx", GSIZE_TO_POINTER((gsize)i));
        g_signal_connect(btn, "clicked", G_CALLBACK(on_loc_candidate_clicked), d);
        gtk_box_append(GTK_BOX(d->sug_popup), btn);
        g_free(lbl);
      }
      gtk_widget_set_visible(d->sug_popup, TRUE);
    } else {
      gtk_widget_set_visible(d->sug_popup, FALSE);
    }
  } else if (res) {
    free(res->cands);
    g_free(res);
  }
  g_clear_error(&gerr);
  g_free(cb);
}

static gboolean on_loc_debounce_timeout(gpointer ud) {
  ComposeData *d = ud;
  d->loc_timer = 0;
  if (!d->alive) return G_SOURCE_REMOVE;
  const char *q = gtk_editable_get_text(GTK_EDITABLE(d->loc_entry));
  if (!q || strlen(q) < 2) {
    gtk_widget_set_visible(d->sug_popup, FALSE);
    return G_SOURCE_REMOVE;
  }
  SgPublicConfig cfg = sg_app_window_get_config(d->host->app_win);
  bool has_key = cfg.amap_key_configured;
  sg_public_config_free(&cfg);
  if (!has_key) return G_SOURCE_REMOVE;

  if (d->loc_cancel) {
    sg_cancel_token_cancel(d->loc_cancel);
    sg_cancel_token_unref(d->loc_cancel);
  }
  d->loc_cancel = sg_cancel_token_new();
  d->loc_seq++;

  LocSearchTask *td = g_new0(LocSearchTask, 1);
  td->backend = sg_app_window_get_backend(d->host->app_win);
  td->query = g_strdup(q);
  td->cancel = sg_cancel_token_new(); /* ref owned by task */
  sg_cancel_token_unref(td->cancel);
  td->cancel = d->loc_cancel;
  sg_cancel_token_ref(td->cancel);

  LocCbCtx *cb = g_new0(LocCbCtx, 1);
  cb->d = d;
  cb->seq = d->loc_seq;

  GTask *task = g_task_new(NULL, NULL, on_loc_search_done, cb);
  g_task_set_task_data(task, td, loc_task_free);
  g_task_run_in_thread(task, loc_search_worker);
  g_object_unref(task);
  return G_SOURCE_REMOVE;
}

static void on_loc_entry_changed(GtkEditable *e, gpointer ud) {
  (void)e;
  ComposeData *d = ud;
  if (d->suppress_loc_change) return;
  if (d->has_saved_location) {
    const char *cur = gtk_editable_get_text(GTK_EDITABLE(d->loc_entry));
    if (strcmp(cur, d->saved_location.display_name) != 0) {
      d->has_saved_location = false;
      compose_update_loc_badge(d);
    }
  }
  compose_schedule_save(d);
  if (d->loc_timer) g_source_remove(d->loc_timer);
  d->loc_timer = g_timeout_add(300, on_loc_debounce_timeout, d);
}

static void compose_insert_snippet(ComposeData *d, const char *before, const char *after) {
  GtkTextIter start, end;
  if (gtk_text_buffer_get_selection_bounds(d->buf, &start, &end)) {
    char *sel = gtk_text_buffer_get_text(d->buf, &start, &end, FALSE);
    gtk_text_buffer_delete(d->buf, &start, &end);
    char *rep = g_strdup_printf("%s%s%s", before, sel, after ? after : "");
    gtk_text_buffer_insert(d->buf, &start, rep, -1);
    g_free(rep);
    g_free(sel);
  } else {
    gtk_text_buffer_insert_at_cursor(d->buf, before, -1);
    if (after && after[0]) gtk_text_buffer_insert_at_cursor(d->buf, after, -1);
  }
  gtk_widget_grab_focus(d->text_view);
}

static void on_md_bold(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "**", "**"); }
static void on_md_italic(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "*", "*"); }
static void on_md_h2(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "## ", ""); }
static void on_md_quote(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "> ", ""); }
static void on_md_ul(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "- ", ""); }
static void on_md_ol(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "1. ", ""); }
static void on_md_link(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "[", "](https://)"); }
static void on_md_math(GtkButton *b, gpointer ud) { (void)b; compose_insert_snippet((ComposeData *)ud, "\n$$\n", "\n$$\n"); }

static void on_image_chosen(bool canceled, const char *path, const SgError *err, void *ud) {
  ComposeData *d = ud;
  if (!d || !d->alive) return;
  if (canceled || !path) {
    if (err && err->message[0]) sg_app_window_show_snackbar(d->host->app_win, err->message);
    return;
  }
  SgImportedMedia media = {0};
  SgError ierr = {0};
  if (sg_backend_import_image(sg_app_window_get_backend(d->host->app_win),
                              d->date, path, &media, &ierr)) {
    char *snippet = g_strdup_printf("![%s](%s)\n",
                                    media.alt ? media.alt : "image",
                                    media.path ? media.path : "");
    gtk_text_buffer_insert_at_cursor(d->buf, snippet, -1);
    g_free(snippet);
    sg_app_window_show_snackbar(d->host->app_win, "图片已复制到日记附件目录");
    compose_save_now(d, false);
  } else {
    sg_app_window_show_snackbar(d->host->app_win, ierr.message[0] ? ierr.message : "导入图片失败");
  }
  sg_imported_media_free(&media);
}

static void on_md_import_image(GtkButton *b, gpointer ud) {
  (void)b;
  ComposeData *d = ud;
  sg_linux_choose_image_file(sg_app_window_get_gtk_window(d->host->app_win), on_image_chosen, d);
}

static void on_compose_done_btn(GtkButton *b, gpointer ud) {
  (void)b;
  ComposeData *d = ud;
  compose_save_now(d, false);
  pop_top_frame(d->host);
}

static void on_compose_save_now_btn(GtkButton *b, gpointer ud) {
  (void)b;
  ComposeData *d = ud;
  compose_save_now(d, false);
  gtk_widget_grab_focus(d->text_view);
}

static void on_compose_fmt_toggle(GtkButton *b, gpointer ud) {
  (void)b;
  ComposeData *d = ud;
  bool show = !gtk_revealer_get_reveal_child(GTK_REVEALER(d->fmt_revealer));
  gtk_revealer_set_reveal_child(GTK_REVEALER(d->fmt_revealer), show);
  if (show) gtk_widget_add_css_class(d->fmt_toggle_btn, "active");
  else gtk_widget_remove_css_class(d->fmt_toggle_btn, "active");
  gtk_widget_grab_focus(d->text_view);
}

static void on_compose_trash_btn(GtkButton *b, gpointer ud) {
  (void)b;
  ComposeData *d = ud;
  SgAppWindow *app_win = d->host->app_win;
  char date_buf[11];
  snprintf(date_buf, sizeof(date_buf), "%s", d->date);
  bool exists = (sg_app_window_find_entry(app_win, date_buf) != NULL);
  d->dirty = false;
  pop_top_frame(d->host);
  if (exists) sg_app_window_request_delete_entry(app_win, date_buf);
}

static void on_compose_close(gpointer p) {
  ComposeData *d = p;
  if (d->autosave_timer) {
    g_source_remove(d->autosave_timer);
    d->autosave_timer = 0;
  }
  if (d->loc_timer) {
    g_source_remove(d->loc_timer);
    d->loc_timer = 0;
  }
  if (d->dirty && d->alive) compose_save_now(d, true);
  d->alive = false;
  if (d->loc_cancel) {
    sg_cancel_token_cancel(d->loc_cancel);
    sg_cancel_token_unref(d->loc_cancel);
  }
  for (size_t i = 0; i < d->preserved_extra_count; i++) free(d->preserved_extras[i].raw_line);
  free(d->preserved_extras);
  free(d->candidates);
  g_free(d);
}

static gboolean on_compose_key(gpointer p, guint keyval, GdkModifierType state) {
  ComposeData *d = p;
  if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
    compose_save_now(d, false);
    return TRUE;
  }
  return FALSE;
}

static GtkWidget *make_toolbar_btn(const char *wname, SgIconId icon, const char *tip,
                                   GCallback cb, gpointer ud) {
  GtkWidget *btn = gtk_button_new();
  if (wname && wname[0]) gtk_widget_set_name(btn, wname);
  gtk_widget_add_css_class(btn, "sg-compose-tool-btn");
  gtk_widget_set_focus_on_click(btn, FALSE);
  gtk_widget_set_valign(btn, GTK_ALIGN_CENTER);
  if (tip) gtk_widget_set_tooltip_text(btn, tip);
  gtk_button_set_child(GTK_BUTTON(btn), sg_icon_widget_new(icon, 17));
  g_signal_connect(btn, "clicked", cb, ud);
  return btn;
}

static GtkWidget *compose_vsep_new(void) {
  GtkWidget *sep = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class(sep, "sg-compose-vsep");
  gtk_widget_set_valign(sep, GTK_ALIGN_CENTER);
  return sep;
}

static gboolean on_compose_editor_key_pressed(GtkEventControllerKey *ctrl, guint keyval,
                                              guint keycode, GdkModifierType state, gpointer ud) {
  (void)ctrl;
  (void)keycode;
  ComposeData *d = ud;
  if (!d || !d->alive) return FALSE;
  if ((keyval == GDK_KEY_Return || keyval == GDK_KEY_KP_Enter) &&
      (state & (GDK_SHIFT_MASK | GDK_CONTROL_MASK | GDK_ALT_MASK)) == 0 &&
      !gtk_text_buffer_get_has_selection(d->buf)) {
    GtkTextIter s, e, citer;
    gtk_text_buffer_get_bounds(d->buf, &s, &e);
    char *text = gtk_text_buffer_get_text(d->buf, &s, &e, FALSE);
    gtk_text_buffer_get_iter_at_mark(d->buf, &citer, gtk_text_buffer_get_insert(d->buf));
    gint char_pos = gtk_text_iter_get_offset(&citer);
    const char *cptr = g_utf8_offset_to_pointer(text, char_pos);
    size_t byte_cursor = (size_t)(cptr - text);
    SgMdTextEdit ed = sg_markdown_continuation_edit(text, byte_cursor);
    if (ed.valid) {
      glong ch_start = g_utf8_pointer_to_offset(text, text + ed.start);
      glong ch_end = g_utf8_pointer_to_offset(text, text + ed.end);
      glong ins_chars = g_utf8_strlen(ed.text ? ed.text : "", -1);
      GtkTextIter rs, re;
      gtk_text_buffer_begin_user_action(d->buf);
      gtk_text_buffer_get_iter_at_offset(d->buf, &rs, (gint)ch_start);
      gtk_text_buffer_get_iter_at_offset(d->buf, &re, (gint)ch_end);
      gtk_text_buffer_delete(d->buf, &rs, &re);
      gtk_text_buffer_insert(d->buf, &rs, ed.text ? ed.text : "", -1);
      gtk_text_buffer_get_iter_at_offset(d->buf, &rs, (gint)(ch_start + ins_chars));
      gtk_text_buffer_place_cursor(d->buf, &rs);
      gtk_text_buffer_end_user_action(d->buf);
      gtk_text_view_scroll_mark_onscreen(GTK_TEXT_VIEW(d->text_view),
                                         gtk_text_buffer_get_insert(d->buf));
      sg_md_text_edit_free(&ed);
      g_free(text);
      return TRUE;
    }
    sg_md_text_edit_free(&ed);
    g_free(text);
  }
  return FALSE;
}

void sg_dialogs_open_compose(SgDialogHost *host, const char *date) {
  if (!host || !sg_is_valid_diary_date(date)) return;
  ComposeData *d = g_new0(ComposeData, 1);
  d->host = host;
  snprintf(d->date, sizeof(d->date), "%s", date);
  d->alive = true;

  SgReadEntryResult rres = {0};
  SgError err = {0};
  char *content = NULL;
  if (sg_backend_read_entry(sg_app_window_get_backend(host->app_win), date, &rres, &err)) {
    content = sg_strdup(rres.content ? rres.content : "");
    d->has_saved_location = rres.has_saved_location;
    if (rres.has_saved_location) d->saved_location = rres.saved_location;
    sg_read_entry_result_free(&rres);
  } else {
    content = sg_create_diary_template();
  }
  SgDiaryEntryData parsed = sg_parse_diary_entry(date, content);
  free(content);

  if (parsed.fields.extra_count > 0) {
    d->preserved_extra_count = parsed.fields.extra_count;
    d->preserved_extras = calloc(d->preserved_extra_count, sizeof(SgExtraField));
    for (size_t i = 0; i < d->preserved_extra_count; i++) {
      d->preserved_extras[i].raw_line = sg_strdup(parsed.fields.extras[i].raw_line);
    }
  }

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

  /* Header */
  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(hdr, "sg-compose-header");

  char full_date[64];
  sg_app_window_format_full_date(date, full_date, sizeof(full_date));
  GtkWidget *title = gtk_label_new(full_date);
  gtk_widget_add_css_class(title, "sg-compose-title");
  gtk_widget_set_hexpand(title, TRUE);
  gtk_widget_set_halign(title, GTK_ALIGN_START);
  gtk_widget_set_valign(title, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(hdr), title);

  d->status_lbl = gtk_label_new("已就绪");
  gtk_widget_add_css_class(d->status_lbl, "sg-muted");
  gtk_widget_set_valign(d->status_lbl, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(hdr), d->status_lbl);

  GtkWidget *close_btn = gtk_button_new();
  gtk_widget_set_name(close_btn, "compose-close");
  gtk_widget_add_css_class(close_btn, "sg-compose-tool-btn");
  gtk_widget_set_focus_on_click(close_btn, FALSE);
  gtk_widget_set_valign(close_btn, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text(close_btn, "关闭");
  gtk_button_set_child(GTK_BUTTON(close_btn), sg_icon_widget_new(SG_ICON_CLOSE, 16));
  g_signal_connect(close_btn, "clicked", G_CALLBACK(on_close_top_btn), host);
  gtk_box_append(GTK_BOX(hdr), close_btn);
  gtk_box_append(GTK_BOX(card), hdr);

  GtkWidget *sheet = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(sheet, "sg-compose-sheet");
  gtk_widget_set_vexpand(sheet, TRUE);

  /* Row 1: Time & Weather hairline row */
  GtkWidget *row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_add_css_class(row1, "sg-compose-field-row");
  gtk_widget_set_margin_start(row1, 20);
  gtk_widget_set_margin_end(row1, 20);
  gtk_widget_set_margin_top(row1, 4);

  GtkWidget *tl = gtk_label_new("时间");
  gtk_widget_add_css_class(tl, "sg-compose-field-label");
  gtk_widget_set_valign(tl, GTK_ALIGN_CENTER);
  d->time_entry = gtk_entry_new();
  gtk_widget_set_name(d->time_entry, "compose-time");
  gtk_widget_add_css_class(d->time_entry, "sg-compose-flat-entry");
  gtk_entry_set_placeholder_text(GTK_ENTRY(d->time_entry), "YYYY-MM-DD HH:MM");
  gtk_editable_set_width_chars(GTK_EDITABLE(d->time_entry), 18);
  gtk_widget_set_valign(d->time_entry, GTK_ALIGN_CENTER);
  if (parsed.fields.time) gtk_editable_set_text(GTK_EDITABLE(d->time_entry), parsed.fields.time);

  GtkWidget *wl = gtk_label_new("天气");
  gtk_widget_add_css_class(wl, "sg-compose-field-label");
  gtk_widget_set_valign(wl, GTK_ALIGN_CENTER);
  d->weather_entry = gtk_entry_new();
  gtk_widget_set_name(d->weather_entry, "compose-weather");
  gtk_widget_add_css_class(d->weather_entry, "sg-compose-flat-entry");
  gtk_entry_set_placeholder_text(GTK_ENTRY(d->weather_entry), "晴 / 多云 / 微风…");
  gtk_widget_set_hexpand(d->weather_entry, TRUE);
  gtk_widget_set_valign(d->weather_entry, GTK_ALIGN_CENTER);
  if (parsed.fields.weather) gtk_editable_set_text(GTK_EDITABLE(d->weather_entry), parsed.fields.weather);

  gtk_box_append(GTK_BOX(row1), tl);
  gtk_box_append(GTK_BOX(row1), d->time_entry);
  gtk_box_append(GTK_BOX(row1), compose_vsep_new());
  gtk_box_append(GTK_BOX(row1), wl);
  gtk_box_append(GTK_BOX(row1), d->weather_entry);
  gtk_box_append(GTK_BOX(sheet), row1);

  /* Row 2: Location hairline row */
  GtkWidget *row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_add_css_class(row2, "sg-compose-field-row");
  gtk_widget_set_margin_start(row2, 20);
  gtk_widget_set_margin_end(row2, 20);

  GtkWidget *ll = gtk_label_new("地点");
  gtk_widget_add_css_class(ll, "sg-compose-field-label");
  gtk_widget_set_valign(ll, GTK_ALIGN_CENTER);
  d->loc_entry = gtk_entry_new();
  gtk_widget_set_name(d->loc_entry, "compose-loc");
  gtk_widget_add_css_class(d->loc_entry, "sg-compose-flat-entry");
  gtk_entry_set_placeholder_text(GTK_ENTRY(d->loc_entry), "输入搜索高德 POI…");
  gtk_widget_set_hexpand(d->loc_entry, TRUE);
  gtk_widget_set_valign(d->loc_entry, GTK_ALIGN_CENTER);
  if (parsed.fields.location) gtk_editable_set_text(GTK_EDITABLE(d->loc_entry), parsed.fields.location);

  d->loc_badge = gtk_label_new("");
  gtk_widget_add_css_class(d->loc_badge, "sg-gallery-badge");
  gtk_widget_add_css_class(d->loc_badge, "sg-tertiary-badge");
  gtk_widget_set_valign(d->loc_badge, GTK_ALIGN_CENTER);
  compose_update_loc_badge(d);

  g_signal_connect(d->time_entry, "changed", G_CALLBACK(on_compose_field_changed), d);
  g_signal_connect(d->weather_entry, "changed", G_CALLBACK(on_compose_field_changed), d);
  g_signal_connect(d->loc_entry, "changed", G_CALLBACK(on_loc_entry_changed), d);

  gtk_box_append(GTK_BOX(row2), ll);
  gtk_box_append(GTK_BOX(row2), d->loc_entry);
  gtk_box_append(GTK_BOX(row2), d->loc_badge);
  gtk_box_append(GTK_BOX(sheet), row2);

  d->sug_popup = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_add_css_class(d->sug_popup, "sg-suggestion-popup");
  gtk_widget_set_margin_start(d->sug_popup, 20);
  gtk_widget_set_margin_end(d->sug_popup, 20);
  gtk_widget_set_margin_top(d->sug_popup, 4);
  gtk_widget_set_visible(d->sug_popup, FALSE);
  gtk_box_append(GTK_BOX(sheet), d->sug_popup);

  /* Seamless Editor */
  GtkWidget *sw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(sw, TRUE);
  gtk_widget_set_hexpand(sw, TRUE);
  d->buf = gtk_text_buffer_new(NULL);
  gtk_text_buffer_set_text(d->buf, parsed.body ? parsed.body : "", -1);
  g_signal_connect(d->buf, "changed", G_CALLBACK(on_compose_buf_changed), d);

  d->text_view = gtk_text_view_new_with_buffer(d->buf);
  gtk_widget_set_name(d->text_view, "compose-editor");
  gtk_widget_add_css_class(d->text_view, "sg-compose-editor");
  GtkEventController *ed_key = gtk_event_controller_key_new();
  gtk_event_controller_set_propagation_phase(ed_key, GTK_PHASE_CAPTURE);
  g_signal_connect(ed_key, "key-pressed", G_CALLBACK(on_compose_editor_key_pressed), d);
  gtk_widget_add_controller(d->text_view, ed_key);
  gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(d->text_view), GTK_WRAP_WORD_CHAR);
  gtk_text_view_set_left_margin(GTK_TEXT_VIEW(d->text_view), 20);
  gtk_text_view_set_right_margin(GTK_TEXT_VIEW(d->text_view), 20);
  gtk_text_view_set_top_margin(GTK_TEXT_VIEW(d->text_view), 14);
  gtk_text_view_set_bottom_margin(GTK_TEXT_VIEW(d->text_view), 10);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), d->text_view);
  gtk_box_append(GTK_BOX(sheet), sw);

  /* Gmail-style Bottom Action & Formatting Bar */
  GtkWidget *bot_bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(bot_bar, "sg-compose-bottom-bar");

  GtkWidget *send_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(send_grp, GTK_ALIGN_CENTER);
  GtkWidget *done_btn = gtk_button_new_with_label("完成");
  gtk_widget_set_name(done_btn, "compose-done");
  gtk_widget_add_css_class(done_btn, "sg-compose-send-leading");
  gtk_widget_set_valign(done_btn, GTK_ALIGN_CENTER);
  g_signal_connect(done_btn, "clicked", G_CALLBACK(on_compose_done_btn), d);

  GtkWidget *save_btn = gtk_button_new();
  gtk_widget_set_name(save_btn, "compose-save-now");
  gtk_widget_add_css_class(save_btn, "sg-compose-send-trailing");
  gtk_widget_set_focus_on_click(save_btn, FALSE);
  gtk_widget_set_valign(save_btn, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text(save_btn, "立即保存草稿 (Ctrl+S)");
  gtk_button_set_child(GTK_BUTTON(save_btn), sg_icon_widget_new(SG_ICON_CHEVRON_DOWN, 14));
  g_signal_connect(save_btn, "clicked", G_CALLBACK(on_compose_save_now_btn), d);

  gtk_box_append(GTK_BOX(send_grp), done_btn);
  gtk_box_append(GTK_BOX(send_grp), save_btn);
  gtk_box_append(GTK_BOX(bot_bar), send_grp);

  GtkWidget *tsw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(tsw), GTK_POLICY_AUTOMATIC, GTK_POLICY_NEVER);
  gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(tsw), FALSE);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(tsw), TRUE);
  gtk_widget_set_hexpand(tsw, TRUE);
  gtk_widget_set_valign(tsw, GTK_ALIGN_CENTER);

  GtkWidget *tool_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(tool_row, GTK_ALIGN_CENTER);
  d->fmt_toggle_btn = make_toolbar_btn("tb-format-toggle", SG_ICON_FORMAT_AA,
                                       "显示/隐藏格式选项", G_CALLBACK(on_compose_fmt_toggle), d);
  gtk_widget_add_css_class(d->fmt_toggle_btn, "active");
  gtk_box_append(GTK_BOX(tool_row), d->fmt_toggle_btn);

  d->fmt_revealer = gtk_revealer_new();
  gtk_revealer_set_transition_type(GTK_REVEALER(d->fmt_revealer),
                                   GTK_REVEALER_TRANSITION_TYPE_SLIDE_RIGHT);
  gtk_revealer_set_transition_duration(GTK_REVEALER(d->fmt_revealer), 160);
  gtk_revealer_set_reveal_child(GTK_REVEALER(d->fmt_revealer), TRUE);

  GtkWidget *fmt_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(fmt_box, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(fmt_box), compose_vsep_new());
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-bold", SG_ICON_BOLD, "加粗", G_CALLBACK(on_md_bold), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-italic", SG_ICON_ITALIC, "斜体", G_CALLBACK(on_md_italic), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-h2", SG_ICON_HEADING, "二级标题", G_CALLBACK(on_md_h2), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-quote", SG_ICON_QUOTE, "引用块", G_CALLBACK(on_md_quote), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-ul", SG_ICON_LIST_BULLET, "无序列表", G_CALLBACK(on_md_ul), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-ol", SG_ICON_LIST_NUMBERED, "有序列表", G_CALLBACK(on_md_ol), d));
  gtk_box_append(GTK_BOX(fmt_box), make_toolbar_btn("tb-math", SG_ICON_MATH, "LaTeX 公式块", G_CALLBACK(on_md_math), d));
  gtk_revealer_set_child(GTK_REVEALER(d->fmt_revealer), fmt_box);
  gtk_box_append(GTK_BOX(tool_row), d->fmt_revealer);

  gtk_box_append(GTK_BOX(tool_row), compose_vsep_new());
  gtk_box_append(GTK_BOX(tool_row), make_toolbar_btn("tb-link", SG_ICON_LINK, "插入链接", G_CALLBACK(on_md_link), d));
  gtk_box_append(GTK_BOX(tool_row), make_toolbar_btn("tb-image", SG_ICON_IMPORT_IMAGE, "插入本地图片", G_CALLBACK(on_md_import_image), d));
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(tsw), tool_row);
  gtk_box_append(GTK_BOX(bot_bar), tsw);

  GtkWidget *del_btn = make_toolbar_btn("compose-delete", SG_ICON_TRASH,
                                        "移入回收站 / 舍弃草稿", G_CALLBACK(on_compose_trash_btn), d);
  gtk_widget_add_css_class(del_btn, "danger");
  gtk_box_append(GTK_BOX(bot_bar), del_btn);

  gtk_box_append(GTK_BOX(sheet), bot_bar);
  gtk_box_append(GTK_BOX(card), sheet);

  sg_diary_entry_data_free(&parsed);
  push_modal_frame(host, card, 840, 640, on_compose_close, on_compose_key, d, false);
}

/* ==================== 5. Settings Modal ==================== */
typedef struct SettingsData {
  SgDialogHost *host;
  GtkWidget *dir_lbl;
  GtkWidget *dark_switch;
  GtkWidget *nav_switch;
  GtkWidget *zoom_scale;
  GtkWidget *zoom_val_lbl;
  GtkWidget *trans_scale;
  GtkWidget *trans_val_lbl;
  GtkWidget *store_dropdown;
  GtkWidget *keyring_lbl;
  GtkWidget *amap_entry;
  GtkWidget *amap_status_lbl;
} SettingsData;

static const char *STORE_OPTIONS[] = {"auto", "gnome-libsecret", "kwallet6", "kwallet5", NULL};

static void apply_patch_and_sync(SettingsData *d, const SgConfigPatch *patch) {
  SgPublicConfig pub = {0};
  SgError err = {0};
  if (sg_backend_update_config(sg_app_window_get_backend(d->host->app_win), patch, &pub, &err)) {
    sg_app_window_apply_config_update(d->host->app_win, &pub);
    sg_public_config_free(&pub);
  } else {
    sg_app_window_show_snackbar(d->host->app_win, err.message[0] ? err.message : "保存配置失败");
  }
}

static void on_set_dark_toggled(GObject *obj, GParamSpec *pspec, gpointer ud) {
  (void)pspec;
  SettingsData *d = ud;
  SgConfigPatch patch = {.has_dark_mode = true,
                         .dark_mode = gtk_switch_get_active(GTK_SWITCH(obj))};
  apply_patch_and_sync(d, &patch);
}

static void on_set_nav_toggled(GObject *obj, GParamSpec *pspec, gpointer ud) {
  (void)pspec;
  SettingsData *d = ud;
  SgConfigPatch patch = {.has_show_navigator = true,
                         .show_navigator = gtk_switch_get_active(GTK_SWITCH(obj))};
  apply_patch_and_sync(d, &patch);
}

static void on_zoom_changed(GtkRange *r, gpointer ud) {
  SettingsData *d = ud;
  int v = ((int)llround(gtk_range_get_value(r)) / 5) * 5;
  char txt[16];
  snprintf(txt, sizeof(txt), "%d%%", v);
  gtk_label_set_text(GTK_LABEL(d->zoom_val_lbl), txt);
  SgConfigPatch patch = {.has_zoom = true, .zoom = v};
  apply_patch_and_sync(d, &patch);
}

static void on_trans_changed(GtkRange *r, gpointer ud) {
  SettingsData *d = ud;
  int v = ((int)llround(gtk_range_get_value(r)) / 5) * 5;
  char txt[16];
  snprintf(txt, sizeof(txt), "%d%%", v);
  gtk_label_set_text(GTK_LABEL(d->trans_val_lbl), txt);
  SgConfigPatch patch = {.has_background_transparency = true, .background_transparency = v};
  apply_patch_and_sync(d, &patch);
}

static void on_store_selected(GObject *obj, GParamSpec *pspec, gpointer ud) {
  (void)pspec;
  SettingsData *d = ud;
  guint idx = gtk_drop_down_get_selected(GTK_DROP_DOWN(obj));
  if (idx < 4) {
    SgConfigPatch patch = {.has_password_store = true, .password_store = STORE_OPTIONS[idx]};
    apply_patch_and_sync(d, &patch);
    sg_app_window_show_snackbar(d->host->app_win, "密钥后端已更新，部分系统凭据后端将在重启后生效");
  }
}

static void on_save_amap_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SettingsData *d = ud;
  const char *key = gtk_editable_get_text(GTK_EDITABLE(d->amap_entry));
  SgConfigPatch patch = {.has_amap_key = true, .amap_key = key ? key : ""};
  apply_patch_and_sync(d, &patch);
  gtk_editable_set_text(GTK_EDITABLE(d->amap_entry), "");
  SgPublicConfig pub = sg_app_window_get_config(d->host->app_win);
  gtk_label_set_text(GTK_LABEL(d->amap_status_lbl),
                     pub.amap_key_configured ? "当前已配置高德 Web 服务 Key（加密存储）" : "未配置高德 Key");
  sg_public_config_free(&pub);
  sg_app_window_show_snackbar(d->host->app_win, "高德 API Key 配置已更新");
}

static void on_clear_amap_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SettingsData *d = ud;
  SgConfigPatch patch = {.has_amap_key = true, .amap_key = ""};
  apply_patch_and_sync(d, &patch);
  gtk_label_set_text(GTK_LABEL(d->amap_status_lbl), "未配置高德 Key");
  sg_app_window_show_snackbar(d->host->app_win, "已清除本地保存的高德 API Key");
}

static void on_set_choose_dir(GtkButton *b, gpointer ud) {
  (void)b;
  SettingsData *d = ud;
  SgDialogHost *host = d->host;
  pop_top_frame(host);
  sg_app_window_choose_directory(host->app_win);
}

static void on_set_open_mig(GtkButton *b, gpointer ud) {
  (void)b;
  SettingsData *d = ud;
  SgDialogHost *host = d->host;
  pop_top_frame(host);
  sg_app_window_open_location_migration(host->app_win);
}

void sg_dialogs_open_settings(SgDialogHost *host) {
  if (!host) return;
  SettingsData *d = g_new0(SettingsData, 1);
  d->host = host;

  SgPublicConfig pub = sg_app_window_get_config(host->app_win);

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_margin_start(hdr, 22);
  gtk_widget_set_margin_end(hdr, 16);
  gtk_widget_set_margin_top(hdr, 18);
  gtk_widget_set_margin_bottom(hdr, 10);

  GtkWidget *title = gtk_label_new("应用设置");
  gtk_widget_add_css_class(title, "sg-view-title");
  gtk_widget_set_hexpand(title, TRUE);
  gtk_widget_set_halign(title, GTK_ALIGN_START);
  gtk_widget_set_valign(title, GTK_ALIGN_CENTER);
  GtkWidget *close_btn = gtk_button_new();
  gtk_widget_set_name(close_btn, "settings-close");
  gtk_widget_add_css_class(close_btn, "sg-icon-btn");
  gtk_widget_set_valign(close_btn, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(close_btn), sg_icon_widget_new(SG_ICON_CLOSE, 16));
  g_signal_connect(close_btn, "clicked", G_CALLBACK(on_close_top_btn), host);
  gtk_box_append(GTK_BOX(hdr), title);
  gtk_box_append(GTK_BOX(hdr), close_btn);
  gtk_box_append(GTK_BOX(card), hdr);

  GtkWidget *sw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(sw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(sw, TRUE);

  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
  gtk_widget_set_margin_start(box, 22);
  gtk_widget_set_margin_end(box, 22);
  gtk_widget_set_margin_bottom(box, 22);

  /* Directory card */
  GtkWidget *sec_dir = gtk_label_new("日记存储");
  gtk_widget_add_css_class(sec_dir, "sg-section-kicker");
  gtk_widget_set_halign(sec_dir, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(box), sec_dir);

  GtkWidget *dir_card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(dir_card, "sg-card-low");
  d->dir_lbl = gtk_label_new(pub.directory_path && pub.directory_path[0] ? pub.directory_path : "未选择目录");
  gtk_widget_set_hexpand(d->dir_lbl, TRUE);
  gtk_label_set_xalign(GTK_LABEL(d->dir_lbl), 0.0f);
  gtk_label_set_ellipsize(GTK_LABEL(d->dir_lbl), PANGO_ELLIPSIZE_MIDDLE);
  GtkWidget *chg_dir = gtk_button_new_with_label("切换目录");
  gtk_widget_add_css_class(chg_dir, "sg-tonal-btn");
  gtk_widget_set_valign(chg_dir, GTK_ALIGN_CENTER);
  g_signal_connect(chg_dir, "clicked", G_CALLBACK(on_set_choose_dir), d);
  gtk_box_append(GTK_BOX(dir_card), d->dir_lbl);
  gtk_box_append(GTK_BOX(dir_card), chg_dir);
  gtk_box_append(GTK_BOX(box), dir_card);

  /* Appearance toggles */
  GtkWidget *sec_app = gtk_label_new("外观与动效");
  gtk_widget_add_css_class(sec_app, "sg-section-kicker");
  gtk_widget_set_halign(sec_app, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(box), sec_app);

  GtkWidget *app_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_add_css_class(app_card, "sg-card-low");

  GtkWidget *r1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *dl = gtk_label_new("深色模式");
  gtk_widget_set_hexpand(dl, TRUE);
  gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
  d->dark_switch = gtk_switch_new();
  gtk_widget_set_name(d->dark_switch, "settings-dark-switch");
  gtk_switch_set_active(GTK_SWITCH(d->dark_switch), pub.dark_mode);
  g_signal_connect(d->dark_switch, "notify::active", G_CALLBACK(on_set_dark_toggled), d);
  gtk_box_append(GTK_BOX(r1), dl);
  gtk_box_append(GTK_BOX(r1), d->dark_switch);
  gtk_box_append(GTK_BOX(app_card), r1);

  GtkWidget *r2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *nl = gtk_label_new("显示右侧时间轴快速导航栏");
  gtk_widget_set_hexpand(nl, TRUE);
  gtk_label_set_xalign(GTK_LABEL(nl), 0.0f);
  d->nav_switch = gtk_switch_new();
  gtk_widget_set_name(d->nav_switch, "settings-nav-switch");
  gtk_switch_set_active(GTK_SWITCH(d->nav_switch), pub.show_navigator);
  g_signal_connect(d->nav_switch, "notify::active", G_CALLBACK(on_set_nav_toggled), d);
  gtk_box_append(GTK_BOX(r2), nl);
  gtk_box_append(GTK_BOX(r2), d->nav_switch);
  gtk_box_append(GTK_BOX(app_card), r2);

  GtkWidget *r3 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_box_append(GTK_BOX(r3), gtk_label_new("界面缩放"));
  d->zoom_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 80, 150, 5);
  gtk_widget_set_name(d->zoom_scale, "settings-zoom-scale");
  gtk_range_set_value(GTK_RANGE(d->zoom_scale), pub.zoom);
  gtk_widget_set_hexpand(d->zoom_scale, TRUE);
  char zt[16];
  snprintf(zt, sizeof(zt), "%d%%", pub.zoom);
  d->zoom_val_lbl = gtk_label_new(zt);
  g_signal_connect(d->zoom_scale, "value-changed", G_CALLBACK(on_zoom_changed), d);
  gtk_box_append(GTK_BOX(r3), d->zoom_scale);
  gtk_box_append(GTK_BOX(r3), d->zoom_val_lbl);
  gtk_box_append(GTK_BOX(app_card), r3);

  GtkWidget *r4 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_box_append(GTK_BOX(r4), gtk_label_new("背景透明度（Wayland 模糊）"));
  d->trans_scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 100, 5);
  gtk_widget_set_name(d->trans_scale, "settings-trans-scale");
  gtk_range_set_value(GTK_RANGE(d->trans_scale), pub.background_transparency);
  gtk_widget_set_hexpand(d->trans_scale, TRUE);
  char tt[16];
  snprintf(tt, sizeof(tt), "%d%%", pub.background_transparency);
  d->trans_val_lbl = gtk_label_new(tt);
  g_signal_connect(d->trans_scale, "value-changed", G_CALLBACK(on_trans_changed), d);
  gtk_box_append(GTK_BOX(r4), d->trans_scale);
  gtk_box_append(GTK_BOX(r4), d->trans_val_lbl);
  gtk_box_append(GTK_BOX(app_card), r4);
  gtk_box_append(GTK_BOX(box), app_card);

  /* Keyring + AMap API Key */
  GtkWidget *sec_loc = gtk_label_new("安全凭据与地点服务");
  gtk_widget_add_css_class(sec_loc, "sg-section-kicker");
  gtk_widget_set_halign(sec_loc, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(box), sec_loc);

  GtkWidget *loc_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_widget_add_css_class(loc_card, "sg-card-low");
  GtkWidget *r5 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *sl = gtk_label_new("系统密钥保管库后端");
  gtk_widget_set_hexpand(sl, TRUE);
  gtk_label_set_xalign(GTK_LABEL(sl), 0.0f);
  d->store_dropdown = gtk_drop_down_new_from_strings(STORE_OPTIONS);
  for (guint i = 0; i < 4; i++) {
    if (strcmp(pub.password_store, STORE_OPTIONS[i]) == 0) {
      gtk_drop_down_set_selected(GTK_DROP_DOWN(d->store_dropdown), i);
      break;
    }
  }
  g_signal_connect(d->store_dropdown, "notify::selected", G_CALLBACK(on_store_selected), d);
  gtk_box_append(GTK_BOX(r5), sl);
  gtk_box_append(GTK_BOX(r5), d->store_dropdown);
  gtk_box_append(GTK_BOX(loc_card), r5);

  char *kr_txt = g_strdup_printf("当前活动后端：%s（%s）",
                                 pub.keyring_backend[0] ? pub.keyring_backend : "unknown",
                                 pub.keyring_available ? "可用" : "不可用");
  d->keyring_lbl = gtk_label_new(kr_txt);
  gtk_widget_add_css_class(d->keyring_lbl, "sg-muted");
  gtk_widget_set_halign(d->keyring_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(loc_card), d->keyring_lbl);
  g_free(kr_txt);

  d->amap_status_lbl = gtk_label_new(
    pub.amap_key_configured ? "当前已配置高德 Web 服务 Key" : "未配置高德 Key");
  gtk_widget_add_css_class(d->amap_status_lbl, "sg-muted");
  gtk_widget_set_halign(d->amap_status_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(loc_card), d->amap_status_lbl);

  GtkWidget *r6 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  d->amap_entry = gtk_password_entry_new();
  gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(d->amap_entry), TRUE);
  g_object_set(d->amap_entry, "placeholder-text", "输入新的高德 Web 服务 API Key", NULL);
  gtk_widget_set_hexpand(d->amap_entry, TRUE);
  GtkWidget *save_k = gtk_button_new_with_label("保存 Key");
  gtk_widget_add_css_class(save_k, "sg-primary-btn");
  gtk_widget_set_valign(save_k, GTK_ALIGN_CENTER);
  g_signal_connect(save_k, "clicked", G_CALLBACK(on_save_amap_clicked), d);
  GtkWidget *clr_k = gtk_button_new_with_label("清除");
  gtk_widget_add_css_class(clr_k, "sg-danger-text-btn");
  gtk_widget_set_valign(clr_k, GTK_ALIGN_CENTER);
  g_signal_connect(clr_k, "clicked", G_CALLBACK(on_clear_amap_clicked), d);
  gtk_box_append(GTK_BOX(r6), d->amap_entry);
  gtk_box_append(GTK_BOX(r6), save_k);
  gtk_box_append(GTK_BOX(r6), clr_k);
  gtk_box_append(GTK_BOX(loc_card), r6);

  GtkWidget *mig_btn = gtk_button_new_with_label("打开旧日记地点批量迁移工具");
  gtk_widget_add_css_class(mig_btn, "sg-tonal-btn");
  gtk_widget_set_halign(mig_btn, GTK_ALIGN_START);
  g_signal_connect(mig_btn, "clicked", G_CALLBACK(on_set_open_mig), d);
  gtk_box_append(GTK_BOX(loc_card), mig_btn);

  gtk_box_append(GTK_BOX(box), loc_card);

  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(sw), box);
  gtk_box_append(GTK_BOX(card), sw);

  sg_public_config_free(&pub);
  push_modal_frame(host, card, 560, 560, g_free, NULL, d, false);
}

/* ==================== 6. Image Preview Lightbox ==================== */
typedef struct PreviewData {
  SgDialogHost *host;
  char date[11];
  SgMdImage *images;
  size_t count;
  size_t index;
  bool alive;
  GCancellable *cancel;
  GdkTexture *tex;

  double scale;
  double pan_x;
  double pan_y;
  double drag_origin_px;
  double drag_origin_py;
  double cursor_x;
  double cursor_y;

  GtkWidget *title_lbl;
  GtkWidget *canvas;
} PreviewData;

static cairo_surface_t *texture_to_cairo_surface(GdkTexture *tex) {
  int w = gdk_texture_get_width(tex);
  int h = gdk_texture_get_height(tex);
  if (w <= 0 || h <= 0) return NULL;
  size_t stride = (size_t)w * 4;
  uint8_t *buf = malloc(stride * (size_t)h);
  if (!buf) return NULL;
  GdkTextureDownloader *dl = gdk_texture_downloader_new(tex);
  gdk_texture_downloader_set_format(dl, GDK_MEMORY_B8G8R8A8_PREMULTIPLIED);
  gdk_texture_downloader_download_into(dl, buf, stride);
  gdk_texture_downloader_free(dl);

  cairo_surface_t *surf = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, w, h);
  unsigned char *dst = cairo_image_surface_get_data(surf);
  int dstride = cairo_image_surface_get_stride(surf);
  for (int y = 0; y < h; y++) {
    memcpy(dst + y * dstride, buf + (size_t)y * stride, stride);
  }
  cairo_surface_mark_dirty(surf);
  free(buf);
  return surf;
}

static void load_preview_image(PreviewData *d);

static void draw_preview_fast(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer ud) {
  (void)area;
  PreviewData *d = ud;
  cairo_surface_t *surf = g_object_get_data(G_OBJECT(d->canvas), "sg-surf");
  if (!surf) return;
  int iw = cairo_image_surface_get_width(surf);
  int ih = cairo_image_surface_get_height(surf);
  if (iw <= 0 || ih <= 0) return;

  double fit = fmin((double)(w - 48) / (double)iw, (double)(h - 48) / (double)ih);
  if (fit <= 0.01) fit = 1.0;
  double s = fit * d->scale;
  double dw = iw * s;
  double dh = ih * s;
  double ox = ((double)w - dw) * 0.5 + d->pan_x;
  double oy = ((double)h - dh) * 0.5 + d->pan_y;

  cairo_save(cr);
  cairo_translate(cr, ox, oy);
  cairo_scale(cr, s, s);
  cairo_set_source_surface(cr, surf, 0, 0);
  cairo_paint(cr);
  cairo_restore(cr);
}

static void on_preview_tex_loaded(GdkTexture *tex, const SgError *err, gpointer ud) {
  (void)err;
  PreviewData *d = ud;
  if (!d || !d->alive) return;
  if (tex) {
    if (d->tex) g_object_unref(d->tex);
    d->tex = g_object_ref(tex);
    cairo_surface_t *surf = texture_to_cairo_surface(tex);
    g_object_set_data_full(G_OBJECT(d->canvas), "sg-surf", surf,
                           (GDestroyNotify)cairo_surface_destroy);
    gtk_widget_queue_draw(d->canvas);
  } else {
    sg_app_window_show_snackbar(d->host->app_win, "加载图片失败");
  }
}

static void load_preview_image(PreviewData *d) {
  if (!d || !d->alive || d->count == 0) return;
  d->index = sg_wrapped_index((long)d->index, d->count);
  d->scale = 1.0;
  d->pan_x = 0.0;
  d->pan_y = 0.0;
  g_object_set_data(G_OBJECT(d->canvas), "sg-surf", NULL);
  if (d->cancel) {
    g_cancellable_cancel(d->cancel);
    g_object_unref(d->cancel);
  }
  d->cancel = g_cancellable_new();

  char *title = g_strdup_printf("%s · 图片 %zu / %zu  (%s)",
                                d->date, d->index + 1, d->count,
                                d->images[d->index].source ? d->images[d->index].source : "");
  gtk_label_set_text(GTK_LABEL(d->title_lbl), title);
  g_free(title);

  const char *root = sg_app_window_get_directory(d->host->app_win);
  if (root && d->images[d->index].source) {
    sg_image_loader_load_async(sg_app_window_get_image_loader(d->host->app_win),
                               root, d->date, d->images[d->index].source, 0,
                               d->cancel, on_preview_tex_loaded, d);
  }
}

static void on_preview_motion(GtkEventControllerMotion *m, double x, double y, gpointer ud) {
  (void)m;
  PreviewData *d = ud;
  d->cursor_x = x;
  d->cursor_y = y;
}

static gboolean on_preview_scroll(GtkEventControllerScroll *s, double dx, double dy, gpointer ud) {
  (void)s;
  (void)dx;
  PreviewData *d = ud;
  double old_s = d->scale;
  double factor = (dy < 0) ? 1.15 : (1.0 / 1.15);
  double new_s = old_s * factor;
  if (new_s < 0.25) new_s = 0.25;
  if (new_s > 6.0) new_s = 6.0;
  double cw = (double)gtk_widget_get_width(d->canvas);
  double ch = (double)gtk_widget_get_height(d->canvas);
  double cx = d->cursor_x - cw * 0.5;
  double cy = d->cursor_y - ch * 0.5;
  double ratio = new_s / old_s;
  d->pan_x = cx - (cx - d->pan_x) * ratio;
  d->pan_y = cy - (cy - d->pan_y) * ratio;
  d->scale = new_s;
  gtk_widget_queue_draw(d->canvas);
  return TRUE;
}

static void on_preview_drag_begin(GtkGestureDrag *g, double sx, double sy, gpointer ud) {
  (void)g;
  (void)sx;
  (void)sy;
  PreviewData *d = ud;
  d->drag_origin_px = d->pan_x;
  d->drag_origin_py = d->pan_y;
}

static void on_preview_drag_update(GtkGestureDrag *g, double ox, double oy, gpointer ud) {
  (void)g;
  PreviewData *d = ud;
  d->pan_x = d->drag_origin_px + ox;
  d->pan_y = d->drag_origin_py + oy;
  gtk_widget_queue_draw(d->canvas);
}

static void on_prev_img(GtkButton *b, gpointer ud) {
  (void)b;
  PreviewData *d = ud;
  d->index = sg_wrapped_index((long)d->index - 1, d->count);
  load_preview_image(d);
}
static void on_next_img(GtkButton *b, gpointer ud) {
  (void)b;
  PreviewData *d = ud;
  d->index = sg_wrapped_index((long)d->index + 1, d->count);
  load_preview_image(d);
}
static void on_reset_zoom_img(GtkButton *b, gpointer ud) {
  (void)b;
  PreviewData *d = ud;
  d->scale = 1.0;
  d->pan_x = 0.0;
  d->pan_y = 0.0;
  gtk_widget_queue_draw(d->canvas);
}

static gboolean on_preview_key(gpointer ud, guint keyval, GdkModifierType state) {
  (void)state;
  PreviewData *d = ud;
  if (keyval == GDK_KEY_Left) {
    on_prev_img(NULL, d);
    return TRUE;
  }
  if (keyval == GDK_KEY_Right) {
    on_next_img(NULL, d);
    return TRUE;
  }
  return FALSE;
}

static void on_preview_close(gpointer p) {
  PreviewData *d = p;
  d->alive = false;
  if (d->cancel) {
    g_cancellable_cancel(d->cancel);
    g_object_unref(d->cancel);
  }
  if (d->tex) g_object_unref(d->tex);
  sg_md_image_list_free(d->images, d->count);
  g_free(d);
}

void sg_dialogs_open_image_preview(SgDialogHost *host, const char *date, size_t initial_index) {
  const SgUiEntry *e = sg_app_window_find_entry(host->app_win, date);
  if (!e || !e->loaded || e->parsed.image_count == 0) return;

  PreviewData *d = g_new0(PreviewData, 1);
  d->host = host;
  snprintf(d->date, sizeof(d->date), "%s", date);
  d->count = e->parsed.image_count;
  d->images = calloc(d->count, sizeof(SgMdImage));
  for (size_t i = 0; i < d->count; i++) {
    d->images[i].source = sg_strdup(e->parsed.images[i].source);
    d->images[i].alt = sg_strdup(e->parsed.images[i].alt);
  }
  d->index = initial_index < d->count ? initial_index : 0;
  d->alive = true;
  d->scale = 1.0;

  GtkWidget *stage = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  GtkWidget *top = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_set_margin_start(top, 20);
  gtk_widget_set_margin_end(top, 20);
  gtk_widget_set_margin_top(top, 14);
  gtk_widget_set_margin_bottom(top, 10);

  d->title_lbl = gtk_label_new("");
  gtk_widget_set_hexpand(d->title_lbl, TRUE);
  gtk_widget_set_halign(d->title_lbl, GTK_ALIGN_START);
  gtk_widget_set_valign(d->title_lbl, GTK_ALIGN_CENTER);

  GtkWidget *prev = gtk_button_new();
  gtk_widget_set_name(prev, "lightbox-prev");
  gtk_widget_add_css_class(prev, "sg-icon-btn");
  gtk_button_set_child(GTK_BUTTON(prev), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 18));
  g_signal_connect(prev, "clicked", G_CALLBACK(on_prev_img), d);

  GtkWidget *next = gtk_button_new();
  gtk_widget_set_name(next, "lightbox-next");
  gtk_widget_add_css_class(next, "sg-icon-btn");
  gtk_button_set_child(GTK_BUTTON(next), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 18));
  g_signal_connect(next, "clicked", G_CALLBACK(on_next_img), d);

  GtkWidget *reset_b = gtk_button_new_with_label("适应窗口");
  gtk_widget_set_name(reset_b, "lightbox-reset");
  gtk_widget_add_css_class(reset_b, "sg-text-btn");
  gtk_widget_set_valign(reset_b, GTK_ALIGN_CENTER);
  g_signal_connect(reset_b, "clicked", G_CALLBACK(on_reset_zoom_img), d);

  GtkWidget *close_b = gtk_button_new();
  gtk_widget_set_name(close_b, "lightbox-close");
  gtk_widget_add_css_class(close_b, "sg-icon-btn");
  gtk_widget_set_valign(close_b, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(close_b), sg_icon_widget_new(SG_ICON_CLOSE, 18));
  g_signal_connect(close_b, "clicked", G_CALLBACK(on_close_top_btn), host);

  GtkWidget *lb_nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(lb_nav, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(lb_nav), prev);
  gtk_box_append(GTK_BOX(lb_nav), next);

  gtk_box_append(GTK_BOX(top), d->title_lbl);
  gtk_box_append(GTK_BOX(top), lb_nav);
  gtk_box_append(GTK_BOX(top), reset_b);
  gtk_box_append(GTK_BOX(top), close_b);
  gtk_box_append(GTK_BOX(stage), top);

  d->canvas = gtk_drawing_area_new();
  gtk_widget_set_name(d->canvas, "lightbox-canvas");
  gtk_widget_set_can_focus(d->canvas, TRUE);
  gtk_widget_set_hexpand(d->canvas, TRUE);
  gtk_widget_set_vexpand(d->canvas, TRUE);
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(d->canvas), draw_preview_fast, d, NULL);

  GtkEventController *mot = gtk_event_controller_motion_new();
  g_signal_connect(mot, "motion", G_CALLBACK(on_preview_motion), d);
  gtk_widget_add_controller(d->canvas, mot);

  GtkEventController *scr = gtk_event_controller_scroll_new(GTK_EVENT_CONTROLLER_SCROLL_VERTICAL);
  g_signal_connect(scr, "scroll", G_CALLBACK(on_preview_scroll), d);
  gtk_widget_add_controller(d->canvas, scr);

  GtkGesture *drag = gtk_gesture_drag_new();
  g_signal_connect(drag, "drag-begin", G_CALLBACK(on_preview_drag_begin), d);
  g_signal_connect(drag, "drag-update", G_CALLBACK(on_preview_drag_update), d);
  gtk_widget_add_controller(d->canvas, GTK_EVENT_CONTROLLER(drag));

  gtk_box_append(GTK_BOX(stage), d->canvas);
  push_modal_frame(host, stage, 0, 0, on_preview_close, on_preview_key, d, true);
  gtk_widget_grab_focus(d->canvas);
  load_preview_image(d);
}

/* ==================== 7. Location Static Map Modal ==================== */
typedef struct MapData {
  SgDialogHost *host;
  SgLocationMapPoint *points;
  size_t total_points;
  size_t page;
  size_t total_pages;
  bool alive;
  SgCancelToken *cancel;
  GtkWidget *page_lbl;
  GtkWidget *pic;
  GtkWidget *status_lbl;
  GtkWidget *legend_box;
} MapData;

static void map_load_page(MapData *d);

static void on_map_prev(GtkButton *b, gpointer ud) {
  (void)b;
  MapData *d = ud;
  if (d->page > 0) { d->page--; map_load_page(d); }
}
static void on_map_next(GtkButton *b, gpointer ud) {
  (void)b;
  MapData *d = ud;
  if (d->page + 1 < d->total_pages) { d->page++; map_load_page(d); }
}

typedef struct MapTaskIn {
  SgBackend *backend;
  SgMapPoint pts[SG_MAX_STATIC_MAP_POINTS];
  size_t count;
  SgCancelToken *cancel;
} MapTaskIn;

static void map_task_in_free(gpointer p) {
  MapTaskIn *in = p;
  if (in->cancel) sg_cancel_token_unref(in->cancel);
  g_free(in);
}

static void map_worker(GTask *task, gpointer src, gpointer td, GCancellable *c) {
  (void)src;
  (void)c;
  MapTaskIn *in = td;
  SgStaticMapResult *res = g_new0(SgStaticMapResult, 1);
  SgError err = {0};
  if (!sg_backend_create_location_map(in->backend, in->pts, in->count, in->cancel, res, &err)) {
    sg_static_map_result_free(res);
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

static void on_map_fetched(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  MapData *d = ud;
  GError *gerr = NULL;
  SgStaticMapResult *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  if (d && d->alive) {
    if (res) {
      SgError derr = {0};
      GdkTexture *tex = sg_image_loader_decode_memory_bytes(res->bytes, res->len,
                                                            res->content_type, 0, &derr);
      if (tex) {
        gtk_picture_set_paintable(GTK_PICTURE(d->pic), GDK_PAINTABLE(tex));
        gtk_label_set_text(GTK_LABEL(d->status_lbl), "");
        g_object_unref(tex);
      } else {
        gtk_label_set_text(GTK_LABEL(d->status_lbl),
                           derr.message[0] ? derr.message : "静态地图解码失败");
      }
      sg_static_map_result_free(res);
      g_free(res);
    } else {
      gtk_label_set_text(GTK_LABEL(d->status_lbl),
                         gerr ? gerr->message : "加载高德静态地图失败（请检查高德 API Key）");
    }
  } else if (res) {
    sg_static_map_result_free(res);
    g_free(res);
  }
  g_clear_error(&gerr);
}

static void map_load_page(MapData *d) {
  if (!d || !d->alive || d->total_points == 0) return;
  if (d->cancel) {
    sg_cancel_token_cancel(d->cancel);
    sg_cancel_token_unref(d->cancel);
  }
  d->cancel = sg_cancel_token_new();

  char *pl = g_strdup_printf("第 %zu / %zu 页", d->page + 1, d->total_pages);
  gtk_label_set_text(GTK_LABEL(d->page_lbl), pl);
  g_free(pl);
  gtk_label_set_text(GTK_LABEL(d->status_lbl), "正在从高德地图获取静态标注图…");

  clear_box_children(d->legend_box);
  size_t start = d->page * SG_MAX_STATIC_MAP_POINTS;
  size_t end = start + SG_MAX_STATIC_MAP_POINTS;
  if (end > d->total_points) end = d->total_points;

  MapTaskIn *in = g_new0(MapTaskIn, 1);
  in->backend = sg_app_window_get_backend(d->host->app_win);
  in->cancel = d->cancel;
  sg_cancel_token_ref(in->cancel);

  for (size_t i = start; i < end; i++) {
    const SgLocationMapPoint *mp = &d->points[i];
    size_t local_idx = i - start;
    in->pts[in->count].longitude = mp->longitude;
    in->pts[in->count].latitude = mp->latitude;
    snprintf(in->pts[in->count].coordinate_system, sizeof(in->pts[in->count].coordinate_system),
             "%s", mp->coordinate_system);
    in->count++;

    char *row_txt = g_strdup_printf("[%c] %s（%d 篇 · %.4f, %.4f）",
                                    (char)('A' + local_idx),
                                    mp->name ? mp->name : "地点",
                                    mp->entry_count, mp->longitude, mp->latitude);
    GtkWidget *rl = gtk_label_new(row_txt);
    gtk_label_set_xalign(GTK_LABEL(rl), 0.0f);
    gtk_label_set_wrap(GTK_LABEL(rl), TRUE);
    gtk_box_append(GTK_BOX(d->legend_box), rl);
    g_free(row_txt);
  }

  GTask *task = g_task_new(NULL, NULL, on_map_fetched, d);
  g_task_set_task_data(task, in, map_task_in_free);
  g_task_run_in_thread(task, map_worker);
  g_object_unref(task);
}

static void on_map_close(gpointer p) {
  MapData *d = p;
  d->alive = false;
  if (d->cancel) {
    sg_cancel_token_cancel(d->cancel);
    sg_cancel_token_unref(d->cancel);
  }
  for (size_t i = 0; i < d->total_points; i++) {
    free(d->points[i].name);
    sg_string_list_free(&d->points[i].source_names);
    free(d->points[i].address);
    free(d->points[i].district);
  }
  free(d->points);
  g_free(d);
}

void sg_dialogs_open_location_map(SgDialogHost *host, const SgAnalysisInsights *insights) {
  if (!host || !insights || insights->locations.map_point_count == 0) return;

  MapData *d = g_new0(MapData, 1);
  d->host = host;
  d->alive = true;
  d->total_points = insights->locations.map_point_count;
  d->total_pages = (d->total_points + SG_MAX_STATIC_MAP_POINTS - 1) / SG_MAX_STATIC_MAP_POINTS;
  d->points = calloc(d->total_points, sizeof(SgLocationMapPoint));
  for (size_t i = 0; i < d->total_points; i++) {
    const SgLocationMapPoint *s = &insights->locations.map_points[i];
    d->points[i].name = sg_strdup(s->name);
    sg_string_list_init(&d->points[i].source_names);
    d->points[i].address = sg_strdup(s->address);
    d->points[i].district = sg_strdup(s->district);
    d->points[i].longitude = s->longitude;
    d->points[i].latitude = s->latitude;
    snprintf(d->points[i].coordinate_system, sizeof(d->points[i].coordinate_system),
             "%s", s->coordinate_system);
    d->points[i].entry_count = s->entry_count;
  }

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_add_css_class(card, "sg-modal-padded");

  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *t = gtk_label_new("足迹静态地图");
  gtk_widget_add_css_class(t, "sg-view-title");
  gtk_widget_set_hexpand(t, TRUE);
  gtk_widget_set_halign(t, GTK_ALIGN_START);
  gtk_widget_set_valign(t, GTK_ALIGN_CENTER);

  GtkWidget *pb = gtk_button_new();
  gtk_widget_set_name(pb, "map-prev");
  gtk_widget_add_css_class(pb, "sg-icon-btn");
  gtk_widget_add_css_class(pb, "sg-btn-group-start");
  gtk_button_set_child(GTK_BUTTON(pb), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 16));
  g_signal_connect(pb, "clicked", G_CALLBACK(on_map_prev), d);
  d->page_lbl = gtk_label_new("");
  gtk_widget_add_css_class(d->page_lbl, "sg-count-pill");
  gtk_widget_set_valign(d->page_lbl, GTK_ALIGN_CENTER);
  GtkWidget *nb = gtk_button_new();
  gtk_widget_set_name(nb, "map-next");
  gtk_widget_add_css_class(nb, "sg-icon-btn");
  gtk_widget_add_css_class(nb, "sg-btn-group-end");
  gtk_button_set_child(GTK_BUTTON(nb), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 16));
  g_signal_connect(nb, "clicked", G_CALLBACK(on_map_next), d);
  GtkWidget *cb = gtk_button_new();
  gtk_widget_set_name(cb, "map-close");
  gtk_widget_add_css_class(cb, "sg-icon-btn");
  gtk_widget_set_valign(cb, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(cb), sg_icon_widget_new(SG_ICON_CLOSE, 16));
  g_signal_connect(cb, "clicked", G_CALLBACK(on_close_top_btn), host);

  GtkWidget *map_nav = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(map_nav, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(map_nav), pb);
  gtk_box_append(GTK_BOX(map_nav), nb);

  gtk_box_append(GTK_BOX(hdr), t);
  gtk_box_append(GTK_BOX(hdr), d->page_lbl);
  gtk_box_append(GTK_BOX(hdr), map_nav);
  gtk_box_append(GTK_BOX(hdr), cb);
  gtk_box_append(GTK_BOX(card), hdr);

  d->status_lbl = gtk_label_new("");
  gtk_widget_add_css_class(d->status_lbl, "sg-muted");
  gtk_widget_set_halign(d->status_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), d->status_lbl);

  GtkWidget *body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
  gtk_widget_set_vexpand(body, TRUE);
  d->pic = gtk_picture_new();
  gtk_picture_set_content_fit(GTK_PICTURE(d->pic), GTK_CONTENT_FIT_CONTAIN);
  gtk_widget_set_size_request(d->pic, 520, 380);
  gtk_widget_set_hexpand(d->pic, TRUE);
  gtk_box_append(GTK_BOX(body), d->pic);

  GtkWidget *lsw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(lsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_size_request(lsw, 260, -1);
  d->legend_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(lsw), d->legend_box);
  gtk_box_append(GTK_BOX(body), lsw);
  gtk_box_append(GTK_BOX(card), body);

  push_modal_frame(host, card, 860, 540, on_map_close, NULL, d, false);
  map_load_page(d);
}

/* ==================== 8. Location Migration Modal ==================== */
typedef struct MigData {
  SgDialogHost *host;
  bool alive;
  bool has_status;
  SgLocationMigrationStatus status;
  char *selected_source_key;
  char *selected_source_label;

  SgSavedLocation *cands;
  size_t cand_count;
  ssize_t selected_cand;

  GtkWidget *summary_lbl;
  GtkWidget *groups_box;
  GtkWidget *detail_title;
  GtkWidget *query_entry;
  GtkWidget *cand_box;
  GtkWidget *scope_dropdown;
  GtkWidget *undo_btn;
  GtkWidget *reset_skips_btn;
} MigData;

static void mig_reload_status(MigData *d);

static void on_mig_cand_clicked(GtkButton *b, gpointer ud) {
  MigData *d = ud;
  d->selected_cand = (ssize_t)GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "sg-idx"));
  GtkWidget *c = gtk_widget_get_first_child(d->cand_box);
  while (c) {
    gtk_widget_remove_css_class(c, "active");
    c = gtk_widget_get_next_sibling(c);
  }
  gtk_widget_add_css_class(GTK_WIDGET(b), "active");
}

static void on_mig_search_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  MigData *d = ud;
  const char *q = gtk_editable_get_text(GTK_EDITABLE(d->query_entry));
  if (!q || !q[0]) return;

  free(d->cands);
  d->cands = NULL;
  d->cand_count = 0;
  d->selected_cand = -1;
  clear_box_children(d->cand_box);

  SgError err = {0};
  if (sg_backend_search_locations(sg_app_window_get_backend(d->host->app_win),
                                  q, NULL, false, false, NULL,
                                  &d->cands, &d->cand_count, &err) && d->cand_count > 0) {
    size_t n = d->cand_count > 8 ? 8 : d->cand_count;
    for (size_t i = 0; i < n; i++) {
      char *lbl = g_strdup_printf("%s — %s", d->cands[i].display_name, d->cands[i].address);
      GtkWidget *cb = gtk_button_new_with_label(lbl);
      gtk_widget_add_css_class(cb, "sg-suggestion-btn");
      g_object_set_data(G_OBJECT(cb), "sg-idx", GSIZE_TO_POINTER((gsize)i));
      g_signal_connect(cb, "clicked", G_CALLBACK(on_mig_cand_clicked), d);
      gtk_box_append(GTK_BOX(d->cand_box), cb);
      g_free(lbl);
    }
    d->selected_cand = 0;
    GtkWidget *first = gtk_widget_get_first_child(d->cand_box);
    if (first) gtk_widget_add_css_class(first, "active");
  } else {
    GtkWidget *nl = gtk_label_new(err.message[0] ? err.message : "未检索到候选 POI");
    gtk_widget_add_css_class(nl, "sg-muted");
    gtk_box_append(GTK_BOX(d->cand_box), nl);
  }
}

static void on_mig_apply_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  MigData *d = ud;
  if (!d->selected_source_key || d->selected_cand < 0 || (size_t)d->selected_cand >= d->cand_count) {
    sg_app_window_show_snackbar(d->host->app_win, "请先选择待迁移地点分组与高德候选 POI");
    return;
  }
  SgMigrationScope scope = {.type = SG_MIG_SCOPE_ALL};
  SgMigrationApplyResult ares = {0};
  SgError err = {0};
  if (sg_backend_location_migration_apply(sg_app_window_get_backend(d->host->app_win),
                                          d->selected_source_key, &d->cands[d->selected_cand],
                                          &scope, &ares, &err)) {
    if (d->has_status) sg_location_migration_status_free(&d->status);
    d->status = ares.status;
    memset(&ares.status, 0, sizeof(ares.status));
    d->has_status = true;
    sg_migration_run_free(&ares.run);
    sg_app_window_show_snackbar(d->host->app_win, "已应用地点绑定并保存迁移快照");
    sg_app_window_reload_directory(d->host->app_win);
    mig_reload_status(d);
  } else {
    sg_migration_apply_result_free(&ares);
    sg_app_window_show_snackbar(d->host->app_win, err.message[0] ? err.message : "应用迁移失败");
  }
}

static void on_mig_skip_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  MigData *d = ud;
  if (!d->selected_source_key) return;
  SgMigrationScope scope = {.type = SG_MIG_SCOPE_ALL};
  SgLocationMigrationStatus st = {0};
  SgError err = {0};
  if (sg_backend_location_migration_skip(sg_app_window_get_backend(d->host->app_win),
                                         d->selected_source_key, &scope, &st, &err)) {
    sg_location_migration_status_free(&st);
    sg_app_window_show_snackbar(d->host->app_win, "已跳过该地点分组");
    mig_reload_status(d);
  } else {
    sg_app_window_show_snackbar(d->host->app_win, err.message[0] ? err.message : "跳过失败");
  }
}

static void on_mig_undo_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  MigData *d = ud;
  SgMigrationUndoResult ures = {0};
  SgError err = {0};
  if (sg_backend_location_migration_undo(sg_app_window_get_backend(d->host->app_win), &ures, &err)) {
    sg_migration_undo_result_free(&ures);
    sg_app_window_show_snackbar(d->host->app_win, "已撤回最近一次地点迁移");
    sg_app_window_reload_directory(d->host->app_win);
    mig_reload_status(d);
  } else {
    sg_app_window_show_snackbar(d->host->app_win, err.message[0] ? err.message : "撤回失败");
  }
}

static void on_mig_reset_skips_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  MigData *d = ud;
  SgLocationMigrationStatus st = {0};
  SgError err = {0};
  if (sg_backend_location_migration_reset_skips(sg_app_window_get_backend(d->host->app_win),
                                                &st, &err)) {
    sg_location_migration_status_free(&st);
    sg_app_window_show_snackbar(d->host->app_win, "已恢复所有跳过的地点条目");
    mig_reload_status(d);
  }
}

static void on_mig_group_clicked(GtkButton *b, gpointer ud) {
  MigData *d = ud;
  gsize idx = GPOINTER_TO_SIZE(g_object_get_data(G_OBJECT(b), "sg-gidx"));
  if (!d->has_status || idx >= d->status.group_count) return;
  const SgMigrationGroup *g = &d->status.groups[idx];
  free(d->selected_source_key);
  free(d->selected_source_label);
  d->selected_source_key = sg_strdup(g->source_key);
  d->selected_source_label = sg_strdup(g->source_label);

  char *dt = g_strdup_printf("%s（%zu 篇 · %s ~ %s）",
                             g->source_label, g->entry_count, g->first_date, g->last_date);
  gtk_label_set_text(GTK_LABEL(d->detail_title), dt);
  g_free(dt);
  gtk_editable_set_text(GTK_EDITABLE(d->query_entry), g->source_label ? g->source_label : "");
  on_mig_search_clicked(NULL, d);
}

static void mig_reload_status(MigData *d) {
  if (!d || !d->alive) return;
  if (d->has_status) sg_location_migration_status_free(&d->status);
  d->has_status = false;

  SgError err = {0};
  if (!sg_backend_location_migration_status(sg_app_window_get_backend(d->host->app_win),
                                            &d->status, &err)) {
    gtk_label_set_text(GTK_LABEL(d->summary_lbl), err.message[0] ? err.message : "扫描失败");
    return;
  }
  d->has_status = true;

  char *sum = g_strdup_printf("总含地点 %zu · 已确认 %zu · 待处理分组 %zu（%zu 篇） · 已跳过 %zu · 冲突 %zu",
                              d->status.summary.location_entry_count,
                              d->status.summary.confirmed_entry_count,
                              d->status.summary.pending_group_count,
                              d->status.summary.pending_entry_count,
                              d->status.summary.skipped_entry_count,
                              d->status.summary.conflict_entry_count);
  gtk_label_set_text(GTK_LABEL(d->summary_lbl), sum);
  g_free(sum);

  gtk_widget_set_sensitive(d->undo_btn, d->status.has_latest_migration);
  gtk_widget_set_sensitive(d->reset_skips_btn, d->status.summary.skipped_entry_count > 0);

  clear_box_children(d->groups_box);
  if (d->status.group_count == 0) {
    GtkWidget *ok = gtk_label_new("所有地点均已完成地理绑定或跳过！");
    gtk_widget_add_css_class(ok, "sg-muted");
    gtk_box_append(GTK_BOX(d->groups_box), ok);
  } else {
    for (size_t i = 0; i < d->status.group_count; i++) {
      const SgMigrationGroup *g = &d->status.groups[i];
      char *lbl = g_strdup_printf("%s (%zu 篇)", g->source_label, g->entry_count);
      GtkWidget *gb = gtk_button_new_with_label(lbl);
      gtk_widget_add_css_class(gb, "sg-suggestion-btn");
      g_object_set_data(G_OBJECT(gb), "sg-gidx", GSIZE_TO_POINTER((gsize)i));
      g_signal_connect(gb, "clicked", G_CALLBACK(on_mig_group_clicked), d);
      gtk_box_append(GTK_BOX(d->groups_box), gb);
      g_free(lbl);
    }
  }
}

static void on_mig_close(gpointer p) {
  MigData *d = p;
  d->alive = false;
  if (d->has_status) sg_location_migration_status_free(&d->status);
  free(d->selected_source_key);
  free(d->selected_source_label);
  free(d->cands);
  g_free(d);
}

void sg_dialogs_open_location_migration(SgDialogHost *host) {
  if (!host) return;
  MigData *d = g_new0(MigData, 1);
  d->host = host;
  d->alive = true;
  d->selected_cand = -1;

  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 12);
  gtk_widget_add_css_class(card, "sg-modal-padded");

  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *t = gtk_label_new("历史日记地点批量迁移");
  gtk_widget_add_css_class(t, "sg-view-title");
  gtk_widget_set_hexpand(t, TRUE);
  gtk_widget_set_halign(t, GTK_ALIGN_START);
  gtk_widget_set_valign(t, GTK_ALIGN_CENTER);

  d->reset_skips_btn = gtk_button_new_with_label("恢复跳过项");
  gtk_widget_set_name(d->reset_skips_btn, "mig-reset-skips");
  gtk_widget_add_css_class(d->reset_skips_btn, "sg-text-btn");
  gtk_widget_set_valign(d->reset_skips_btn, GTK_ALIGN_CENTER);
  g_signal_connect(d->reset_skips_btn, "clicked", G_CALLBACK(on_mig_reset_skips_clicked), d);

  d->undo_btn = gtk_button_new_with_label("撤回上次迁移");
  gtk_widget_set_name(d->undo_btn, "mig-undo");
  gtk_widget_add_css_class(d->undo_btn, "sg-tonal-btn");
  gtk_widget_set_valign(d->undo_btn, GTK_ALIGN_CENTER);
  g_signal_connect(d->undo_btn, "clicked", G_CALLBACK(on_mig_undo_clicked), d);

  GtkWidget *cb = gtk_button_new();
  gtk_widget_set_name(cb, "mig-close");
  gtk_widget_add_css_class(cb, "sg-icon-btn");
  gtk_widget_set_valign(cb, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(cb), sg_icon_widget_new(SG_ICON_CLOSE, 16));
  g_signal_connect(cb, "clicked", G_CALLBACK(on_close_top_btn), host);

  gtk_box_append(GTK_BOX(hdr), t);
  gtk_box_append(GTK_BOX(hdr), d->reset_skips_btn);
  gtk_box_append(GTK_BOX(hdr), d->undo_btn);
  gtk_box_append(GTK_BOX(hdr), cb);
  gtk_box_append(GTK_BOX(card), hdr);

  d->summary_lbl = gtk_label_new("正在扫描历史日记地点…");
  gtk_widget_add_css_class(d->summary_lbl, "sg-muted");
  gtk_widget_set_halign(d->summary_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), d->summary_lbl);

  GtkWidget *cols = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
  gtk_widget_set_vexpand(cols, TRUE);

  GtkWidget *gsw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(gsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_size_request(gsw, 260, -1);
  d->groups_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(gsw), d->groups_box);
  gtk_box_append(GTK_BOX(cols), gsw);

  GtkWidget *right = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_widget_set_hexpand(right, TRUE);
  d->detail_title = gtk_label_new("请从左侧选择要迁移的旧地点名称分组");
  gtk_widget_add_css_class(d->detail_title, "sg-bubble-weekday");
  gtk_widget_set_halign(d->detail_title, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(right), d->detail_title);

  GtkWidget *srow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  d->query_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(d->query_entry), "搜索高德标准地点");
  gtk_widget_set_hexpand(d->query_entry, TRUE);
  GtkWidget *sbtn = gtk_button_new_with_label("搜索 POI");
  gtk_widget_add_css_class(sbtn, "sg-tonal-btn");
  gtk_widget_set_valign(sbtn, GTK_ALIGN_CENTER);
  g_signal_connect(sbtn, "clicked", G_CALLBACK(on_mig_search_clicked), d);
  gtk_box_append(GTK_BOX(srow), d->query_entry);
  gtk_box_append(GTK_BOX(srow), sbtn);
  gtk_box_append(GTK_BOX(right), srow);

  GtkWidget *csw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(csw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(csw, TRUE);
  d->cand_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(csw), d->cand_box);
  gtk_box_append(GTK_BOX(right), csw);

  GtkWidget *arow = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign(arow, GTK_ALIGN_END);
  GtkWidget *skip_b = gtk_button_new_with_label("跳过此分组");
  gtk_widget_set_name(skip_b, "mig-skip");
  gtk_widget_add_css_class(skip_b, "sg-text-btn");
  g_signal_connect(skip_b, "clicked", G_CALLBACK(on_mig_skip_clicked), d);
  GtkWidget *apply_b = gtk_button_new_with_label("绑定到所选 POI");
  gtk_widget_set_name(apply_b, "mig-apply");
  gtk_widget_add_css_class(apply_b, "sg-primary-btn");
  g_signal_connect(apply_b, "clicked", G_CALLBACK(on_mig_apply_clicked), d);
  gtk_box_append(GTK_BOX(arow), skip_b);
  gtk_box_append(GTK_BOX(arow), apply_b);
  gtk_box_append(GTK_BOX(right), arow);

  gtk_box_append(GTK_BOX(cols), right);
  gtk_box_append(GTK_BOX(card), cols);

  push_modal_frame(host, card, 820, 560, on_mig_close, NULL, d, false);
  mig_reload_status(d);
}
