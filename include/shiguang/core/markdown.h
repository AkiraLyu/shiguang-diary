#ifndef SHIGUANG_CORE_MARKDOWN_H
#define SHIGUANG_CORE_MARKDOWN_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef struct SgMdImage {
  char *alt;
  char *source;
} SgMdImage;

void sg_markdown_extract_images(const char *markdown, SgMdImage **out_images, size_t *out_count);
char *sg_markdown_remove_images(const char *markdown);
void sg_md_image_list_free(SgMdImage *images, size_t count);

typedef struct SgMdTextEdit {
  bool valid;
  size_t start;
  size_t end;
  char *text;
  size_t selection_start;
  size_t selection_end;
} SgMdTextEdit;

typedef char *(*SgLinePrefixFn)(size_t index, void *user_data);

SgMdTextEdit sg_markdown_prefix_lines(const char *value, size_t sel_start, size_t sel_end,
                                      SgLinePrefixFn prefix_for_index, void *user_data);
SgMdTextEdit sg_markdown_continuation_edit(const char *value, size_t cursor);
void sg_md_text_edit_free(SgMdTextEdit *edit);

/* Markdown AST for native GTK4 rendering */
typedef enum SgMdInlineType {
  SG_INL_TEXT = 0,
  SG_INL_BOLD,
  SG_INL_ITALIC,
  SG_INL_STRIKE,
  SG_INL_CODE,
  SG_INL_LINK,
  SG_INL_MATH,
  SG_INL_LINEBREAK
} SgMdInlineType;

typedef struct SgMdInline {
  SgMdInlineType type;
  char *text;
  char *href; /* only for SG_INL_LINK */
} SgMdInline;

typedef enum SgMdBlockType {
  SG_MD_PARAGRAPH = 0,
  SG_MD_HEADING,
  SG_MD_CODE_BLOCK,
  SG_MD_MATH_BLOCK,
  SG_MD_BLOCKQUOTE,
  SG_MD_LIST,
  SG_MD_HR
} SgMdBlockType;

typedef struct SgMdListItem {
  SgMdInline *inlines;
  size_t inline_count;
} SgMdListItem;

typedef struct SgMdBlock {
  SgMdBlockType type;
  int heading_level; /* 1..4 */
  bool ordered;
  char *raw_text; /* code block or math block source */
  SgMdInline *inlines;
  size_t inline_count;
  SgMdListItem *items;
  size_t item_count;
} SgMdBlock;

typedef struct SgMdDocument {
  SgMdBlock *blocks;
  size_t block_count;
} SgMdDocument;

SgMdDocument sg_markdown_parse(const char *markdown);
void sg_markdown_document_free(SgMdDocument *doc);

#ifdef __cplusplus
}
#endif

#endif
