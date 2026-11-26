#ifndef SHIGUANG_CORE_MEDIA_IMPORT_H
#define SHIGUANG_CORE_MEDIA_IMPORT_H

#include "shiguang/core/error.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgImportedMedia {
  char *filename;
  char *alt;
  char *path;
} SgImportedMedia;

bool sg_is_supported_image_extension(const char *ext);
char *sg_safe_media_filename(const char *file_path);
bool sg_copy_image_into_diary(const char *diary_root, const char *date, const char *source_path,
                              size_t max_size, SgImportedMedia *out_result, SgError *err);
void sg_imported_media_free(SgImportedMedia *media);

#ifdef __cplusplus
}
#endif

#endif
