#include "ui/gtk4/trash_view.h"
#include "ui/gtk4/app_window.h"
#include "ui/gtk4/dialogs.h"
#include "ui/gtk4/icons.h"
#include <gio/gio.h>
#include <stdio.h>
#include <stdlib.h>

struct SgTrashView {
  SgAppWindow *app_win;
  GtkWidget *scrolled;
  GtkWidget *outer;
  GtkWidget *count_lbl;
  GtkWidget *empty_btn;
  GtkWidget *list_box;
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

typedef struct TrashListRes {
  SgTrashEntry *entries;
  size_t count;
} TrashListRes;

static void trash_list_worker(GTask *task, gpointer src, gpointer td, GCancellable *c) {
  (void)src;
  (void)c;
  SgBackend *backend = td;
  TrashListRes *res = g_new0(TrashListRes, 1);
  SgError err = {0};
  if (!sg_backend_list_trash(backend, &res->entries, &res->count, &err)) {
    g_free(res);
    g_task_return_new_error(task, G_IO_ERROR, G_IO_ERROR_FAILED, "%s", err.message);
    return;
  }
  g_task_return_pointer(task, res, NULL);
}

static void on_restore_clicked(GtkButton *btn, gpointer ud) {
  SgTrashView *view = ud;
  const char *id = g_object_get_data(G_OBJECT(btn), "sg-trash-id");
  if (!id) return;

  SgTrashRestoreResult res = {0};
  SgError err = {0};
  if (sg_backend_restore_trash(sg_app_window_get_backend(view->app_win), id, &res, &err)) {
    sg_app_window_on_entry_restored(view->app_win, res.date);
    sg_app_window_show_snackbar(view->app_win, "已从回收站恢复日记");
    sg_trash_restore_result_free(&res);
    sg_trash_view_refresh(view);
  } else {
    sg_trash_restore_result_free(&res);
    if (err.is_conflict) {
      sg_app_window_show_snackbar(view->app_win, "恢复失败：该日期已存在同名日记，请先处理冲突文件");
    } else {
      sg_app_window_show_snackbar(view->app_win, err.message[0] ? err.message : "恢复日记失败");
    }
  }
}

static void on_confirm_delete_one(bool confirmed, void *ud) {
  GtkWidget *btn = ud;
  SgTrashView *view = g_object_get_data(G_OBJECT(btn), "sg-view");
  const char *id = g_object_get_data(G_OBJECT(btn), "sg-trash-id");
  if (confirmed && view && view->alive && id) {
    SgTrashDeleteResult res = {0};
    SgError err = {0};
    if (sg_backend_delete_trash(sg_app_window_get_backend(view->app_win), id, &res, &err)) {
      sg_app_window_show_snackbar(view->app_win, "已彻底删除该回收站项目");
      sg_trash_view_refresh(view);
    } else {
      sg_app_window_show_snackbar(view->app_win, err.message[0] ? err.message : "彻底删除失败");
    }
    sg_trash_delete_result_free(&res);
  }
  g_object_unref(btn);
}

static void on_perm_delete_clicked(GtkButton *btn, gpointer ud) {
  SgTrashView *view = ud;
  g_object_set_data(G_OBJECT(btn), "sg-view", view);
  sg_dialogs_confirm(view->app_win,
                     "彻底删除回收站日记",
                     "彻底删除后该日记及相关记录将无法再找回，确认继续？",
                     "彻底删除", true,
                     on_confirm_delete_one, g_object_ref(btn));
}

static void on_confirm_empty_all(bool confirmed, void *ud) {
  SgTrashView *view = ud;
  if (!confirmed || !view || !view->alive) return;
  SgTrashEmptyResult res = {0};
  SgError err = {0};
  if (sg_backend_empty_trash(sg_app_window_get_backend(view->app_win), &res, &err)) {
    char *msg = g_strdup_printf("已清空回收站（共删除 %zu 项）", res.deleted_count);
    sg_app_window_show_snackbar(view->app_win, msg);
    g_free(msg);
    sg_trash_view_refresh(view);
  } else {
    sg_app_window_show_snackbar(view->app_win, err.message[0] ? err.message : "清空回收站失败");
  }
  sg_trash_empty_result_free(&res);
}

static void on_empty_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  SgTrashView *view = ud;
  sg_dialogs_confirm(view->app_win,
                     "清空回收站",
                     "此操作将永久清除回收站内的所有已删除日记且无法撤销。",
                     "清空回收站", true,
                     on_confirm_empty_all, view);
}

