#include "ui/gtk4/calendar_view.h"
#include "shiguang/core/util.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/dialogs.h"
#include "ui/gtk4/icons.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct SgCalendarView {
  SgAppWindow *app_win;
  GtkWidget *root_scrolled;
  GtkWidget *outer_box;
  GtkWidget *year_btn;
  GtkWidget *year_stats_lbl;
  GtkWidget *months_flow;

  int current_year;
  GHashTable *recorded_dates;
};

static bool check_recorded_date(const char *date, void *ud) {
  GHashTable *set = ud;
  return set && date && g_hash_table_contains(set, date);
}

static void render_calendar(SgCalendarView *view);

static void on_prev_year(GtkButton *btn, gpointer ud) {
  (void)btn;
  SgCalendarView *view = ud;
  sg_calendar_view_set_year(view, view->current_year - 1);
}

static void on_next_year(GtkButton *btn, gpointer ud) {
  (void)btn;
  SgCalendarView *view = ud;
  sg_calendar_view_set_year(view, view->current_year + 1);
}

static void on_year_selected_cb(int year, void *ud) {
  sg_calendar_view_set_year((SgCalendarView *)ud, year);
}

static void on_year_btn_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  SgCalendarView *view = ud;
  sg_dialogs_select_year(view->app_win, view->current_year, on_year_selected_cb, view);
}

static void on_today_year(GtkButton *btn, gpointer ud) {
  (void)btn;
  SgCalendarView *view = ud;
  char today[11];
  sg_today_local_date(today);
  int y = atoi(today);
  if (y > 1900) sg_calendar_view_set_year(view, y);
}

static void on_month_jump_clicked(GtkButton *btn, gpointer ud) {
  SgCalendarView *view = ud;
  const char *mk = g_object_get_data(G_OBJECT(btn), "sg-month-key");
  if (mk) sg_app_window_set_active_view(view->app_win, SG_VIEW_DIARY, mk);
}

static void on_day_clicked(GtkButton *btn, gpointer ud) {
  SgCalendarView *view = ud;
  const char *date = g_object_get_data(G_OBJECT(btn), "sg-date");
  bool recorded = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "sg-recorded")) != 0;
  if (!date) return;
  if (recorded) {
    sg_app_window_open_timeline_date(view->app_win, date);
  } else {
    sg_app_window_create_entry(view->app_win, date);
  }
}

static void clear_flowbox(GtkWidget *fb) {
  GtkWidget *child = gtk_widget_get_first_child(fb);
  while (child) {
    GtkWidget *next = gtk_widget_get_next_sibling(child);
    gtk_flow_box_remove(GTK_FLOW_BOX(fb), child);
    child = next;
  }
}

