#ifndef SHIGUANG_PLATFORM_LINUX_WAYLAND_BLUR_H
#define SHIGUANG_PLATFORM_LINUX_WAYLAND_BLUR_H

#include <stdbool.h>

#ifdef __cplusplus
extern "C" {
#endif

struct wl_display;
struct wl_surface;
typedef struct _GtkWindow GtkWindow;

typedef struct SgWaylandBlurContext SgWaylandBlurContext;
typedef struct SgWaylandBlurSurface SgWaylandBlurSurface;
typedef struct SgGtkWaylandBlur SgGtkWaylandBlur;

/* Low-level Wayland client protocol bridge (testable directly against a mock wl_display) */
SgWaylandBlurContext *sg_wayland_blur_context_new(struct wl_display *display);
void sg_wayland_blur_context_free(SgWaylandBlurContext *ctx);
bool sg_wayland_blur_context_has_blur(const SgWaylandBlurContext *ctx);
bool sg_wayland_blur_context_process(SgWaylandBlurContext *ctx);

SgWaylandBlurSurface *sg_wayland_blur_surface_attach(SgWaylandBlurContext *ctx,
                                                     struct wl_surface *surface);
void sg_wayland_blur_surface_set_region(SgWaylandBlurSurface *surf, int width, int height,
                                        bool enabled);
void sg_wayland_blur_surface_free(SgWaylandBlurSurface *surf);

/* GTK4 GtkWindow controller adapter */
bool sg_gtk_wayland_blur_uses_css_backdrop(void);
SgGtkWaylandBlur *sg_gtk_wayland_blur_attach(GtkWindow *window);
void sg_gtk_wayland_blur_set_enabled(SgGtkWaylandBlur *ctrl, bool enabled);
void sg_gtk_wayland_blur_detach(SgGtkWaylandBlur *ctrl);

#ifdef __cplusplus
}
#endif

#endif