static void on_refresh_clicked(GtkButton *b, gpointer ud) {
  (void)b;
  sg_trash_view_refresh((SgTrashView *)ud);
}

static void on_trash_listed(GObject *src, GAsyncResult *result, gpointer ud) {
  (void)src;
  SgTrashView *view = ud;
  GError *gerr = NULL;
  TrashListRes *res = g_task_propagate_pointer(G_TASK(result), &gerr);

  if (!view || !view->alive) {
    if (res) {
      sg_trash_entries_free(res->entries, res->count);
      g_free(res);
    }
    g_clear_error(&gerr);
    return;
  }

  clear_box(view->list_box);
  if (!res) {
    gtk_label_set_text(GTK_LABEL(view->count_lbl), "读取回收站失败");
    gtk_widget_set_sensitive(view->empty_btn, FALSE);
    g_clear_error(&gerr);
    return;
  }

  char *cnt = g_strdup_printf("回收站中共有 %zu 篇已删除日记", res->count);
  gtk_label_set_text(GTK_LABEL(view->count_lbl), cnt);
  g_free(cnt);
  gtk_widget_set_sensitive(view->empty_btn, res->count > 0);

  if (res->count == 0) {
    GtkWidget *empty_card = gtk_box_new(GTK_ORIENTATION_VERTICAL, 14);
    gtk_widget_add_css_class(empty_card, "sg-card-low");
    gtk_widget_set_halign(empty_card, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_top(empty_card, 28);

    GtkWidget *badge = sg_expressive_badge_new(
        SG_SHAPE_COOKIE_8, SG_ICON_SPARKLE, 76, 30,
        "sg-shape-fill-primary", "sg-shape-fg-primary");
    gtk_widget_set_halign(badge, GTK_ALIGN_CENTER);

    GtkWidget *empty_t = gtk_label_new("回收站暂无内容");
    gtk_widget_add_css_class(empty_t, "sg-view-title");
    gtk_widget_set_halign(empty_t, GTK_ALIGN_CENTER);

    GtkWidget *empty = gtk_label_new("回收站为空。删除日记后会暂存在此处，可随时恢复。");
    gtk_widget_add_css_class(empty, "sg-muted");
    gtk_widget_set_halign(empty, GTK_ALIGN_CENTER);

    gtk_box_append(GTK_BOX(empty_card), badge);
    gtk_box_append(GTK_BOX(empty_card), empty_t);
    gtk_box_append(GTK_BOX(empty_card), empty);
    gtk_box_append(GTK_BOX(view->list_box), empty_card);
  } else {
    for (size_t i = 0; i < res->count; i++) {
      const SgTrashEntry *te = &res->entries[i];
      GtkWidget *card = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
      gtk_widget_add_css_class(card, "sg-card-low");

      GtkWidget *info = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
      gtk_widget_set_hexpand(info, TRUE);

      char full[64];
      sg_app_window_format_full_date(te->date, full, sizeof(full));
      GtkWidget *dl = gtk_label_new(full);
      gtk_widget_add_css_class(dl, "sg-bubble-weekday");
      gtk_widget_set_halign(dl, GTK_ALIGN_START);
      gtk_box_append(GTK_BOX(info), dl);

      char *sub = g_strdup_printf("删除于 %s · ID %s",
                                  te->deleted_at ? te->deleted_at : "未知时间",
                                  te->id ? te->id : "");
      GtkWidget *sl = gtk_label_new(sub);
      gtk_widget_add_css_class(sl, "sg-muted");
      gtk_widget_set_halign(sl, GTK_ALIGN_START);
      gtk_box_append(GTK_BOX(info), sl);
      g_free(sub);

      GtkWidget *restore_btn = gtk_button_new();
      gtk_widget_add_css_class(restore_btn, "sg-tonal-btn");
      gtk_widget_set_valign(restore_btn, GTK_ALIGN_CENTER);
      GtkWidget *rb = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 6);
      gtk_box_append(GTK_BOX(rb), sg_icon_widget_new(SG_ICON_RESTORE, 15));
      gtk_box_append(GTK_BOX(rb), gtk_label_new("恢复"));
      gtk_button_set_child(GTK_BUTTON(restore_btn), rb);
      g_object_set_data_full(G_OBJECT(restore_btn), "sg-trash-id", g_strdup(te->id), g_free);
      g_signal_connect(restore_btn, "clicked", G_CALLBACK(on_restore_clicked), view);

      GtkWidget *del_btn = gtk_button_new();
      gtk_widget_add_css_class(del_btn, "sg-danger-text-btn");
      gtk_widget_set_valign(del_btn, GTK_ALIGN_CENTER);
      gtk_button_set_label(GTK_BUTTON(del_btn), "彻底删除");
      g_object_set_data_full(G_OBJECT(del_btn), "sg-trash-id", g_strdup(te->id), g_free);
      g_signal_connect(del_btn, "clicked", G_CALLBACK(on_perm_delete_clicked), view);

      gtk_box_append(GTK_BOX(card), info);
      gtk_box_append(GTK_BOX(card), restore_btn);
      gtk_box_append(GTK_BOX(card), del_btn);
      gtk_box_append(GTK_BOX(view->list_box), card);
    }
  }

  sg_trash_entries_free(res->entries, res->count);
  g_free(res);
  g_clear_error(&gerr);
}

