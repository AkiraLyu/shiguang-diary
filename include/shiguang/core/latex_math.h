#ifndef SHIGUANG_CORE_LATEX_MATH_H
#define SHIGUANG_CORE_LATEX_MATH_H

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef enum SgLatexNodeType {
  SG_TEX_ROW = 0,
  SG_TEX_SYMBOL,
  SG_TEX_OPERATOR,
  SG_TEX_TEXT,
  SG_TEX_SPACE,
  SG_TEX_FRAC,
  SG_TEX_SQRT,
  SG_TEX_SCRIPTS,
  SG_TEX_DELIM,
  SG_TEX_ACCENT,
  SG_TEX_STYLE,
  SG_TEX_MATRIX
} SgLatexNodeType;

typedef enum SgLatexStyleKind {
  SG_TEX_STYLE_NORMAL = 0,
  SG_TEX_STYLE_ROMAN,
  SG_TEX_STYLE_BOLD,
  SG_TEX_STYLE_ITALIC,
  SG_TEX_STYLE_BLACKBOARD,
  SG_TEX_STYLE_CALIGRAPHIC,
  SG_TEX_STYLE_MONOSPACE
} SgLatexStyleKind;

typedef enum SgLatexMatrixKind {
  SG_TEX_MATRIX_PLAIN = 0,
  SG_TEX_MATRIX_PAREN,
  SG_TEX_MATRIX_BRACKET,
  SG_TEX_MATRIX_VBAR,
  SG_TEX_MATRIX_CASES
} SgLatexMatrixKind;

typedef struct SgLatexNode SgLatexNode;

struct SgLatexNode {
  SgLatexNodeType type;
  char *text;
  char *left_delim;
  char *right_delim;
  SgLatexStyleKind style;
  SgLatexMatrixKind matrix_kind;
  bool big_op;
  bool limits_above_below;
  bool italic_var;
  double space_em;
  SgLatexNode **children;
  size_t child_count;
  size_t rows;
  size_t cols;
  SgLatexNode *num;
  SgLatexNode *den;
  SgLatexNode *base;
  SgLatexNode *sub;
  SgLatexNode *sup;
};

SgLatexNode *sg_latex_parse(const char *source);
void sg_latex_node_free(SgLatexNode *node);

#ifdef __cplusplus
}
#endif

#endif
