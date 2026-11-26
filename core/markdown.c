#include "shiguang/core/markdown.h"
#include "shiguang/core/util.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct ImageMatchSpan {
  size_t start;
  size_t end;
  char *alt;
  char *source;
} ImageMatchSpan;

static bool match_image_at(const char *s, size_t pos, ImageMatchSpan *out) {
  if (s[pos] != '!' || s[pos + 1] != '[') return false;
  size_t i = pos + 2;
  while (s[i] && s[i] != ']') i++;
  if (s[i] != ']') return false;
  size_t alt_start = pos + 2;
  size_t alt_len = i - alt_start;
  i++; /* skip ']' */
  if (s[i] != '(') return false;
  i++; /* skip '(' */

  size_t src_start = 0, src_len = 0;
  if (s[i] == '<') {
    i++;
    src_start = i;
    while (s[i] && s[i] != '>') i++;
    if (s[i] != '>') return false;
    src_len = i - src_start;
    i++;
  } else {
    src_start = i;
    while (s[i] && s[i] != ')' && !isspace((unsigned char)s[i])) i++;
    src_len = i - src_start;
    if (src_len == 0) return false;
  }

  /* Optional whitespace + quoted title */
  if (isspace((unsigned char)s[i])) {
    size_t ws = i;
    while (isspace((unsigned char)s[ws])) ws++;
    if (s[ws] == '"' || s[ws] == '\'') {
      char q = s[ws++];
      while (s[ws] && s[ws] != q) ws++;
      if (s[ws] != q) return false;
      ws++;
      i = ws;
    }
  }
  if (s[i] != ')') return false;
  i++;

  if (out) {
    out->start = pos;
    out->end = i;
    out->alt = alt_len > 0 ? sg_strndup(s + alt_start, alt_len) : sg_strdup("日记图片");
    out->source = sg_strndup(s + src_start, src_len);
  }
  return true;
}

void sg_markdown_extract_images(const char *markdown, SgMdImage **out_images, size_t *out_count) {
  *out_images = NULL;
  *out_count = 0;
  if (!markdown) return;

  size_t count = 0, cap = 0;
  SgMdImage *list = NULL;
  for (size_t i = 0; markdown[i];) {
    ImageMatchSpan m = {0};
    if (match_image_at(markdown, i, &m)) {
      if (count == cap) {
        cap = cap ? cap * 2 : 8;
        list = sg_realloc_array(list, cap, sizeof(SgMdImage));
      }
      list[count].alt = m.alt;
      list[count].source = m.source;
      count++;
      i = m.end;
    } else {
      i++;
    }
  }
  *out_images = list;
  *out_count = count;
}

char *sg_markdown_remove_images(const char *markdown) {
  if (!markdown) return sg_strdup("");
  SgBuffer buf;
  sg_buffer_init(&buf);
  for (size_t i = 0; markdown[i];) {
    ImageMatchSpan m = {0};
    if (match_image_at(markdown, i, &m)) {
      free(m.alt);
      free(m.source);
      i = m.end;
    } else {
      sg_buffer_append_char(&buf, markdown[i]);
      i++;
    }
  }
  if (!buf.data) return sg_strdup("");
  return (char *)buf.data;
}

void sg_md_image_list_free(SgMdImage *images, size_t count) {
  if (!images) return;
  for (size_t i = 0; i < count; i++) {
    free(images[i].alt);
    free(images[i].source);
  }
  free(images);
}

