#include "ui/gtk4/analysis_view.h"
#include "shiguang/core/analysis_store.h"
#include "shiguang/core/util.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/icons.h"
#include "ui/gtk4/theme_md3.h"
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

struct SgAnalysisView {
  SgAppWindow *app_win;
  GtkWidget *scrolled;
  GtkWidget *outer;

  GtkWidget *all_btn;
  GtkWidget *yr_btn;
  GtkWidget *start_entry;
  GtkWidget *end_entry;
  GtkWidget *sync_meta_lbl;

  GtkWidget *progress_box;
  GtkWidget *progress_bar;
  GtkWidget *progress_lbl;

  GtkWidget *body_box;

  bool alive;
  bool loading;
  guint req_seq;
  bool has_insights;
  SgAnalysisInsights insights;
};

static void clear_box(GtkWidget *box) {
  GtkWidget *c = gtk_widget_get_first_child(box);
  while (c) {
    GtkWidget *n = gtk_widget_get_next_sibling(c);
    gtk_box_remove(GTK_BOX(box), c);
    c = n;
  }
}

typedef struct BarDrawData {
  double ratio;
  bool dark_mode;
  bool use_tertiary;
} BarDrawData;

static void draw_bar_func(GtkDrawingArea *area, cairo_t *cr, int w, int h, gpointer ud) {
  (void)area;
  BarDrawData *bd = ud;
  const SgMd3Palette *p = sg_md3_palette_get(bd->dark_mode);
  GdkRGBA bg, fg;
  sg_md3_parse_hex_rgba(p->surface_container_highest, 1.0, &bg);
  sg_md3_parse_hex_rgba(bd->use_tertiary ? p->tertiary : p->primary, 1.0, &fg);

  double r = (double)h / 2.0;
  double gap = 4.0;
  double fill_w = (double)w * bd->ratio;
  if (bd->ratio > 0.0 && fill_w < (double)h) fill_w = (double)h;
  if (fill_w > (double)w) fill_w = (double)w;

  double track_start = bd->ratio > 0.0 ? (fill_w + gap) : 0.0;
  if (track_start + (double)h <= (double)w) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, (double)w - r, r, r, -G_PI / 2, G_PI / 2);
    cairo_arc(cr, track_start + r, r, r, G_PI / 2, 3 * G_PI / 2);
    cairo_close_path(cr);
    gdk_cairo_set_source_rgba(cr, &bg);
    cairo_fill(cr);
  }

  if (bd->ratio > 0.0 && fill_w > 0.5) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, fill_w - r, r, r, -G_PI / 2, G_PI / 2);
    cairo_arc(cr, r, r, r, G_PI / 2, 3 * G_PI / 2);
    cairo_close_path(cr);
    gdk_cairo_set_source_rgba(cr, &fg);
    cairo_fill(cr);
  }

  if (bd->ratio < 0.98 && (bd->ratio <= 0.0 || track_start + (double)h <= (double)w)) {
    cairo_new_sub_path(cr);
    cairo_arc(cr, (double)w - r, r, 2.0, 0.0, 2.0 * G_PI);
    gdk_cairo_set_source_rgba(cr, &fg);
    cairo_fill(cr);
  }
}

static GtkWidget *make_bar_widget(double ratio, bool dark_mode, bool use_tertiary) {
  GtkWidget *da = gtk_drawing_area_new();
  gtk_widget_set_hexpand(da, TRUE);
  gtk_widget_set_valign(da, GTK_ALIGN_CENTER);
  gtk_drawing_area_set_content_height(GTK_DRAWING_AREA(da), 12);
  BarDrawData *bd = g_new0(BarDrawData, 1);
  bd->ratio = ratio < 0.0 ? 0.0 : (ratio > 1.0 ? 1.0 : ratio);
  bd->dark_mode = dark_mode;
  bd->use_tertiary = use_tertiary;
  gtk_drawing_area_set_draw_func(GTK_DRAWING_AREA(da), draw_bar_func, bd, g_free);
  return da;
}

