#include "shiguang/core/latex_math.h"
#include "shiguang/core/util.h"
#include <ctype.h>
#include <stdlib.h>
#include <string.h>

typedef struct TexParser {
  const char *src;
  size_t pos;
  size_t len;
} TexParser;

static SgLatexNode *alloc_node(SgLatexNodeType type) {
  SgLatexNode *n = sg_calloc(1, sizeof(*n));
  n->type = type;
  return n;
}

static void row_push(SgLatexNode *row, SgLatexNode *child) {
  if (!child) return;
  row->children = sg_realloc_array(row->children, row->child_count + 1, sizeof(SgLatexNode *));
  row->children[row->child_count++] = child;
}

static void skip_spaces(TexParser *p) {
  while (p->pos < p->len && isspace((unsigned char)p->src[p->pos])) p->pos++;
}

typedef struct SymbolEntry {
  const char *cmd;
  const char *utf8;
  bool big_op;
  bool is_op;
} SymbolEntry;

static const SymbolEntry k_symbols[] = {
  {"alpha", "α", false, false}, {"beta", "β", false, false}, {"gamma", "γ", false, false},
  {"delta", "δ", false, false}, {"epsilon", "ϵ", false, false}, {"varepsilon", "ε", false, false},
  {"zeta", "ζ", false, false}, {"eta", "η", false, false}, {"theta", "θ", false, false},
  {"vartheta", "ϑ", false, false}, {"iota", "ι", false, false}, {"kappa", "κ", false, false},
  {"lambda", "λ", false, false}, {"mu", "μ", false, false}, {"nu", "ν", false, false},
  {"xi", "ξ", false, false}, {"pi", "π", false, false}, {"varpi", "ϖ", false, false},
  {"rho", "ρ", false, false}, {"varrho", "ϱ", false, false}, {"sigma", "σ", false, false},
  {"varsigma", "ς", false, false}, {"tau", "τ", false, false}, {"upsilon", "υ", false, false},
  {"phi", "ϕ", false, false}, {"varphi", "φ", false, false}, {"chi", "χ", false, false},
  {"psi", "ψ", false, false}, {"omega", "ω", false, false},
  {"Gamma", "Γ", false, false}, {"Delta", "Δ", false, false}, {"Theta", "Θ", false, false},
  {"Lambda", "Λ", false, false}, {"Xi", "Ξ", false, false}, {"Pi", "Π", false, false},
  {"Sigma", "Σ", false, false}, {"Upsilon", "Υ", false, false}, {"Phi", "Φ", false, false},
  {"Psi", "Ψ", false, false}, {"Omega", "Ω", false, false},
  {"pm", "±", false, true}, {"mp", "∓", false, true}, {"times", "×", false, true},
  {"div", "÷", false, true}, {"cdot", "·", false, true}, {"ast", "∗", false, true},
  {"star", "⋆", false, true}, {"circ", "∘", false, true}, {"bullet", "•", false, true},
  {"leq", "≤", false, true}, {"le", "≤", false, true}, {"geq", "≥", false, true},
  {"ge", "≥", false, true}, {"neq", "≠", false, true}, {"ne", "≠", false, true},
  {"approx", "≈", false, true}, {"equiv", "≡", false, true}, {"sim", "∼", false, true},
  {"simeq", "≃", false, true}, {"cong", "≅", false, true}, {"propto", "∝", false, true},
  {"ll", "≪", false, true}, {"gg", "≫", false, true},
  {"infty", "∞", false, false}, {"partial", "∂", false, false}, {"nabla", "∇", false, false},
  {"aleph", "ℵ", false, false}, {"hbar", "ℏ", false, false}, {"ell", "ℓ", false, false},
  {"Re", "ℜ", false, false}, {"Im", "ℑ", false, false}, {"emptyset", "∅", false, false},
  {"varnothing", "∅", false, false},
  {"in", "∈", false, true}, {"notin", "∉", false, true}, {"ni", "∋", false, true},
  {"subset", "⊂", false, true}, {"supset", "⊃", false, true},
  {"subseteq", "⊆", false, true}, {"supseteq", "⊇", false, true},
  {"cup", "∪", false, true}, {"cap", "∩", false, true},
  {"setminus", "∖", false, true},
  {"forall", "∀", false, false}, {"exists", "∃", false, false}, {"nexists", "∄", false, false},
  {"neg", "¬", false, false}, {"lnot", "¬", false, false},
  {"land", "∧", false, true}, {"wedge", "∧", false, true},
  {"lor", "∨", false, true}, {"vee", "∨", false, true},
  {"top", "⊤", false, false}, {"bot", "⊥", false, false}, {"perp", "⊥", false, true},
  {"vdash", "⊢", false, true}, {"models", "⊨", false, true},
  {"to", "→", false, true}, {"rightarrow", "→", false, true}, {"leftarrow", "←", false, true},
  {"leftrightarrow", "↔", false, true}, {"Rightarrow", "⇒", false, true},
  {"Leftarrow", "⇐", false, true}, {"Leftrightarrow", "⇔", false, true},
  {"iff", "⟺", false, true}, {"implies", "⟹", false, true}, {"mapsto", "↦", false, true},
  {"uparrow", "↑", false, true}, {"downarrow", "↓", false, true},
  {"dots", "…", false, false}, {"ldots", "…", false, false}, {"cdots", "⋯", false, false},
  {"vdots", "⋮", false, false}, {"ddots", "⋱", false, false},
  {"sum", "∑", true, true}, {"prod", "∏", true, true}, {"coprod", "∐", true, true},
  {"int", "∫", true, true}, {"iint", "∬", true, true}, {"iiint", "∭", true, true},
  {"oint", "∮", true, true}, {"bigcup", "⋃", true, true}, {"bigcap", "⋂", true, true},
  {"bigoplus", "⨁", true, true}, {"bigotimes", "⨂", true, true},
  {"angle", "∠", false, false}, {"triangle", "△", false, false}, {"degree", "°", false, false},
  {"quad", " ", false, false}, {"qquad", "  ", false, false},
  {"{", "{", false, false}, {"}", "}", false, false},
  {"%", "%", false, false}, {"$", "$", false, false}, {"&", "&", false, false},
  {"#", "#", false, false}, {"_", "_", false, false},
  {"|", "‖", false, false},
};

