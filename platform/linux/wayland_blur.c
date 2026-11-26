#include "shiguang/platform/linux_wayland_blur.h"
#include "shiguang/core/util.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static bool env_truthy(const char *name) {
  const char *v = getenv(name);
  return v && (strcmp(v, "1") == 0 || strcasecmp(v, "true") == 0);
}

static void on_probe_css_error(GtkCssProvider *provider, GtkCssSection *section,
                               GError *error, gpointer user_data) {
  (void)provider;
  (void)section;
  (void)error;
  bool *ok = user_data;
  if (ok) *ok = false;
}

bool sg_gtk_wayland_blur_uses_css_backdrop(void) {
  if (env_truthy("SHIGUANG_DISABLE_WAYLAND_BLUR")) return false;
  guint maj = gtk_get_major_version();
  guint min = gtk_get_minor_version();
  if (!(maj > 4 || (maj == 4 && min >= 22))) return false;

  static int cached = -1;
  if (cached < 0 && gtk_is_initialized()) {
    bool ok = true;
    GtkCssProvider *probe = gtk_css_provider_new();
    gulong hid = g_signal_connect(probe, "parsing-error",
                                  G_CALLBACK(on_probe_css_error), &ok);
    gtk_css_provider_load_from_string(probe, ".sg-probe { backdrop-filter: blur(1px); }");
    g_signal_handler_disconnect(probe, hid);
    g_object_unref(probe);
    cached = ok ? 1 : 0;
  }
  return cached != 0;
}

#if SHIGUANG_HAVE_WAYLAND_BLUR
#include <gdk/wayland/gdkwayland.h>
#include <wayland-client.h>
#include "ext-background-effect-v1-client-protocol.h"

struct SgWaylandBlurContext {
  struct wl_display *display;
  struct wl_registry *registry;
  struct wl_compositor *compositor;
  struct ext_background_effect_manager_v1 *manager;
  uint32_t manager_name;
  uint32_t compositor_name;
  bool has_blur;
  bool debug;
};

struct SgWaylandBlurSurface {
  SgWaylandBlurContext *ctx;
  struct wl_surface *surface;
  struct ext_background_effect_surface_v1 *effect;
  bool enabled;
  int width;
  int height;
};

static void on_manager_capabilities(void *data,
                                    struct ext_background_effect_manager_v1 *manager,
                                    uint32_t flags) {
  (void)manager;
  SgWaylandBlurContext *ctx = data;
  ctx->has_blur = (flags & EXT_BACKGROUND_EFFECT_MANAGER_V1_CAPABILITY_BLUR) != 0;
  if (ctx->debug) {
    fprintf(stderr, "[shiguang-wayland-blur] capabilities=0x%x has_blur=%d\n",
            flags, ctx->has_blur ? 1 : 0);
  }
}

static const struct ext_background_effect_manager_v1_listener k_manager_listener = {
  .capabilities = on_manager_capabilities,
};

static void on_registry_global(void *data, struct wl_registry *registry,
                               uint32_t name, const char *interface, uint32_t version) {
  SgWaylandBlurContext *ctx = data;
  if (strcmp(interface, wl_compositor_interface.name) == 0 && !ctx->compositor) {
    uint32_t bind_ver = version < 4 ? version : 4;
    ctx->compositor = wl_registry_bind(registry, name, &wl_compositor_interface, bind_ver);
    ctx->compositor_name = name;
  } else if (strcmp(interface, ext_background_effect_manager_v1_interface.name) == 0
             && !ctx->manager) {
    ctx->manager = wl_registry_bind(registry, name, &ext_background_effect_manager_v1_interface, 1);
    ctx->manager_name = name;
    ext_background_effect_manager_v1_add_listener(ctx->manager, &k_manager_listener, ctx);
    if (ctx->debug) {
      fprintf(stderr, "[shiguang-wayland-blur] bound ext_background_effect_manager_v1 (name=%u)\n",
              name);
    }
  }
}

