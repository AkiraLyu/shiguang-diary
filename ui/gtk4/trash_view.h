#ifndef SHIGUANG_UI_TRASH_VIEW_H
#define SHIGUANG_UI_TRASH_VIEW_H

#include "ui/gtk4/ui_common.h"

typedef struct SgTrashView SgTrashView;

SgTrashView *sg_trash_view_new(SgAppWindow *app_win);
void sg_trash_view_free(SgTrashView *view);
GtkWidget *sg_trash_view_get_widget(SgTrashView *view);

void sg_trash_view_refresh(SgTrashView *view);

#endif