static const char *const k_func_names[] = {
  "sin", "cos", "tan", "cot", "sec", "csc",
  "arcsin", "arccos", "arctan", "sinh", "cosh", "tanh",
  "log", "ln", "lg", "exp", "lim", "limsup", "liminf",
  "sup", "inf", "max", "min", "arg", "det", "dim", "gcd", "ker", "Pr", "deg", "hom", "mod", "bmod"
};

static const SymbolEntry *lookup_symbol(const char *cmd) {
  for (size_t i = 0; i < sizeof(k_symbols) / sizeof(k_symbols[0]); i++) {
    if (strcmp(k_symbols[i].cmd, cmd) == 0) return &k_symbols[i];
  }
  return NULL;
}

static bool is_func_name(const char *cmd) {
  for (size_t i = 0; i < sizeof(k_func_names) / sizeof(k_func_names[0]); i++) {
    if (strcmp(k_func_names[i], cmd) == 0) return true;
  }
  return false;
}

static SgLatexNode *parse_row(TexParser *p, const char *stop_token, bool stop_on_rbrace);

static char *read_command_name(TexParser *p) {
  p->pos++; /* skip '\' */
  if (p->pos >= p->len) return sg_strdup("");
  if (!isalpha((unsigned char)p->src[p->pos])) {
    return sg_strndup(p->src + p->pos++, 1);
  }
  size_t start = p->pos;
  while (p->pos < p->len && isalpha((unsigned char)p->src[p->pos])) p->pos++;
  return sg_strndup(p->src + start, p->pos - start);
}

