#ifndef SHIGUANG_CORE_FRONTMATTER_H
#define SHIGUANG_CORE_FRONTMATTER_H

#include "shiguang/core/markdown.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_MAX_LOCATION_LENGTH 160

typedef struct SgLocationMetadata {
  bool present;
  char *source_label;
  char *source_key;
} SgLocationMetadata;

typedef struct SgExtraField {
  char *raw_line;
} SgExtraField;

typedef struct SgDiaryFields {
  char *time;
  char *weather;
  char *location;
  SgExtraField *extras;
  size_t extra_count;
} SgDiaryFields;

typedef struct SgDiaryEntryData {
  char date[11];
  bool has_content;
  char *content;
  SgDiaryFields fields;
  char *body;
  SgMdImage *images;
  size_t image_count;
} SgDiaryEntryData;

char *sg_normalize_location_key(const char *value);
SgLocationMetadata sg_extract_location_metadata(const char *content);
void sg_location_metadata_free(SgLocationMetadata *meta);

char *sg_create_diary_template(void);
SgDiaryEntryData sg_parse_diary_entry(const char *date, const char *content);
char *sg_serialize_diary_draft(const SgDiaryFields *fields, const char *body);
void sg_diary_fields_copy(SgDiaryFields *dst, const SgDiaryFields *src);
void sg_diary_fields_free(SgDiaryFields *fields);
void sg_diary_entry_data_free(SgDiaryEntryData *entry);

#ifdef __cplusplus
}
#endif

#endif