static GtkWidget *make_kpi_tile(const char *label, const char *value, const char *sub,
                                const char *card_cls, bool tertiary_val) {
  GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_add_css_class(card, card_cls && card_cls[0] ? card_cls : "sg-card-low");

  GtkWidget *l = gtk_label_new(label);
  gtk_widget_add_css_class(l, "sg-muted");
  gtk_widget_set_halign(l, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), l);

  GtkWidget *v = gtk_label_new(value);
  gtk_widget_add_css_class(v, "sg-kpi-value");
  if (tertiary_val) {
    gtk_widget_add_css_class(v, "sg-tertiary-text");
  }
  gtk_widget_set_halign(v, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(card), v);

  if (sub && sub[0]) {
    GtkWidget *s = gtk_label_new(sub);
    gtk_widget_add_css_class(s, "sg-muted");
    gtk_widget_set_halign(s, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(card), s);
  }
  return card;
}

static void on_term_chip_clicked(GtkButton *btn, gpointer ud) {
  SgAnalysisView *view = ud;
  const char *term = g_object_get_data(G_OBJECT(btn), "sg-term");
  if (term) sg_app_window_search_from_insight(view->app_win, term);
}

static void on_month_row_clicked(GtkButton *btn, gpointer ud) {
  SgAnalysisView *view = ud;
  const char *mk = g_object_get_data(G_OBJECT(btn), "sg-month");
  if (mk) sg_app_window_set_active_view(view->app_win, SG_VIEW_DIARY, mk);
}

static void on_open_map_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  SgAnalysisView *view = ud;
  if (view->has_insights) sg_app_window_open_location_map(view->app_win, &view->insights);
}

static void on_open_migration_clicked(GtkButton *btn, gpointer ud) {
  (void)btn;
  sg_app_window_open_location_migration(((SgAnalysisView *)ud)->app_win);
}

