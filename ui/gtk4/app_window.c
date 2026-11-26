#include "ui/gtk4/app_window.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/util.h"
#include "shiguang/platform/linux_desktop.h"
#include "shiguang/platform/linux_wayland_blur.h"
#include "ui/gtk4/analysis_view.h"
#include "ui/gtk4/calendar_view.h"
#include "ui/gtk4/dialogs.h"
#include "ui/gtk4/icons.h"
#include "ui/gtk4/theme_md3.h"
#include "ui/gtk4/timeline_view.h"
#include "ui/gtk4/trash_view.h"
#include "ui/gtk4/wander_view.h"
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Forward declarations from dialogs.c */
void sg_dialog_host_open_confirm(SgDialogHost *host, const char *title, const char *message,
                                 const char *confirm_label, bool danger,
                                 SgConfirmFn cb, void *ud);

struct SgAppWindow {
  GtkApplication *app;
  SgBackend *backend;
  SgImageLoader *image_loader;
  GtkCssProvider *css_provider;
  SgGtkWaylandBlur *wayland_blur;

  GtkWidget *win;
  GtkWidget *root_overlay;
  GtkWidget *main_hbox;
  GtkWidget *sidebar;
  GtkWidget *drawer_backdrop;
  GtkWidget *drawer_slot;
  bool is_narrow;
  bool drawer_open;

  GtkWidget *menu_btn;
  GtkWidget *search_entry;
  GtkWidget *search_clear_btn;
  GtkWidget *nav_btns[6];
  GtkWidget *view_title_lbl;
  GtkWidget *entry_count_lbl;
  GtkWidget *save_status_box;
  GtkWidget *save_status_lbl;
  GtkWidget *quick_nav_toggle_btn;

  GtkWidget *main_content_stack; /* "welcome" vs "workspace" */
  GtkWidget *view_stack;
  GtkWidget *quick_nav_panel;
  GtkWidget *quick_nav_box;

  GtkWidget *snackbar_revealer;
  GtkWidget *snackbar_lbl;
  guint snackbar_timer_id;

  SgTimelineView *timeline_view;
  SgCalendarView *calendar_view;
  SgWanderView *wander_view;
  SgAnalysisView *analysis_view;
  SgTrashView *trash_view;
  SgDialogHost *dialog_host;

  char *current_directory;
  SgUiEntry *entries;
  size_t entry_count;
  SgAppViewId active_view;
  bool analysis_loaded_once;

  guint search_timer_id;
  guint win_state_timer_id;
  guint responsive_tick_id;
  bool alive;
};

static const char *VIEW_IDS[6] = {"diary", "gallery", "calendar", "wander", "analysis", "trash"};
static const char *VIEW_TITLES[6] = {"时间轴", "图片画廊", "日历热力", "随机漫步", "数据洞察", "回收站"};

static void clear_entries_array(SgAppWindow *win) {
  if (!win->entries) return;
  for (size_t i = 0; i < win->entry_count; i++) {
    sg_diary_entry_data_free(&win->entries[i].parsed);
  }
  free(win->entries);
  win->entries = NULL;
  win->entry_count = 0;
}

static ssize_t find_entry_index(const SgAppWindow *win, const char *date) {
  if (!win || !date || !win->entries) return -1;
  for (size_t i = 0; i < win->entry_count; i++) {
    if (strcmp(win->entries[i].date, date) == 0) return (ssize_t)i;
  }
  return -1;
}

static void clear_box(GtkWidget *box) {
  GtkWidget *c = gtk_widget_get_first_child(box);
  while (c) {
    GtkWidget *n = gtk_widget_get_next_sibling(c);
    gtk_box_remove(GTK_BOX(box), c);
    c = n;
  }
}

static void on_quick_month_clicked(GtkButton *btn, gpointer ud) {
  SgAppWindow *win = ud;
  const char *mk = g_object_get_data(G_OBJECT(btn), "sg-month");
  if (mk) sg_timeline_view_scroll_to_month(win->timeline_view, mk);
}

static void rebuild_quick_navigator(SgAppWindow *win, const char *active_month) {
  clear_box(win->quick_nav_box);
  size_t gc = 0;
  const SgTimelineMonthGroup *groups = sg_timeline_view_get_month_groups(win->timeline_view, &gc);

  SgPublicConfig cfg = sg_backend_get_public_config(win->backend);
  bool show = cfg.show_navigator && !win->is_narrow && gc > 0 &&
              (win->active_view == SG_VIEW_DIARY || win->active_view == SG_VIEW_GALLERY);
  sg_public_config_free(&cfg);
  gtk_widget_set_visible(win->quick_nav_panel, show);
  if (!show) return;

  char last_year[5] = {0};
  for (size_t i = 0; i < gc; i++) {
    const SgTimelineMonthGroup *g = &groups[i];
    if (strcmp(last_year, g->year) != 0) {
      snprintf(last_year, sizeof(last_year), "%s", g->year);
      GtkWidget *yl = gtk_label_new(g->year);
      gtk_widget_add_css_class(yl, "sg-quick-year");
      gtk_widget_set_halign(yl, GTK_ALIGN_START);
      gtk_widget_set_margin_top(yl, i == 0 ? 0 : 6);
      gtk_box_append(GTK_BOX(win->quick_nav_box), yl);
    }

    int m_num = atoi(g->key + 5);
    char *lbl = g_strdup_printf("%d月 (%zu)", m_num, g->entry_count);
    GtkWidget *mb = gtk_button_new_with_label(lbl);
    gtk_widget_add_css_class(mb, "sg-quick-month");
    if (active_month && strcmp(active_month, g->key) == 0) {
      gtk_widget_add_css_class(mb, "active");
    }
    g_object_set_data_full(G_OBJECT(mb), "sg-month", g_strdup(g->key), g_free);
    g_signal_connect(mb, "clicked", G_CALLBACK(on_quick_month_clicked), win);
    gtk_box_append(GTK_BOX(win->quick_nav_box), mb);
    g_free(lbl);
  }
}

static void on_timeline_visible_month(const char *month_key, void *ud) {
  SgAppWindow *win = ud;
  GtkWidget *c = gtk_widget_get_first_child(win->quick_nav_box);
  while (c) {
    if (GTK_IS_BUTTON(c)) {
      const char *mk = g_object_get_data(G_OBJECT(c), "sg-month");
      if (mk && month_key && strcmp(mk, month_key) == 0) {
        gtk_widget_add_css_class(c, "active");
      } else {
        gtk_widget_remove_css_class(c, "active");
      }
    }
    c = gtk_widget_get_next_sibling(c);
  }
}