SgMdTextEdit sg_markdown_prefix_lines(const char *value, size_t sel_start, size_t sel_end,
                                      SgLinePrefixFn prefix_for_index, void *user_data) {
  SgMdTextEdit edit = {0};
  if (!value || !prefix_for_index) return edit;
  size_t len = strlen(value);
  if (sel_start > len) sel_start = len;
  if (sel_end > len) sel_end = len;
  if (sel_end < sel_start) sel_end = sel_start;

  size_t line_start = 0;
  if (sel_start > 0) {
    for (size_t i = sel_start; i > 0; i--) {
      if (value[i - 1] == '\n') {
        line_start = i;
        break;
      }
    }
  }

  size_t line_end_search = (sel_end > sel_start && value[sel_end - 1] == '\n')
    ? sel_end - 1 : sel_end;
  const char *nl = strchr(value + line_end_search, '\n');
  size_t line_end = nl ? (size_t)(nl - value) : len;

  SgBuffer out;
  sg_buffer_init(&out);
  size_t first_prefix_len = 0;
  size_t total_prefix_len = 0;
  size_t line_idx = 0;
  size_t pos = line_start;

  for (;;) {
    const char *cur_nl = memchr(value + pos, '\n', line_end - pos);
    size_t seg_len = cur_nl ? (size_t)(cur_nl - (value + pos)) : (line_end - pos);
    char *prefix = prefix_for_index(line_idx, user_data);
    if (!prefix) prefix = sg_strdup("");
    size_t plen = strlen(prefix);
    if (line_idx == 0) first_prefix_len = plen;
    total_prefix_len += plen;
    sg_buffer_append_str(&out, prefix);
    sg_buffer_append(&out, value + pos, seg_len);
    free(prefix);
    if (!cur_nl) break;
    sg_buffer_append_char(&out, '\n');
    pos = (size_t)(cur_nl - value) + 1;
    line_idx++;
  }

  edit.valid = true;
  edit.start = line_start;
  edit.end = line_end;
  edit.text = out.data ? (char *)out.data : sg_strdup("");
  edit.selection_start = sel_start + first_prefix_len;
  edit.selection_end = (sel_start == sel_end)
    ? edit.selection_start
    : sel_end + total_prefix_len;
  return edit;
}

SgMdTextEdit sg_markdown_continuation_edit(const char *value, size_t cursor) {
  SgMdTextEdit edit = {0};
  if (!value) return edit;
  size_t len = strlen(value);
  if (cursor > len) cursor = len;

  size_t line_start = 0;
  if (cursor > 0) {
    for (size_t i = cursor; i > 0; i--) {
      if (value[i - 1] == '\n') {
        line_start = i;
        break;
      }
    }
  }
  const char *nl = strchr(value + cursor, '\n');
  size_t line_end = nl ? (size_t)(nl - value) : len;
  char *line = sg_strndup(value + line_start, line_end - line_start);

  size_t indent_len = 0;
  while (line[indent_len] == ' ' || line[indent_len] == '\t') indent_len++;

  char *next_prefix = NULL;
  size_t orig_prefix_len = 0;
  bool is_empty = false;

  /* 1. Unordered list: ^(\s*)([-+*])\s+(.*)$ */
  if ((line[indent_len] == '-' || line[indent_len] == '+' || line[indent_len] == '*')
      && (line[indent_len + 1] == ' ' || line[indent_len + 1] == '\t')) {
    size_t p = indent_len + 1;
    while (line[p] == ' ' || line[p] == '\t') p++;
    orig_prefix_len = indent_len + 2;
    next_prefix = sg_sprintf("%.*s%c ", (int)indent_len, line, line[indent_len]);
    char *rest = sg_strdup(line + p);
    sg_trim_inplace(rest);
    is_empty = (rest[0] == '\0');
    free(rest);
  }
  /* 2. Ordered list: ^(\s*)(\d+)([.)])\s+(.*)$ */
  else if (isdigit((unsigned char)line[indent_len])) {
    size_t d = indent_len;
    while (isdigit((unsigned char)line[d])) d++;
    if ((line[d] == '.' || line[d] == ')') && (line[d + 1] == ' ' || line[d + 1] == '\t')) {
      size_t p = d + 1;
      while (line[p] == ' ' || line[p] == '\t') p++;
      char *num_str = sg_strndup(line + indent_len, d - indent_len);
      long num = strtol(num_str, NULL, 10);
      free(num_str);
      orig_prefix_len = (d + 2);
      next_prefix = sg_sprintf("%.*s%ld%c ", (int)indent_len, line, num + 1, line[d]);
      char *rest = sg_strdup(line + p);
      sg_trim_inplace(rest);
      is_empty = (rest[0] == '\0');
      free(rest);
    }
  }
  /* 3. Blockquote: ^(\s*(?:>\s*)+)(.*)$ */
  else if (line[indent_len] == '>') {
    size_t p = indent_len;
    while (line[p] == '>') {
      p++;
      while (line[p] == ' ' || line[p] == '\t') p++;
    }
    orig_prefix_len = p;
    bool ends_ws = (p > 0 && (line[p - 1] == ' ' || line[p - 1] == '\t'));
    next_prefix = ends_ws ? sg_strndup(line, p) : sg_sprintf("%.*s ", (int)p, line);
    if (!ends_ws) orig_prefix_len = strlen(next_prefix);
    char *rest = sg_strdup(line + p);
    sg_trim_inplace(rest);
    is_empty = (rest[0] == '\0');
    free(rest);
  }

  free(line);
  if (!next_prefix || cursor < line_start + orig_prefix_len) {
    free(next_prefix);
    return edit;
  }

  edit.valid = true;
  if (is_empty) {
    free(next_prefix);
    edit.start = line_start;
    edit.end = line_end;
    edit.text = sg_strdup("\n");
    edit.selection_start = line_start + 1;
    edit.selection_end = line_start + 1;
  } else {
    edit.start = cursor;
    edit.end = cursor;
    edit.text = sg_sprintf("\n%s", next_prefix);
    free(next_prefix);
    edit.selection_start = cursor + strlen(edit.text);
    edit.selection_end = edit.selection_start;
  }
  return edit;
}

