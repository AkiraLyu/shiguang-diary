#include "shiguang/core/app_backend.h"
#include "shiguang/platform/platform.h"
#include "ui/gtk4/app_window.h"
#include <gtk/gtk.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct MainAppCtx {
  SgPlatform platform;
  SgBackend *backend;
  SgAppWindow *window;
  GMutex lock;
  bool shutting_down;
} MainAppCtx;

typedef struct IdleProgressData {
  MainAppCtx *ctx;
  SgAnalysisProgress progress;
} IdleProgressData;

static gboolean on_idle_progress(gpointer ud) {
  IdleProgressData *d = ud;
  g_mutex_lock(&d->ctx->lock);
  SgAppWindow *win = d->ctx->shutting_down ? NULL : d->ctx->window;
  if (win) sg_app_window_on_analysis_progress(win, &d->progress);
  g_mutex_unlock(&d->ctx->lock);
  g_free(d);
  return G_SOURCE_REMOVE;
}

static void on_backend_progress(const SgAnalysisProgress *progress, void *ud) {
  MainAppCtx *ctx = ud;
  if (!ctx || !progress) return;
  IdleProgressData *d = g_new0(IdleProgressData, 1);
  d->ctx = ctx;
  d->progress = *progress;
  g_idle_add(on_idle_progress, d);
}

static void on_app_activate(GtkApplication *app, gpointer ud) {
  MainAppCtx *ctx = ud;
  if (!ctx->window) {
    ctx->window = sg_app_window_new(app, ctx->backend);
  }
  gtk_window_present(sg_app_window_get_gtk_window(ctx->window));
}

static void on_app_shutdown(GtkApplication *app, gpointer ud) {
  (void)app;
  MainAppCtx *ctx = ud;
  g_mutex_lock(&ctx->lock);
  ctx->shutting_down = true;
  SgAppWindow *win = ctx->window;
  ctx->window = NULL;
  g_mutex_unlock(&ctx->lock);
  if (win) sg_app_window_free(win);
}

int main(int argc, char **argv) {
  for (int i = 1; i < argc; i++) {
    if (strcmp(argv[i], "--version") == 0 || strcmp(argv[i], "-v") == 0) {
      printf("shiguang-diary %s\n", SHIGUANG_VERSION);
      return 0;
    }
  }

  MainAppCtx ctx = {0};
  g_mutex_init(&ctx.lock);
  ctx.platform = sg_platform_linux_create();

  SgError err = {0};
  ctx.backend = sg_backend_new(ctx.platform, on_backend_progress, &ctx, &err);
  if (!ctx.backend) {
    fprintf(stderr, "Failed to initialize backend: %s\n", err.message);
    sg_platform_linux_destroy(&ctx.platform);
    g_mutex_clear(&ctx.lock);
    return 1;
  }

  GtkApplication *app = gtk_application_new("dev.local.shiguang.diary", G_APPLICATION_DEFAULT_FLAGS);
  g_signal_connect(app, "activate", G_CALLBACK(on_app_activate), &ctx);
  g_signal_connect(app, "shutdown", G_CALLBACK(on_app_shutdown), &ctx);

  int status = g_application_run(G_APPLICATION(app), argc, argv);
  g_object_unref(app);

  sg_backend_free(ctx.backend);
  sg_platform_linux_destroy(&ctx.platform);
  g_mutex_clear(&ctx.lock);
  return status;
}
