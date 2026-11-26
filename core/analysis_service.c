#include "shiguang/core/analysis_service.h"
#include "shiguang/core/util.h"
#include <errno.h>
#include <pthread.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef enum AnalysisReqKind {
  REQ_INSIGHTS = 0,
  REQ_REINDEX,
  REQ_INDEX_DATE,
  REQ_REMOVE_DATE,
} AnalysisReqKind;

typedef struct AnalysisReq {
  AnalysisReqKind kind;
  char *start_date;
  char *end_date;
  int term_limit;
  char date[11];

  bool is_sync;
  bool done;
  bool ok;
  SgAnalysisInsights result;
  SgError err;
  pthread_cond_t done_cond;

  SgAnalysisInsightsDoneFn on_done;
  void *user_data;

  struct AnalysisReq *next;
} AnalysisReq;

struct SgAnalysisService {
  char *diary_root;
  SgAnalysisProgressFn on_progress;
  void *progress_user_data;

  pthread_t worker;
  pthread_mutex_t mutex;
  pthread_cond_t queue_cond;
  bool shutting_down;
  AnalysisReq *head;
  AnalysisReq *tail;
};

static void req_free(AnalysisReq *r) {
  if (!r) return;
  free(r->start_date);
  free(r->end_date);
  if (!r->is_sync) sg_analysis_insights_free(&r->result);
  if (r->is_sync) pthread_cond_destroy(&r->done_cond);
  free(r);
}

static void *analysis_worker_main(void *arg) {
  SgAnalysisService *svc = arg;
  SgError open_err;
  sg_error_clear(&open_err);
  SgAnalysisStore *store = sg_analysis_store_new(svc->diary_root, &open_err);

  for (;;) {
    pthread_mutex_lock(&svc->mutex);
    while (!svc->shutting_down && !svc->head) {
      pthread_cond_wait(&svc->queue_cond, &svc->mutex);
    }
    if (svc->shutting_down && !svc->head) {
      pthread_mutex_unlock(&svc->mutex);
      break;
    }
    AnalysisReq *req = svc->head;
    svc->head = req->next;
    if (!svc->head) svc->tail = NULL;
    pthread_mutex_unlock(&svc->mutex);

    sg_error_clear(&req->err);
    memset(&req->result, 0, sizeof(req->result));
    req->ok = false;

    if (!store) {
      req->err = open_err;
    } else if (req->kind == REQ_INSIGHTS || req->kind == REQ_REINDEX) {
      SgSyncResult sync = {0};
      bool force = (req->kind == REQ_REINDEX);
      if (sg_analysis_store_synchronize(store, force, svc->on_progress, svc->progress_user_data,
                                        &sync, &req->err)
          && sg_analysis_store_insights(store, req->start_date, req->end_date, req->term_limit,
                                        &req->result, &req->err)) {
        req->result.has_synchronization = true;
        req->result.synchronization = sync;
        req->ok = true;
      }
    } else if (req->kind == REQ_INDEX_DATE) {
      bool idx = false, rem = false;
      req->ok = sg_analysis_store_index_date(store, req->date, true, &idx, &rem, &req->err);
    } else if (req->kind == REQ_REMOVE_DATE) {
      bool rem = false;
      if (sg_analysis_store_open(store, &req->err)) {
        req->ok = sg_analysis_store_remove_date(store, req->date, &rem, &req->err);
      }
    }

    if (req->is_sync) {
      pthread_mutex_lock(&svc->mutex);
      req->done = true;
      pthread_cond_broadcast(&req->done_cond);
      pthread_mutex_unlock(&svc->mutex);
    } else {
      if (req->on_done) {
        req->on_done(req->ok, &req->result, &req->err, req->user_data);
      }
      req_free(req);
    }
  }

  sg_analysis_store_close(store);
  return NULL;
}

SgAnalysisService *sg_analysis_service_new(const char *diary_root,
                                           SgAnalysisProgressFn on_progress,
                                           void *progress_user_data) {
  if (!diary_root || !diary_root[0]) return NULL;
  SgAnalysisService *svc = sg_calloc(1, sizeof(*svc));
  svc->diary_root = sg_strdup(diary_root);
  svc->on_progress = on_progress;
  svc->progress_user_data = progress_user_data;
  pthread_mutex_init(&svc->mutex, NULL);
  pthread_cond_init(&svc->queue_cond, NULL);
  pthread_create(&svc->worker, NULL, analysis_worker_main, svc);
  return svc;
}

void sg_analysis_service_close(SgAnalysisService *service) {
  if (!service) return;
  pthread_mutex_lock(&service->mutex);
  service->shutting_down = true;
  AnalysisReq *cur = service->head;
  service->head = NULL;
  service->tail = NULL;
  pthread_cond_broadcast(&service->queue_cond);
  pthread_mutex_unlock(&service->mutex);

  while (cur) {
    AnalysisReq *next = cur->next;
    if (cur->is_sync) {
      pthread_mutex_lock(&service->mutex);
      cur->ok = false;
      sg_error_set(&cur->err, ECANCELED, "分析服务已关闭");
      cur->done = true;
      pthread_cond_broadcast(&cur->done_cond);
      pthread_mutex_unlock(&service->mutex);
    } else {
      SgError cerr;
      sg_error_set(&cerr, ECANCELED, "分析服务已关闭");
      if (cur->on_done) cur->on_done(false, &cur->result, &cerr, cur->user_data);
      req_free(cur);
    }
    cur = next;
  }

  pthread_join(service->worker, NULL);
  pthread_cond_destroy(&service->queue_cond);
  pthread_mutex_destroy(&service->mutex);
  free(service->diary_root);
  free(service);
}

