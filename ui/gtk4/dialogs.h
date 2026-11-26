#ifndef SHIGUANG_UI_DIALOGS_H
#define SHIGUANG_UI_DIALOGS_H

#include "ui/gtk4/ui_common.h"

typedef struct SgDialogHost SgDialogHost;

typedef void (*SgConfirmFn)(bool confirmed, void *user_data);
typedef void (*SgYearSelectedFn)(int year, void *user_data);

SgDialogHost *sg_dialog_host_new(SgAppWindow *app_win);
void sg_dialog_host_free(SgDialogHost *host);
GtkWidget *sg_dialog_host_get_widget(SgDialogHost *host);

bool sg_dialog_host_is_open(const SgDialogHost *host);
bool sg_dialog_host_handle_escape(SgDialogHost *host);
bool sg_dialog_host_handle_key(SgDialogHost *host, guint keyval, GdkModifierType state);
void sg_dialog_host_close_top(SgDialogHost *host);

void sg_dialogs_confirm(SgAppWindow *app_win, const char *title, const char *message,
                        const char *confirm_label, bool danger,
                        SgConfirmFn cb, void *user_data);
void sg_dialogs_select_year(SgAppWindow *app_win, int current_year,
                            SgYearSelectedFn cb, void *user_data);

void sg_dialogs_open_date_picker(SgDialogHost *host);
void sg_dialogs_open_year_picker(SgDialogHost *host, int current_year,
                                 SgYearSelectedFn cb, void *user_data);
void sg_dialogs_open_compose(SgDialogHost *host, const char *date);
void sg_dialogs_open_settings(SgDialogHost *host);
void sg_dialogs_open_image_preview(SgDialogHost *host, const char *date, size_t initial_index);
void sg_dialogs_open_location_map(SgDialogHost *host, const SgAnalysisInsights *insights);
void sg_dialogs_open_location_migration(SgDialogHost *host);

/* Bridge hooks implemented by app_window.c */
void sg_app_window_present_confirm(SgAppWindow *app_win, const char *title, const char *message,
                                   const char *confirm_label, bool danger,
                                   SgConfirmFn cb, void *user_data);
void sg_app_window_present_year_picker(SgAppWindow *app_win, int current_year,
                                       SgYearSelectedFn cb, void *user_data);

#endif