static void on_registry_global_remove(void *data, struct wl_registry *registry, uint32_t name) {
  (void)registry;
  SgWaylandBlurContext *ctx = data;
  if (name == ctx->manager_name) {
    ctx->has_blur = false;
  }
}

static const struct wl_registry_listener k_registry_listener = {
  .global = on_registry_global,
  .global_remove = on_registry_global_remove,
};

SgWaylandBlurContext *sg_wayland_blur_context_new(struct wl_display *display) {
  if (!display || env_truthy("SHIGUANG_DISABLE_WAYLAND_BLUR")) return NULL;
  SgWaylandBlurContext *ctx = sg_calloc(1, sizeof(*ctx));
  ctx->display = display;
  ctx->debug = env_truthy("SHIGUANG_WAYLAND_BLUR_DEBUG");
  ctx->registry = wl_display_get_registry(display);
  if (!ctx->registry) {
    free(ctx);
    return NULL;
  }
  wl_registry_add_listener(ctx->registry, &k_registry_listener, ctx);
  wl_display_roundtrip(display);
  if (ctx->manager) {
    /* Second roundtrip ensures initial capabilities event from manager is received */
    wl_display_roundtrip(display);
  }
  return ctx;
}

void sg_wayland_blur_context_free(SgWaylandBlurContext *ctx) {
  if (!ctx) return;
  if (ctx->manager) ext_background_effect_manager_v1_destroy(ctx->manager);
  if (ctx->compositor) wl_compositor_destroy(ctx->compositor);
  if (ctx->registry) wl_registry_destroy(ctx->registry);
  free(ctx);
}

bool sg_wayland_blur_context_has_blur(const SgWaylandBlurContext *ctx) {
  return ctx && ctx->manager != NULL && ctx->compositor != NULL && ctx->has_blur;
}

bool sg_wayland_blur_context_process(SgWaylandBlurContext *ctx) {
  if (!ctx || !ctx->display) return false;
  return wl_display_roundtrip(ctx->display) >= 0;
}

SgWaylandBlurSurface *sg_wayland_blur_surface_attach(SgWaylandBlurContext *ctx,
                                                     struct wl_surface *surface) {
  if (!ctx || !surface) return NULL;
  SgWaylandBlurSurface *surf = sg_calloc(1, sizeof(*surf));
  surf->ctx = ctx;
  surf->surface = surface;
  return surf;
}

void sg_wayland_blur_surface_set_region(SgWaylandBlurSurface *surf, int width, int height,
                                        bool enabled) {
  if (!surf || !surf->ctx || !surf->surface) return;
  surf->width = width;
  surf->height = height;
  surf->enabled = enabled;

  if (!surf->ctx->manager || !surf->ctx->compositor) return;

  if (!surf->effect) {
    if (!enabled || !surf->ctx->has_blur || width <= 0 || height <= 0) return;
    surf->effect = ext_background_effect_manager_v1_get_background_effect(
      surf->ctx->manager, surf->surface);
  }
  if (!surf->effect) return;

  if (enabled && surf->ctx->has_blur && width > 0 && height > 0) {
    struct wl_region *region = wl_compositor_create_region(surf->ctx->compositor);
    wl_region_add(region, 0, 0, width, height);
    ext_background_effect_surface_v1_set_blur_region(surf->effect, region);
    wl_region_destroy(region);
    if (surf->ctx->debug) {
      fprintf(stderr, "[shiguang-wayland-blur] set_blur_region %dx%d\n", width, height);
    }
  } else {
    ext_background_effect_surface_v1_set_blur_region(surf->effect, NULL);
    if (surf->ctx->debug) {
      fprintf(stderr, "[shiguang-wayland-blur] cleared blur region\n");
    }
  }
}

void sg_wayland_blur_surface_free(SgWaylandBlurSurface *surf) {
  if (!surf) return;
  if (surf->effect) ext_background_effect_surface_v1_destroy(surf->effect);
  free(surf);
}