static char *read_braced_raw(TexParser *p) {
  skip_spaces(p);
  if (p->pos >= p->len) return sg_strdup("");
  if (p->src[p->pos] != '{') {
    if (p->src[p->pos] == '\\') return read_command_name(p);
    return sg_strndup(p->src + p->pos++, 1);
  }
  p->pos++; /* '{' */
  int depth = 1;
  size_t start = p->pos;
  while (p->pos < p->len && depth > 0) {
    if (p->src[p->pos] == '\\' && p->pos + 1 < p->len) {
      p->pos += 2;
      continue;
    }
    if (p->src[p->pos] == '{') depth++;
    else if (p->src[p->pos] == '}') {
      depth--;
      if (depth == 0) break;
    }
    p->pos++;
  }
  size_t end = p->pos;
  if (p->pos < p->len && p->src[p->pos] == '}') p->pos++;
  return sg_strndup(p->src + start, end - start);
}

static SgLatexNode *parse_group_or_atom(TexParser *p);

static char *read_delim_token(TexParser *p) {
  skip_spaces(p);
  if (p->pos >= p->len) return sg_strdup("");
  if (p->src[p->pos] == '\\') {
    char *cmd = read_command_name(p);
    const SymbolEntry *sym = lookup_symbol(cmd);
    if (sym) {
      free(cmd);
      return sg_strdup(sym->utf8);
    }
    if (strcmp(cmd, "langle") == 0) {
      free(cmd);
      return sg_strdup("⟨");
    }
    if (strcmp(cmd, "rangle") == 0) {
      free(cmd);
      return sg_strdup("⟩");
    }
    if (strcmp(cmd, "lfloor") == 0) {
      free(cmd);
      return sg_strdup("⌊");
    }
    if (strcmp(cmd, "rfloor") == 0) {
      free(cmd);
      return sg_strdup("⌋");
    }
    if (strcmp(cmd, "lceil") == 0) {
      free(cmd);
      return sg_strdup("⌈");
    }
    if (strcmp(cmd, "rceil") == 0) {
      free(cmd);
      return sg_strdup("⌉");
    }
    return cmd;
  }
  if (p->src[p->pos] == '.') {
    p->pos++;
    return sg_strdup("");
  }
  return sg_strndup(p->src + p->pos++, 1);
}

static SgLatexNode *parse_matrix(TexParser *p, const char *env_name) {
  SgLatexMatrixKind kind = SG_TEX_MATRIX_PLAIN;
  if (strcmp(env_name, "pmatrix") == 0) kind = SG_TEX_MATRIX_PAREN;
  else if (strcmp(env_name, "bmatrix") == 0) kind = SG_TEX_MATRIX_BRACKET;
  else if (strcmp(env_name, "vmatrix") == 0) kind = SG_TEX_MATRIX_VBAR;
  else if (strcmp(env_name, "cases") == 0) kind = SG_TEX_MATRIX_CASES;

  char *end_marker = sg_sprintf("\\end{%s}", env_name);
  const char *found = strstr(p->src + p->pos, end_marker);
  size_t body_end = found ? (size_t)(found - p->src) : p->len;
  char *body = sg_strndup(p->src + p->pos, body_end - p->pos);
  p->pos = found ? (body_end + strlen(end_marker)) : p->len;
  free(end_marker);

  SgLatexNode *mat = alloc_node(SG_TEX_MATRIX);
  mat->matrix_kind = kind;

  /* Split rows by \\ and columns by & outside nested braces */
  size_t rows = 0, max_cols = 0;
  SgStringList raw_cells;
  sg_string_list_init(&raw_cells);
  size_t *row_col_counts = NULL;

  int depth = 0;
  size_t cell_start = 0;
  size_t cur_cols = 0;
  size_t blen = strlen(body);
  for (size_t i = 0; i <= blen; i++) {
    bool at_end = (i == blen);
    bool is_row_sep = (!at_end && depth == 0 && body[i] == '\\' && body[i + 1] == '\\');
    bool is_col_sep = (!at_end && depth == 0 && body[i] == '&');
    if (!at_end) {
      if (body[i] == '{') depth++;
      else if (body[i] == '}' && depth > 0) depth--;
    }
    if (at_end || is_row_sep || is_col_sep) {
      char *cell = sg_strndup(body + cell_start, i - cell_start);
      sg_trim_inplace(cell);
      sg_string_list_push_take(&raw_cells, cell);
      cur_cols++;
      if (is_col_sep) {
        cell_start = i + 1;
      } else {
        if (cur_cols > max_cols) max_cols = cur_cols;
        row_col_counts = sg_realloc_array(row_col_counts, rows + 1, sizeof(size_t));
        row_col_counts[rows++] = cur_cols;
        cur_cols = 0;
        if (is_row_sep) {
          i++;
          cell_start = i + 1;
        }
      }
    }
  }
  free(body);

  mat->rows = rows;
  mat->cols = max_cols > 0 ? max_cols : 1;
  mat->children = sg_calloc(rows * mat->cols, sizeof(SgLatexNode *));
  mat->child_count = rows * mat->cols;

  size_t src_idx = 0;
  for (size_t r = 0; r < rows; r++) {
    size_t rcols = row_col_counts[r];
    for (size_t c = 0; c < mat->cols; c++) {
      if (c < rcols) {
        mat->children[r * mat->cols + c] = sg_latex_parse(raw_cells.items[src_idx++]);
      } else {
        mat->children[r * mat->cols + c] = alloc_node(SG_TEX_ROW);
      }
    }
  }
  free(row_col_counts);
  sg_string_list_free(&raw_cells);
  return mat;
}

