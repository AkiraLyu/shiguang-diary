#ifndef SHIGUANG_PLATFORM_LINUX_DESKTOP_H
#define SHIGUANG_PLATFORM_LINUX_DESKTOP_H

#include "shiguang/core/error.h"
#include <gtk/gtk.h>
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef void (*SgPathChosenFn)(bool canceled, const char *path, const SgError *err, void *user_data);

void sg_linux_choose_directory(GtkWindow *parent, const char *initial_path,
                               SgPathChosenFn on_done, void *user_data);
void sg_linux_choose_image_file(GtkWindow *parent,
                                SgPathChosenFn on_done, void *user_data);
void sg_linux_open_uri(GtkWindow *parent, const char *uri);
void sg_linux_open_folder(GtkWindow *parent, const char *folder_path);

#ifdef __cplusplus
}
#endif

#endif