static void render_insights(SgAnalysisView *view) {
  clear_box(view->body_box);
  if (!view->has_insights) {
    GtkWidget *empty = gtk_label_new("点击“刷新分析”统计当前日记本内容、写作趋势与地点足迹。");
    gtk_widget_add_css_class(empty, "sg-muted");
    gtk_widget_set_halign(empty, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(view->body_box), empty);
    return;
  }

  const SgAnalysisInsights *in = &view->insights;
  SgPublicConfig cfg = sg_app_window_get_config(view->app_win);

  if (in->synchronized_at && in->synchronized_at[0]) {
    char *m = g_strdup_printf("已索引 %d 篇 · 最近同步 %s", in->indexed_entries, in->synchronized_at);
    gtk_label_set_text(GTK_LABEL(view->sync_meta_lbl), m);
    g_free(m);
  }

  /* 1. KPI Grid */
  GtkWidget *kpi_flow = gtk_flow_box_new();
  gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(kpi_flow), GTK_SELECTION_NONE);
  gtk_flow_box_set_homogeneous(GTK_FLOW_BOX(kpi_flow), TRUE);
  gtk_flow_box_set_min_children_per_line(GTK_FLOW_BOX(kpi_flow), 2);
  gtk_flow_box_set_max_children_per_line(GTK_FLOW_BOX(kpi_flow), 3);
  gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(kpi_flow), 12);
  gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(kpi_flow), 12);

  char v1[64], s1[64], v2[64], s2[64], v3[64], s3[64], v4[64], s4[64], v5[64], s5[64], v6[64], s6[64];
  snprintf(v1, sizeof(v1), "%d 篇", in->entry_count);
  snprintf(s1, sizeof(s1), "%s 至 %s",
           in->first_date && in->first_date[0] ? in->first_date : "—",
           in->last_date && in->last_date[0] ? in->last_date : "—");
  snprintf(v2, sizeof(v2), "%d 词", in->word_count);
  snprintf(s2, sizeof(s2), "%d 字符 · %d 段 · %d 句", in->character_count, in->paragraph_count, in->sentence_count);
  snprintf(v3, sizeof(v3), "%d 天", in->active_days);
  snprintf(s3, sizeof(s3), "区间覆盖率 %.1f%%（共 %d 天）", in->coverage_rate * 100.0, in->calendar_days);
  snprintf(v4, sizeof(v4), "%d 天", in->longest_streak);
  snprintf(s4, sizeof(s4), "当前连续记录 %d 天", in->current_streak);
  snprintf(v5, sizeof(v5), "%d 词/篇", in->average_words_per_entry);
  snprintf(s5, sizeof(s5), "基于所选时间区间");
  snprintf(v6, sizeof(v6), "%d 处", in->locations.geocoded_entry_count);
  snprintf(s6, sizeof(s6), "地点提及 %d 篇（唯一地点 %d）",
           in->locations.location_entry_count, in->locations.unique_location_count);

  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("记录规模", v1, s1, "sg-card-accent", false));
  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("表达体量", v2, s2, "sg-card-low", false));
  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("时间覆盖", v3, s3, "sg-card-low", false));
  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("最长连续打卡", v4, s4, "sg-card-low", false));
  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("平均篇幅", v5, s5, "sg-card-low", false));
  gtk_flow_box_append(GTK_FLOW_BOX(kpi_flow), make_kpi_tile("已定位日记", v6, s6, "sg-card-low", true));
  gtk_box_append(GTK_BOX(view->body_box), kpi_flow);

  /* 2. Highlights */
  SgStringList hl;
  sg_string_list_init(&hl);
  sg_build_analysis_highlights(in, &hl);
  if (hl.count > 0) {
    GtkWidget *hl_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(hl_card, "sg-card");
    GtkWidget *ht = gtk_label_new("洞察摘要");
    gtk_widget_add_css_class(ht, "sg-bubble-weekday");
    gtk_widget_set_halign(ht, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(hl_card), ht);
    for (size_t i = 0; i < hl.count; i++) {
      GtkWidget *row = gtk_label_new(hl.items[i]);
      gtk_label_set_wrap(GTK_LABEL(row), TRUE);
      gtk_label_set_xalign(GTK_LABEL(row), 0.0f);
      gtk_box_append(GTK_BOX(hl_card), row);
    }
    gtk_box_append(GTK_BOX(view->body_box), hl_card);
  }
  sg_string_list_free(&hl);

  /* 3. Monthly Distribution */
  if (in->monthly_count > 0) {
    GtkWidget *m_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(m_card, "sg-card");
    GtkWidget *mt = gtk_label_new("月度写作趋势（点击月份跳转到时间轴）");
    gtk_widget_add_css_class(mt, "sg-bubble-weekday");
    gtk_widget_set_halign(mt, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(m_card), mt);

    int max_m = 1;
    for (size_t i = 0; i < in->monthly_count; i++) {
      if (in->monthly[i].entry_count > max_m) max_m = in->monthly[i].entry_count;
    }

    size_t start_idx = in->monthly_count > 24 ? in->monthly_count - 24 : 0;
    for (size_t i = start_idx; i < in->monthly_count; i++) {
      const SgMonthlyStat *ms = &in->monthly[i];
      GtkWidget *btn = gtk_button_new();
      gtk_widget_add_css_class(btn, "sg-text-btn");
      GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
      GtkWidget *ml = gtk_label_new(ms->month);
      gtk_widget_set_size_request(ml, 72, -1);
      gtk_label_set_xalign(GTK_LABEL(ml), 0.0f);
      gtk_box_append(GTK_BOX(row), ml);
      gtk_box_append(GTK_BOX(row), make_bar_widget((double)ms->entry_count / (double)max_m, cfg.dark_mode, false));

      char *info = g_strdup_printf("%d 篇 · %d 词", ms->entry_count, ms->word_count);
      GtkWidget *il = gtk_label_new(info);
      gtk_widget_add_css_class(il, "sg-muted");
      gtk_widget_set_size_request(il, 118, -1);
      gtk_label_set_xalign(GTK_LABEL(il), 1.0f);
      gtk_box_append(GTK_BOX(row), il);
      g_free(info);

      gtk_button_set_child(GTK_BUTTON(btn), row);
      g_object_set_data_full(G_OBJECT(btn), "sg-month", g_strdup(ms->month), g_free);
      g_signal_connect(btn, "clicked", G_CALLBACK(on_month_row_clicked), view);
      gtk_box_append(GTK_BOX(m_card), btn);
    }
    gtk_box_append(GTK_BOX(view->body_box), m_card);
  }

  /* 4. Weekday Distribution */
  {
    static const char *wd_labels[7] = {"周一", "周二", "周三", "周四", "周五", "周六", "周日"};
    int max_w = 1;
    for (int i = 0; i < 7; i++) {
      if (in->weekdays[i].entry_count > max_w) max_w = in->weekdays[i].entry_count;
    }
    GtkWidget *w_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(w_card, "sg-card");
    GtkWidget *wt = gtk_label_new("星期活跃分布");
    gtk_widget_add_css_class(wt, "sg-bubble-weekday");
    gtk_widget_set_halign(wt, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(w_card), wt);

    for (int i = 0; i < 7; i++) {
      GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
      GtkWidget *wl = gtk_label_new(wd_labels[i]);
      gtk_widget_set_size_request(wl, 48, -1);
      gtk_label_set_xalign(GTK_LABEL(wl), 0.0f);
      gtk_box_append(GTK_BOX(row), wl);
      gtk_box_append(GTK_BOX(row), make_bar_widget((double)in->weekdays[i].entry_count / (double)max_w,
                                                   cfg.dark_mode, false));
      char *wi = g_strdup_printf("%d 篇 · %d 词",
                                 in->weekdays[i].entry_count, in->weekdays[i].word_count);
      GtkWidget *wil = gtk_label_new(wi);
      gtk_widget_add_css_class(wil, "sg-muted");
      gtk_widget_set_size_request(wil, 118, -1);
      gtk_label_set_xalign(GTK_LABEL(wil), 1.0f);
      gtk_box_append(GTK_BOX(row), wil);
      g_free(wi);
      gtk_box_append(GTK_BOX(w_card), row);
    }
    gtk_box_append(GTK_BOX(view->body_box), w_card);
  }

  /* 5. Location Insights */
  {
    GtkWidget *l_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(l_card, "sg-card");

    GtkWidget *lhdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
    GtkWidget *lt = gtk_label_new("地点足迹与地理编码");
    gtk_widget_add_css_class(lt, "sg-bubble-weekday");
    gtk_widget_set_hexpand(lt, TRUE);
    gtk_widget_set_halign(lt, GTK_ALIGN_START);
    gtk_widget_set_valign(lt, GTK_ALIGN_CENTER);
    gtk_box_append(GTK_BOX(lhdr), lt);

    GtkWidget *mig_btn = gtk_button_new_with_label("地点迁移整理");
    gtk_widget_set_name(mig_btn, "analysis-open-mig");
    gtk_widget_add_css_class(mig_btn, "sg-tonal-btn");
    gtk_widget_set_valign(mig_btn, GTK_ALIGN_CENTER);
    g_signal_connect(mig_btn, "clicked", G_CALLBACK(on_open_migration_clicked), view);
    gtk_box_append(GTK_BOX(lhdr), mig_btn);

    GtkWidget *map_btn = gtk_button_new();
    gtk_widget_set_name(map_btn, "analysis-open-map");
    gtk_widget_add_css_class(map_btn, "sg-primary-btn");
    gtk_widget_set_valign(map_btn, GTK_ALIGN_CENTER);
    GtkWidget *mbox = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
    gtk_box_append(GTK_BOX(mbox), sg_icon_widget_new(SG_ICON_MAP, 15));
    gtk_box_append(GTK_BOX(mbox), gtk_label_new("静态地图"));
    gtk_button_set_child(GTK_BUTTON(map_btn), mbox);
    gtk_widget_set_sensitive(map_btn, in->locations.map_point_count > 0);
    g_signal_connect(map_btn, "clicked", G_CALLBACK(on_open_map_clicked), view);
    gtk_box_append(GTK_BOX(lhdr), map_btn);

    gtk_box_append(GTK_BOX(l_card), lhdr);

    char *lsum = g_strdup_printf(
      "包含地点日记 %d 篇 · 已地理编码 %d 篇 · 待迁移/未定位 %d 篇 · 涉及行政区 %d 个",
      in->locations.location_entry_count, in->locations.geocoded_entry_count,
      in->locations.unresolved_entry_count, in->locations.unique_district_count);
    GtkWidget *ls_lbl = gtk_label_new(lsum);
    gtk_widget_add_css_class(ls_lbl, "sg-muted");
    gtk_widget_set_halign(ls_lbl, GTK_ALIGN_START);
    gtk_label_set_wrap(GTK_LABEL(ls_lbl), TRUE);
    gtk_box_append(GTK_BOX(l_card), ls_lbl);
    g_free(lsum);

    if (in->locations.top_location_count > 0) {
      GtkWidget *flow = gtk_flow_box_new();
      gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
      gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 6);
      gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 6);
      for (size_t i = 0; i < in->locations.top_location_count; i++) {
        const SgLocationStat *ls = &in->locations.top_locations[i];
        char *txt = g_strdup_printf("%s · %d", ls->name, ls->entry_count);
        GtkWidget *chip = gtk_button_new_with_label(txt);
        gtk_widget_add_css_class(chip, "sg-chip-btn");
        g_object_set_data_full(G_OBJECT(chip), "sg-term", g_strdup(ls->name), g_free);
        g_signal_connect(chip, "clicked", G_CALLBACK(on_term_chip_clicked), view);
        gtk_flow_box_append(GTK_FLOW_BOX(flow), chip);
        g_free(txt);
      }
      gtk_box_append(GTK_BOX(l_card), flow);
    }

    if (in->locations.district_count > 0) {
      int max_d = 1;
      for (size_t i = 0; i < in->locations.district_count; i++) {
        if (in->locations.districts[i].entry_count > max_d) max_d = in->locations.districts[i].entry_count;
      }
      size_t dn = in->locations.district_count > 8 ? 8 : in->locations.district_count;
      for (size_t i = 0; i < dn; i++) {
        GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
        GtkWidget *dl = gtk_label_new(in->locations.districts[i].name);
        gtk_widget_set_size_request(dl, 120, -1);
        gtk_label_set_xalign(GTK_LABEL(dl), 0.0f);
        gtk_label_set_ellipsize(GTK_LABEL(dl), PANGO_ELLIPSIZE_END);
        gtk_box_append(GTK_BOX(row), dl);
        gtk_box_append(GTK_BOX(row), make_bar_widget((double)in->locations.districts[i].entry_count / (double)max_d,
                                                     cfg.dark_mode, true));
        char *dc = g_strdup_printf("%d 篇", in->locations.districts[i].entry_count);
        GtkWidget *dcl = gtk_label_new(dc);
        gtk_widget_add_css_class(dcl, "sg-muted");
        gtk_box_append(GTK_BOX(row), dcl);
        g_free(dc);
        gtk_box_append(GTK_BOX(l_card), row);
      }
    }
    gtk_box_append(GTK_BOX(view->body_box), l_card);
  }

  /* 6. Word Cloud & Top Terms */
  if (in->top_term_count > 0) {
    GtkWidget *t_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_widget_add_css_class(t_card, "sg-card");
    GtkWidget *tt = gtk_label_new("高频关键词词云（点击筛选相关日记）");
    gtk_widget_add_css_class(tt, "sg-bubble-weekday");
    gtk_widget_set_halign(tt, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(t_card), tt);

    GtkWidget *flow = gtk_flow_box_new();
    gtk_flow_box_set_selection_mode(GTK_FLOW_BOX(flow), GTK_SELECTION_NONE);
    gtk_flow_box_set_row_spacing(GTK_FLOW_BOX(flow), 8);
    gtk_flow_box_set_column_spacing(GTK_FLOW_BOX(flow), 8);

    size_t n_cloud = in->top_term_count > 36 ? 36 : in->top_term_count;
    for (size_t i = 0; i < n_cloud; i++) {
      const SgTopTerm *t = &in->top_terms[i];
      char *lbl = g_strdup_printf("%s (%d)", t->term, t->count);
      GtkWidget *chip = gtk_button_new_with_label(lbl);
      gtk_widget_add_css_class(chip, i < 12 ? "sg-tonal-btn" : "sg-chip-btn");
      g_object_set_data_full(G_OBJECT(chip), "sg-term", g_strdup(t->term), g_free);
      g_signal_connect(chip, "clicked", G_CALLBACK(on_term_chip_clicked), view);
      gtk_flow_box_append(GTK_FLOW_BOX(flow), chip);
      g_free(lbl);
    }
    gtk_box_append(GTK_BOX(t_card), flow);
    gtk_box_append(GTK_BOX(view->body_box), t_card);
  }

  /* 7. Term Associations */
  if (in->association_count > 0) {
    GtkWidget *a_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_widget_add_css_class(a_card, "sg-card");
    GtkWidget *at = gtk_label_new("关联概念共现");
    gtk_widget_add_css_class(at, "sg-bubble-weekday");
    gtk_widget_set_halign(at, GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(a_card), at);

    size_t an = in->association_count > 12 ? 12 : in->association_count;
    for (size_t i = 0; i < an; i++) {
      const SgTermAssociation *a = &in->associations[i];
      GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
      gtk_widget_add_css_class(row, "sg-assoc-row");
      char *pair = g_strdup_printf("%s  ↔  %s", a->left, a->right);
      GtkWidget *pl = gtk_label_new(pair);
      gtk_widget_set_hexpand(pl, TRUE);
      gtk_widget_set_halign(pl, GTK_ALIGN_START);
      gtk_box_append(GTK_BOX(row), pl);
      g_free(pair);

      char *stats = g_strdup_printf("共现 %d 天 · 提升度 %.2f", a->support_days, a->lift);
      GtkWidget *sl = gtk_label_new(stats);
      gtk_widget_add_css_class(sl, "sg-muted");
      gtk_box_append(GTK_BOX(row), sl);
      g_free(stats);
      gtk_box_append(GTK_BOX(a_card), row);
    }
    gtk_box_append(GTK_BOX(view->body_box), a_card);
  }
  sg_public_config_free(&cfg);
}

