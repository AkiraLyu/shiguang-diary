#ifndef SHIGUANG_CORE_ANALYSIS_SERVICE_H
#define SHIGUANG_CORE_ANALYSIS_SERVICE_H

#include "shiguang/core/analysis_store.h"
#include "shiguang/core/error.h"
#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgAnalysisService SgAnalysisService;

typedef void (*SgAnalysisInsightsDoneFn)(bool ok, SgAnalysisInsights *insights,
                                         const SgError *err, void *user_data);

SgAnalysisService *sg_analysis_service_new(const char *diary_root,
                                           SgAnalysisProgressFn on_progress,
                                           void *progress_user_data);
void sg_analysis_service_close(SgAnalysisService *service);

/* Synchronous blocking calls (processed serially on the dedicated worker thread) */
bool sg_analysis_service_insights_sync(SgAnalysisService *service, const char *start_date,
                                       const char *end_date, int term_limit,
                                       SgAnalysisInsights *out_insights, SgError *err);
bool sg_analysis_service_reindex_sync(SgAnalysisService *service, const char *start_date,
                                      const char *end_date, int term_limit,
                                      SgAnalysisInsights *out_insights, SgError *err);

/* Non-blocking fire-and-forget index updates */
void sg_analysis_service_index_date_async(SgAnalysisService *service, const char *date);
void sg_analysis_service_remove_date_async(SgAnalysisService *service, const char *date);

/* Asynchronous callback query */
void sg_analysis_service_insights_async(SgAnalysisService *service, const char *start_date,
                                        const char *end_date, int term_limit, bool force_reindex,
                                        SgAnalysisInsightsDoneFn on_done, void *user_data);

#ifdef __cplusplus
}
#endif

#endif