static void update_sidebar_location(SgAppWindow *win) {
  int w = gtk_widget_get_width(win->win);
  bool narrow = (w > 0 && w < 820);
  if (narrow == win->is_narrow) return;
  win->is_narrow = narrow;
  gtk_widget_set_visible(win->menu_btn, narrow);

  g_object_ref(win->sidebar);
  GtkWidget *parent = gtk_widget_get_parent(win->sidebar);
  if (parent == win->main_hbox) gtk_box_remove(GTK_BOX(win->main_hbox), win->sidebar);
  else if (parent == win->drawer_slot) gtk_box_remove(GTK_BOX(win->drawer_slot), win->sidebar);

  if (narrow) {
    gtk_widget_add_css_class(win->sidebar, "sg-drawer");
    gtk_widget_add_css_class(win->main_content_stack, "narrow");
    gtk_box_append(GTK_BOX(win->drawer_slot), win->sidebar);
    win->drawer_open = false;
    gtk_widget_set_visible(win->drawer_backdrop, FALSE);
  } else {
    gtk_widget_remove_css_class(win->sidebar, "sg-drawer");
    gtk_widget_remove_css_class(win->main_content_stack, "narrow");
    gtk_box_prepend(GTK_BOX(win->main_hbox), win->sidebar);
    win->drawer_open = false;
    gtk_widget_set_visible(win->drawer_backdrop, FALSE);
  }
  g_object_unref(win->sidebar);
  rebuild_quick_navigator(win, NULL);
}

static gboolean on_window_tick(gpointer ud) {
  SgAppWindow *win = ud;
  if (!win->alive) {
    win->responsive_tick_id = 0;
    return G_SOURCE_REMOVE;
  }
  update_sidebar_location(win);
  return G_SOURCE_CONTINUE;
}

static void toggle_drawer(SgAppWindow *win, bool open) {
  if (!win->is_narrow) return;
  win->drawer_open = open;
  gtk_widget_set_visible(win->drawer_backdrop, open);
}

static void on_menu_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SgAppWindow *win = ud;
  toggle_drawer(win, !win->drawer_open);
}

static void on_drawer_backdrop_clicked(GtkGestureClick *g, int np, double x, double y, gpointer ud) {
  (void)g;
  (void)np;
  SgAppWindow *win = ud;
  GtkWidget *picked = gtk_widget_pick(win->drawer_backdrop, x, y, GTK_PICK_DEFAULT);
  if (picked == win->drawer_backdrop) toggle_drawer(win, false);
}

static gboolean on_save_win_state_timeout(gpointer ud) {
  SgAppWindow *win = ud;
  win->win_state_timer_id = 0;
  if (!win->alive || !win->win) return G_SOURCE_REMOVE;

  bool max = gtk_window_is_maximized(GTK_WINDOW(win->win));
  int w = 0, h = 0;
  gtk_window_get_default_size(GTK_WINDOW(win->win), &w, &h);
  int cur_w = gtk_widget_get_width(win->win);
  int cur_h = gtk_widget_get_height(win->win);
  if (!max && cur_w >= SG_MIN_WINDOW_WIDTH && cur_h >= SG_MIN_WINDOW_HEIGHT) {
    w = cur_w;
    h = cur_h;
  }
  SgWindowState st = sg_normalize_window_state(w, h, max, w > 0, h > 0);
  SgError err = {0};
  sg_backend_set_window_state(win->backend, &st, &err);
  return G_SOURCE_REMOVE;
}

static void schedule_win_state_save(SgAppWindow *win) {
  if (!win || !win->alive) return;
  if (win->win_state_timer_id) g_source_remove(win->win_state_timer_id);
  win->win_state_timer_id = g_timeout_add(350, on_save_win_state_timeout, win);
}

static void on_window_size_notify(GObject *obj, GParamSpec *pspec, gpointer ud) {
  (void)obj;
  (void)pspec;
  SgAppWindow *win = ud;
  update_sidebar_location(win);
  schedule_win_state_save(win);
}

static gboolean on_window_close_request(GtkWindow *w, gpointer ud) {
  (void)w;
  SgAppWindow *win = ud;
  if (win->timeline_view) sg_timeline_view_flush_pending_edit(win->timeline_view);
  if (win->win_state_timer_id) {
    g_source_remove(win->win_state_timer_id);
    win->win_state_timer_id = 0;
  }
  on_save_win_state_timeout(win);
  return FALSE;
}

static void update_header_counts(SgAppWindow *win) {
  char *cnt = g_strdup_printf("共 %zu 篇", win->entry_count);
  gtk_label_set_text(GTK_LABEL(win->entry_count_lbl), cnt);
  g_free(cnt);
}

static void broadcast_entries_to_views(SgAppWindow *win) {
  update_header_counts(win);
  sg_timeline_view_set_entries(win->timeline_view, win->entries, win->entry_count);
  sg_calendar_view_set_entries(win->calendar_view, win->entries, win->entry_count);
  sg_wander_view_set_entries(win->wander_view, win->entries, win->entry_count);
  rebuild_quick_navigator(win, NULL);
}

static gboolean on_search_debounce_timeout(gpointer ud) {
  SgAppWindow *win = ud;
  win->search_timer_id = 0;
  if (!win->alive) return G_SOURCE_REMOVE;
  const char *q = gtk_editable_get_text(GTK_EDITABLE(win->search_entry));
  gtk_widget_set_visible(win->search_clear_btn, q && q[0] != '\0');
  sg_timeline_view_set_search_query(win->timeline_view, q);
  rebuild_quick_navigator(win, NULL);
  return G_SOURCE_REMOVE;
}

static void on_search_changed(GtkEditable *e, gpointer ud) {
  SgAppWindow *win = ud;
  const char *q = gtk_editable_get_text(e);
  gtk_widget_set_visible(win->search_clear_btn, q && q[0] != '\0');
  if (win->search_timer_id) g_source_remove(win->search_timer_id);
  win->search_timer_id = g_timeout_add(180, on_search_debounce_timeout, win);
}

static void on_search_clear_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_app_window_search_from_insight((SgAppWindow *)ud, "");
}

static void on_nav_btn_clicked(GtkButton *b, gpointer ud) {
  SgAppWindow *win = ud;
  int id = GPOINTER_TO_INT(g_object_get_data(G_OBJECT(b), "sg-view-id"));
  sg_app_window_set_active_view(win, (SgAppViewId)id, NULL);
  toggle_drawer(win, false);
}

static void on_new_today_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  char today[11];
  sg_today_local_date(today);
  sg_app_window_create_entry((SgAppWindow *)ud, today);
}

static void on_choose_date_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_app_window_open_date_dialog((SgAppWindow *)ud);
}

static void on_refresh_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_app_window_reload_directory((SgAppWindow *)ud);
}

static void on_open_folder_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SgAppWindow *win = ud;
  if (win->current_directory && win->current_directory[0]) {
    sg_linux_open_folder(GTK_WINDOW(win->win), win->current_directory);
  }
}

static void on_settings_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_app_window_open_settings((SgAppWindow *)ud);
}

static void on_choose_dir_btn_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_app_window_choose_directory((SgAppWindow *)ud);
}

static void on_quick_nav_toggle_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SgAppWindow *win = ud;
  SgPublicConfig pub = sg_backend_get_public_config(win->backend);
  SgConfigPatch patch = {.has_show_navigator = true, .show_navigator = !pub.show_navigator};
  sg_public_config_free(&pub);
  SgPublicConfig next = {0};
  SgError err = {0};
  if (sg_backend_update_config(win->backend, &patch, &next, &err)) {
    sg_app_window_apply_config_update(win, &next);
    sg_public_config_free(&next);
  }
}

