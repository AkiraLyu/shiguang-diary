#ifndef SHIGUANG_CORE_MODELS_H
#define SHIGUANG_CORE_MODELS_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgTimelineMonthGroup {
  char key[8];   /* YYYY-MM */
  char year[5];  /* YYYY */
  bool year_boundary;
  size_t start_index;
  size_t entry_count;
} SgTimelineMonthGroup;

typedef struct SgVirtualRange {
  size_t start;
  size_t end;
} SgVirtualRange;

typedef struct SgCalendarCell {
  bool empty;
  int day;
  char date[11];
  bool recorded;
} SgCalendarCell;

typedef struct SgCalendarMonth {
  int year;
  int month_index; /* 0..11 */
  int count;
  SgCalendarCell cells[42];
  size_t cell_count;
} SgCalendarMonth;

size_t sg_group_dates_by_month(const char **dates, size_t count,
                               SgTimelineMonthGroup **out_groups);
void sg_build_month_offsets(const SgTimelineMonthGroup *groups, size_t group_count,
                            const double *measured_heights, double *out_offsets);
size_t sg_find_month_index_at_offset(const double *offsets, size_t group_count, double offset);
SgVirtualRange sg_virtual_range(size_t total, size_t center, size_t window_size);

void sg_calendar_date_key(int year, int month_index, int day, char out[11]);
SgCalendarMonth sg_build_calendar_month(int year, int month_index,
                                        bool (*is_recorded)(const char *date, void *ud),
                                        void *ud);
void sg_build_calendar_year(int year,
                            bool (*is_recorded)(const char *date, void *ud),
                            void *ud,
                            SgCalendarMonth out_months[12]);

bool sg_whole_month_distance(const char *date_key, const char *reference_key, int *out_months);
size_t sg_entries_at_whole_month_intervals(const char **dates, size_t count,
                                           const char *reference_key,
                                           size_t **out_indices);
void sg_shuffle_indices(size_t *indices, size_t count);
size_t sg_wrapped_index(long index, size_t length);

#ifdef __cplusplus
}
#endif

#endif
