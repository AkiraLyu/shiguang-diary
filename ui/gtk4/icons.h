#ifndef SHIGUANG_UI_ICONS_H
#define SHIGUANG_UI_ICONS_H

#include <gtk/gtk.h>

typedef enum SgIconId {
  SG_ICON_BOOK = 0,
  SG_ICON_PLUS,
  SG_ICON_SEARCH,
  SG_ICON_CALENDAR,
  SG_ICON_GALLERY,
  SG_ICON_CALENDAR_GRID,
  SG_ICON_COMPASS,
  SG_ICON_CHART,
  SG_ICON_TRASH,
  SG_ICON_SETTINGS,
  SG_ICON_MENU,
  SG_ICON_NAV_LIST,
  SG_ICON_CLOSE,
  SG_ICON_CHEVRON_LEFT,
  SG_ICON_CHEVRON_RIGHT,
  SG_ICON_CHEVRON_DOWN,
  SG_ICON_FOLDER_PLUS,
  SG_ICON_EDIT,
  SG_ICON_CLOCK,
  SG_ICON_WEATHER,
  SG_ICON_PIN,
  SG_ICON_MAP,
  SG_ICON_EXTERNAL,
  SG_ICON_SHUFFLE,
  SG_ICON_RESTORE,
  SG_ICON_REFRESH,
  SG_ICON_WARNING,
  SG_ICON_CHECK,
  SG_ICON_LINK,
  SG_ICON_LIST_BULLET,
  SG_ICON_LIST_NUMBERED,
  SG_ICON_QUOTE,
  SG_ICON_IMPORT_IMAGE,
  SG_ICON_SPARKLE,
  SG_ICON_FORMAT_AA,
  SG_ICON_BOLD,
  SG_ICON_ITALIC,
  SG_ICON_HEADING,
  SG_ICON_MATH,
} SgIconId;

typedef enum SgExpressiveShape {
  SG_SHAPE_CLOVER_4 = 0,
  SG_SHAPE_COOKIE_8,
  SG_SHAPE_SOFT_BURST,
} SgExpressiveShape;

GtkWidget *sg_icon_widget_new(SgIconId id, int size_px);
GtkWidget *sg_expressive_badge_new(SgExpressiveShape shape, SgIconId icon,
                                   int badge_px, int icon_px,
                                   const char *bg_css_class, const char *fg_css_class);

#endif