static gboolean on_window_key_pressed(GtkEventControllerKey *ctrl, guint keyval,
                                      guint keycode, GdkModifierType state, gpointer ud) {
  (void)ctrl;
  (void)keycode;
  SgAppWindow *win = ud;
  if (sg_dialog_host_handle_key(win->dialog_host, keyval, state)) return TRUE;

  if (keyval == GDK_KEY_Escape && win->drawer_open) {
    toggle_drawer(win, false);
    return TRUE;
  }

  if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_s || keyval == GDK_KEY_S)) {
    sg_timeline_view_flush_pending_edit(win->timeline_view);
    return TRUE;
  }
  if ((state & GDK_CONTROL_MASK) && (keyval == GDK_KEY_k || keyval == GDK_KEY_K)) {
    if (win->active_view != SG_VIEW_DIARY && win->active_view != SG_VIEW_GALLERY) {
      sg_app_window_set_active_view(win, SG_VIEW_DIARY, NULL);
    }
    gtk_widget_grab_focus(win->search_entry);
    return TRUE;
  }

  if (win->active_view == SG_VIEW_WANDER &&
      (keyval == GDK_KEY_Left || keyval == GDK_KEY_Right)) {
    GtkWidget *focus = gtk_window_get_focus(GTK_WINDOW(win->win));
    if (!GTK_IS_ENTRY(focus) && !GTK_IS_TEXT(focus) && !GTK_IS_TEXT_VIEW(focus)) {
      sg_wander_view_step_random(win->wander_view, keyval == GDK_KEY_Right ? 1 : -1);
      return TRUE;
    }
  }
  return FALSE;
}

static void on_dir_chosen(bool canceled, const char *path, const SgError *err, void *ud) {
  SgAppWindow *win = ud;
  if (!win || !win->alive) return;
  if (canceled || !path) {
    if (err && err->message[0]) sg_app_window_show_snackbar(win, err->message);
    return;
  }
  bool created = false;
  SgError berr = {0};
  if (sg_backend_set_directory(win->backend, path, &created, &berr)) {
    sg_app_window_reload_directory(win);
    sg_app_window_show_snackbar(win, created ? "已初始化新日记目录" : "已切换日记目录");
  } else {
    sg_app_window_show_snackbar(win, berr.message[0] ? berr.message : "设置日记目录失败");
  }
}

static GtkWidget *make_nav_button(SgAppWindow *win, SgAppViewId id, SgIconId icon, const char *title) {
  GtkWidget *btn = gtk_button_new();
  gtk_widget_add_css_class(btn, "sg-nav-btn");
  gtk_widget_set_focus_on_click(btn, FALSE);

  GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 14);
  gtk_widget_set_valign(box, GTK_ALIGN_CENTER);
  GtkWidget *ic = sg_icon_widget_new(icon, 19);

  GtkWidget *lbl = gtk_label_new(title);
  gtk_widget_add_css_class(lbl, "sg-nav-label");
  gtk_widget_set_halign(lbl, GTK_ALIGN_START);
  gtk_widget_set_hexpand(lbl, TRUE);

  gtk_box_append(GTK_BOX(box), ic);
  gtk_box_append(GTK_BOX(box), lbl);
  gtk_button_set_child(GTK_BUTTON(btn), box);

  g_object_set_data(G_OBJECT(btn), "sg-view-id", GINT_TO_POINTER((int)id));
  g_signal_connect(btn, "clicked", G_CALLBACK(on_nav_btn_clicked), win);
  return btn;
}

