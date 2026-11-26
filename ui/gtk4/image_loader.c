#include "ui/gtk4/image_loader.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/util.h"
#include <avif/avif.h>
#include <gdk-pixbuf/gdk-pixbuf.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <webp/decode.h>

#define MAX_IMAGE_CACHE_ITEMS 256

struct SgImageLoader {
  GHashTable *cache; /* key -> GdkTexture* */
  GQueue *lru_keys;
};

SgImageLoader *sg_image_loader_new(void) {
  SgImageLoader *l = g_new0(SgImageLoader, 1);
  l->cache = g_hash_table_new_full(g_str_hash, g_str_equal, g_free, g_object_unref);
  l->lru_keys = g_queue_new();
  return l;
}

void sg_image_loader_clear_cache(SgImageLoader *loader) {
  if (!loader) return;
  g_hash_table_remove_all(loader->cache);
  g_queue_clear_full(loader->lru_keys, g_free);
}

void sg_image_loader_free(SgImageLoader *loader) {
  if (!loader) return;
  sg_image_loader_clear_cache(loader);
  g_hash_table_destroy(loader->cache);
  g_queue_free(loader->lru_keys);
  g_free(loader);
}

void sg_image_loader_invalidate_date(SgImageLoader *loader, const char *date) {
  if (!loader || !date) return;
  char *prefix = g_strdup_printf("%s|", date);
  GHashTableIter iter;
  gpointer key, val;
  GPtrArray *to_remove = g_ptr_array_new();
  g_hash_table_iter_init(&iter, loader->cache);
  while (g_hash_table_iter_next(&iter, &key, &val)) {
    if (g_str_has_prefix((const char *)key, prefix)) g_ptr_array_add(to_remove, g_strdup(key));
  }
  for (guint i = 0; i < to_remove->len; i++) {
    const char *k = g_ptr_array_index(to_remove, i);
    g_hash_table_remove(loader->cache, k);
    GList *node = g_queue_find_custom(loader->lru_keys, k, (GCompareFunc)g_strcmp0);
    if (node) {
      g_free(node->data);
      g_queue_delete_link(loader->lru_keys, node);
    }
    g_free((gpointer)k);
  }
  g_ptr_array_free(to_remove, TRUE);
  g_free(prefix);
}

static void cache_insert(SgImageLoader *loader, const char *key, GdkTexture *tex) {
  if (!loader || !key || !tex) return;
  if (g_hash_table_contains(loader->cache, key)) return;
  while (g_hash_table_size(loader->cache) >= MAX_IMAGE_CACHE_ITEMS && !g_queue_is_empty(loader->lru_keys)) {
    char *old_key = g_queue_pop_head(loader->lru_keys);
    g_hash_table_remove(loader->cache, old_key);
    g_free(old_key);
  }
  g_hash_table_insert(loader->cache, g_strdup(key), g_object_ref(tex));
  g_queue_push_tail(loader->lru_keys, g_strdup(key));
}

static GdkTexture *texture_from_rgba_downscale(const uint8_t *rgba, int w, int h,
                                               size_t stride, int max_dim) {
  if (!rgba || w <= 0 || h <= 0) return NULL;
  GdkPixbuf *pb = gdk_pixbuf_new_from_data(rgba, GDK_COLORSPACE_RGB, TRUE, 8, w, h,
                                           (int)stride, NULL, NULL);
  if (!pb) return NULL;
  GdkPixbuf *scaled = NULL;
  if (max_dim > 0 && (w > max_dim || h > max_dim)) {
    double ratio = (double)max_dim / (double)(w > h ? w : h);
    int nw = (int)(w * ratio);
    int nh = (int)(h * ratio);
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    scaled = gdk_pixbuf_scale_simple(pb, nw, nh, GDK_INTERP_BILINEAR);
  }
  GdkPixbuf *target = scaled ? scaled : pb;
  int tw = gdk_pixbuf_get_width(target);
  int th = gdk_pixbuf_get_height(target);
  int tstride = gdk_pixbuf_get_rowstride(target);
  const guchar *pixels = gdk_pixbuf_read_pixels(target);
  GBytes *gbytes = g_bytes_new(pixels, (gsize)tstride * (gsize)th);
  GdkTexture *tex = gdk_memory_texture_new(tw, th, GDK_MEMORY_R8G8B8A8, gbytes, (gsize)tstride);
  g_bytes_unref(gbytes);
  if (scaled) g_object_unref(scaled);
  g_object_unref(pb);
  return tex;
}