static SgLatexNode *parse_atom(TexParser *p) {
  skip_spaces(p);
  if (p->pos >= p->len) return NULL;
  char ch = p->src[p->pos];

  if (ch == '{') {
    p->pos++;
    SgLatexNode *inner = parse_row(p, NULL, true);
    if (p->pos < p->len && p->src[p->pos] == '}') p->pos++;
    return inner;
  }

  if (ch == '\\') {
    char *cmd = read_command_name(p);

    if (strcmp(cmd, ",") == 0 || strcmp(cmd, ";") == 0 || strcmp(cmd, ":") == 0 || strcmp(cmd, " ") == 0) {
      SgLatexNode *sp = alloc_node(SG_TEX_SPACE);
      sp->space_em = (cmd[0] == ',') ? 0.17 : (cmd[0] == ';') ? 0.28 : 0.22;
      free(cmd);
      return sp;
    }
    if (strcmp(cmd, "!") == 0) {
      SgLatexNode *sp = alloc_node(SG_TEX_SPACE);
      sp->space_em = -0.05;
      free(cmd);
      return sp;
    }

    if (strcmp(cmd, "frac") == 0 || strcmp(cmd, "dfrac") == 0 || strcmp(cmd, "tfrac") == 0) {
      free(cmd);
      SgLatexNode *fr = alloc_node(SG_TEX_FRAC);
      fr->num = parse_group_or_atom(p);
      fr->den = parse_group_or_atom(p);
      return fr;
    }

    if (strcmp(cmd, "sqrt") == 0) {
      free(cmd);
      SgLatexNode *sq = alloc_node(SG_TEX_SQRT);
      skip_spaces(p);
      if (p->pos < p->len && p->src[p->pos] == '[') {
        p->pos++;
        size_t start = p->pos;
        while (p->pos < p->len && p->src[p->pos] != ']') p->pos++;
        char *deg = sg_strndup(p->src + start, p->pos - start);
        if (p->pos < p->len && p->src[p->pos] == ']') p->pos++;
        sq->sup = sg_latex_parse(deg);
        free(deg);
      }
      sq->base = parse_group_or_atom(p);
      return sq;
    }

    if (strcmp(cmd, "left") == 0) {
      free(cmd);
      SgLatexNode *dl = alloc_node(SG_TEX_DELIM);
      dl->left_delim = read_delim_token(p);
      dl->base = parse_row(p, "\\right", false);
      if (sg_str_starts_with(p->src + p->pos, "\\right")) {
        p->pos += 6;
        dl->right_delim = read_delim_token(p);
      } else {
        dl->right_delim = sg_strdup("");
      }
      return dl;
    }

    if (strcmp(cmd, "text") == 0 || strcmp(cmd, "textrm") == 0 || strcmp(cmd, "mbox") == 0
        || strcmp(cmd, "mathrm") == 0 || strcmp(cmd, "mathbf") == 0 || strcmp(cmd, "textbf") == 0
        || strcmp(cmd, "mathit") == 0 || strcmp(cmd, "mathbb") == 0 || strcmp(cmd, "mathcal") == 0
        || strcmp(cmd, "texttt") == 0) {
      SgLatexStyleKind sk = SG_TEX_STYLE_ROMAN;
      bool raw_text = (strcmp(cmd, "text") == 0 || strcmp(cmd, "textrm") == 0 || strcmp(cmd, "mbox") == 0);
      if (strcmp(cmd, "mathbf") == 0 || strcmp(cmd, "textbf") == 0) sk = SG_TEX_STYLE_BOLD;
      else if (strcmp(cmd, "mathit") == 0) sk = SG_TEX_STYLE_ITALIC;
      else if (strcmp(cmd, "mathbb") == 0) sk = SG_TEX_STYLE_BLACKBOARD;
      else if (strcmp(cmd, "mathcal") == 0) sk = SG_TEX_STYLE_CALIGRAPHIC;
      else if (strcmp(cmd, "texttt") == 0) sk = SG_TEX_STYLE_MONOSPACE;
      free(cmd);
      if (raw_text) {
        SgLatexNode *tn = alloc_node(SG_TEX_TEXT);
        tn->text = read_braced_raw(p);
        return tn;
      }
      SgLatexNode *st = alloc_node(SG_TEX_STYLE);
      st->style = sk;
      st->base = parse_group_or_atom(p);
      return st;
    }

    if (strcmp(cmd, "hat") == 0 || strcmp(cmd, "bar") == 0 || strcmp(cmd, "overline") == 0
        || strcmp(cmd, "underline") == 0 || strcmp(cmd, "vec") == 0 || strcmp(cmd, "tilde") == 0
        || strcmp(cmd, "dot") == 0 || strcmp(cmd, "ddot") == 0) {
      SgLatexNode *ac = alloc_node(SG_TEX_ACCENT);
      ac->text = cmd;
      ac->base = parse_group_or_atom(p);
      return ac;
    }

    if (strcmp(cmd, "begin") == 0) {
      free(cmd);
      char *env = read_braced_raw(p);
      SgLatexNode *mat = parse_matrix(p, env);
      free(env);
      return mat;
    }

    if (strcmp(cmd, "limits") == 0 || strcmp(cmd, "nolimits") == 0) {
      free(cmd);
      return alloc_node(SG_TEX_ROW);
    }

    const SymbolEntry *sym = lookup_symbol(cmd);
    if (sym) {
      SgLatexNode *sn = alloc_node(sym->is_op ? SG_TEX_OPERATOR : SG_TEX_SYMBOL);
      sn->text = sg_strdup(sym->utf8);
      sn->big_op = sym->big_op;
      sn->limits_above_below = sym->big_op;
      free(cmd);
      return sn;
    }

    if (is_func_name(cmd)) {
      SgLatexNode *fn = alloc_node(SG_TEX_OPERATOR);
      bool is_lim = (strcmp(cmd, "lim") == 0 || strcmp(cmd, "limsup") == 0
                     || strcmp(cmd, "liminf") == 0 || strcmp(cmd, "sup") == 0
                     || strcmp(cmd, "inf") == 0 || strcmp(cmd, "max") == 0
                     || strcmp(cmd, "min") == 0);
      fn->text = cmd;
      fn->limits_above_below = is_lim;
      return fn;
    }

    /* Unknown command -> show readable fallback */
    SgLatexNode *unk = alloc_node(SG_TEX_TEXT);
    unk->text = sg_sprintf("\\%s", cmd);
    free(cmd);
    return unk;
  }

  /* Single UTF-8 character */
  size_t start = p->pos;
  p->pos++;
  while (p->pos < p->len && ((unsigned char)p->src[p->pos] & 0xC0) == 0x80) p->pos++;
  char *tok = sg_strndup(p->src + start, p->pos - start);

  if (strchr("+-=<>*/|!,:;()[]", tok[0]) && tok[1] == '\0') {
    SgLatexNode *op = alloc_node(SG_TEX_OPERATOR);
    op->text = tok;
    return op;
  }
  SgLatexNode *sym = alloc_node(SG_TEX_SYMBOL);
  sym->text = tok;
  sym->italic_var = (isalpha((unsigned char)tok[0]) && tok[1] == '\0');
  return sym;
}