typedef struct InsightsTaskData {
  SgBackend *backend;
  char *start;
  char *end;
  bool force_reindex;
} InsightsTaskData;

static void insights_task_data_free(gpointer p) {
  InsightsTaskData *td = p;
  if (!td) return;
  g_free(td->start);
  g_free(td->end);
  g_free(td);
}

static void insights_worker(GTask *task, gpointer src, gpointer task_data, GCancellable *c) {
  (void)src;
  (void)c;
  InsightsTaskData *td = task_data;
  SgAnalysisInsights *res = g_new0(SgAnalysisInsights, 1);
  SgError err = {0};
  if (!sg_backend_get_insights(td->backend,
                               (td->start && td->start[0]) ? td->start : NULL,
                               (td->end && td->end[0]) ? td->end : NULL,
                               48, td->force_reindex, res, &err)) {
    sg_analysis_insights_free(res);
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

typedef struct InsightsCbCtx {
  SgAnalysisView *view;
  guint seq;
} InsightsCbCtx;

static void on_insights_done(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  InsightsCbCtx *ctx = ud;
  GError *gerr = NULL;
  SgAnalysisInsights *res = g_task_propagate_pointer(G_TASK(result), &gerr);
  SgAnalysisView *view = ctx->view;

  if (view && view->alive && ctx->seq == view->req_seq) {
    view->loading = false;
    gtk_widget_set_visible(view->progress_box, FALSE);
    if (res) {
      if (view->has_insights) sg_analysis_insights_free(&view->insights);
      view->insights = *res;
      view->has_insights = true;
      g_free(res);
      render_insights(view);
    } else {
      sg_app_window_show_snackbar(view->app_win, gerr ? gerr->message : "加载数据分析失败");
    }
  } else if (res) {
    sg_analysis_insights_free(res);
    g_free(res);
  }
  g_clear_error(&gerr);
  g_free(ctx);
}

static void on_refresh_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_analysis_view_load((SgAnalysisView *)ud, false);
}

static void on_reindex_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_analysis_view_load((SgAnalysisView *)ud, true);
}