static GdkTexture *decode_webp_bytes(const uint8_t *bytes, size_t len, int max_dim) {
  int w = 0, h = 0;
  uint8_t *rgba = WebPDecodeRGBA(bytes, len, &w, &h);
  if (!rgba) return NULL;
  GdkTexture *tex = texture_from_rgba_downscale(rgba, w, h, (size_t)w * 4u, max_dim);
  WebPFree(rgba);
  return tex;
}

static GdkTexture *decode_avif_bytes(const uint8_t *bytes, size_t len, int max_dim) {
  avifDecoder *dec = avifDecoderCreate();
  if (!dec) return NULL;
  GdkTexture *tex = NULL;
  if (avifDecoderSetIOMemory(dec, bytes, len) == AVIF_RESULT_OK
      && avifDecoderParse(dec) == AVIF_RESULT_OK
      && avifDecoderNextImage(dec) == AVIF_RESULT_OK) {
    avifRGBImage rgb;
    avifRGBImageSetDefaults(&rgb, dec->image);
    rgb.format = AVIF_RGB_FORMAT_RGBA;
    rgb.depth = 8;
    if (avifRGBImageAllocatePixels(&rgb) == AVIF_RESULT_OK) {
      if (avifImageYUVToRGB(dec->image, &rgb) == AVIF_RESULT_OK) {
        tex = texture_from_rgba_downscale(rgb.pixels, (int)rgb.width, (int)rgb.height,
                                          rgb.rowBytes, max_dim);
      }
      avifRGBImageFreePixels(&rgb);
    }
  }
  avifDecoderDestroy(dec);
  return tex;
}

static GdkTexture *decode_pixbuf_bytes(const uint8_t *bytes, size_t len, int max_dim) {
  GError *gerr = NULL;
  GdkPixbufLoader *loader = gdk_pixbuf_loader_new();
  if (!gdk_pixbuf_loader_write(loader, bytes, len, &gerr)) {
    g_clear_error(&gerr);
    g_object_unref(loader);
    return NULL;
  }
  if (!gdk_pixbuf_loader_close(loader, &gerr)) {
    g_clear_error(&gerr);
    g_object_unref(loader);
    return NULL;
  }
  GdkPixbuf *pb = gdk_pixbuf_loader_get_pixbuf(loader);
  if (!pb) {
    g_object_unref(loader);
    return NULL;
  }
  GdkPixbuf *oriented = gdk_pixbuf_apply_embedded_orientation(pb);
  GdkPixbuf *use_pb = oriented ? oriented : g_object_ref(pb);
  g_object_unref(loader);

  int w = gdk_pixbuf_get_width(use_pb);
  int h = gdk_pixbuf_get_height(use_pb);
  GdkPixbuf *scaled = NULL;
  if (max_dim > 0 && (w > max_dim || h > max_dim)) {
    double ratio = (double)max_dim / (double)(w > h ? w : h);
    int nw = (int)(w * ratio);
    int nh = (int)(h * ratio);
    if (nw < 1) nw = 1;
    if (nh < 1) nh = 1;
    scaled = gdk_pixbuf_scale_simple(use_pb, nw, nh, GDK_INTERP_BILINEAR);
  }
  GdkPixbuf *final_pb = scaled ? scaled : use_pb;
  int fw = gdk_pixbuf_get_width(final_pb);
  int fh = gdk_pixbuf_get_height(final_pb);
  int stride = gdk_pixbuf_get_rowstride(final_pb);
  gboolean alpha = gdk_pixbuf_get_has_alpha(final_pb);
  const guchar *pixels = gdk_pixbuf_read_pixels(final_pb);
  GBytes *gbytes = g_bytes_new(pixels, (gsize)stride * (gsize)fh);
  GdkTexture *tex = gdk_memory_texture_new(
    fw, fh, alpha ? GDK_MEMORY_R8G8B8A8 : GDK_MEMORY_R8G8B8, gbytes, (gsize)stride);
  g_bytes_unref(gbytes);
  if (scaled) g_object_unref(scaled);
  g_object_unref(use_pb);
  return tex;
}

GdkTexture *sg_image_loader_decode_memory_bytes(const uint8_t *bytes, size_t len,
                                                const char *mime_type, int max_dim,
                                                SgError *err) {
  if (!bytes || len == 0) {
    sg_error_set(err, EINVAL, "图片数据为空");
    return NULL;
  }
  GdkTexture *tex = NULL;
  if (mime_type && strcmp(mime_type, "image/webp") == 0) {
    tex = decode_webp_bytes(bytes, len, max_dim);
  } else if (mime_type && strcmp(mime_type, "image/avif") == 0) {
    tex = decode_avif_bytes(bytes, len, max_dim);
  } else {
    tex = decode_pixbuf_bytes(bytes, len, max_dim);
  }
  if (!tex && (!mime_type || (strcmp(mime_type, "image/webp") != 0
                              && strcmp(mime_type, "image/avif") != 0))) {
    GBytes *gb = g_bytes_new(bytes, len);
    tex = gdk_texture_new_from_bytes(gb, NULL);
    g_bytes_unref(gb);
  }
  if (!tex) {
    sg_error_set(err, EINVAL, "无法解码图片");
  }
  return tex;
}