SgAppWindow *sg_app_window_new(GtkApplication *app, SgBackend *backend) {
  SgAppWindow *win = g_new0(SgAppWindow, 1);
  win->app = app;
  win->backend = backend;
  win->alive = true;
  win->image_loader = sg_image_loader_new();
  win->css_provider = gtk_css_provider_new();
  gtk_style_context_add_provider_for_display(
    gdk_display_get_default(),
    GTK_STYLE_PROVIDER(win->css_provider),
    GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);

  win->win = gtk_application_window_new(app);
  gtk_window_set_title(GTK_WINDOW(win->win), "拾光日记");
  gtk_window_set_icon_name(GTK_WINDOW(win->win), "dev.local.shiguang.diary");
  gtk_widget_add_css_class(win->win, "sg-window");

  SgWindowState wst = sg_backend_get_window_state(backend);
  gtk_window_set_default_size(GTK_WINDOW(win->win), wst.width, wst.height);
  if (wst.maximized) gtk_window_maximize(GTK_WINDOW(win->win));
  gtk_widget_set_size_request(win->win, 640, 480);

  g_signal_connect(win->win, "notify::default-width", G_CALLBACK(on_window_size_notify), win);
  g_signal_connect(win->win, "notify::default-height", G_CALLBACK(on_window_size_notify), win);
  g_signal_connect(win->win, "notify::maximized", G_CALLBACK(on_window_size_notify), win);
  g_signal_connect(win->win, "close-request", G_CALLBACK(on_window_close_request), win);

  GtkEventController *key_ctrl = gtk_event_controller_key_new();
  gtk_event_controller_set_propagation_phase(key_ctrl, GTK_PHASE_CAPTURE);
  g_signal_connect(key_ctrl, "key-pressed", G_CALLBACK(on_window_key_pressed), win);
  gtk_widget_add_controller(win->win, key_ctrl);

  /* Root overlay -> main_hbox + drawer + modal host + snackbar */
  win->root_overlay = gtk_overlay_new();
  win->main_hbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class(win->main_hbox, "sg-window-frame");
  gtk_overlay_set_child(GTK_OVERLAY(win->root_overlay), win->main_hbox);

  /* Sidebar (expanded M3 Expressive navigation rail desktop, overlay drawer when < 820px) */
  win->sidebar = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
  gtk_widget_add_css_class(win->sidebar, "sg-sidebar");
  gtk_widget_set_size_request(win->sidebar, 256, -1);
  gtk_widget_set_hexpand(win->sidebar, FALSE);
  gtk_widget_set_halign(win->sidebar, GTK_ALIGN_START);

  GtkWidget *brand = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_widget_set_vexpand(brand, FALSE);
  gtk_widget_set_valign(brand, GTK_ALIGN_CENTER);
  GtkWidget *bmark = sg_expressive_badge_new(SG_SHAPE_CLOVER_4, SG_ICON_BOOK, 42, 20,
                                             "sg-shape-fill-brand", "sg-shape-fg-brand");
  GtkWidget *btitle = gtk_label_new("拾光日记");
  gtk_widget_add_css_class(btitle, "sg-brand-title");
  gtk_widget_set_valign(btitle, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(brand), bmark);
  gtk_box_append(GTK_BOX(brand), btitle);
  gtk_box_append(GTK_BOX(win->sidebar), brand);

  /* M3 Expressive Split Button CTA */
  GtkWidget *cta_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  GtkWidget *new_btn = gtk_button_new();
  gtk_widget_set_name(new_btn, "btn-new-today");
  gtk_widget_add_css_class(new_btn, "sg-primary-btn");
  gtk_widget_add_css_class(new_btn, "sg-split-leading");
  gtk_widget_set_hexpand(new_btn, TRUE);
  gtk_widget_set_valign(new_btn, GTK_ALIGN_CENTER);
  GtkWidget *nb_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  gtk_widget_set_halign(nb_box, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(nb_box), sg_icon_widget_new(SG_ICON_PLUS, 17));
  gtk_box_append(GTK_BOX(nb_box), gtk_label_new("写日记"));
  gtk_button_set_child(GTK_BUTTON(new_btn), nb_box);
  g_signal_connect(new_btn, "clicked", G_CALLBACK(on_new_today_clicked), win);

  GtkWidget *date_btn = gtk_button_new();
  gtk_widget_set_name(date_btn, "btn-choose-date");
  gtk_widget_add_css_class(date_btn, "sg-split-trailing");
  gtk_widget_set_valign(date_btn, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text(date_btn, "选择指定日期");
  gtk_button_set_child(GTK_BUTTON(date_btn), sg_icon_widget_new(SG_ICON_CALENDAR, 16));
  g_signal_connect(date_btn, "clicked", G_CALLBACK(on_choose_date_clicked), win);
  gtk_box_append(GTK_BOX(cta_row), new_btn);
  gtk_box_append(GTK_BOX(cta_row), date_btn);
  gtk_box_append(GTK_BOX(win->sidebar), cta_row);

  /* Search box */
  GtkWidget *sbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(sbox, "sg-search-box");
  gtk_box_append(GTK_BOX(sbox), sg_icon_widget_new(SG_ICON_SEARCH, 15));
  win->search_entry = gtk_entry_new();
  gtk_widget_set_name(win->search_entry, "entry-search");
  gtk_widget_add_css_class(win->search_entry, "sg-search-entry");
  gtk_entry_set_placeholder_text(GTK_ENTRY(win->search_entry), "搜索日记内容…");
  gtk_editable_set_width_chars(GTK_EDITABLE(win->search_entry), 8);
  gtk_editable_set_max_width_chars(GTK_EDITABLE(win->search_entry), 14);
  gtk_widget_set_hexpand(win->search_entry, TRUE);
  g_signal_connect(win->search_entry, "changed", G_CALLBACK(on_search_changed), win);
  gtk_box_append(GTK_BOX(sbox), win->search_entry);

  win->search_clear_btn = gtk_button_new();
  gtk_widget_set_name(win->search_clear_btn, "btn-search-clear");
  gtk_widget_add_css_class(win->search_clear_btn, "sg-icon-btn");
  gtk_widget_set_valign(win->search_clear_btn, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(win->search_clear_btn), sg_icon_widget_new(SG_ICON_CLOSE, 13));
  gtk_widget_set_visible(win->search_clear_btn, FALSE);
  g_signal_connect(win->search_clear_btn, "clicked", G_CALLBACK(on_search_clear_clicked), win);
  gtk_box_append(GTK_BOX(sbox), win->search_clear_btn);

  GtkWidget *kbd = gtk_label_new("Ctrl+K");
  gtk_widget_add_css_class(kbd, "sg-kbd");
  gtk_widget_set_valign(kbd, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(sbox), kbd);
  gtk_box_append(GTK_BOX(win->sidebar), sbox);

  /* Nav items in scrollable container so height stays compact */
  GtkWidget *nav_sw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(nav_sw),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(nav_sw, TRUE);
  GtkWidget *nav_list = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  static const SgIconId nav_icons[6] = {
    SG_ICON_BOOK, SG_ICON_GALLERY, SG_ICON_CALENDAR_GRID,
    SG_ICON_COMPASS, SG_ICON_CHART, SG_ICON_TRASH
  };
  static const char *nav_names[6] = {
    "nav-diary", "nav-gallery", "nav-calendar",
    "nav-wander", "nav-analysis", "nav-trash"
  };
  for (int i = 0; i < 6; i++) {
    win->nav_btns[i] = make_nav_button(win, (SgAppViewId)i, nav_icons[i], VIEW_TITLES[i]);
    gtk_widget_set_name(win->nav_btns[i], nav_names[i]);
    gtk_box_append(GTK_BOX(nav_list), win->nav_btns[i]);
  }
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(nav_sw), nav_list);
  gtk_box_append(GTK_BOX(win->sidebar), nav_sw);

  /* Bottom utility pill */
  GtkWidget *foot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
  gtk_widget_add_css_class(foot, "sg-rail-utility-bar");
  GtkWidget *ref_b = gtk_button_new();
  gtk_widget_set_name(ref_b, "btn-refresh");
  gtk_widget_add_css_class(ref_b, "sg-icon-btn");
  gtk_widget_set_tooltip_text(ref_b, "重新加载日记目录");
  gtk_button_set_child(GTK_BUTTON(ref_b), sg_icon_widget_new(SG_ICON_REFRESH, 16));
  g_signal_connect(ref_b, "clicked", G_CALLBACK(on_refresh_clicked), win);

  GtkWidget *fld_b = gtk_button_new();
  gtk_widget_set_name(fld_b, "btn-open-folder");
  gtk_widget_add_css_class(fld_b, "sg-icon-btn");
  gtk_widget_set_tooltip_text(fld_b, "在文件管理器中打开日记目录");
  gtk_button_set_child(GTK_BUTTON(fld_b), sg_icon_widget_new(SG_ICON_FOLDER_PLUS, 16));
  g_signal_connect(fld_b, "clicked", G_CALLBACK(on_open_folder_clicked), win);

  GtkWidget *set_b = gtk_button_new();
  gtk_widget_set_name(set_b, "btn-settings");
  gtk_widget_add_css_class(set_b, "sg-icon-btn");
  gtk_widget_set_tooltip_text(set_b, "设置");
  gtk_button_set_child(GTK_BUTTON(set_b), sg_icon_widget_new(SG_ICON_SETTINGS, 16));
  g_signal_connect(set_b, "clicked", G_CALLBACK(on_settings_clicked), win);

  GtkWidget *fsp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand(fsp, TRUE);
  gtk_box_append(GTK_BOX(foot), ref_b);
  gtk_box_append(GTK_BOX(foot), fld_b);
  gtk_box_append(GTK_BOX(foot), fsp);
  gtk_box_append(GTK_BOX(foot), set_b);
  gtk_box_append(GTK_BOX(win->sidebar), foot);

  gtk_box_append(GTK_BOX(win->main_hbox), win->sidebar);

  /* Main Panel */
  GtkWidget *main_panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(main_panel, "sg-main-panel");
  gtk_widget_set_hexpand(main_panel, TRUE);
  gtk_widget_set_vexpand(main_panel, TRUE);

  /* Topbar inside GtkWindowHandle for drag-to-move */
  GtkWidget *handle = gtk_window_handle_new();
  GtkWidget *topbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  gtk_widget_add_css_class(topbar, "sg-topbar");

  win->menu_btn = gtk_button_new();
  gtk_widget_set_name(win->menu_btn, "btn-menu");
  gtk_widget_add_css_class(win->menu_btn, "sg-icon-btn");
  gtk_widget_set_valign(win->menu_btn, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(win->menu_btn), sg_icon_widget_new(SG_ICON_MENU, 18));
  gtk_widget_set_visible(win->menu_btn, FALSE);
  g_signal_connect(win->menu_btn, "clicked", G_CALLBACK(on_menu_clicked), win);
  gtk_box_append(GTK_BOX(topbar), win->menu_btn);

  win->view_title_lbl = gtk_label_new("时间轴");
  gtk_widget_add_css_class(win->view_title_lbl, "sg-view-title");
  gtk_widget_set_valign(win->view_title_lbl, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(topbar), win->view_title_lbl);

  win->entry_count_lbl = gtk_label_new("共 0 篇");
  gtk_widget_add_css_class(win->entry_count_lbl, "sg-entry-count");
  gtk_widget_add_css_class(win->entry_count_lbl, "sg-count-pill");
  gtk_widget_set_valign(win->entry_count_lbl, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(topbar), win->entry_count_lbl);

  GtkWidget *tsp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand(tsp, TRUE);
  gtk_box_append(GTK_BOX(topbar), tsp);

  win->save_status_box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
  gtk_widget_add_css_class(win->save_status_box, "sg-save-status");
  gtk_widget_set_valign(win->save_status_box, GTK_ALIGN_CENTER);
  GtkWidget *sdot = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class(sdot, "sg-save-dot");
  gtk_widget_set_valign(sdot, GTK_ALIGN_CENTER);
  win->save_status_lbl = gtk_label_new("就绪");
  gtk_box_append(GTK_BOX(win->save_status_box), sdot);
  gtk_box_append(GTK_BOX(win->save_status_box), win->save_status_lbl);
  gtk_box_append(GTK_BOX(topbar), win->save_status_box);

  win->quick_nav_toggle_btn = gtk_button_new();
  gtk_widget_set_name(win->quick_nav_toggle_btn, "btn-quick-nav-toggle");
  gtk_widget_add_css_class(win->quick_nav_toggle_btn, "sg-icon-btn");
  gtk_widget_set_valign(win->quick_nav_toggle_btn, GTK_ALIGN_CENTER);
  gtk_widget_set_tooltip_text(win->quick_nav_toggle_btn, "开关时间轴月份导航栏");
  gtk_button_set_child(GTK_BUTTON(win->quick_nav_toggle_btn), sg_icon_widget_new(SG_ICON_NAV_LIST, 16));
  g_signal_connect(win->quick_nav_toggle_btn, "clicked", G_CALLBACK(on_quick_nav_toggle_clicked), win);
  gtk_box_append(GTK_BOX(topbar), win->quick_nav_toggle_btn);

  gtk_window_handle_set_child(GTK_WINDOW_HANDLE(handle), topbar);
  gtk_box_append(GTK_BOX(main_panel), handle);

  /* Welcome vs Workspace canonical M3 rounded content sheet */
  win->main_content_stack = gtk_stack_new();
  gtk_widget_add_css_class(win->main_content_stack, "sg-workspace-sheet");
  gtk_stack_set_hhomogeneous(GTK_STACK(win->main_content_stack), FALSE);
  gtk_stack_set_vhomogeneous(GTK_STACK(win->main_content_stack), FALSE);
  gtk_widget_set_vexpand(win->main_content_stack, TRUE);

  GtkWidget *welcome = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
  gtk_widget_set_halign(welcome, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(welcome, GTK_ALIGN_CENTER);
  gtk_widget_set_margin_start(welcome, 24);
  gtk_widget_set_margin_end(welcome, 24);
  GtkWidget *wic_box = sg_expressive_badge_new(SG_SHAPE_COOKIE_8, SG_ICON_BOOK, 88, 36,
                                               "sg-shape-fill-primary", "sg-shape-fg-primary");
  GtkWidget *wk = gtk_label_new("拾光手账 · 本地优先");
  gtk_widget_add_css_class(wk, "sg-section-kicker");
  GtkWidget *wt = gtk_label_new("欢迎来到拾光日记");
  gtk_widget_add_css_class(wt, "sg-display-title");
  GtkWidget *wd = gtk_label_new("所有日记以纯正 Markdown + 本地 SQLite 索引保存，完全离线归属本地文件。");
  gtk_widget_add_css_class(wd, "sg-welcome-desc");
  gtk_label_set_wrap(GTK_LABEL(wd), TRUE);
  gtk_label_set_justify(GTK_LABEL(wd), GTK_JUSTIFY_CENTER);
  gtk_label_set_max_width_chars(GTK_LABEL(wd), 42);
  GtkWidget *wbtn = gtk_button_new_with_label("选择或创建日记文件夹");
  gtk_widget_set_name(wbtn, "btn-welcome-choose-dir");
  gtk_widget_add_css_class(wbtn, "sg-primary-btn");
  gtk_widget_set_halign(wbtn, GTK_ALIGN_CENTER);
  g_signal_connect(wbtn, "clicked", G_CALLBACK(on_choose_dir_btn_clicked), win);
  gtk_box_append(GTK_BOX(welcome), wic_box);
  gtk_box_append(GTK_BOX(welcome), wk);
  gtk_box_append(GTK_BOX(welcome), wt);
  gtk_box_append(GTK_BOX(welcome), wd);
  gtk_box_append(GTK_BOX(welcome), wbtn);
  gtk_stack_add_named(GTK_STACK(win->main_content_stack), welcome, "welcome");

  /* Workspace = Stack of views + Docked Right Quick Nav Panel */
  GtkWidget *ws_row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand(ws_row, TRUE);
  gtk_widget_set_vexpand(ws_row, TRUE);
  win->view_stack = gtk_stack_new();
  gtk_widget_set_hexpand(win->view_stack, TRUE);
  gtk_widget_set_vexpand(win->view_stack, TRUE);
  gtk_stack_set_hhomogeneous(GTK_STACK(win->view_stack), FALSE);
  gtk_stack_set_vhomogeneous(GTK_STACK(win->view_stack), FALSE);
  gtk_stack_set_transition_type(GTK_STACK(win->view_stack), GTK_STACK_TRANSITION_TYPE_CROSSFADE);
  gtk_stack_set_transition_duration(GTK_STACK(win->view_stack), 140);

  win->timeline_view = sg_timeline_view_new(win);
  sg_timeline_view_set_visible_month_callback(win->timeline_view, on_timeline_visible_month, win);
  win->calendar_view = sg_calendar_view_new(win);
  win->wander_view = sg_wander_view_new(win);
  win->analysis_view = sg_analysis_view_new(win);
  win->trash_view = sg_trash_view_new(win);

  gtk_stack_add_named(GTK_STACK(win->view_stack), sg_timeline_view_get_widget(win->timeline_view), "diary");
  gtk_stack_add_named(GTK_STACK(win->view_stack), sg_calendar_view_get_widget(win->calendar_view), "calendar");
  gtk_stack_add_named(GTK_STACK(win->view_stack), sg_wander_view_get_widget(win->wander_view), "wander");
  gtk_stack_add_named(GTK_STACK(win->view_stack), sg_analysis_view_get_widget(win->analysis_view), "analysis");
  gtk_stack_add_named(GTK_STACK(win->view_stack), sg_trash_view_get_widget(win->trash_view), "trash");
  gtk_box_append(GTK_BOX(ws_row), win->view_stack);

  /* Quick navigator panel docked right (avoids overlapping action buttons) */
  win->quick_nav_panel = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_add_css_class(win->quick_nav_panel, "sg-quick-nav");
  gtk_widget_set_hexpand(win->quick_nav_panel, FALSE);
  gtk_widget_set_valign(win->quick_nav_panel, GTK_ALIGN_CENTER);
  gtk_widget_set_margin_top(win->quick_nav_panel, 12);
  gtk_widget_set_margin_bottom(win->quick_nav_panel, 12);
  gtk_widget_set_margin_end(win->quick_nav_panel, 14);
  gtk_widget_set_size_request(win->quick_nav_panel, 108, -1);

  GtkWidget *qsw = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(qsw), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_scrolled_window_set_max_content_height(GTK_SCROLLED_WINDOW(qsw), 380);
  gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(qsw), TRUE);
  win->quick_nav_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 2);
  gtk_widget_set_margin_start(win->quick_nav_box, 8);
  gtk_widget_set_margin_end(win->quick_nav_box, 8);
  gtk_widget_set_margin_top(win->quick_nav_box, 10);
  gtk_widget_set_margin_bottom(win->quick_nav_box, 10);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(qsw), win->quick_nav_box);
  gtk_box_append(GTK_BOX(win->quick_nav_panel), qsw);
  gtk_box_append(GTK_BOX(ws_row), win->quick_nav_panel);

  gtk_stack_add_named(GTK_STACK(win->main_content_stack), ws_row, "workspace");
  gtk_box_append(GTK_BOX(main_panel), win->main_content_stack);
  gtk_box_append(GTK_BOX(win->main_hbox), main_panel);

  /* Drawer backdrop overlay for narrow width (<820px) */
  win->drawer_backdrop = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_add_css_class(win->drawer_backdrop, "sg-scrim");
  gtk_widget_set_visible(win->drawer_backdrop, FALSE);
  GtkGesture *dclick = gtk_gesture_click_new();
  g_signal_connect(dclick, "pressed", G_CALLBACK(on_drawer_backdrop_clicked), win);
  gtk_widget_add_controller(win->drawer_backdrop, GTK_EVENT_CONTROLLER(dclick));
  win->drawer_slot = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
  gtk_widget_set_halign(win->drawer_slot, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(win->drawer_backdrop), win->drawer_slot);
  gtk_overlay_add_overlay(GTK_OVERLAY(win->root_overlay), win->drawer_backdrop);

  /* Dialog host overlay */
  win->dialog_host = sg_dialog_host_new(win);
  gtk_overlay_add_overlay(GTK_OVERLAY(win->root_overlay), sg_dialog_host_get_widget(win->dialog_host));

  /* Snackbar bottom center */
  win->snackbar_revealer = gtk_revealer_new();
  gtk_revealer_set_transition_type(GTK_REVEALER(win->snackbar_revealer),
                                   GTK_REVEALER_TRANSITION_TYPE_SLIDE_UP);
  gtk_widget_set_halign(win->snackbar_revealer, GTK_ALIGN_CENTER);
  gtk_widget_set_valign(win->snackbar_revealer, GTK_ALIGN_END);
  gtk_widget_set_margin_bottom(win->snackbar_revealer, 20);
  win->snackbar_lbl = gtk_label_new("");
  gtk_widget_add_css_class(win->snackbar_lbl, "sg-snackbar");
  gtk_revealer_set_child(GTK_REVEALER(win->snackbar_revealer), win->snackbar_lbl);
  gtk_overlay_add_overlay(GTK_OVERLAY(win->root_overlay), win->snackbar_revealer);

  gtk_window_set_child(GTK_WINDOW(win->win), win->root_overlay);

  win->wayland_blur = sg_gtk_wayland_blur_attach(GTK_WINDOW(win->win));
  win->responsive_tick_id = g_timeout_add(180, on_window_tick, win);

  sg_app_window_refresh_theme(win);
  sg_app_window_set_active_view(win, SG_VIEW_DIARY, NULL);
  sg_app_window_reload_directory(win);

  return win;
}

