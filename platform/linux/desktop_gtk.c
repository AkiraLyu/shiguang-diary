#include "shiguang/platform/linux_desktop.h"
#include "shiguang/core/diary_files.h"
#include <errno.h>

typedef struct DialogCallbackData {
  SgPathChosenFn on_done;
  void *user_data;
  bool is_folder;
} DialogCallbackData;

static void on_file_dialog_done(GObject *source, GAsyncResult *res, gpointer user_data) {
  DialogCallbackData *data = user_data;
  GtkFileDialog *dialog = GTK_FILE_DIALOG(source);
  GError *gerr = NULL;
  GFile *file = data->is_folder
    ? gtk_file_dialog_select_folder_finish(dialog, res, &gerr)
    : gtk_file_dialog_open_finish(dialog, res, &gerr);

  if (!file) {
    bool canceled = !gerr || g_error_matches(gerr, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_DISMISSED)
      || g_error_matches(gerr, GTK_DIALOG_ERROR, GTK_DIALOG_ERROR_CANCELLED);
    SgError err;
    sg_error_clear(&err);
    if (!canceled && gerr) sg_error_set(&err, gerr->code, gerr->message);
    if (data->on_done) data->on_done(canceled, NULL, canceled ? NULL : &err, data->user_data);
    g_clear_error(&gerr);
  } else {
    char *path = g_file_get_path(file);
    if (path) {
      if (data->on_done) data->on_done(false, path, NULL, data->user_data);
      g_free(path);
    } else {
      SgError err;
      sg_error_set(&err, EINVAL, "所选路径不是本地文件或目录");
      if (data->on_done) data->on_done(false, NULL, &err, data->user_data);
    }
    g_object_unref(file);
  }
  g_free(data);
}

void sg_linux_choose_directory(GtkWindow *parent, const char *initial_path,
                               SgPathChosenFn on_done, void *user_data) {
  GtkFileDialog *dialog = gtk_file_dialog_new();
  gtk_file_dialog_set_title(dialog, "选择或创建 Diary 日记目录");
  gtk_file_dialog_set_accept_label(dialog, "使用此目录");
  gtk_file_dialog_set_modal(dialog, TRUE);
  if (initial_path && initial_path[0]) {
    GFile *init = g_file_new_for_path(initial_path);
    gtk_file_dialog_set_initial_folder(dialog, init);
    g_object_unref(init);
  }
  DialogCallbackData *data = g_new0(DialogCallbackData, 1);
  data->on_done = on_done;
  data->user_data = user_data;
  data->is_folder = true;
  gtk_file_dialog_select_folder(dialog, parent, NULL, on_file_dialog_done, data);
  g_object_unref(dialog);
}

void sg_linux_choose_image_file(GtkWindow *parent,
                                SgPathChosenFn on_done, void *user_data) {
  GtkFileDialog *dialog = gtk_file_dialog_new();
  gtk_file_dialog_set_title(dialog, "选择要插入的图片");
  gtk_file_dialog_set_accept_label(dialog, "复制并插入");
  gtk_file_dialog_set_modal(dialog, TRUE);

  GtkFileFilter *filter = gtk_file_filter_new();
  gtk_file_filter_set_name(filter, "图片 (PNG, JPEG, GIF, WebP, AVIF)");
  SgStringList exts;
  sg_diary_supported_image_extensions(&exts);
  for (size_t i = 0; i < exts.count; i++) {
    gtk_file_filter_add_suffix(filter, exts.items[i]);
  }
  sg_string_list_free(&exts);

  GListStore *filters = g_list_store_new(GTK_TYPE_FILE_FILTER);
  g_list_store_append(filters, filter);
  gtk_file_dialog_set_filters(dialog, G_LIST_MODEL(filters));
  gtk_file_dialog_set_default_filter(dialog, filter);
  g_object_unref(filter);
  g_object_unref(filters);

  DialogCallbackData *data = g_new0(DialogCallbackData, 1);
  data->on_done = on_done;
  data->user_data = user_data;
  data->is_folder = false;
  gtk_file_dialog_open(dialog, parent, NULL, on_file_dialog_done, data);
  g_object_unref(dialog);
}

static void on_uri_launched(GObject *src, GAsyncResult *res, gpointer ud) {
  (void)ud;
  GError *gerr = NULL;
  gtk_uri_launcher_launch_finish(GTK_URI_LAUNCHER(src), res, &gerr);
  g_clear_error(&gerr);
}

void sg_linux_open_uri(GtkWindow *parent, const char *uri) {
  if (!uri || !uri[0]) return;
  GtkUriLauncher *launcher = gtk_uri_launcher_new(uri);
  gtk_uri_launcher_launch(launcher, parent, NULL, on_uri_launched, NULL);
  g_object_unref(launcher);
}

static void on_file_launched(GObject *src, GAsyncResult *res, gpointer ud) {
  (void)ud;
  GError *gerr = NULL;
  gtk_file_launcher_launch_finish(GTK_FILE_LAUNCHER(src), res, &gerr);
  g_clear_error(&gerr);
}

void sg_linux_open_folder(GtkWindow *parent, const char *folder_path) {
  if (!folder_path || !folder_path[0]) return;
  GFile *file = g_file_new_for_path(folder_path);
  GtkFileLauncher *launcher = gtk_file_launcher_new(file);
  gtk_file_launcher_launch(launcher, parent, NULL, on_file_launched, NULL);
  g_object_unref(launcher);
  g_object_unref(file);
}
