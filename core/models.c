#include "shiguang/core/models.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/util.h"
#include <openssl/rand.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define DEFAULT_ENTRY_HEIGHT 132.0
#define MONTH_HEADER_HEIGHT 42.0
#define YEAR_HEADER_HEIGHT 38.0

size_t sg_group_dates_by_month(const char **dates, size_t count,
                               SgTimelineMonthGroup **out_groups) {
  *out_groups = NULL;
  if (!dates || count == 0) return 0;

  size_t gcount = 0, gcap = 0;
  SgTimelineMonthGroup *groups = NULL;

  for (size_t i = 0; i < count; i++) {
    const char *d = dates[i];
    if (!d || strlen(d) < 7) continue;
    char key[8];
    memcpy(key, d, 7);
    key[7] = '\0';

    SgTimelineMonthGroup *cur = gcount > 0 ? &groups[gcount - 1] : NULL;
    if (!cur || strcmp(cur->key, key) != 0) {
      if (gcount == gcap) {
        gcap = gcap ? gcap * 2 : 16;
        groups = sg_realloc_array(groups, gcap, sizeof(SgTimelineMonthGroup));
      }
      SgTimelineMonthGroup *prev = gcount > 0 ? &groups[gcount - 1] : NULL;
      cur = &groups[gcount++];
      memset(cur, 0, sizeof(*cur));
      memcpy(cur->key, key, 8);
      memcpy(cur->year, key, 4);
      cur->year[4] = '\0';
      cur->year_boundary = (!prev || strcmp(prev->year, cur->year) != 0);
      cur->start_index = i;
      cur->entry_count = 0;
    }
    cur->entry_count++;
  }
  *out_groups = groups;
  return gcount;
}

static double estimate_month_height(const SgTimelineMonthGroup *g) {
  return MONTH_HEADER_HEIGHT + (g->year_boundary ? YEAR_HEADER_HEIGHT : 0.0)
    + (double)g->entry_count * DEFAULT_ENTRY_HEIGHT;
}

void sg_build_month_offsets(const SgTimelineMonthGroup *groups, size_t group_count,
                            const double *measured_heights, double *out_offsets) {
  out_offsets[0] = 0.0;
  for (size_t i = 0; i < group_count; i++) {
    double h = (measured_heights && measured_heights[i] > 0.0)
      ? measured_heights[i]
      : estimate_month_height(&groups[i]);
    out_offsets[i + 1] = out_offsets[i] + h;
  }
}

size_t sg_find_month_index_at_offset(const double *offsets, size_t group_count, double offset) {
  if (group_count == 0) return 0;
  double max_off = offsets[group_count] - 1.0;
  if (max_off < 0.0) max_off = 0.0;
  double target = offset;
  if (target < 0.0) target = 0.0;
  if (target > max_off) target = max_off;

  size_t low = 0;
  size_t high = group_count - 1;
  while (low <= high) {
    size_t mid = low + (high - low) / 2;
    if (target < offsets[mid]) {
      if (mid == 0) break;
      high = mid - 1;
    } else if (target >= offsets[mid + 1]) {
      low = mid + 1;
    } else {
      return mid;
    }
  }
  if (low >= group_count) return group_count - 1;
  return low;
}

SgVirtualRange sg_virtual_range(size_t total, size_t center, size_t window_size) {
  SgVirtualRange r = {0, 0};
  if (total == 0) return r;
  if (window_size < 1) window_size = 1;
  size_t size = total < window_size ? total : window_size;
  size_t safe_center = center >= total ? total - 1 : center;
  size_t half = size / 2;
  size_t start = safe_center > half ? safe_center - half : 0;
  if (start + size > total) start = total - size;
  r.start = start;
  r.end = start + size;
  return r;
}

void sg_calendar_date_key(int year, int month_index, int day, char out[11]) {
  char buf[32];
  int n = snprintf(buf, sizeof(buf), "%04d-%02d-%02d", year, month_index + 1, day);
  if (n < 0) n = 0;
  size_t cp = (size_t)n < 10 ? (size_t)n : 10;
  memcpy(out, buf, cp);
  out[cp] = '\0';
}

SgCalendarMonth sg_build_calendar_month(int year, int month_index,
                                        bool (*is_recorded)(const char *date, void *ud),
                                        void *ud) {
  SgCalendarMonth m = {0};
  m.year = year;
  m.month_index = month_index;

  int days = sg_days_in_month(year, month_index + 1);
  int offset = sg_weekday_monday_first(year, month_index + 1, 1);

  for (int i = 0; i < offset; i++) {
    m.cells[m.cell_count++].empty = true;
  }
  for (int day = 1; day <= days; day++) {
    SgCalendarCell *cell = &m.cells[m.cell_count++];
    cell->empty = false;
    cell->day = day;
    sg_calendar_date_key(year, month_index, day, cell->date);
    cell->recorded = is_recorded ? is_recorded(cell->date, ud) : false;
    if (cell->recorded) m.count++;
  }
  while (m.cell_count % 7 != 0) {
    m.cells[m.cell_count++].empty = true;
  }
  return m;
}

void sg_build_calendar_year(int year,
                            bool (*is_recorded)(const char *date, void *ud),
                            void *ud,
                            SgCalendarMonth out_months[12]) {
  for (int m = 0; m < 12; m++) {
    out_months[m] = sg_build_calendar_month(year, m, is_recorded, ud);
  }
}

bool sg_whole_month_distance(const char *date_key, const char *reference_key, int *out_months) {
  if (!sg_is_valid_diary_date(date_key) || !sg_is_valid_diary_date(reference_key)) return false;
  int dy = atoi(date_key);
  int dm = atoi(date_key + 5);
  int dd = atoi(date_key + 8);
  int ry = atoi(reference_key);
  int rm = atoi(reference_key + 5);
  int rd = atoi(reference_key + 8);
  if (dd != rd) return false;
  *out_months = (ry - dy) * 12 + (rm - dm);
  return true;
}

size_t sg_entries_at_whole_month_intervals(const char **dates, size_t count,
                                           const char *reference_key,
                                           size_t **out_indices) {
  *out_indices = NULL;
  if (!dates || count == 0) return 0;
  size_t *res = sg_calloc(count, sizeof(size_t));
  size_t found = 0;
  for (size_t i = 0; i < count; i++) {
    int dist = 0;
    if (sg_whole_month_distance(dates[i], reference_key, &dist) && dist > 0) {
      res[found++] = i;
    }
  }
  if (found == 0) {
    free(res);
    return 0;
  }
  *out_indices = res;
  return found;
}

void sg_shuffle_indices(size_t *indices, size_t count) {
  if (!indices || count < 2) return;
  for (size_t i = count - 1; i > 0; i--) {
    uint32_t rnd = 0;
    if (RAND_bytes((unsigned char *)&rnd, sizeof(rnd)) != 1) {
      rnd = (uint32_t)rand();
    }
    size_t target = (size_t)(rnd % (i + 1));
    size_t tmp = indices[i];
    indices[i] = indices[target];
    indices[target] = tmp;
  }
}

size_t sg_wrapped_index(long index, size_t length) {
  if (length == 0) return 0;
  long mod = index % (long)length;
  if (mod < 0) mod += (long)length;
  return (size_t)mod;
}