static void render_calendar(SgCalendarView *view) {
  if (!view) return;
  char today[11];
  sg_today_local_date(today);

  char *y_lbl = g_strdup_printf("%d 年", view->current_year);
  gtk_button_set_label(GTK_BUTTON(view->year_btn), y_lbl);
  g_free(y_lbl);

  SgCalendarMonth months[12];
  sg_build_calendar_year(view->current_year, check_recorded_date, view->recorded_dates, months);

  int total_in_year = 0;
  int active_months = 0;
  for (int m = 0; m < 12; m++) {
    total_in_year += months[m].count;
    if (months[m].count > 0) active_months++;
  }

  char *stats = g_strdup_printf("%d 年共记录 %d 篇 · 活跃 %d 个月",
                                view->current_year, total_in_year, active_months);
  gtk_label_set_text(GTK_LABEL(view->year_stats_lbl), stats);
  g_free(stats);

  clear_flowbox(view->months_flow);

  static const char *wd_names[7] = {"一", "二", "三", "四", "五", "六", "日"};

  for (int m = 0; m < 12; m++) {
    const SgCalendarMonth *cm = &months[m];
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(card, "sg-card");

    /* Month header */
    GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    char mk[32];
    snprintf(mk, sizeof(mk), "%04d-%02d", cm->year, cm->month_index + 1);
    char *mtitle = g_strdup_printf("%d 月", cm->month_index + 1);
    GtkWidget *mbtn = gtk_button_new_with_label(mtitle);
    gtk_widget_add_css_class(mbtn, "sg-text-btn");
    g_object_set_data_full(G_OBJECT(mbtn), "sg-month-key", g_strdup(mk), g_free);
    g_signal_connect(mbtn, "clicked", G_CALLBACK(on_month_jump_clicked), view);
    gtk_widget_set_sensitive(mbtn, cm->count > 0);
    gtk_box_append(GTK_BOX(hdr), mbtn);
    g_free(mtitle);

    GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_hexpand(spacer, TRUE);
    gtk_box_append(GTK_BOX(hdr), spacer);

    int dim = sg_days_in_month(cm->year, cm->month_index + 1);
    char *cnt = g_strdup_printf("%d/%d", cm->count, dim);
    GtkWidget *cnt_lbl = gtk_label_new(cnt);
    gtk_widget_add_css_class(cnt_lbl, cm->count > 0 ? "sg-gallery-badge" : "sg-muted");
    gtk_widget_set_valign(cnt_lbl, GTK_ALIGN_CENTER);
    if (cm->count > 0) {
      gtk_widget_add_css_class(cnt_lbl, "sg-tertiary-badge");
    }
    gtk_box_append(GTK_BOX(hdr), cnt_lbl);
    g_free(cnt);
    gtk_box_append(GTK_BOX(card), hdr);

    /* Day grid */
    GtkWidget *grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 4);
    gtk_grid_set_column_homogeneous(GTK_GRID(grid), TRUE);

    for (int col = 0; col < 7; col++) {
      GtkWidget *wl = gtk_label_new(wd_names[col]);
      gtk_widget_add_css_class(wl, "sg-muted");
      gtk_widget_set_halign(wl, GTK_ALIGN_CENTER);
      gtk_grid_attach(GTK_GRID(grid), wl, col, 0, 1, 1);
    }

    for (size_t idx = 0; idx < cm->cell_count; idx++) {
      const SgCalendarCell *cell = &cm->cells[idx];
      int row = (int)(idx / 7) + 1;
      int col = (int)(idx % 7);
      if (cell->empty) {
        GtkWidget *ph = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
        gtk_widget_set_size_request(ph, 28, 28);
        gtk_grid_attach(GTK_GRID(grid), ph, col, row, 1, 1);
        continue;
      }

      char dtxt[8];
      snprintf(dtxt, sizeof(dtxt), "%d", cell->day);
      GtkWidget *dbtn = gtk_button_new_with_label(dtxt);
      gtk_widget_add_css_class(dbtn, "sg-calendar-day");
      if (cell->recorded) gtk_widget_add_css_class(dbtn, "recorded");
      if (strcmp(cell->date, today) == 0) gtk_widget_add_css_class(dbtn, "today");
      gtk_widget_set_halign(dbtn, GTK_ALIGN_CENTER);
      gtk_widget_set_tooltip_text(dbtn, cell->recorded ? "点击跳转到该日日记" : "点击创建该日日记");

      g_object_set_data_full(G_OBJECT(dbtn), "sg-date", g_strdup(cell->date), g_free);
      g_object_set_data(G_OBJECT(dbtn), "sg-recorded", GINT_TO_POINTER(cell->recorded ? 1 : 0));
      g_signal_connect(dbtn, "clicked", G_CALLBACK(on_day_clicked), view);
      gtk_grid_attach(GTK_GRID(grid), dbtn, col, row, 1, 1);
    }

    gtk_box_append(GTK_BOX(card), grid);
    gtk_flow_box_append(GTK_FLOW_BOX(view->months_flow), card);
  }
}

