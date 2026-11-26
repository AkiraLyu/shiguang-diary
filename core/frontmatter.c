#include "shiguang/core/frontmatter.h"
#include "shiguang/core/util.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *normalize_crlf_and_strip_bom(const char *content) {
  if (!content) return sg_strdup("");
  const unsigned char *u = (const unsigned char *)content;
  if (u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) content += 3;
  SgBuffer buf;
  sg_buffer_init(&buf);
  for (size_t i = 0; content[i]; i++) {
    if (content[i] == '\r') {
      sg_buffer_append_char(&buf, '\n');
      if (content[i + 1] == '\n') i++;
    } else {
      sg_buffer_append_char(&buf, content[i]);
    }
  }
  if (!buf.data) return sg_strdup("");
  return (char *)buf.data;
}

static bool is_horizontal_ws_only(const char *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (s[i] != ' ' && s[i] != '\t') return false;
  }
  return true;
}

/* Matches ^---[ \t]*\n([\s\S]*?)\n---[ \t]*(?:\n|$) */
static bool find_frontmatter_span(const char *norm, size_t *fm_start, size_t *fm_end,
                                  size_t *body_start) {
  if (!sg_str_starts_with(norm, "---")) return false;
  const char *first_nl = strchr(norm + 3, '\n');
  if (!first_nl) return false;
  if (!is_horizontal_ws_only(norm + 3, (size_t)(first_nl - (norm + 3)))) return false;

  const char *p = first_nl + 1;
  *fm_start = (size_t)(p - norm);
  while (*p) {
    const char *line_end = strchr(p, '\n');
    size_t line_len = line_end ? (size_t)(line_end - p) : strlen(p);
    if (line_len >= 3 && strncmp(p, "---", 3) == 0 && is_horizontal_ws_only(p + 3, line_len - 3)) {
      *fm_end = (size_t)(p - norm);
      const char *after = line_end ? line_end + 1 : p + line_len;
      *body_start = (size_t)(after - norm);
      return true;
    }
    if (!line_end) break;
    p = line_end + 1;
  }
  return false;
}

char *sg_normalize_location_key(const char *value) {
  return sg_clean_singleline_string(value, SG_MAX_LOCATION_LENGTH, true);
}

static char *unquote_location_value(const char *val) {
  size_t len = strlen(val);
  if (len >= 2 && val[0] == val[len - 1] && (val[0] == '"' || val[0] == '\'')) {
    return sg_strndup(val + 1, len - 2);
  }
  return sg_strdup(val);
}

SgLocationMetadata sg_extract_location_metadata(const char *content) {
  SgLocationMetadata meta = {0};
  char *norm = normalize_crlf_and_strip_bom(content);
  size_t fm_start = 0, fm_end = 0, body_start = 0;
  if (!find_frontmatter_span(norm, &fm_start, &fm_end, &body_start)) {
    free(norm);
    meta.source_label = sg_strdup("");
    meta.source_key = sg_strdup("");
    return meta;
  }

  const char *p = norm + fm_start;
  const char *end = norm + fm_end;
  while (p < end) {
    const char *nl = memchr(p, '\n', (size_t)(end - p));
    size_t len = nl ? (size_t)(nl - p) : (size_t)(end - p);
    const char *colon = memchr(p, ':', len);
    if (colon) {
      char *key = sg_strndup(p, (size_t)(colon - p));
      sg_trim_inplace(key);
      if (strcmp(key, "地点") == 0) {
        char *raw_val = sg_strndup(colon + 1, (size_t)((p + len) - (colon + 1)));
        sg_trim_inplace(raw_val);
        char *unquoted = unquote_location_value(raw_val);
        meta.present = true;
        meta.source_label = sg_normalize_location_key(unquoted);
        meta.source_key = sg_normalize_location_key(meta.source_label);
        free(unquoted);
        free(raw_val);
        free(key);
        free(norm);
        return meta;
      }
      free(key);
    }
    if (!nl) break;
    p = nl + 1;
  }

  free(norm);
  meta.source_label = sg_strdup("");
  meta.source_key = sg_strdup("");
  return meta;
}

void sg_location_metadata_free(SgLocationMetadata *meta) {
  if (!meta) return;
  free(meta->source_label);
  free(meta->source_key);
  meta->source_label = NULL;
  meta->source_key = NULL;
  meta->present = false;
}

char *sg_create_diary_template(void) {
  char ts[17];
  sg_now_creation_timestamp(ts);
  return sg_sprintf("---\n时间: %s\n天气:\n地点:\n---\n\n", ts);
}