void sg_app_window_free(SgAppWindow *win) {
  if (!win) return;
  win->alive = false;
  if (win->snackbar_timer_id) g_source_remove(win->snackbar_timer_id);
  if (win->search_timer_id) g_source_remove(win->search_timer_id);
  if (win->win_state_timer_id) g_source_remove(win->win_state_timer_id);
  if (win->responsive_tick_id) g_source_remove(win->responsive_tick_id);
  if (win->wayland_blur) sg_gtk_wayland_blur_detach(win->wayland_blur);

  sg_dialog_host_free(win->dialog_host);
  sg_timeline_view_free(win->timeline_view);
  sg_calendar_view_free(win->calendar_view);
  sg_wander_view_free(win->wander_view);
  sg_analysis_view_free(win->analysis_view);
  sg_trash_view_free(win->trash_view);

  clear_entries_array(win);
  free(win->current_directory);
  sg_image_loader_free(win->image_loader);
  g_object_unref(win->css_provider);
  g_free(win);
}

GtkWindow *sg_app_window_get_gtk_window(SgAppWindow *win) { return GTK_WINDOW(win->win); }
SgBackend *sg_app_window_get_backend(SgAppWindow *win) { return win->backend; }
SgImageLoader *sg_app_window_get_image_loader(SgAppWindow *win) { return win->image_loader; }
SgPublicConfig sg_app_window_get_config(SgAppWindow *win) { return sg_backend_get_public_config(win->backend); }
const char *sg_app_window_get_directory(SgAppWindow *win) { return win->current_directory; }

