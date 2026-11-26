#include "tests/test_common.h"
#include "shiguang/core/latex_math.h"
#include "shiguang/core/markdown.h"
#include "shiguang/core/models.h"

static void test_markdown_ast_and_editing(void) {
  const char *md =
    "# 标题一\n\n"
    "普通段落包含 **加粗**、*斜体*、`代码`、$x^2$ 与 [链接](https://example.com)。\n\n"
    "> 引用文字\n\n"
    "- 第一项\n- 第二项\n\n"
    "```c\nint x = 1;\n```\n\n"
    "$$\n\\frac{a}{b}\n$$\n\n"
    "---\n";

  SgMdDocument doc = sg_markdown_parse(md);
  assert(doc.block_count == 7);
  assert(doc.blocks[0].type == SG_MD_HEADING && doc.blocks[0].heading_level == 1);
  assert(doc.blocks[1].type == SG_MD_PARAGRAPH && doc.blocks[1].inline_count >= 5);
  assert(doc.blocks[2].type == SG_MD_BLOCKQUOTE);
  assert(doc.blocks[3].type == SG_MD_LIST && !doc.blocks[3].ordered && doc.blocks[3].item_count == 2);
  assert(doc.blocks[4].type == SG_MD_CODE_BLOCK);
  assert(doc.blocks[5].type == SG_MD_MATH_BLOCK);
  assert(doc.blocks[6].type == SG_MD_HR);
  sg_markdown_document_free(&doc);

  /* Image extraction & removal */
  SgMdImage *imgs = NULL;
  size_t icount = 0;
  sg_markdown_extract_images("文本![pic](a.jpg)更多![b](b.webp)", &imgs, &icount);
  assert(icount == 2);
  assert(strcmp(imgs[0].source, "a.jpg") == 0);
  assert(strcmp(imgs[1].source, "b.webp") == 0);
  sg_md_image_list_free(imgs, icount);

  char *cleaned = sg_markdown_remove_images("前![a](x.png)后");
  assert(strstr(cleaned, "x.png") == NULL);
  assert(strstr(cleaned, "前") != NULL && strstr(cleaned, "后") != NULL);
  free(cleaned);

  /* List continuation edit */
  SgMdTextEdit ced = sg_markdown_continuation_edit("- 项目一", strlen("- 项目一"));
  assert(ced.valid);
  assert(strstr(ced.text, "- ") != NULL);
  sg_md_text_edit_free(&ced);
}

static void test_latex_parser(void) {
  SgLatexNode *root = sg_latex_parse("\\int_{0}^{1} \\frac{\\sqrt{x} + \\alpha}{2} \\, dx");
  assert(root != NULL);
  assert(root->type == SG_TEX_ROW && root->child_count >= 3);
  sg_latex_node_free(root);

  SgLatexNode *mat = sg_latex_parse("\\begin{pmatrix} 1 & 2 \\\\ 3 & 4 \\end{pmatrix}");
  assert(mat != NULL);
  sg_latex_node_free(mat);
}

static void test_timeline_and_echo_models(void) {
  const char *dates[] = {"2025-03-10", "2025-03-02", "2025-02-14", "2024-03-10"};
  SgTimelineMonthGroup *groups = NULL;
  size_t gc = sg_group_dates_by_month(dates, 4, &groups);
  assert(gc == 3);
  assert(strcmp(groups[0].key, "2025-03") == 0 && groups[0].entry_count == 2 && groups[0].year_boundary);
  assert(strcmp(groups[1].key, "2025-02") == 0 && !groups[1].year_boundary);
  assert(strcmp(groups[2].key, "2024-03") == 0 && groups[2].year_boundary);
  free(groups);

  int dist = 0;
  assert(sg_whole_month_distance("2024-03-10", "2025-03-10", &dist) && dist == 12);
  assert(sg_whole_month_distance("2025-02-10", "2025-03-10", &dist) && dist == 1);
  assert(!sg_whole_month_distance("2025-03-02", "2025-03-10", &dist));

  size_t *echo_idx = NULL;
  size_t echo_n = sg_entries_at_whole_month_intervals(dates, 4, "2025-03-10", &echo_idx);
  assert(echo_n == 1 && echo_idx[0] == 3);
  free(echo_idx);
}

int main(void) {
  test_markdown_ast_and_editing();
  test_latex_parser();
  test_timeline_and_echo_models();
  printf("test_markdown_and_models passed\n");
  return 0;
}