SgTrashView *sg_trash_view_new(SgAppWindow *app_win) {
  SgTrashView *view = g_new0(SgTrashView, 1);
  view->app_win = app_win;
  view->alive = true;

  view->outer = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
  gtk_widget_set_margin_start(view->outer, 24);
  gtk_widget_set_margin_end(view->outer, 24);
  gtk_widget_set_margin_top(view->outer, 18);
  gtk_widget_set_margin_bottom(view->outer, 28);

  GtkWidget *hdr = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
  gtk_widget_add_css_class(hdr, "sg-card");

  GtkWidget *trash_badge = sg_expressive_badge_new(
      SG_SHAPE_CLOVER_4, SG_ICON_TRASH, 46, 20,
      "sg-shape-fill-danger", "sg-shape-fg-danger");
  gtk_widget_set_valign(trash_badge, GTK_ALIGN_CENTER);

  GtkWidget *tbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
  gtk_widget_set_hexpand(tbox, TRUE);
  GtkWidget *title = gtk_label_new("回收站");
  gtk_widget_add_css_class(title, "sg-view-title");
  gtk_widget_set_halign(title, GTK_ALIGN_START);
  view->count_lbl = gtk_label_new("正在加载回收站…");
  gtk_widget_add_css_class(view->count_lbl, "sg-muted");
  gtk_widget_set_halign(view->count_lbl, GTK_ALIGN_START);
  gtk_box_append(GTK_BOX(tbox), title);
  gtk_box_append(GTK_BOX(tbox), view->count_lbl);

  GtkWidget *ref_btn = gtk_button_new();
  gtk_widget_add_css_class(ref_btn, "sg-icon-btn");
  gtk_widget_set_valign(ref_btn, GTK_ALIGN_CENTER);
  gtk_button_set_child(GTK_BUTTON(ref_btn), sg_icon_widget_new(SG_ICON_REFRESH, 16));
  gtk_widget_set_tooltip_text(ref_btn, "刷新回收站");
  g_signal_connect(ref_btn, "clicked", G_CALLBACK(on_refresh_clicked), view);

  view->empty_btn = gtk_button_new_with_label("清空回收站");
  gtk_widget_add_css_class(view->empty_btn, "sg-danger-btn");
  gtk_widget_set_valign(view->empty_btn, GTK_ALIGN_CENTER);
  gtk_widget_set_sensitive(view->empty_btn, FALSE);
  g_signal_connect(view->empty_btn, "clicked", G_CALLBACK(on_empty_clicked), view);

  gtk_box_append(GTK_BOX(hdr), trash_badge);
  gtk_box_append(GTK_BOX(hdr), tbox);
  gtk_box_append(GTK_BOX(hdr), ref_btn);
  gtk_box_append(GTK_BOX(hdr), view->empty_btn);
  gtk_box_append(GTK_BOX(view->outer), hdr);

  view->list_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
  gtk_box_append(GTK_BOX(view->outer), view->list_box);

  view->scrolled = gtk_scrolled_window_new();
  gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(view->scrolled),
                                 GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
  gtk_widget_set_vexpand(view->scrolled, TRUE);
  gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(view->scrolled), view->outer);

  return view;
}

void sg_trash_view_free(SgTrashView *view) {
  if (!view) return;
  view->alive = false;
  g_free(view);
}

GtkWidget *sg_trash_view_get_widget(SgTrashView *view) {
  return view->scrolled;
}

void sg_trash_view_refresh(SgTrashView *view) {
  if (!view || !view->alive) return;
  SgBackend *backend = sg_app_window_get_backend(view->app_win);
  if (!backend || !sg_backend_has_directory(backend)) return;
  GTask *task = g_task_new(NULL, NULL, on_trash_listed, view);
  g_task_set_task_data(task, backend, NULL);
  g_task_run_in_thread(task, trash_list_worker);
  g_object_unref(task);
}