const SgUiEntry *sg_app_window_get_entries(SgAppWindow *win, size_t *out_count) {
  if (out_count) *out_count = win->entry_count;
  return win->entries;
}

const SgUiEntry *sg_app_window_find_entry(SgAppWindow *win, const char *date) {
  ssize_t idx = find_entry_index(win, date);
  return idx >= 0 ? &win->entries[idx] : NULL;
}

static gboolean on_hide_snackbar(gpointer ud) {
  SgAppWindow *win = ud;
  win->snackbar_timer_id = 0;
  if (win->alive) gtk_revealer_set_reveal_child(GTK_REVEALER(win->snackbar_revealer), FALSE);
  return G_SOURCE_REMOVE;
}

void sg_app_window_show_snackbar(SgAppWindow *win, const char *message) {
  if (!win || !win->alive || !message || !message[0]) return;
  gtk_label_set_text(GTK_LABEL(win->snackbar_lbl), message);
  gtk_revealer_set_reveal_child(GTK_REVEALER(win->snackbar_revealer), TRUE);
  if (win->snackbar_timer_id) g_source_remove(win->snackbar_timer_id);
  win->snackbar_timer_id = g_timeout_add(2800, on_hide_snackbar, win);
}

void sg_app_window_set_save_status(SgAppWindow *win, const char *state_cls, const char *text) {
  if (!win || !win->alive) return;
  gtk_widget_remove_css_class(win->save_status_box, "saving");
  gtk_widget_remove_css_class(win->save_status_box, "saved");
  gtk_widget_remove_css_class(win->save_status_box, "error");
  if (state_cls && state_cls[0]) gtk_widget_add_css_class(win->save_status_box, state_cls);
  gtk_label_set_text(GTK_LABEL(win->save_status_lbl), text ? text : "就绪");
}

