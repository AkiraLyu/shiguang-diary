#ifndef SHIGUANG_UI_COMMON_H
#define SHIGUANG_UI_COMMON_H

#include "shiguang/core/analysis_store.h"
#include "shiguang/core/app_backend.h"
#include "shiguang/core/config.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/location_migration.h"
#include "shiguang/core/location_service.h"
#include "shiguang/core/location_store.h"
#include "shiguang/core/models.h"
#include "shiguang/core/trash_store.h"
#include <gtk/gtk.h>
#include <stdbool.h>
#include <stddef.h>

typedef enum SgAppViewId {
  SG_VIEW_DIARY = 0,
  SG_VIEW_GALLERY,
  SG_VIEW_CALENDAR,
  SG_VIEW_WANDER,
  SG_VIEW_ANALYSIS,
  SG_VIEW_TRASH
} SgAppViewId;

typedef struct SgUiEntry {
  char date[11];
  bool loaded;
  SgDiaryEntryData parsed;
  bool has_saved_location;
  SgSavedLocation saved_location;
} SgUiEntry;

typedef struct SgAppWindow SgAppWindow;

#endif
