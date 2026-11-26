#ifndef SHIGUANG_UI_WANDER_VIEW_H
#define SHIGUANG_UI_WANDER_VIEW_H

#include "ui/gtk4/ui_common.h"

typedef struct SgWanderView SgWanderView;

SgWanderView *sg_wander_view_new(SgAppWindow *app_win);
void sg_wander_view_free(SgWanderView *view);
GtkWidget *sg_wander_view_get_widget(SgWanderView *view);

void sg_wander_view_set_entries(SgWanderView *view, const SgUiEntry *entries, size_t count);
void sg_wander_view_notify_entry_changed(SgWanderView *view, const char *date);
void sg_wander_view_step_random(SgWanderView *view, int delta);
void sg_wander_view_step_echo(SgWanderView *view, int delta);

#endif