typedef struct ImageTaskData {
  SgImageLoader *loader;
  char *cache_key;
  char *diary_root;
  char date[11];
  char *source;
  int max_dim;
  SgImageLoadedFn on_done;
  void *user_data;
  GdkTexture *result_texture;
  SgError err;
} ImageTaskData;

static void image_task_data_free(gpointer p) {
  ImageTaskData *d = p;
  if (!d) return;
  g_free(d->cache_key);
  g_free(d->diary_root);
  g_free(d->source);
  if (d->result_texture) g_object_unref(d->result_texture);
  g_free(d);
}

static void image_task_worker(GTask *task, gpointer source_obj, gpointer task_data,
                              GCancellable *cancellable) {
  (void)source_obj;
  ImageTaskData *d = task_data;
  if (g_cancellable_is_cancelled(cancellable)) {
    sg_error_set(&d->err, ECANCELED, "已取消");
    g_task_return_boolean(task, FALSE);
    return;
  }

  char *target = NULL;
  const char *mime = NULL;
  if (!sg_resolve_diary_image_path(d->diary_root, d->date, d->source, &target, &mime)) {
    sg_error_set(&d->err, EINVAL, "图片路径无效或格式不受支持");
    g_task_return_boolean(task, FALSE);
    return;
  }

  struct stat st;
  if (stat(target, &st) != 0 || !S_ISREG(st.st_mode) || (size_t)st.st_size > SG_MAX_DIARY_IMAGE_BYTES) {
    free(target);
    sg_error_set(&d->err, ENOENT, "图片不存在或超出 12 MB 限制");
    g_task_return_boolean(task, FALSE);
    return;
  }

  SgBuffer buf;
  if (!sg_read_entire_file(target, SG_MAX_DIARY_IMAGE_BYTES, &buf, &d->err)) {
    free(target);
    g_task_return_boolean(task, FALSE);
    return;
  }
  free(target);

  if (g_cancellable_is_cancelled(cancellable)) {
    sg_buffer_free(&buf);
    sg_error_set(&d->err, ECANCELED, "已取消");
    g_task_return_boolean(task, FALSE);
    return;
  }

  d->result_texture = sg_image_loader_decode_memory_bytes(buf.data, buf.len, mime, d->max_dim, &d->err);
  sg_buffer_free(&buf);
  g_task_return_boolean(task, d->result_texture != NULL);
}

static void on_image_task_done(GObject *source, GAsyncResult *res, gpointer ud) {
  (void)source;
  (void)ud;
  GTask *task = G_TASK(res);
  ImageTaskData *d = g_task_get_task_data(task);
  if (d->result_texture && d->loader) {
    cache_insert(d->loader, d->cache_key, d->result_texture);
  }
  if (d->on_done) {
    d->on_done(d->result_texture, d->result_texture ? NULL : &d->err, d->user_data);
  }
}

void sg_image_loader_load_async(SgImageLoader *loader, const char *diary_root,
                                const char *date, const char *source, int max_dim,
                                GCancellable *cancellable,
                                SgImageLoadedFn on_done, void *user_data) {
  if (!diary_root || !date || !source) {
    SgError err;
    sg_error_set(&err, EINVAL, "图片参数无效");
    if (on_done) on_done(NULL, &err, user_data);
    return;
  }
  char *key = g_strdup_printf("%s|%s|%d", date, source, max_dim);
  if (loader) {
    GdkTexture *cached = g_hash_table_lookup(loader->cache, key);
    if (cached) {
      g_free(key);
      if (on_done) on_done(cached, NULL, user_data);
      return;
    }
  }

  ImageTaskData *d = g_new0(ImageTaskData, 1);
  d->loader = loader;
  d->cache_key = key;
  d->diary_root = g_strdup(diary_root);
  snprintf(d->date, sizeof(d->date), "%s", date);
  d->source = g_strdup(source);
  d->max_dim = max_dim;
  d->on_done = on_done;
  d->user_data = user_data;

  GTask *task = g_task_new(NULL, cancellable, on_image_task_done, NULL);
  g_task_set_task_data(task, d, image_task_data_free);
  g_task_run_in_thread(task, image_task_worker);
  g_object_unref(task);
}