SgCalendarView *sg_calendar_view_new(SgAppWindow *app_win) {
  SgCalendarView *view = g_new0(SgCalendarView, 1);
  view->app_win = app_win;
  view->recorded_dates = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, NULL);

  char today[11];
  sg_today_local_date(today);
  view->current_year = atoi(today);
  if (view->current_year < 1970) view->current_year = 2025;

  view->outer_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
  gtk_widget_set_margin_start(view->outer_box, 24);
  gtk_widget_set_margin_end(view->outer_box, 24);
  gtk_widget_set_margin_top(view->outer_box, 18);
  gtk_widget_set_margin_bottom(view->outer_box, 28);

  /* Year toolbar */
  GtkWidget *toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(toolbar, "sg-calendar-toolbar");

  GtkWidget *prev_btn = gtk_button_new();
  gtk_widget_set_name(prev_btn, "cal-prev-year");
  gtk_widget_add_css_class(prev_btn, "sg-icon-btn");
  gtk_widget_add_css_class(prev_btn, "sg-btn-group-start");
  gtk_button_set_child(GTK_BUTTON(prev_btn), sg_icon_widget_new(SG_ICON_CHEVRON_LEFT, 16));
  g_signal_connect(prev_btn, "clicked", G_CALLBACK(on_prev_year), view);

  view->year_btn = gtk_button_new_with_label("");
  gtk_widget_set_name(view->year_btn, "cal-year-btn");
  gtk_widget_add_css_class(view->year_btn, "sg-tonal-btn");
  gtk_widget_add_css_class(view->year_btn, "sg-btn-group-mid");
  gtk_widget_add_css_class(view->year_btn, "active");
  g_signal_connect(view->year_btn, "clicked", G_CALLBACK(on_year_btn_clicked), view);

  GtkWidget *next_btn = gtk_button_new();
  gtk_widget_set_name(next_btn, "cal-next-year");
  gtk_widget_add_css_class(next_btn, "sg-icon-btn");
  gtk_widget_add_css_class(next_btn, "sg-btn-group-end");
  gtk_button_set_child(GTK_BUTTON(next_btn), sg_icon_widget_new(SG_ICON_CHEVRON_RIGHT, 16));
  g_signal_connect(next_btn, "clicked", G_CALLBACK(on_next_year), view);

  GtkWidget *today_btn = gtk_button_new_with_label("今年");
  gtk_widget_set_name(today_btn, "cal-today-year");
  gtk_widget_add_css_class(today_btn, "sg-tonal-btn");
  gtk_widget_set_valign(today_btn, GTK_ALIGN_CENTER);
  g_signal_connect(today_btn, "clicked", G_CALLBACK(on_today_year), view);

  view->year_stats_lbl = gtk_label_new("");
  gtk_widget_add_css_class(view->year_stats_lbl, "sg-muted");
  gtk_widget_add_css_class(view->year_stats_lbl, "sg-count-pill");
  gtk_widget_set_hexpand(view->year_stats_lbl, TRUE);
  gtk_widget_set_halign(view->year_stats_lbl, GTK_ALIGN_END);
  gtk_widget_set_valign(view->year_stats_lbl, GTK_ALIGN_CENTER);

  GtkWidget *yr_group = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(yr_group, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(yr_group), prev_btn);
  gtk_box_append(GTK_BOX(yr_group), view->year_btn);
  gtk_box_append(GTK_BOX(yr_group), next_btn);
  gtk_box_append(GTK_BOX(toolbar), yr_group);
  gtk_box_append(GTK_BOX(toolbar), today_btn);
  gtk_box_append(GTK_BOX(toolbar), view->year_stats_lbl);
  gtk_box_append(GTK_BOX(view->outer_box), toolbar);

  view->months_flow = gtk_flow_box_new();
  gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(view->months_flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(view->months_flow), TRUE);
  gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(view->months_flow), 1);
  gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(view->months_flow), 3);
  gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(view->months_flow), 14);
  gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(view->months_flow), 14);
  gtk_box_append(GTK_BOX(view->outer_box), view->months_flow);

  view->root_scrolled = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(view->root_scrolled),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(view->root_scrolled, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(view->root_scrolled), view->outer_box);

  render_calendar(view);
  return view;
}

void sg_calendar_view_free(SgCalendarView *view) {
  if (!view) return;
  g_hash_table_destroy(view->recorded_dates);
  g_free(view);
}

GtkWidget *sg_calendar_view_get_widget(SgCalendarView *view) {
  return view->root_scrolled;
}

void sg_calendar_view_set_entries(SgCalendarView *view, const SgUiEntry *entries, size_t count) {
  if (!view) return;
  g_hash_table_remove_all(view->recorded_dates);
  for (size_t i = 0; i < count; i++) {
    g_hash_table_add(view->recorded_dates, g_strdup(entries[i].date));
  }
  render_calendar(view);
}

void sg_calendar_view_set_year(SgCalendarView *view, int year) {
  if (!view || year < 1900 || year > 2200) return;
  view->current_year = year;
  render_calendar(view);
}

int sg_calendar_view_get_year(SgCalendarView *view) {
  return view ? view->current_year : 2025;
}