static SgLatexNode *parse_group_or_atom(TexParser *p) {
  SgLatexNode *n = parse_atom(p);
  return n ? n : alloc_node(SG_TEX_ROW);
}

static SgLatexNode *parse_atom_with_scripts(TexParser *p) {
  SgLatexNode *base = parse_atom(p);
  if (!base) return NULL;

  SgLatexNode *sub = NULL;
  SgLatexNode *sup = NULL;
  for (;;) {
    skip_spaces(p);
    if (p->pos >= p->len) break;
    if (p->src[p->pos] == '_' && !sub) {
      p->pos++;
      sub = parse_group_or_atom(p);
    } else if (p->src[p->pos] == '^' && !sup) {
      p->pos++;
      sup = parse_group_or_atom(p);
    } else if (p->src[p->pos] == '\'') {
      size_t primes = 0;
      while (p->pos < p->len && p->src[p->pos] == '\'') {
        p->pos++;
        primes++;
      }
      SgBuffer pb;
      sg_buffer_init(&pb);
      for (size_t k = 0; k < primes; k++) sg_buffer_append_str(&pb, "′");
      SgLatexNode *pnode = alloc_node(SG_TEX_SYMBOL);
      pnode->text = (char *)pb.data;
      if (!sup) {
        sup = pnode;
      } else {
        SgLatexNode *wrap = alloc_node(SG_TEX_ROW);
        row_push(wrap, sup);
        row_push(wrap, pnode);
        sup = wrap;
      }
    } else {
      break;
    }
  }

  if (!sub && !sup) return base;
  SgLatexNode *sc = alloc_node(SG_TEX_SCRIPTS);
  sc->base = base;
  sc->sub = sub;
  sc->sup = sup;
  sc->limits_above_below = base->limits_above_below;
  return sc;
}