/* --- GTK4 Window Adapter --- */

struct SgGtkWaylandBlur {
  GtkWindow *window;
  SgWaylandBlurContext *ctx;
  SgWaylandBlurSurface *surf;
  bool enabled;
  gulong realize_id;
  gulong unrealize_id;
  gulong layout_id;
  GdkSurface *bound_gdk_surface;
};

static void apply_gtk_surface_blur(SgGtkWaylandBlur *ctrl) {
  if (!ctrl->surf || !ctrl->bound_gdk_surface) return;
  int w = gdk_surface_get_width(ctrl->bound_gdk_surface);
  int h = gdk_surface_get_height(ctrl->bound_gdk_surface);
  sg_wayland_blur_surface_set_region(ctrl->surf, w, h, ctrl->enabled);
}

static gboolean on_surface_layout(GdkSurface *surface, int width, int height, gpointer user_data) {
  (void)surface;
  SgGtkWaylandBlur *ctrl = user_data;
  if (ctrl->surf) {
    sg_wayland_blur_surface_set_region(ctrl->surf, width, height, ctrl->enabled);
  }
  return FALSE;
}

static void on_window_realize(GtkWidget *widget, gpointer user_data) {
  SgGtkWaylandBlur *ctrl = user_data;
  if (sg_gtk_wayland_blur_uses_css_backdrop()) {
    if (env_truthy("SHIGUANG_WAYLAND_BLUR_DEBUG")) {
      fprintf(stderr,
              "[shiguang-wayland-blur] GTK >= 4.22 manages ext_background_effect_surface_v1 natively; using CSS backdrop-filter\n");
    }
    return;
  }
  if (env_truthy("SHIGUANG_DISABLE_WAYLAND_BLUR")) return;
  GdkDisplay *display = gtk_widget_get_display(widget);
  if (!display || !GDK_IS_WAYLAND_DISPLAY(display)) return;

  GtkNative *native = gtk_widget_get_native(widget);
  if (!native) return;
  GdkSurface *gdk_surface = gtk_native_get_surface(native);
  if (!gdk_surface || !GDK_IS_WAYLAND_SURFACE(gdk_surface)) return;

  struct wl_display *wl_disp = gdk_wayland_display_get_wl_display(display);
  struct wl_surface *wl_surf = gdk_wayland_surface_get_wl_surface(gdk_surface);
  if (!wl_disp || !wl_surf) return;

  if (!ctrl->ctx) ctrl->ctx = sg_wayland_blur_context_new(wl_disp);
  if (!ctrl->ctx) return;

  if (ctrl->surf) sg_wayland_blur_surface_free(ctrl->surf);
  ctrl->surf = sg_wayland_blur_surface_attach(ctrl->ctx, wl_surf);
  if (ctrl->bound_gdk_surface) {
    if (ctrl->layout_id) {
      g_signal_handler_disconnect(ctrl->bound_gdk_surface, ctrl->layout_id);
      ctrl->layout_id = 0;
    }
    g_object_remove_weak_pointer(G_OBJECT(ctrl->bound_gdk_surface),
                                 (gpointer *)&ctrl->bound_gdk_surface);
    ctrl->bound_gdk_surface = NULL;
  }
  ctrl->bound_gdk_surface = gdk_surface;
  g_object_add_weak_pointer(G_OBJECT(gdk_surface), (gpointer *)&ctrl->bound_gdk_surface);
  ctrl->layout_id = g_signal_connect(gdk_surface, "layout", G_CALLBACK(on_surface_layout), ctrl);
  apply_gtk_surface_blur(ctrl);
}