static void on_preset_all(GtkButton *b, gpointer ud) {
  (void)b;
  SgAnalysisView *view = ud;
  gtk_widget_add_css_class(view->all_btn, "active");
  gtk_widget_remove_css_class(view->yr_btn, "active");
  gtk_editable_set_text(GTK_EDITABLE(view->start_entry), "");
  gtk_editable_set_text(GTK_EDITABLE(view->end_entry), "");
  sg_analysis_view_load(view, false);
}

static void on_preset_this_year(GtkButton *b, gpointer ud) {
  (void)b;
  SgAnalysisView *view = ud;
  gtk_widget_add_css_class(view->yr_btn, "active");
  gtk_widget_remove_css_class(view->all_btn, "active");
  char today[11];
  sg_today_local_date(today);
  char s[11], e[11];
  snprintf(s, sizeof(s), "%.4s-01-01", today);
  snprintf(e, sizeof(e), "%.4s-12-31", today);
  gtk_editable_set_text(GTK_EDITABLE(view->start_entry), s);
  gtk_editable_set_text(GTK_EDITABLE(view->end_entry), e);
  sg_analysis_view_load(view, false);
}

SgAnalysisView *sg_analysis_view_new(SgAppWindow *app_win) {
  SgAnalysisView *view = g_new0(SgAnalysisView, 1);
  view->app_win = app_win;
  view->alive = true;

  view->outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
  gtk_widget_set_margin_start(view->outer, 24);
  gtk_widget_set_margin_end(view->outer, 24);
  gtk_widget_set_margin_top(view->outer, 18);
  gtk_widget_set_margin_bottom(view->outer, 28);

  /* Filter & controls card */
  GtkWidget *ctrl = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_widget_add_css_class(ctrl, "sg-card");

  GtkWidget *row1 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10);
  GtkWidget *title = gtk_label_new("数据分析与词汇洞察");
  gtk_widget_add_css_class(title, "sg-view-title");
  gtk_box_append(GTK_BOX(row1), title);

  view->sync_meta_lbl = gtk_label_new("");
  gtk_widget_add_css_class(view->sync_meta_lbl, "sg-muted");
  gtk_widget_set_hexpand(view->sync_meta_lbl, TRUE);
  gtk_widget_set_halign(view->sync_meta_lbl, GTK_ALIGN_END);
  gtk_box_append(GTK_BOX(row1), view->sync_meta_lbl);
  gtk_box_append(GTK_BOX(ctrl), row1);

  GtkWidget *row2 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  view->all_btn = gtk_button_new_with_label("全部");
  gtk_widget_add_css_class(view->all_btn, "sg-chip-btn");
  gtk_widget_add_css_class(view->all_btn, "sg-btn-group-start");
  gtk_widget_add_css_class(view->all_btn, "active");
  g_signal_connect(view->all_btn, "clicked", G_CALLBACK(on_preset_all), view);

  view->yr_btn = gtk_button_new_with_label("今年");
  gtk_widget_add_css_class(view->yr_btn, "sg-chip-btn");
  gtk_widget_add_css_class(view->yr_btn, "sg-btn-group-end");
  g_signal_connect(view->yr_btn, "clicked", G_CALLBACK(on_preset_this_year), view);

  GtkWidget *preset_grp = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 2);
  gtk_widget_set_valign(preset_grp, GTK_ALIGN_CENTER);
  gtk_box_append(GTK_BOX(preset_grp), view->all_btn);
  gtk_box_append(GTK_BOX(preset_grp), view->yr_btn);

  view->start_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(view->start_entry), "起始 YYYY-MM-DD");
  gtk_widget_set_size_request(view->start_entry, 128, -1);
  gtk_widget_set_valign(view->start_entry, GTK_ALIGN_CENTER);

  view->end_entry = gtk_entry_new();
  gtk_entry_set_placeholder_text(GTK_ENTRY(view->end_entry), "结束 YYYY-MM-DD");
  gtk_widget_set_size_request(view->end_entry, 128, -1);
  gtk_widget_set_valign(view->end_entry, GTK_ALIGN_CENTER);

  gtk_box_append(GTK_BOX(row2), preset_grp);
  gtk_box_append(GTK_BOX(row2), view->start_entry);
  gtk_box_append(GTK_BOX(row2), view->end_entry);
  gtk_box_append(GTK_BOX(ctrl), row2);

  GtkWidget *row3 = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
  GtkWidget *spacer = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
  gtk_widget_set_hexpand(spacer, TRUE);

  GtkWidget *ref_btn = gtk_button_new_with_label("刷新分析");
  gtk_widget_set_name(ref_btn, "analysis-refresh");
  gtk_widget_add_css_class(ref_btn, "sg-primary-btn");
  gtk_widget_set_valign(ref_btn, GTK_ALIGN_CENTER);
  g_signal_connect(ref_btn, "clicked", G_CALLBACK(on_refresh_clicked), view);

  GtkWidget *rei_btn = gtk_button_new_with_label("重建索引");
  gtk_widget_set_name(rei_btn, "analysis-reindex");
  gtk_widget_add_css_class(rei_btn, "sg-tonal-btn");
  gtk_widget_set_valign(rei_btn, GTK_ALIGN_CENTER);
  g_signal_connect(rei_btn, "clicked", G_CALLBACK(on_reindex_clicked), view);

  gtk_box_append(GTK_BOX(row3), spacer);
  gtk_box_append(GTK_BOX(row3), rei_btn);
  gtk_box_append(GTK_BOX(row3), ref_btn);
  gtk_box_append(GTK_BOX(ctrl), row3);
  gtk_box_append(GTK_BOX(view->outer), ctrl);

  /* Live progress bar */
  view->progress_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
  gtk_widget_add_css_class(view->progress_box, "sg-card-low");
  view->progress_lbl = gtk_label_new("正在建立分析索引…");
  gtk_widget_set_halign(view->progress_lbl, GTK_ALIGN_START);
  view->progress_bar = gtk_progress_bar_new();
  gtk_box_append(GTK_BOX(view->progress_box), view->progress_lbl);
  gtk_box_append(GTK_BOX(view->progress_box), view->progress_bar);
  gtk_widget_set_visible(view->progress_box, FALSE);
  gtk_box_append(GTK_BOX(view->outer), view->progress_box);

  view->body_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
  gtk_box_append(GTK_BOX(view->outer), view->body_box);

  view->scrolled = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(view->scrolled),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(view->scrolled, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(view->scrolled), view->outer);

  render_insights(view);
  return view;
}

