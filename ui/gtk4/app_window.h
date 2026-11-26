#ifndef SHIGUANG_UI_APP_WINDOW_H
#define SHIGUANG_UI_APP_WINDOW_H

#include "ui/gtk4/image_loader.h"
#include "ui/gtk4/ui_common.h"

SgAppWindow *sg_app_window_new(GtkApplication *app, SgBackend *backend);
void sg_app_window_free(SgAppWindow *win);
GtkWindow *sg_app_window_get_gtk_window(SgAppWindow *win);
SgBackend *sg_app_window_get_backend(SgAppWindow *win);
SgImageLoader *sg_app_window_get_image_loader(SgAppWindow *win);
SgPublicConfig sg_app_window_get_config(SgAppWindow *win);
const char *sg_app_window_get_directory(SgAppWindow *win);

const SgUiEntry *sg_app_window_get_entries(SgAppWindow *win, size_t *out_count);
const SgUiEntry *sg_app_window_find_entry(SgAppWindow *win, const char *date);

void sg_app_window_show_snackbar(SgAppWindow *win, const char *message);
void sg_app_window_set_save_status(SgAppWindow *win, const char *state_cls, const char *text);
void sg_app_window_refresh_theme(SgAppWindow *win);
void sg_app_window_apply_config_update(SgAppWindow *win, const SgPublicConfig *pub);

void sg_app_window_set_active_view(SgAppWindow *win, SgAppViewId view, const char *target_month);
void sg_app_window_choose_directory(SgAppWindow *win);
void sg_app_window_reload_directory(SgAppWindow *win);
void sg_app_window_open_settings(SgAppWindow *win);
void sg_app_window_open_date_dialog(SgAppWindow *win);
void sg_app_window_create_entry(SgAppWindow *win, const char *date);
void sg_app_window_open_compose(SgAppWindow *win, const char *date);
void sg_app_window_open_timeline_date(SgAppWindow *win, const char *date);
void sg_app_window_request_delete_entry(SgAppWindow *win, const char *date);
void sg_app_window_open_image_preview(SgAppWindow *win, const char *date, size_t index);
void sg_app_window_open_saved_location(SgAppWindow *win, const char *date);
void sg_app_window_search_from_insight(SgAppWindow *win, const char *needle);
void sg_app_window_open_location_migration(SgAppWindow *win);
void sg_app_window_open_location_map(SgAppWindow *win, const SgAnalysisInsights *insights);
void sg_app_window_reload_analysis(SgAppWindow *win, bool force);

void sg_app_window_on_entry_updated(SgAppWindow *win, const char *date,
                                    const SgDiaryEntryData *parsed,
                                    bool has_loc, const SgSavedLocation *loc);
void sg_app_window_on_entry_deleted(SgAppWindow *win, const char *date);
void sg_app_window_on_entry_restored(SgAppWindow *win, const char *date);
void sg_app_window_on_analysis_progress(SgAppWindow *win, const SgAnalysisProgress *progress);

void sg_app_window_format_weekday(const char *date, char *out, size_t out_size);
void sg_app_window_format_full_date(const char *date, char *out, size_t out_size);
void sg_app_window_format_short_month(const char *date, char *out, size_t out_size);

#endif