void sg_md_text_edit_free(SgMdTextEdit *edit) {
  if (!edit) return;
  free(edit->text);
  memset(edit, 0, sizeof(*edit));
}

/* --- Markdown AST Parser --- */

typedef struct InlineVec {
  SgMdInline *items;
  size_t count;
  size_t cap;
} InlineVec;

static void inline_vec_push(InlineVec *vec, SgMdInlineType type, const char *text,
                            size_t text_len, const char *href, size_t href_len) {
  if (type == SG_INL_TEXT && text_len == 0) return;
  if (type == SG_INL_TEXT && vec->count > 0 && vec->items[vec->count - 1].type == SG_INL_TEXT) {
    SgMdInline *prev = &vec->items[vec->count - 1];
    size_t old_len = strlen(prev->text);
    prev->text = sg_realloc_array(prev->text, old_len + text_len + 1, 1);
    memcpy(prev->text + old_len, text, text_len);
    prev->text[old_len + text_len] = '\0';
    return;
  }
  if (vec->count == vec->cap) {
    vec->cap = vec->cap ? vec->cap * 2 : 8;
    vec->items = sg_realloc_array(vec->items, vec->cap, sizeof(SgMdInline));
  }
  SgMdInline *inl = &vec->items[vec->count++];
  inl->type = type;
  inl->text = text ? sg_strndup(text, text_len) : sg_strdup("");
  inl->href = href ? sg_strndup(href, href_len) : NULL;
}