void sg_analysis_view_free(SgAnalysisView *view) {
  if (!view) return;
  view->alive = false;
  if (view->has_insights) sg_analysis_insights_free(&view->insights);
  g_free(view);
}

GtkWidget *sg_analysis_view_get_widget(SgAnalysisView *view) {
  return view->scrolled;
}

void sg_analysis_view_load(SgAnalysisView *view, bool force_reindex) {
  if (!view || !view->alive) return;
  SgBackend *backend = sg_app_window_get_backend(view->app_win);
  if (!backend || !sg_backend_has_directory(backend)) return;

  view->loading = true;
  view->req_seq++;
  gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(view->progress_bar), 0.0);
  gtk_label_set_text(GTK_LABEL(view->progress_lbl),
                     force_reindex ? "正在全量重建 SQLite 分词索引…" : "正在同步日记分析索引…");
  gtk_widget_set_visible(view->progress_box, TRUE);

  InsightsTaskData *td = g_new0(InsightsTaskData, 1);
  td->backend = backend;
  td->start = g_strdup(gtk_editable_get_text(GTK_EDITABLE(view->start_entry)));
  td->end = g_strdup(gtk_editable_get_text(GTK_EDITABLE(view->end_entry)));
  td->force_reindex = force_reindex;

  InsightsCbCtx *cb = g_new0(InsightsCbCtx, 1);
  cb->view = view;
  cb->seq = view->req_seq;

  GTask *task = g_task_new(NULL, NULL, on_insights_done, cb);
  g_task_set_task_data(task, td, insights_task_data_free);
  g_task_run_in_thread(task, insights_worker);
  g_object_unref(task);
}

void sg_analysis_view_on_progress(SgAnalysisView *view, const SgAnalysisProgress *progress) {
  if (!view || !view->alive || !progress) return;
  double frac = (progress->total > 0)
    ? ((double)progress->completed / (double)progress->total)
    : 0.0;
  if (frac < 0.0) frac = 0.0;
  if (frac > 1.0) frac = 1.0;
  gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(view->progress_bar), frac);
  char *msg = g_strdup_printf("索引阶段：%s（%zu / %zu，更新 %zu，移除 %zu）",
                              progress->phase, progress->completed, progress->total,
                              progress->changed, progress->removed);
  gtk_label_set_text(GTK_LABEL(view->progress_lbl), msg);
  g_free(msg);
  gtk_widget_set_visible(view->progress_box, true);
}