static bool enqueue_req(SgAnalysisService *svc, AnalysisReq *req, SgError *err) {
  pthread_mutex_lock(&svc->mutex);
  if (svc->shutting_down) {
    pthread_mutex_unlock(&svc->mutex);
    sg_error_set(err, ECANCELED, "分析服务已关闭");
    return false;
  }
  req->next = NULL;
  if (svc->tail) svc->tail->next = req;
  else svc->head = req;
  svc->tail = req;
  pthread_cond_signal(&svc->queue_cond);
  pthread_mutex_unlock(&svc->mutex);
  return true;
}

static bool run_sync_insights(SgAnalysisService *service, AnalysisReqKind kind,
                              const char *start_date, const char *end_date, int term_limit,
                              SgAnalysisInsights *out_insights, SgError *err) {
  memset(out_insights, 0, sizeof(*out_insights));
  if (!service) {
    sg_error_set(err, EINVAL, "分析服务不可用");
    return false;
  }
  AnalysisReq *req = sg_calloc(1, sizeof(*req));
  req->kind = kind;
  req->start_date = start_date ? sg_strdup(start_date) : sg_strdup("");
  req->end_date = end_date ? sg_strdup(end_date) : sg_strdup("");
  req->term_limit = term_limit > 0 ? term_limit : 40;
  req->is_sync = true;
  pthread_cond_init(&req->done_cond, NULL);

  if (!enqueue_req(service, req, err)) {
    req_free(req);
    return false;
  }

  pthread_mutex_lock(&service->mutex);
  while (!req->done) {
    pthread_cond_wait(&req->done_cond, &service->mutex);
  }
  pthread_mutex_unlock(&service->mutex);

  bool ok = req->ok;
  if (ok) {
    *out_insights = req->result;
    memset(&req->result, 0, sizeof(req->result));
  } else if (err) {
    *err = req->err;
  }
  req_free(req);
  return ok;
}

bool sg_analysis_service_insights_sync(SgAnalysisService *service, const char *start_date,
                                       const char *end_date, int term_limit,
                                       SgAnalysisInsights *out_insights, SgError *err) {
  return run_sync_insights(service, REQ_INSIGHTS, start_date, end_date, term_limit, out_insights, err);
}

bool sg_analysis_service_reindex_sync(SgAnalysisService *service, const char *start_date,
                                      const char *end_date, int term_limit,
                                      SgAnalysisInsights *out_insights, SgError *err) {
  return run_sync_insights(service, REQ_REINDEX, start_date, end_date, term_limit, out_insights, err);
}

void sg_analysis_service_index_date_async(SgAnalysisService *service, const char *date) {
  if (!service || !date || !date[0]) return;
  AnalysisReq *req = sg_calloc(1, sizeof(*req));
  req->kind = REQ_INDEX_DATE;
  snprintf(req->date, sizeof(req->date), "%s", date);
  SgError err;
  if (!enqueue_req(service, req, &err)) req_free(req);
}

void sg_analysis_service_remove_date_async(SgAnalysisService *service, const char *date) {
  if (!service || !date || !date[0]) return;
  AnalysisReq *req = sg_calloc(1, sizeof(*req));
  req->kind = REQ_REMOVE_DATE;
  snprintf(req->date, sizeof(req->date), "%s", date);
  SgError err;
  if (!enqueue_req(service, req, &err)) req_free(req);
}

void sg_analysis_service_insights_async(SgAnalysisService *service, const char *start_date,
                                        const char *end_date, int term_limit, bool force_reindex,
                                        SgAnalysisInsightsDoneFn on_done, void *user_data) {
  if (!service) {
    SgAnalysisInsights empty = {0};
    SgError err;
    sg_error_set(&err, EINVAL, "分析服务不可用");
    if (on_done) on_done(false, &empty, &err, user_data);
    return;
  }
  AnalysisReq *req = sg_calloc(1, sizeof(*req));
  req->kind = force_reindex ? REQ_REINDEX : REQ_INSIGHTS;
  req->start_date = start_date ? sg_strdup(start_date) : sg_strdup("");
  req->end_date = end_date ? sg_strdup(end_date) : sg_strdup("");
  req->term_limit = term_limit > 0 ? term_limit : 40;
  req->is_sync = false;
  req->on_done = on_done;
  req->user_data = user_data;
  SgError err;
  if (!enqueue_req(service, req, &err)) {
    SgAnalysisInsights empty = {0};
    if (on_done) on_done(false, &empty, &err, user_data);
    req_free(req);
  }
}