void sg_app_window_refresh_theme(SgAppWindow *win) {
  if (!win || !win->alive) return;
  SgPublicConfig pub = sg_backend_get_public_config(win->backend);
  int parse_errs = 0;
  sg_md3_apply_theme(win->css_provider, pub.dark_mode, pub.zoom,
                     pub.background_transparency, &parse_errs);
  if (win->wayland_blur) {
    sg_gtk_wayland_blur_set_enabled(win->wayland_blur, pub.background_transparency > 0);
  }
  if (pub.show_navigator) gtk_widget_add_css_class(win->quick_nav_toggle_btn, "active");
  else gtk_widget_remove_css_class(win->quick_nav_toggle_btn, "active");
  sg_public_config_free(&pub);
}

void sg_app_window_apply_config_update(SgAppWindow *win, const SgPublicConfig *pub) {
  (void)pub;
  sg_app_window_refresh_theme(win);
  broadcast_entries_to_views(win);
}

void sg_app_window_set_active_view(SgAppWindow *win, SgAppViewId view, const char *target_month) {
  if (!win || !win->alive) return;
  sg_timeline_view_flush_pending_edit(win->timeline_view);
  win->active_view = view;

  for (int i = 0; i < 6; i++) {
    if (i == (int)view) gtk_widget_add_css_class(win->nav_btns[i], "active");
    else gtk_widget_remove_css_class(win->nav_btns[i], "active");
  }
  gtk_label_set_text(GTK_LABEL(win->view_title_lbl), VIEW_TITLES[view]);

  bool is_timeline = (view == SG_VIEW_DIARY || view == SG_VIEW_GALLERY);
  gtk_widget_set_visible(win->quick_nav_toggle_btn, is_timeline);

  if (is_timeline) {
    sg_timeline_view_set_gallery_mode(win->timeline_view, view == SG_VIEW_GALLERY);
    gtk_stack_set_visible_child_name(GTK_STACK(win->view_stack), "diary");
    rebuild_quick_navigator(win, target_month);
    if (target_month && target_month[0]) sg_timeline_view_scroll_to_month(win->timeline_view, target_month);
  } else {
    gtk_stack_set_visible_child_name(GTK_STACK(win->view_stack), VIEW_IDS[view]);
    rebuild_quick_navigator(win, NULL);
    if (view == SG_VIEW_ANALYSIS && !win->analysis_loaded_once) {
      win->analysis_loaded_once = true;
      sg_analysis_view_load(win->analysis_view, false);
    } else if (view == SG_VIEW_TRASH) {
      sg_trash_view_refresh(win->trash_view);
    }
  }
}

void sg_app_window_choose_directory(SgAppWindow *win) {
  sg_linux_choose_directory(GTK_WINDOW(win->win), win->current_directory, on_dir_chosen, win);
}

void sg_app_window_reload_directory(SgAppWindow *win) {
  if (!win || !win->alive) return;
  if (!sg_backend_has_directory(win->backend)) {
    gtk_stack_set_visible_child_name(GTK_STACK(win->main_content_stack), "welcome");
    clear_entries_array(win);
    broadcast_entries_to_views(win);
    return;
  }

  gtk_stack_set_visible_child_name(GTK_STACK(win->main_content_stack), "workspace");
  sg_image_loader_clear_cache(win->image_loader);

  char *root = NULL;
  SgEntrySummary *summaries = NULL;
  size_t count = 0;
  SgError err = {0};
  if (!sg_backend_list_entries(win->backend, &root, &summaries, &count, &err)) {
    sg_app_window_show_snackbar(win, err.message[0] ? err.message : "扫描日记目录失败");
    return;
  }

  free(win->current_directory);
  win->current_directory = root;

  clear_entries_array(win);
  if (count > 0) {
    win->entries = calloc(count, sizeof(SgUiEntry));
    win->entry_count = count;
    for (size_t i = 0; i < count; i++) {
      snprintf(win->entries[i].date, sizeof(win->entries[i].date), "%s", summaries[i].date);
      win->entries[i].has_saved_location = summaries[i].has_saved_location;
      if (summaries[i].has_saved_location) win->entries[i].saved_location = summaries[i].saved_location;
    }
  }
  free(summaries);

  win->analysis_loaded_once = false;
  broadcast_entries_to_views(win);
  if (win->active_view == SG_VIEW_TRASH) sg_trash_view_refresh(win->trash_view);
  else if (win->active_view == SG_VIEW_ANALYSIS) sg_analysis_view_load(win->analysis_view, false);
}

void sg_app_window_open_settings(SgAppWindow *win) {
  sg_dialogs_open_settings(win->dialog_host);
}

void sg_app_window_open_date_dialog(SgAppWindow *win) {
  sg_dialogs_open_date_picker(win->dialog_host);
}

void sg_app_window_create_entry(SgAppWindow *win, const char *date) {
  if (!win || !sg_is_valid_diary_date(date)) return;
  if (!sg_backend_has_directory(win->backend)) {
    sg_app_window_choose_directory(win);
    return;
  }
  sg_dialogs_open_compose(win->dialog_host, date);
}

void sg_app_window_open_compose(SgAppWindow *win, const char *date) {
  sg_dialogs_open_compose(win->dialog_host, date);
}

void sg_app_window_open_timeline_date(SgAppWindow *win, const char *date) {
  if (!win || !date) return;
  sg_app_window_set_active_view(win, SG_VIEW_DIARY, NULL);
  sg_timeline_view_scroll_to_date(win->timeline_view, date, false);
}

typedef struct DelEntryCtx {
  SgAppWindow *win;
  char date[11];
} DelEntryCtx;

static void on_delete_entry_confirmed(bool confirmed, void *ud) {
  DelEntryCtx *ctx = ud;
  if (confirmed && ctx->win && ctx->win->alive) {
    SgTrashMoveResult res = {0};
    SgError err = {0};
    if (sg_backend_delete_entry(ctx->win->backend, ctx->date, &res, &err)) {
      sg_app_window_on_entry_deleted(ctx->win, ctx->date);
      sg_app_window_show_snackbar(ctx->win, "已移入回收站");
    } else {
      sg_app_window_show_snackbar(ctx->win, err.message[0] ? err.message : "删除日记失败");
    }
    sg_trash_move_result_free(&res);
  }
  g_free(ctx);
}