static void parse_inlines_into(const char *s, size_t len, InlineVec *vec) {
  size_t i = 0;
  while (i < len) {
    /* 1. Inline code: `...` */
    if (s[i] == '`') {
      const char *close = memchr(s + i + 1, '`', len - (i + 1));
      if (close && close > s + i + 1) {
        size_t clen = (size_t)(close - (s + i + 1));
        inline_vec_push(vec, SG_INL_CODE, s + i + 1, clen, NULL, 0);
        i = (size_t)(close - s) + 1;
        continue;
      }
    }
    /* 2. Inline math: \(...\) */
    if (i + 1 < len && s[i] == '\\' && s[i + 1] == '(') {
      const char *p = s + i + 2;
      const char *found = NULL;
      while (p + 1 < s + len) {
        if (p[0] == '\\' && p[1] == ')') {
          found = p;
          break;
        }
        p++;
      }
      if (found && found > s + i + 2) {
        inline_vec_push(vec, SG_INL_MATH, s + i + 2, (size_t)(found - (s + i + 2)), NULL, 0);
        i = (size_t)(found - s) + 2;
        continue;
      }
    }
    /* 3. Inline math: $...$ (not preceded by \) */
    if (s[i] == '$' && (i == 0 || s[i - 1] != '\\')) {
      const char *p = s + i + 1;
      const char *found = NULL;
      while (p < s + len) {
        if (*p == '\n') break;
        if (*p == '$') {
          found = p;
          break;
        }
        p++;
      }
      if (found && found > s + i + 1) {
        inline_vec_push(vec, SG_INL_MATH, s + i + 1, (size_t)(found - (s + i + 1)), NULL, 0);
        i = (size_t)(found - s) + 1;
        continue;
      }
    }
    /* 4. Link: [text](https://... | http://... | mailto:...) */
    if (s[i] == '[') {
      const char *rb = memchr(s + i + 1, ']', len - (i + 1));
      if (rb && rb > s + i + 1 && (size_t)(rb - s) + 2 < len && rb[1] == '(') {
        const char *href_start = rb + 2;
        const char *rp = memchr(href_start, ')', len - (size_t)(href_start - s));
        if (rp && rp > href_start) {
          size_t hlen = (size_t)(rp - href_start);
          bool ws_in_href = false;
          for (size_t k = 0; k < hlen; k++) {
            if (isspace((unsigned char)href_start[k])) {
              ws_in_href = true;
              break;
            }
          }
          bool valid_scheme = !ws_in_href && (
            (hlen > 8 && strncmp(href_start, "https://", 8) == 0)
            || (hlen > 7 && strncmp(href_start, "http://", 7) == 0)
            || (hlen > 7 && strncmp(href_start, "mailto:", 7) == 0)
          );
          if (valid_scheme) {
            inline_vec_push(vec, SG_INL_LINK, s + i + 1, (size_t)(rb - (s + i + 1)),
                            href_start, hlen);
            i = (size_t)(rp - s) + 1;
            continue;
          }
        }
      }
    }
    /* 5. Bold: **...** or __...__ */
    if (i + 1 < len && ((s[i] == '*' && s[i + 1] == '*') || (s[i] == '_' && s[i + 1] == '_'))) {
      char mark = s[i];
      const char *p = s + i + 2;
      const char *found = NULL;
      while (p + 1 < s + len) {
        if (p[0] == mark && p[1] == mark) {
          found = p;
          break;
        }
        p++;
      }
      if (found && found > s + i + 2) {
        inline_vec_push(vec, SG_INL_BOLD, s + i + 2, (size_t)(found - (s + i + 2)), NULL, 0);
        i = (size_t)(found - s) + 2;
        continue;
      }
    }
    /* 6. Italic: *...* */
    if (s[i] == '*') {
      const char *p = s + i + 1;
      const char *found = NULL;
      while (p < s + len) {
        if (*p == '\n') break;
        if (*p == '*') {
          found = p;
          break;
        }
        p++;
      }
      if (found && found > s + i + 1) {
        inline_vec_push(vec, SG_INL_ITALIC, s + i + 1, (size_t)(found - (s + i + 1)), NULL, 0);
        i = (size_t)(found - s) + 1;
        continue;
      }
    }
    /* 7. Strike: ~~...~~ */
    if (i + 1 < len && s[i] == '~' && s[i + 1] == '~') {
      const char *p = s + i + 2;
      const char *found = NULL;
      while (p + 1 < s + len) {
        if (p[0] == '~' && p[1] == '~') {
          found = p;
          break;
        }
        p++;
      }
      if (found && found > s + i + 2) {
        inline_vec_push(vec, SG_INL_STRIKE, s + i + 2, (size_t)(found - (s + i + 2)), NULL, 0);
        i = (size_t)(found - s) + 2;
        continue;
      }
    }

    inline_vec_push(vec, SG_INL_TEXT, s + i, 1, NULL, 0);
    i++;
  }
}

static SgMdBlock *append_block(SgMdDocument *doc, SgMdBlockType type) {
  doc->blocks = sg_realloc_array(doc->blocks, doc->block_count + 1, sizeof(SgMdBlock));
  SgMdBlock *b = &doc->blocks[doc->block_count++];
  memset(b, 0, sizeof(*b));
  b->type = type;
  return b;
}

static void flush_paragraph(SgMdDocument *doc, SgStringList *para_lines) {
  if (para_lines->count == 0) return;
  SgMdBlock *b = append_block(doc, SG_MD_PARAGRAPH);
  InlineVec vec = {0};
  for (size_t i = 0; i < para_lines->count; i++) {
    if (i > 0) inline_vec_push(&vec, SG_INL_LINEBREAK, "", 0, NULL, 0);
    parse_inlines_into(para_lines->items[i], strlen(para_lines->items[i]), &vec);
  }
  b->inlines = vec.items;
  b->inline_count = vec.count;
  sg_string_list_free(para_lines);
  sg_string_list_init(para_lines);
}

