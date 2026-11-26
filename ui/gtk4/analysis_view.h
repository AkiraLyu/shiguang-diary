#ifndef SHIGUANG_UI_ANALYSIS_VIEW_H
#define SHIGUANG_UI_ANALYSIS_VIEW_H

#include "ui/gtk4/ui_common.h"

typedef struct SgAnalysisView SgAnalysisView;

SgAnalysisView *sg_analysis_view_new(SgAppWindow *app_win);
void sg_analysis_view_free(SgAnalysisView *view);
GtkWidget *sg_analysis_view_get_widget(SgAnalysisView *view);

void sg_analysis_view_load(SgAnalysisView *view, bool force_reindex);
void sg_analysis_view_on_progress(SgAnalysisView *view, const SgAnalysisProgress *progress);

#endif