void sg_app_window_request_delete_entry(SgAppWindow *win, const char *date) {
  if (!win || !date) return;
  DelEntryCtx *ctx = g_new0(DelEntryCtx, 1);
  ctx->win = win;
  snprintf(ctx->date, sizeof(ctx->date), "%s", date);

  char *msg = g_strdup_printf("将 %s 的日记移入本地回收站，可随时在“回收站”视图恢复。", date);
  sg_dialogs_confirm(win, "删除日记", msg, "移入回收站", true, on_delete_entry_confirmed, ctx);
  g_free(msg);
}

void sg_app_window_open_image_preview(SgAppWindow *win, const char *date, size_t index) {
  sg_dialogs_open_image_preview(win->dialog_host, date, index);
}

void sg_app_window_open_saved_location(SgAppWindow *win, const char *date) {
  char *url = NULL;
  SgError err = {0};
  if (sg_backend_get_entry_location_url(win->backend, date, &url, &err) && url) {
    sg_linux_open_uri(GTK_WINDOW(win->win), url);
    free(url);
  } else {
    sg_app_window_show_snackbar(win, err.message[0] ? err.message : "无法生成高德地图链接");
  }
}

void sg_app_window_search_from_insight(SgAppWindow *win, const char *needle) {
  if (!win) return;
  if (needle && needle[0]) sg_app_window_set_active_view(win, SG_VIEW_DIARY, NULL);
  gtk_editable_set_text(GTK_EDITABLE(win->search_entry), needle ? needle : "");
  if (win->search_timer_id) {
    g_source_remove(win->search_timer_id);
    win->search_timer_id = 0;
  }
  gtk_widget_set_visible(win->search_clear_btn, needle && needle[0] != '\0');
  sg_timeline_view_set_search_query(win->timeline_view, needle ? needle : "");
  rebuild_quick_navigator(win, NULL);
}

void sg_app_window_open_location_migration(SgAppWindow *win) {
  sg_dialogs_open_location_migration(win->dialog_host);
}

void sg_app_window_open_location_map(SgAppWindow *win, const SgAnalysisInsights *insights) {
  sg_dialogs_open_location_map(win->dialog_host, insights);
}

void sg_app_window_reload_analysis(SgAppWindow *win, bool force) {
  sg_analysis_view_load(win->analysis_view, force);
}

static int cmp_ui_entry_desc(const void *a, const void *b) {
  const SgUiEntry *ea = a;
  const SgUiEntry *eb = b;
  return strcmp(eb->date, ea->date);
}

void sg_app_window_on_entry_updated(SgAppWindow *win, const char *date,
                                    const SgDiaryEntryData *parsed,
                                    bool has_loc, const SgSavedLocation *loc) {
  if (!win || !date || !parsed) return;
  ssize_t idx = find_entry_index(win, date);
  bool added = (idx < 0);
  if (added) {
    win->entries = realloc(win->entries, (win->entry_count + 1) * sizeof(SgUiEntry));
    idx = (ssize_t)win->entry_count;
    memset(&win->entries[idx], 0, sizeof(SgUiEntry));
    snprintf(win->entries[idx].date, sizeof(win->entries[idx].date), "%s", date);
    win->entry_count++;
  }

  SgUiEntry *slot = &win->entries[idx];
  sg_diary_entry_data_free(&slot->parsed);
  slot->parsed = sg_parse_diary_entry(date, parsed->content ? parsed->content : "");
  slot->loaded = true;
  slot->has_saved_location = has_loc;
  if (has_loc && loc) slot->saved_location = *loc;

  if (added) {
    qsort(win->entries, win->entry_count, sizeof(SgUiEntry), cmp_ui_entry_desc);
    broadcast_entries_to_views(win);
  } else {
    sg_timeline_view_notify_entry_changed(win->timeline_view, date);
    sg_wander_view_notify_entry_changed(win->wander_view, date);
  }
}

void sg_app_window_on_entry_deleted(SgAppWindow *win, const char *date) {
  if (!win || !date) return;
  ssize_t idx = find_entry_index(win, date);
  if (idx < 0) return;
  sg_diary_entry_data_free(&win->entries[idx].parsed);
  if ((size_t)idx + 1 < win->entry_count) {
    memmove(&win->entries[idx], &win->entries[idx + 1],
            (win->entry_count - (size_t)idx - 1) * sizeof(SgUiEntry));
  }
  win->entry_count--;
  sg_image_loader_invalidate_date(win->image_loader, date);
  broadcast_entries_to_views(win);
}

void sg_app_window_on_entry_restored(SgAppWindow *win, const char *date) {
  (void)date;
  sg_app_window_reload_directory(win);
}

void sg_app_window_on_analysis_progress(SgAppWindow *win, const SgAnalysisProgress *progress) {
  if (win && win->alive && win->analysis_view) {
    sg_analysis_view_on_progress(win->analysis_view, progress);
  }
}

void sg_app_window_present_confirm(SgAppWindow *app_win, const char *title, const char *message,
                                   const char *confirm_label, bool danger,
                                   SgConfirmFn cb, void *user_data) {
  if (app_win && app_win->dialog_host) {
    sg_dialog_host_open_confirm(app_win->dialog_host, title, message, confirm_label, danger, cb, user_data);
  }
}

void sg_app_window_present_year_picker(SgAppWindow *app_win, int current_year,
                                       SgYearSelectedFn cb, void *user_data) {
  if (app_win && app_win->dialog_host) {
    sg_dialogs_open_year_picker(app_win->dialog_host, current_year, cb, user_data);
  }
}

void sg_app_window_format_weekday(const char *date, char *out, size_t out_size) {
  static const char *wd[7] = {"周一", "周二", "周三", "周四", "周五", "周六", "周日"};
  if (!sg_is_valid_diary_date(date)) {
    snprintf(out, out_size, "日记");
    return;
  }
  int y = 0, m = 0, d = 0;
  sscanf(date, "%d-%d-%d", &y, &m, &d);
  int w = sg_weekday_monday_first(y, m, d);
  snprintf(out, out_size, "%s", (w >= 0 && w < 7) ? wd[w] : "日记");
}

void sg_app_window_format_full_date(const char *date, char *out, size_t out_size) {
  if (!sg_is_valid_diary_date(date)) {
    snprintf(out, out_size, "%s", date ? date : "");
    return;
  }
  int y = 0, m = 0, d = 0;
  sscanf(date, "%d-%d-%d", &y, &m, &d);
  char wd[16];
  sg_app_window_format_weekday(date, wd, sizeof(wd));
  snprintf(out, out_size, "%d年%d月%d日 · %s", y, m, d, wd);
}

void sg_app_window_format_short_month(const char *date, char *out, size_t out_size) {
  if (!date || strlen(date) < 7) {
    if (out_size > 0) out[0] = '\0';
    return;
  }
  int m = atoi(date + 5);
  snprintf(out, out_size, "%d月", m);
}