static SgLatexNode *parse_row(TexParser *p, const char *stop_token, bool stop_on_rbrace) {
  SgLatexNode *row = alloc_node(SG_TEX_ROW);
  while (p->pos < p->len) {
    skip_spaces(p);
    if (p->pos >= p->len) break;
    if (stop_on_rbrace && p->src[p->pos] == '}') break;
    if (stop_token && sg_str_starts_with(p->src + p->pos, stop_token)) break;
    SgLatexNode *item = parse_atom_with_scripts(p);
    if (!item) break;
    row_push(row, item);
  }
  return row;
}

SgLatexNode *sg_latex_parse(const char *source) {
  if (!source) source = "";
  TexParser p = {
    .src = source,
    .pos = 0,
    .len = strlen(source)
  };
  return parse_row(&p, NULL, false);
}

void sg_latex_node_free(SgLatexNode *node) {
  if (!node) return;
  free(node->text);
  free(node->left_delim);
  free(node->right_delim);
  for (size_t i = 0; i < node->child_count; i++) {
    sg_latex_node_free(node->children[i]);
  }
  free(node->children);
  sg_latex_node_free(node->num);
  sg_latex_node_free(node->den);
  sg_latex_node_free(node->base);
  sg_latex_node_free(node->sub);
  sg_latex_node_free(node->sup);
  free(node);
}
