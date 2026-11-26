#ifndef SHIGUANG_CORE_ANALYSIS_STORE_H
#define SHIGUANG_CORE_ANALYSIS_STORE_H

#include "shiguang/core/error.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_ANALYSIS_DIRECTORY_NAME ".shiguang"
#define SG_ANALYSIS_DATABASE_NAME "analysis.sqlite3"
#define SG_ANALYSIS_SCHEMA_VERSION 2
#define SG_ANALYZER_VERSION "4"

typedef struct SgTermCount {
  char *term;
  int count;
} SgTermCount;

typedef struct SgContentAnalysis {
  int character_count;
  int word_count;
  int paragraph_count;
  int sentence_count;
  int unique_term_count;
  SgTermCount *terms;
  size_t term_count;
} SgContentAnalysis;

typedef struct SgAnalysisProgress {
  char phase[24];
  size_t completed;
  size_t total;
  size_t changed;
  size_t removed;
} SgAnalysisProgress;

typedef void (*SgAnalysisProgressFn)(const SgAnalysisProgress *progress, void *user_data);

typedef struct SgSyncResult {
  size_t total;
  size_t changed;
  size_t removed;
  char synchronized_at[40];
} SgSyncResult;

typedef struct SgMonthlyStat {
  char month[8];
  int entry_count;
  int character_count;
  int word_count;
} SgMonthlyStat;

typedef struct SgWeekdayStat {
  int index; /* 0 = Monday .. 6 = Sunday */
  int entry_count;
  int word_count;
} SgWeekdayStat;

typedef struct SgTopTerm {
  char *term;
  int count;
  int document_count;
  double document_ratio;
} SgTopTerm;

typedef struct SgTermAssociation {
  char *left;
  char *right;
  int support_days;
  double support;
  double confidence_left;
  double confidence_right;
  double lift;
} SgTermAssociation;

typedef struct SgLocationStat {
  char *name;
  int entry_count;
  int geocoded_entry_count;
} SgLocationStat;

typedef struct SgDistrictStat {
  char *name;
  int entry_count;
} SgDistrictStat;

typedef struct SgLocationMapPoint {
  char *name;
  SgStringList source_names;
  char *address;
  char *district;
  double longitude;
  double latitude;
  char coordinate_system[16];
  int entry_count;
  char first_date[11];
  char last_date[11];
} SgLocationMapPoint;

typedef struct SgLocationInsights {
  int location_entry_count;
  int unique_location_count;
  int geocoded_entry_count;
  int unresolved_entry_count;
  int mappable_entry_count;
  int unique_coordinate_count;
  int unique_district_count;
  double coverage_rate;
  double geocoded_rate;
  SgLocationStat *top_locations;
  size_t top_location_count;
  SgDistrictStat *districts;
  size_t district_count;
  SgLocationMapPoint *map_points;
  size_t map_point_count;
  bool coordinate_db_available;
  char *coordinate_db_path;
} SgLocationInsights;

typedef struct SgAnalysisInsights {
  char analyzer_version[16];
  char *database_path;
  int schema_version;
  int indexed_entries;
  char *synchronized_at;
  bool has_synchronization;
  SgSyncResult synchronization;
  char *requested_start;
  char *requested_end;
  char *first_date;
  char *last_date;
  int entry_count;
  int active_days;
  int calendar_days;
  double coverage_rate;
  int character_count;
  int word_count;
  int paragraph_count;
  int sentence_count;
  int average_words_per_entry;
  int longest_streak;
  int current_streak;
  SgMonthlyStat *monthly;
  size_t monthly_count;
  SgWeekdayStat weekdays[7];
  SgLocationInsights locations;
  SgTopTerm *top_terms;
  size_t top_term_count;
  SgTermAssociation *associations;
  size_t association_count;
} SgAnalysisInsights;

typedef struct SgAnalysisStore SgAnalysisStore;

char *sg_extract_diary_location(const char *content);
char *sg_clean_markdown_for_analysis(const char *content);
bool sg_analyze_diary_content(const char *content, SgContentAnalysis *out, SgError *err);
void sg_content_analysis_free(SgContentAnalysis *analysis);
int sg_content_analysis_get_term_count(const SgContentAnalysis *analysis, const char *term);

SgAnalysisStore *sg_analysis_store_new(const char *diary_root, SgError *err);
bool sg_analysis_store_open(SgAnalysisStore *store, SgError *err);
void sg_analysis_store_close(SgAnalysisStore *store);
bool sg_analysis_store_index_date(SgAnalysisStore *store, const char *date, bool force,
                                  bool *out_indexed, bool *out_removed, SgError *err);
bool sg_analysis_store_remove_date(SgAnalysisStore *store, const char *date,
                                   bool *out_removed, SgError *err);
bool sg_analysis_store_synchronize(SgAnalysisStore *store, bool force,
                                   SgAnalysisProgressFn on_progress, void *user_data,
                                   SgSyncResult *out_sync, SgError *err);
bool sg_analysis_store_insights(SgAnalysisStore *store, const char *start_date,
                                const char *end_date, int term_limit,
                                SgAnalysisInsights *out_insights, SgError *err);

void sg_analysis_insights_free(SgAnalysisInsights *insights);
void sg_build_analysis_highlights(const SgAnalysisInsights *insights, SgStringList *out_lines);

#ifdef __cplusplus
}
#endif

#endif