SgDiaryEntryData sg_parse_diary_entry(const char *date, const char *content) {
  SgDiaryEntryData entry = {0};
  if (date) snprintf(entry.date, sizeof(entry.date), "%s", date);
  entry.fields.time = sg_strdup("");
  entry.fields.weather = sg_strdup("");
  entry.fields.location = sg_strdup("");

  if (!content) {
    entry.has_content = false;
    entry.body = sg_strdup("");
    return entry;
  }

  entry.has_content = true;
  entry.content = normalize_crlf_and_strip_bom(content);

  size_t fm_start = 0, fm_end = 0, body_start = 0;
  if (find_frontmatter_span(entry.content, &fm_start, &fm_end, &body_start)) {
    const char *p = entry.content + fm_start;
    const char *end = entry.content + fm_end;
    while (p < end) {
      const char *nl = memchr(p, '\n', (size_t)(end - p));
      size_t len = nl ? (size_t)(nl - p) : (size_t)(end - p);
      const char *colon = memchr(p, ':', len);
      if (colon) {
        char *key = sg_strndup(p, (size_t)(colon - p));
        sg_trim_inplace(key);
        char *val = sg_strndup(colon + 1, (size_t)((p + len) - (colon + 1)));
        sg_trim_inplace(val);
        if (strcmp(key, "时间") == 0) {
          free(entry.fields.time);
          entry.fields.time = val;
        } else if (strcmp(key, "天气") == 0) {
          free(entry.fields.weather);
          entry.fields.weather = val;
        } else if (strcmp(key, "地点") == 0) {
          free(entry.fields.location);
          entry.fields.location = val;
        } else {
          free(val);
          entry.fields.extras = sg_realloc_array(
            entry.fields.extras, entry.fields.extra_count + 1, sizeof(SgExtraField));
          entry.fields.extras[entry.fields.extra_count++].raw_line = sg_strndup(p, len);
        }
        free(key);
      }
      if (!nl) break;
      p = nl + 1;
    }
    const char *b = entry.content + body_start;
    while (*b == '\n') b++;
    entry.body = sg_strdup(b);
  } else {
    entry.body = sg_strdup(entry.content);
  }

  sg_markdown_extract_images(entry.body, &entry.images, &entry.image_count);
  return entry;
}

static void append_field_line(SgBuffer *buf, const char *key, const char *value) {
  char *clean = sg_clean_singleline_string(value ? value : "", 4096, false);
  sg_buffer_append_str(buf, key);
  sg_buffer_append_char(buf, ':');
  if (clean[0]) {
    sg_buffer_append_char(buf, ' ');
    sg_buffer_append_str(buf, clean);
  }
  sg_buffer_append_char(buf, '\n');
  free(clean);
}

char *sg_serialize_diary_draft(const SgDiaryFields *fields, const char *body) {
  SgBuffer buf;
  sg_buffer_init(&buf);
  sg_buffer_append_str(&buf, "---\n");
  append_field_line(&buf, "时间", fields ? fields->time : "");
  append_field_line(&buf, "天气", fields ? fields->weather : "");
  append_field_line(&buf, "地点", fields ? fields->location : "");
  if (fields && fields->extra_count > 0) {
    for (size_t i = 0; i < fields->extra_count; i++) {
      if (fields->extras[i].raw_line && fields->extras[i].raw_line[0]) {
        sg_buffer_append_str(&buf, fields->extras[i].raw_line);
        sg_buffer_append_char(&buf, '\n');
      }
    }
  }
  sg_buffer_append_str(&buf, "---\n\n");
  char *norm_body = normalize_crlf_and_strip_bom(body ? body : "");
  sg_buffer_append_str(&buf, norm_body);
  free(norm_body);
  return (char *)buf.data;
}

void sg_diary_fields_copy(SgDiaryFields *dst, const SgDiaryFields *src) {
  if (!dst) return;
  memset(dst, 0, sizeof(*dst));
  dst->time = sg_strdup(src && src->time ? src->time : "");
  dst->weather = sg_strdup(src && src->weather ? src->weather : "");
  dst->location = sg_strdup(src && src->location ? src->location : "");
  if (src && src->extra_count > 0) {
    dst->extra_count = src->extra_count;
    dst->extras = sg_calloc(src->extra_count, sizeof(SgExtraField));
    for (size_t i = 0; i < src->extra_count; i++) {
      dst->extras[i].raw_line = sg_strdup(src->extras[i].raw_line);
    }
  }
}

void sg_diary_fields_free(SgDiaryFields *fields) {
  if (!fields) return;
  free(fields->time);
  free(fields->weather);
  free(fields->location);
  for (size_t i = 0; i < fields->extra_count; i++) {
    free(fields->extras[i].raw_line);
  }
  free(fields->extras);
  memset(fields, 0, sizeof(*fields));
}

void sg_diary_entry_data_free(SgDiaryEntryData *entry) {
  if (!entry) return;
  free(entry->content);
  free(entry->body);
  sg_diary_fields_free(&entry->fields);
  sg_md_image_list_free(entry->images, entry->image_count);
  memset(entry, 0, sizeof(*entry));
}