static void on_window_unrealize(GtkWidget *widget, gpointer user_data) {
  (void)widget;
  SgGtkWaylandBlur *ctrl = user_data;
  if (ctrl->bound_gdk_surface) {
    if (ctrl->layout_id) {
      g_signal_handler_disconnect(ctrl->bound_gdk_surface, ctrl->layout_id);
    }
    g_object_remove_weak_pointer(G_OBJECT(ctrl->bound_gdk_surface),
                                 (gpointer *)&ctrl->bound_gdk_surface);
    ctrl->bound_gdk_surface = NULL;
  }
  ctrl->layout_id = 0;
  if (ctrl->surf) {
    sg_wayland_blur_surface_free(ctrl->surf);
    ctrl->surf = NULL;
  }
  if (ctrl->ctx) {
    sg_wayland_blur_context_free(ctrl->ctx);
    ctrl->ctx = NULL;
  }
}

SgGtkWaylandBlur *sg_gtk_wayland_blur_attach(GtkWindow *window) {
  if (!window) return NULL;
  SgGtkWaylandBlur *ctrl = sg_calloc(1, sizeof(*ctrl));
  ctrl->window = window;
  g_object_add_weak_pointer(G_OBJECT(window), (gpointer *)&ctrl->window);
  ctrl->realize_id = g_signal_connect(window, "realize", G_CALLBACK(on_window_realize), ctrl);
  ctrl->unrealize_id = g_signal_connect(window, "unrealize", G_CALLBACK(on_window_unrealize), ctrl);
  if (gtk_widget_get_realized(GTK_WIDGET(window))) {
    on_window_realize(GTK_WIDGET(window), ctrl);
  }
  return ctrl;
}

void sg_gtk_wayland_blur_set_enabled(SgGtkWaylandBlur *ctrl, bool enabled) {
  if (!ctrl) return;
  ctrl->enabled = enabled;
  if (ctrl->surf && ctrl->bound_gdk_surface) {
    apply_gtk_surface_blur(ctrl);
    if (ctrl->window) gtk_widget_queue_draw(GTK_WIDGET(ctrl->window));
  }
}

void sg_gtk_wayland_blur_detach(SgGtkWaylandBlur *ctrl) {
  if (!ctrl) return;
  if (ctrl->window) {
    GtkWindow *win = ctrl->window;
    g_object_remove_weak_pointer(G_OBJECT(win), (gpointer *)&ctrl->window);
    ctrl->window = NULL;
    if (ctrl->realize_id) g_signal_handler_disconnect(win, ctrl->realize_id);
    if (ctrl->unrealize_id) g_signal_handler_disconnect(win, ctrl->unrealize_id);
  }
  ctrl->realize_id = 0;
  ctrl->unrealize_id = 0;
  on_window_unrealize(NULL, ctrl);
  free(ctrl);
}

#else

SgWaylandBlurContext *sg_wayland_blur_context_new(struct wl_display *display) {
  (void)display;
  return NULL;
}
void sg_wayland_blur_context_free(SgWaylandBlurContext *ctx) { (void)ctx; }
bool sg_wayland_blur_context_has_blur(const SgWaylandBlurContext *ctx) { (void)ctx; return false; }
bool sg_wayland_blur_context_process(SgWaylandBlurContext *ctx) { (void)ctx; return false; }
SgWaylandBlurSurface *sg_wayland_blur_surface_attach(SgWaylandBlurContext *ctx, struct wl_surface *surface) {
  (void)ctx; (void)surface; return NULL;
}
void sg_wayland_blur_surface_set_region(SgWaylandBlurSurface *surf, int width, int height, bool enabled) {
  (void)surf; (void)width; (void)height; (void)enabled;
}
void sg_wayland_blur_surface_free(SgWaylandBlurSurface *surf) { (void)surf; }

struct SgGtkWaylandBlur { int dummy; };
SgGtkWaylandBlur *sg_gtk_wayland_blur_attach(GtkWindow *window) {
  (void)window;
  return sg_calloc(1, sizeof(SgGtkWaylandBlur));
}
void sg_gtk_wayland_blur_set_enabled(SgGtkWaylandBlur *ctrl, bool enabled) {
  (void)ctrl; (void)enabled;
}
void sg_gtk_wayland_blur_detach(SgGtkWaylandBlur *ctrl) { free(ctrl); }

#endif