static bool is_hr_line(const char *trimmed) {
  return strcmp(trimmed, "---") == 0 || strcmp(trimmed, "***") == 0;
}

SgMdDocument sg_markdown_parse(const char *markdown) {
  SgMdDocument doc = {0};
  char *no_images = sg_markdown_remove_images(markdown ? markdown : "");

  SgStringList para_lines;
  sg_string_list_init(&para_lines);
  SgBuffer code_buf;
  sg_buffer_init(&code_buf);
  SgBuffer math_buf;
  sg_buffer_init(&math_buf);

  bool in_code = false;
  bool in_math = false;
  char math_closing[4] = {0};
  SgMdBlock *active_list = NULL;

  const char *p = no_images;
  while (p) {
    const char *cr = strchr(p, '\n');
    size_t raw_len = cr ? (size_t)(cr - p) : strlen(p);
    if (raw_len > 0 && p[raw_len - 1] == '\r') raw_len--;
    char *line = sg_strndup(p, raw_len);
    char *trimmed = sg_strdup(line);
    sg_trim_inplace(trimmed);

    if (in_math) {
      if (sg_str_ends_with(trimmed, math_closing)) {
        const char *last = NULL;
        size_t mlen = strlen(math_closing);
        size_t llen = strlen(line);
        if (llen >= mlen) {
          for (size_t k = llen - mlen + 1; k > 0; k--) {
            if (strncmp(line + k - 1, math_closing, mlen) == 0) {
              last = line + k - 1;
              break;
            }
          }
        }
        if (math_buf.len > 0) sg_buffer_append_char(&math_buf, '\n');
        if (last) sg_buffer_append(&math_buf, line, (size_t)(last - line));
        SgMdBlock *mb = append_block(&doc, SG_MD_MATH_BLOCK);
        mb->raw_text = math_buf.data ? (char *)math_buf.data : sg_strdup("");
        sg_buffer_init(&math_buf);
        in_math = false;
      } else {
        if (math_buf.len > 0) sg_buffer_append_char(&math_buf, '\n');
        sg_buffer_append_str(&math_buf, line);
      }
      goto next_line;
    }

    if (sg_str_starts_with(line, "```")) {
      flush_paragraph(&doc, &para_lines);
      active_list = NULL;
      if (in_code) {
        SgMdBlock *cb = append_block(&doc, SG_MD_CODE_BLOCK);
        cb->raw_text = code_buf.data ? (char *)code_buf.data : sg_strdup("");
        sg_buffer_init(&code_buf);
      }
      in_code = !in_code;
      goto next_line;
    }

    if (in_code) {
      if (code_buf.len > 0) sg_buffer_append_char(&code_buf, '\n');
      sg_buffer_append_str(&code_buf, line);
      goto next_line;
    }

    if (sg_str_starts_with(trimmed, "$$") || sg_str_starts_with(trimmed, "\\[")) {
      flush_paragraph(&doc, &para_lines);
      active_list = NULL;
      snprintf(math_closing, sizeof(math_closing), "%s",
               trimmed[0] == '$' ? "$$" : "\\]");
      const char *content = trimmed + 2;
      if (sg_str_ends_with(content, math_closing)) {
        SgMdBlock *mb = append_block(&doc, SG_MD_MATH_BLOCK);
        mb->raw_text = sg_strndup(content, strlen(content) - strlen(math_closing));
      } else {
        sg_buffer_free(&math_buf);
        sg_buffer_init(&math_buf);
        sg_buffer_append_str(&math_buf, content);
        in_math = true;
      }
      goto next_line;
    }

    /* Heading: ^(#{1,4})\s+(.+)$ */
    if (line[0] == '#') {
      int level = 0;
      while (level < 4 && line[level] == '#') level++;
      if (level >= 1 && level <= 4 && isspace((unsigned char)line[level])) {
        const char *t = line + level;
        while (*t && isspace((unsigned char)*t)) t++;
        if (*t) {
          flush_paragraph(&doc, &para_lines);
          active_list = NULL;
          SgMdBlock *hb = append_block(&doc, SG_MD_HEADING);
          hb->heading_level = level;
          InlineVec vec = {0};
          parse_inlines_into(t, strlen(t), &vec);
          hb->inlines = vec.items;
          hb->inline_count = vec.count;
          goto next_line;
        }
      }
    }

    /* HR */
    if (is_hr_line(trimmed)) {
      flush_paragraph(&doc, &para_lines);
      active_list = NULL;
      append_block(&doc, SG_MD_HR);
      goto next_line;
    }

    /* Blockquote: ^>\s?(.*)$ */
    if (line[0] == '>') {
      flush_paragraph(&doc, &para_lines);
      active_list = NULL;
      const char *q = line + 1;
      if (*q == ' ') q++;
      SgMdBlock *qb = append_block(&doc, SG_MD_BLOCKQUOTE);
      InlineVec vec = {0};
      parse_inlines_into(q, strlen(q), &vec);
      qb->inlines = vec.items;
      qb->inline_count = vec.count;
      goto next_line;
    }

    /* Unordered / Ordered list */
    {
      size_t ws = 0;
      while (line[ws] == ' ' || line[ws] == '\t') ws++;
      const char *item_text = NULL;
      bool is_ordered = false;
      if ((line[ws] == '-' || line[ws] == '*' || line[ws] == '+')
          && isspace((unsigned char)line[ws + 1])) {
        const char *t = line + ws + 1;
        while (*t && isspace((unsigned char)*t)) t++;
        if (*t) item_text = t;
      } else if (isdigit((unsigned char)line[ws])) {
        size_t d = ws;
        while (isdigit((unsigned char)line[d])) d++;
        if ((line[d] == '.' || line[d] == ')') && isspace((unsigned char)line[d + 1])) {
          const char *t = line + d + 1;
          while (*t && isspace((unsigned char)*t)) t++;
          if (*t) {
            item_text = t;
            is_ordered = true;
          }
        }
      }
      if (item_text) {
        flush_paragraph(&doc, &para_lines);
        if (!active_list || active_list->ordered != is_ordered) {
          active_list = append_block(&doc, SG_MD_LIST);
          active_list->ordered = is_ordered;
        }
        active_list->items = sg_realloc_array(
          active_list->items, active_list->item_count + 1, sizeof(SgMdListItem));
        InlineVec vec = {0};
        parse_inlines_into(item_text, strlen(item_text), &vec);
        active_list->items[active_list->item_count].inlines = vec.items;
        active_list->items[active_list->item_count].inline_count = vec.count;
        active_list->item_count++;
        goto next_line;
      }
    }

    if (trimmed[0] == '\0') {
      flush_paragraph(&doc, &para_lines);
      active_list = NULL;
      goto next_line;
    }

    active_list = NULL;
    sg_string_list_push(&para_lines, line);

  next_line:
    free(trimmed);
    free(line);
    p = cr ? cr + 1 : NULL;
  }

  if (in_math) {
    SgMdBlock *mb = append_block(&doc, SG_MD_MATH_BLOCK);
    mb->raw_text = math_buf.data ? (char *)math_buf.data : sg_strdup("");
    sg_buffer_init(&math_buf);
  } else {
    sg_buffer_free(&math_buf);
  }
  if (in_code) {
    SgMdBlock *cb = append_block(&doc, SG_MD_CODE_BLOCK);
    cb->raw_text = code_buf.data ? (char *)code_buf.data : sg_strdup("");
    sg_buffer_init(&code_buf);
  } else {
    sg_buffer_free(&code_buf);
  }
  flush_paragraph(&doc, &para_lines);
  sg_string_list_free(&para_lines);
  free(no_images);
  return doc;
}

static void free_inlines(SgMdInline *inlines, size_t count) {
  for (size_t i = 0; i < count; i++) {
    free(inlines[i].text);
    free(inlines[i].href);
  }
  free(inlines);
}

void sg_markdown_document_free(SgMdDocument *doc) {
  if (!doc) return;
  for (size_t i = 0; i < doc->block_count; i++) {
    SgMdBlock *b = &doc->blocks[i];
    free(b->raw_text);
    free_inlines(b->inlines, b->inline_count);
    for (size_t j = 0; j < b->item_count; j++) {
      free_inlines(b->items[j].inlines, b->items[j].inline_count);
    }
    free(b->items);
  }
  free(doc->blocks);
  memset(doc, 0, sizeof(*doc));
}
