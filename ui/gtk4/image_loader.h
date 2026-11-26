#ifndef SHIGUANG_UI_IMAGE_LOADER_H
#define SHIGUANG_UI_IMAGE_LOADER_H

#include "shiguang/core/error.h"
#include <gtk/gtk.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

typedef struct SgImageLoader SgImageLoader;
typedef void (*SgImageLoadedFn)(GdkTexture *texture, const SgError *err, void *user_data);

SgImageLoader *sg_image_loader_new(void);
void sg_image_loader_free(SgImageLoader *loader);
void sg_image_loader_clear_cache(SgImageLoader *loader);
void sg_image_loader_invalidate_date(SgImageLoader *loader, const char *date);

void sg_image_loader_load_async(SgImageLoader *loader, const char *diary_root,
                                const char *date, const char *source, int max_dim,
                                GCancellable *cancellable,
                                SgImageLoadedFn on_done, void *user_data);

GdkTexture *sg_image_loader_decode_memory_bytes(const uint8_t *bytes, size_t len,
                                                const char *mime_type, int max_dim,
                                                SgError *err);

#endif
