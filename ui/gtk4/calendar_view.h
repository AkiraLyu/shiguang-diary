#ifndef SHIGUANG_UI_CALENDAR_VIEW_H
#define SHIGUANG_UI_CALENDAR_VIEW_H

#include "ui/gtk4/ui_common.h"

typedef struct SgCalendarView SgCalendarView;

SgCalendarView *sg_calendar_view_new(SgAppWindow *app_win);
void sg_calendar_view_free(SgCalendarView *view);
GtkWidget *sg_calendar_view_get_widget(SgCalendarView *view);

void sg_calendar_view_set_entries(SgCalendarView *view, const SgUiEntry *entries, size_t count);
void sg_calendar_view_set_year(SgCalendarView *view, int year);
int sg_calendar_view_get_year(SgCalendarView *view);

#endif
