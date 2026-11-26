#ifndef SHIGUANG_UI_TIMELINE_VIEW_H
#define SHIGUANG_UI_TIMELINE_VIEW_H

#include "ui/gtk4/ui_common.h"

typedef struct SgTimelineView SgTimelineView;

typedef void (*SgTimelineVisibleMonthFn)(const char *month_key, void *user_data);

SgTimelineView *sg_timeline_view_new(SgAppWindow *app_win);
void sg_timeline_view_free(SgTimelineView *view);
GtkWidget *sg_timeline_view_get_widget(SgTimelineView *view);

void sg_timeline_view_set_gallery_mode(SgTimelineView *view, bool gallery_mode);
void sg_timeline_view_set_entries(SgTimelineView *view, const SgUiEntry *entries, size_t count);
void sg_timeline_view_set_search_query(SgTimelineView *view, const char *query);
void sg_timeline_view_notify_entry_changed(SgTimelineView *view, const char *date);

void sg_timeline_view_scroll_to_month(SgTimelineView *view, const char *month_key);
void sg_timeline_view_scroll_to_date(SgTimelineView *view, const char *date, bool open_edit);
void sg_timeline_view_flush_pending_edit(SgTimelineView *view);

void sg_timeline_view_set_visible_month_callback(SgTimelineView *view,
                                                 SgTimelineVisibleMonthFn cb,
                                                 void *user_data);
const SgTimelineMonthGroup *sg_timeline_view_get_month_groups(SgTimelineView *view,
                                                              size_t *out_count);

#endif
