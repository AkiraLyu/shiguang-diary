#ifndef SHIGUANG_CORE_TRASH_STORE_H
#define SHIGUANG_CORE_TRASH_STORE_H

#include "shiguang/core/error.h"
#include "shiguang/core/util.h"
#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define SG_TRASH_DIRECTORY_NAME ".Trash"

typedef struct SgTrashId {
  bool valid;
  char id[64];
  char date[11];
  int sequence;
} SgTrashId;

typedef struct SgTrashEntry {
  char *id;
  char date[11];
  int sequence;
  char *deleted_at;
} SgTrashEntry;

typedef struct SgTrashMoveResult {
  char *id;
  char date[11];
  bool deleted;
  bool recoverable;
} SgTrashMoveResult;

typedef struct SgTrashRestoreResult {
  char *id;
  char date[11];
  bool restored;
} SgTrashRestoreResult;

typedef struct SgTrashDeleteResult {
  char *id;
  char date[11];
  bool deleted;
} SgTrashDeleteResult;

typedef struct SgTrashEmptyResult {
  size_t deleted_count;
  SgStringList ids;
} SgTrashEmptyResult;

bool sg_parse_trash_id(const char *id, SgTrashId *out);
bool sg_move_entry_to_trash(const char *diary_root, const char *date,
                            SgTrashMoveResult *out, SgError *err);
bool sg_list_trash_entries(const char *diary_root, SgTrashEntry **out_entries,
                           size_t *out_count, SgError *err);
bool sg_restore_trash_entry(const char *diary_root, const char *id,
                            SgTrashRestoreResult *out, SgError *err);
bool sg_delete_trash_entry(const char *diary_root, const char *id,
                           SgTrashDeleteResult *out, SgError *err);
bool sg_empty_trash_entries(const char *diary_root, SgTrashEmptyResult *out, SgError *err);

void sg_trash_entries_free(SgTrashEntry *entries, size_t count);
void sg_trash_move_result_free(SgTrashMoveResult *res);
void sg_trash_restore_result_free(SgTrashRestoreResult *res);
void sg_trash_delete_result_free(SgTrashDeleteResult *res);
void sg_trash_empty_result_free(SgTrashEmptyResult *res);

#ifdef __cplusplus
}
#endif

#endif
