#include "shiguang/core/analysis_store.h"
#include "shiguang/core/diary_files.h"
#include "shiguang/core/frontmatter.h"
#include "shiguang/core/location_store.h"
#include <ctype.h>
#include <errno.h>
#include <math.h>
#include <sqlite3.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unicode/ubrk.h>
#include <unicode/uchar.h>
#include <unicode/uscript.h>
#include <unicode/ustring.h>
#include <unicode/utf8.h>

#define MAX_TERM_LENGTH 40
#define TOP_ASSOCIATION_TERMS 30

static const char *const k_stop_words[] = {
  "的", "了", "和", "与", "及", "以及", "是", "在", "有", "也", "都", "就", "又", "还", "很", "太", "更", "最",
  "把", "被", "让", "给", "对", "向", "从", "到", "为", "而", "或", "并", "但", "但是", "因为", "所以", "如果",
  "然后", "而且", "不过", "其实", "已经", "仍然", "没有", "不是", "可以", "可能", "需要", "应该", "能够",
  "一个", "一些", "一种", "这个", "那个", "这些", "那些", "这里", "那里", "这样", "那样", "什么", "怎么", "为什么",
  "我", "你", "他", "她", "它", "我们", "你们", "他们", "她们", "它们", "自己", "别人", "大家",
  "今天", "昨天", "明天", "现在", "时候", "事情", "东西", "感觉", "觉得", "真的", "一下", "一点", "一次",
  "the", "a", "an", "and", "or", "but", "is", "are", "was", "were", "to", "of", "in", "on", "for", "with", "this",
  "that", "it", "i", "you", "he", "she", "we", "they", "my", "your", "our", "their"
};

static bool is_stop_word(const char *term) {
  for (size_t i = 0; i < sizeof(k_stop_words) / sizeof(k_stop_words[0]); i++) {
    if (strcmp(term, k_stop_words[i]) == 0) return true;
  }
  return false;
}

struct SgAnalysisStore {
  char *diary_root;
  char *analysis_dir;
  char *db_path;
  sqlite3 *db;
};

char *sg_extract_diary_location(const char *content) {
  SgLocationMetadata meta = sg_extract_location_metadata(content);
  char *label = sg_strdup(meta.source_label ? meta.source_label : "");
  sg_location_metadata_free(&meta);
  return label;
}

static bool is_ws_only_span(const char *s, size_t len) {
  for (size_t i = 0; i < len; i++) {
    if (s[i] != ' ' && s[i] != '\t') return false;
  }
  return true;
}

static char *strip_leading_frontmatter_alloc(const char *norm) {
  if (sg_str_starts_with(norm, "---")) {
    const char *first_nl = strchr(norm + 3, '\n');
    if (first_nl && is_ws_only_span(norm + 3, (size_t)(first_nl - (norm + 3)))) {
      const char *p = first_nl + 1;
      while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len >= 3 && strncmp(p, "---", 3) == 0 && is_ws_only_span(p + 3, len - 3)) {
          return sg_strdup(nl ? nl + 1 : p + len);
        }
        if (!nl) break;
        p = nl + 1;
      }
    }
  }
  return sg_strdup(norm);
}

static char *strip_fenced_code_blocks(const char *text) {
  SgBuffer out;
  sg_buffer_init(&out);
  const char *p = text;
  bool in_fence = false;
  char fence_ch = 0;
  size_t fence_len = 0;

  while (p) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);

    size_t sp = 0;
    while (sp < 3 && sp < len && p[sp] == ' ') sp++;
    if (!in_fence) {
      if (sp < len && (p[sp] == '`' || p[sp] == '~')) {
        char fc = p[sp];
        size_t fl = 0;
        while (sp + fl < len && p[sp + fl] == fc) fl++;
        if (fl >= 3) {
          /* Check if closing fence exists later */
          bool has_close = false;
          const char *q = nl ? nl + 1 : NULL;
          while (q) {
            const char *qnl = strchr(q, '\n');
            size_t qlen = qnl ? (size_t)(qnl - q) : strlen(q);
            size_t qsp = 0;
            while (qsp < 3 && qsp < qlen && q[qsp] == ' ') qsp++;
            if (qsp + fl <= qlen) {
              bool same = true;
              for (size_t k = 0; k < fl; k++) {
                if (q[qsp + k] != fc) {
                  same = false;
                  break;
                }
              }
              if (same && is_ws_only_span(q + qsp + fl, qlen - qsp - fl)) {
                has_close = true;
                break;
              }
            }
            q = qnl ? qnl + 1 : NULL;
          }
          if (has_close) {
            in_fence = true;
            fence_ch = fc;
            fence_len = fl;
            sg_buffer_append_char(&out, ' ');
            p = nl ? nl + 1 : NULL;
            continue;
          }
        }
      }
      sg_buffer_append(&out, p, len);
      if (nl) sg_buffer_append_char(&out, '\n');
    } else {
      if (sp + fence_len <= len) {
        bool same = true;
        for (size_t k = 0; k < fence_len; k++) {
          if (p[sp + k] != fence_ch) {
            same = false;
            break;
          }
        }
        if (same && is_ws_only_span(p + sp + fence_len, len - sp - fence_len)) {
          in_fence = false;
        }
      }
    }
    p = nl ? nl + 1 : NULL;
  }
  if (!out.data) return sg_strdup("");
  return (char *)out.data;
}

static char *replace_delimited_spans(const char *text, const char *open, const char *close,
                                     bool allow_newline) {
  SgBuffer out;
  sg_buffer_init(&out);
  size_t olen = strlen(open);
  size_t clen = strlen(close);
  for (size_t i = 0; text[i];) {
    if (strncmp(text + i, open, olen) == 0) {
      const char *search = text + i + olen;
      const char *end = strstr(search, close);
      if (end && (allow_newline || memchr(search, '\n', (size_t)(end - search)) == NULL)) {
        if (olen == 1 && open[0] == '$' && end == search) {
          sg_buffer_append_char(&out, text[i++]);
          continue;
        }
        sg_buffer_append_char(&out, ' ');
        i = (size_t)(end - text) + clen;
        continue;
      }
    }
    sg_buffer_append_char(&out, text[i++]);
  }
  if (!out.data) return sg_strdup("");
  return (char *)out.data;
}

static char *replace_md_links_and_images(const char *text) {
  SgBuffer out;
  sg_buffer_init(&out);
  for (size_t i = 0; text[i];) {
    bool is_img = (text[i] == '!' && text[i + 1] == '[');
    if (is_img || text[i] == '[') {
      size_t lb = is_img ? i + 1 : i;
      const char *rb = strchr(text + lb + 1, ']');
      if (rb && strchr(text + lb + 1, '\n') > rb) { /* okay */ }
      if (rb && rb[1] == '(') {
        size_t j = (size_t)(rb + 2 - text);
        bool valid_url = false;
        if (text[j] == '<') {
          const char *gt = strchr(text + j + 1, '>');
          if (gt) {
            j = (size_t)(gt + 1 - text);
            valid_url = true;
          }
        } else {
          size_t start_u = j;
          while (text[j] && !isspace((unsigned char)text[j]) && text[j] != ')') j++;
          if (j > start_u) valid_url = true;
        }
        if (valid_url) {
          size_t ws = j;
          while (text[ws] && text[ws] != '\n' && isspace((unsigned char)text[ws])) ws++;
          if (text[ws] == '"' || text[ws] == '\'') {
            char q = text[ws++];
            while (text[ws] && text[ws] != q) ws++;
            if (text[ws] == q) j = ws + 1;
          }
          if (text[j] == ')') {
            sg_buffer_append_char(&out, ' ');
            sg_buffer_append(&out, text + lb + 1, (size_t)(rb - (text + lb + 1)));
            sg_buffer_append_char(&out, ' ');
            i = j + 1;
            continue;
          }
        }
      } else if (!is_img && rb && rb[1] == '[') {
        const char *rb2 = strchr(rb + 2, ']');
        if (rb2) {
          sg_buffer_append_char(&out, ' ');
          sg_buffer_append(&out, text + lb + 1, (size_t)(rb - (text + lb + 1)));
          sg_buffer_append_char(&out, ' ');
          i = (size_t)(rb2 + 1 - text);
          continue;
        }
      }
    }
    sg_buffer_append_char(&out, text[i++]);
  }
  if (!out.data) return sg_strdup("");
  return (char *)out.data;
}

static char *strip_urls_and_tags_and_entities(const char *text) {
  SgBuffer out;
  sg_buffer_init(&out);
  for (size_t i = 0; text[i];) {
    if ((strncasecmp(text + i, "<http://", 8) == 0 || strncasecmp(text + i, "<https://", 9) == 0)) {
      const char *gt = strchr(text + i + 1, '>');
      if (gt) {
        sg_buffer_append_char(&out, ' ');
        i = (size_t)(gt + 1 - text);
        continue;
      }
    }
    if (strncasecmp(text + i, "http://", 7) == 0 || strncasecmp(text + i, "https://", 8) == 0) {
      while (text[i] && !isspace((unsigned char)text[i])) i++;
      sg_buffer_append_char(&out, ' ');
      continue;
    }
    if (text[i] == '<') {
      const char *gt = strchr(text + i + 1, '>');
      if (gt && gt > text + i + 1) {
        sg_buffer_append_char(&out, ' ');
        i = (size_t)(gt + 1 - text);
        continue;
      }
    }
    if (strncasecmp(text + i, "&nbsp;", 6) == 0) {
      sg_buffer_append_char(&out, ' ');
      i += 6;
      continue;
    }
    if (strncasecmp(text + i, "&amp;", 5) == 0) {
      sg_buffer_append_char(&out, '&');
      i += 5;
      continue;
    }
    if (strncasecmp(text + i, "&lt;", 4) == 0) {
      sg_buffer_append_char(&out, '<');
      i += 4;
      continue;
    }
    if (strncasecmp(text + i, "&gt;", 4) == 0) {
      sg_buffer_append_char(&out, '>');
      i += 4;
      continue;
    }
    if (strncasecmp(text + i, "&quot;", 6) == 0) {
      sg_buffer_append_char(&out, '"');
      i += 6;
      continue;
    }
    if (strncmp(text + i, "&#39;", 5) == 0) {
      sg_buffer_append_char(&out, '\'');
      i += 5;
      continue;
    }
    sg_buffer_append_char(&out, text[i++]);
  }
  if (!out.data) return sg_strdup("");
  return (char *)out.data;
}

static char *strip_line_prefixes_and_marks(const char *text) {
  SgBuffer out;
  sg_buffer_init(&out);
  const char *p = text;
  while (p) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    size_t i = 0;
    while (i < len && isspace((unsigned char)p[i]) && p[i] != '\n') i++;
    size_t ws = i;
    bool matched = false;
    if (ws <= 3 && i < len) {
      if (p[i] == '#') {
        size_t h = 0;
        while (i + h < len && h < 6 && p[i + h] == '#') h++;
        if (i + h < len && (p[i + h] == ' ' || p[i + h] == '\t')) {
          i += h;
          while (i < len && (p[i] == ' ' || p[i] == '\t')) i++;
          matched = true;
        }
      } else if ((p[i] == '>' || p[i] == '-' || p[i] == '+' || p[i] == '*')
                 && i + 1 < len && (p[i + 1] == ' ' || p[i + 1] == '\t')) {
        i += 1;
        while (i < len && (p[i] == ' ' || p[i] == '\t')) i++;
        matched = true;
      } else if (isdigit((unsigned char)p[i])) {
        size_t d = i;
        while (d < len && isdigit((unsigned char)p[d])) d++;
        if (d + 1 < len && (p[d] == '.' || p[d] == ')') && (p[d + 1] == ' ' || p[d + 1] == '\t')) {
          i = d + 1;
          while (i < len && (p[i] == ' ' || p[i] == '\t')) i++;
          matched = true;
        }
      }
    }
    if (!matched) i = 0;

    for (; i < len; i++) {
      char c = p[i];
      if (c == '|' || c == '*' || c == '_' || c == '~') sg_buffer_append_char(&out, ' ');
      else sg_buffer_append_char(&out, c);
    }
    if (nl) sg_buffer_append_char(&out, '\n');
    p = nl ? nl + 1 : NULL;
  }
  if (!out.data) return sg_strdup("");
  return (char *)out.data;
}

static char *collapse_spaces_and_newlines(const char *text) {
  SgBuffer out;
  sg_buffer_init(&out);
  bool prev_space = false;
  int nl_run = 0;
  for (size_t i = 0; text[i]; i++) {
    char c = text[i];
    if (c == ' ' || c == '\t') {
      if (!prev_space) {
        sg_buffer_append_char(&out, ' ');
        prev_space = true;
      }
      nl_run = 0;
    } else if (c == '\n') {
      prev_space = false;
      if (nl_run < 2) {
        sg_buffer_append_char(&out, '\n');
        nl_run++;
      }
    } else {
      prev_space = false;
      nl_run = 0;
      sg_buffer_append_char(&out, c);
    }
  }
  if (!out.data) return sg_strdup("");
  sg_trim_inplace((char *)out.data);
  return (char *)out.data;
}

char *sg_clean_markdown_for_analysis(const char *content) {
  if (!content) return sg_strdup("");
  const unsigned char *u = (const unsigned char *)content;
  if (u[0] == 0xEF && u[1] == 0xBB && u[2] == 0xBF) content += 3;

  SgBuffer crlf;
  sg_buffer_init(&crlf);
  for (size_t i = 0; content[i]; i++) {
    if (content[i] == '\r') {
      sg_buffer_append_char(&crlf, '\n');
      if (content[i + 1] == '\n') i++;
    } else {
      sg_buffer_append_char(&crlf, content[i]);
    }
  }
  char *s0 = crlf.data ? (char *)crlf.data : sg_strdup("");
  char *s1 = strip_leading_frontmatter_alloc(s0);
  free(s0);
  char *s2 = replace_delimited_spans(s1, "<!--", "-->", true);
  free(s1);
  char *s3 = strip_fenced_code_blocks(s2);
  free(s2);
  char *s4 = replace_delimited_spans(s3, "$$", "$$", true);
  free(s3);
  char *s5 = replace_delimited_spans(s4, "\\[", "\\]", true);
  free(s4);
  char *s6 = replace_md_links_and_images(s5);
  free(s5);
  char *s7 = replace_delimited_spans(s6, "`", "`", false);
  free(s6);
  char *s8 = replace_delimited_spans(s7, "$", "$", false);
  free(s7);
  char *s9 = strip_urls_and_tags_and_entities(s8);
  free(s8);
  char *s10 = strip_line_prefixes_and_marks(s9);
  free(s9);
  char *s11 = collapse_spaces_and_newlines(s10);
  free(s10);
  return s11;
}

static bool is_single_han_char(const char *term) {
  if (!term || !term[0]) return false;
  int32_t i = 0;
  UChar32 c;
  U8_NEXT(term, i, -1, c);
  if (c < 0 || term[i] != '\0') return false;
  UErrorCode st = U_ZERO_ERROR;
  return uscript_getScript(c, &st) == USCRIPT_HAN;
}

static bool is_useful_term(const char *term) {
  if (!term || !term[0]) return false;
  size_t cp_count = sg_utf8_codepoint_count(term);
  if (cp_count == 0 || cp_count > MAX_TERM_LENGTH) return false;
  if (is_stop_word(term)) return false;

  if (cp_count == 1 && isalpha((unsigned char)term[0]) && term[1] == '\0') return false;

  bool all_num_or_punct = true;
  bool has_letter_or_han = false;
  int32_t i = 0;
  while (term[i]) {
    UChar32 c;
    U8_NEXT(term, i, -1, c);
    if (c < 0) continue;
    UErrorCode st = U_ZERO_ERROR;
    UScriptCode sc = uscript_getScript(c, &st);
    if (u_isalpha(c) || sc == USCRIPT_HAN) {
      has_letter_or_han = true;
    }
    bool num_or_punct = u_isdigit(c) || u_charType(c) == U_DECIMAL_DIGIT_NUMBER
      || u_charType(c) == U_LETTER_NUMBER || u_charType(c) == U_OTHER_NUMBER
      || u_isUWhiteSpace(c)
      || (c < 128 && strchr(".,:%+-/", (char)c) != NULL);
    if (!num_or_punct) all_num_or_punct = false;
  }
  if (all_num_or_punct || !has_letter_or_han) return false;
  return true;
}

/* Open-addressing hash map for term counts */
typedef struct TermMap {
  SgTermCount *slots;
  size_t cap;
  size_t count;
} TermMap;

static uint64_t hash_str(const char *s) {
  uint64_t h = 14695981039346656037ULL;
  for (const unsigned char *p = (const unsigned char *)s; *p; p++) {
    h ^= *p;
    h *= 1099511628211ULL;
  }
  return h;
}

static void term_map_add(TermMap *m, const char *term) {
  if (!is_useful_term(term)) return;
  if ((m->count + 1) * 2 >= m->cap) {
    size_t new_cap = m->cap ? m->cap * 2 : 64;
    SgTermCount *new_slots = sg_calloc(new_cap, sizeof(SgTermCount));
    for (size_t i = 0; i < m->cap; i++) {
      if (!m->slots[i].term) continue;
      size_t idx = (size_t)(hash_str(m->slots[i].term) & (new_cap - 1));
      while (new_slots[idx].term) idx = (idx + 1) & (new_cap - 1);
      new_slots[idx] = m->slots[i];
    }
    free(m->slots);
    m->slots = new_slots;
    m->cap = new_cap;
  }
  size_t idx = (size_t)(hash_str(term) & (m->cap - 1));
  while (m->slots[idx].term) {
    if (strcmp(m->slots[idx].term, term) == 0) {
      m->slots[idx].count++;
      return;
    }
    idx = (idx + 1) & (m->cap - 1);
  }
  m->slots[idx].term = sg_strdup(term);
  m->slots[idx].count = 1;
  m->count++;
}

static void flush_single_han_run(SgStringList *run, TermMap *map) {
  if (run->count == 1) {
    term_map_add(map, run->items[0]);
  } else if (run->count >= 2 && run->count <= 6) {
    SgBuffer joined;
    sg_buffer_init(&joined);
    for (size_t i = 0; i < run->count; i++) sg_buffer_append_str(&joined, run->items[i]);
    if (joined.data) term_map_add(map, (const char *)joined.data);
    sg_buffer_free(&joined);
  } else if (run->count > 6) {
    for (size_t i = 0; i + 1 < run->count; i++) {
      char *pair = sg_sprintf("%s%s", run->items[i], run->items[i + 1]);
      term_map_add(map, pair);
      free(pair);
    }
  }
  sg_string_list_free(run);
  sg_string_list_init(run);
}

static UChar *to_utf16(const char *src, int32_t *out_len) {
  UErrorCode st = U_ZERO_ERROR;
  int32_t needed = 0;
  u_strFromUTF8(NULL, 0, &needed, src, -1, &st);
  if (st != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(st)) {
    *out_len = 0;
    return sg_calloc(1, sizeof(UChar));
  }
  UChar *buf = sg_calloc((size_t)needed + 1, sizeof(UChar));
  st = U_ZERO_ERROR;
  u_strFromUTF8(buf, needed + 1, &needed, src, -1, &st);
  *out_len = U_SUCCESS(st) ? needed : 0;
  return buf;
}

static char *from_utf16(const UChar *src, int32_t len) {
  if (!src || len <= 0) return sg_strdup("");
  UErrorCode st = U_ZERO_ERROR;
  int32_t needed = 0;
  u_strToUTF8(NULL, 0, &needed, src, len, &st);
  if (st != U_BUFFER_OVERFLOW_ERROR && U_FAILURE(st)) return sg_strdup("");
  char *out = malloc((size_t)needed + 1);
  if (!out) abort();
  st = U_ZERO_ERROR;
  u_strToUTF8(out, needed + 1, &needed, src, len, &st);
  out[U_SUCCESS(st) ? needed : 0] = '\0';
  return out;
}

bool sg_analyze_diary_content(const char *content, SgContentAnalysis *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  char *text = sg_clean_markdown_for_analysis(content);

  int32_t u16_len = 0;
  UChar *u16 = to_utf16(text, &u16_len);

  TermMap map = {0};
  SgStringList single_han_run;
  sg_string_list_init(&single_han_run);
  int word_count = 0;

  UErrorCode status = U_ZERO_ERROR;
  UBreakIterator *wbi = ubrk_open(UBRK_WORD, "zh_CN", u16, u16_len, &status);
  if (U_FAILURE(status) || !wbi) {
    free(u16);
    free(text);
    sg_string_list_free(&single_han_run);
    sg_error_set(err, EIO, "无法初始化中文分词器");
    return false;
  }

  int32_t start = ubrk_first(wbi);
  for (int32_t end = ubrk_next(wbi); end != UBRK_DONE; start = end, end = ubrk_next(wbi)) {
    int32_t rule_status = ubrk_getRuleStatus(wbi);
    if (rule_status == UBRK_WORD_NONE) {
      flush_single_han_run(&single_han_run, &map);
      continue;
    }
    char *raw_seg = from_utf16(u16 + start, end - start);
    char *nfkc = sg_utf8_normalize_nfkc(raw_seg);
    char *lower = sg_utf8_to_lower_zh(nfkc);
    sg_trim_inplace(lower);
    free(raw_seg);
    free(nfkc);
    if (!lower[0]) {
      free(lower);
      continue;
    }
    word_count++;
    if (is_single_han_char(lower) && !is_stop_word(lower)) {
      sg_string_list_push_take(&single_han_run, lower);
    } else {
      flush_single_han_run(&single_han_run, &map);
      term_map_add(&map, lower);
      free(lower);
    }
  }
  flush_single_han_run(&single_han_run, &map);
  ubrk_close(wbi);

  int sentence_count = 0;
  status = U_ZERO_ERROR;
  UBreakIterator *sbi = ubrk_open(UBRK_SENTENCE, "zh_CN", u16, u16_len, &status);
  if (U_SUCCESS(status) && sbi) {
    int32_t ss = ubrk_first(sbi);
    for (int32_t se = ubrk_next(sbi); se != UBRK_DONE; ss = se, se = ubrk_next(sbi)) {
      bool has_non_ws = false;
      for (int32_t k = ss; k < se; k++) {
        if (!u_isUWhiteSpace(u16[k])) {
          has_non_ws = true;
          break;
        }
      }
      if (has_non_ws) sentence_count++;
    }
    ubrk_close(sbi);
  }
  free(u16);

  int paragraph_count = 0;
  const char *p = text;
  while (p && *p) {
    const char *nl = strchr(p, '\n');
    size_t len = nl ? (size_t)(nl - p) : strlen(p);
    bool non_ws = false;
    for (size_t k = 0; k < len; k++) {
      if (!isspace((unsigned char)p[k])) {
        non_ws = true;
        break;
      }
    }
    if (non_ws) paragraph_count++;
    p = nl ? nl + 1 : NULL;
  }

  int char_count = 0;
  int32_t ti = 0;
  while (text[ti]) {
    UChar32 cp;
    U8_NEXT(text, ti, -1, cp);
    if (cp >= 0 && !u_isUWhiteSpace(cp)) char_count++;
  }
  free(text);

  SgTermCount *compact = map.count ? sg_calloc(map.count, sizeof(SgTermCount)) : NULL;
  size_t pos = 0;
  for (size_t i = 0; i < map.cap; i++) {
    if (map.slots[i].term) compact[pos++] = map.slots[i];
  }
  free(map.slots);

  out->character_count = char_count;
  out->word_count = word_count;
  out->paragraph_count = paragraph_count;
  out->sentence_count = sentence_count;
  out->unique_term_count = (int)map.count;
  out->terms = compact;
  out->term_count = map.count;
  return true;
}

void sg_content_analysis_free(SgContentAnalysis *analysis) {
  if (!analysis) return;
  for (size_t i = 0; i < analysis->term_count; i++) free(analysis->terms[i].term);
  free(analysis->terms);
  memset(analysis, 0, sizeof(*analysis));
}

int sg_content_analysis_get_term_count(const SgContentAnalysis *analysis, const char *term) {
  if (!analysis || !term) return 0;
  for (size_t i = 0; i < analysis->term_count; i++) {
    if (strcmp(analysis->terms[i].term, term) == 0) return analysis->terms[i].count;
  }
  return 0;
}

/* --- SQLite Analysis Store --- */

SgAnalysisStore *sg_analysis_store_new(const char *diary_root, SgError *err) {
  if (!diary_root || !diary_root[0]) {
    sg_error_set(err, EINVAL, "日记目录无效");
    return NULL;
  }
  char *resolved = realpath(diary_root, NULL);
  char *root = resolved ? resolved : sg_strdup(diary_root);
  SgAnalysisStore *s = sg_calloc(1, sizeof(*s));
  s->diary_root = root;
  s->analysis_dir = sg_path_join(root, SG_ANALYSIS_DIRECTORY_NAME);
  s->db_path = sg_path_join(s->analysis_dir, SG_ANALYSIS_DATABASE_NAME);
  return s;
}

static bool a_exec(sqlite3 *db, const char *sql, SgError *err) {
  char *errmsg = NULL;
  if (sqlite3_exec(db, sql, NULL, NULL, &errmsg) != SQLITE_OK) {
    sg_error_setf(err, EIO, "%s", errmsg ? errmsg : sqlite3_errmsg(db));
    sqlite3_free(errmsg);
    return false;
  }
  return true;
}

bool sg_analysis_store_open(SgAnalysisStore *store, SgError *err) {
  if (!store) return false;
  if (store->db) return true;
  if (!sg_mkdir_p(store->analysis_dir, err)) return false;

  sqlite3 *db = NULL;
  if (sqlite3_open(store->db_path, &db) != SQLITE_OK) {
    sg_error_setf(err, EIO, "无法打开分析数据库: %s", db ? sqlite3_errmsg(db) : "SQLite 错误");
    if (db) sqlite3_close(db);
    return false;
  }

  if (!a_exec(db,
      "PRAGMA foreign_keys = ON;"
      "PRAGMA journal_mode = WAL;"
      "PRAGMA synchronous = NORMAL;"
      "PRAGMA busy_timeout = 5000;", err)) {
    sqlite3_close(db);
    return false;
  }

  sqlite3_stmt *vstmt = NULL;
  int current_ver = 0;
  if (sqlite3_prepare_v2(db, "PRAGMA user_version;", -1, &vstmt, NULL) == SQLITE_OK) {
    if (sqlite3_step(vstmt) == SQLITE_ROW) current_ver = sqlite3_column_int(vstmt, 0);
    sqlite3_finalize(vstmt);
  }
  if (current_ver > SG_ANALYSIS_SCHEMA_VERSION) {
    sqlite3_close(db);
    sg_error_set(err, EINVAL, "分析数据库来自更新版本，当前应用无法读取");
    return false;
  }

  char *schema_sql = sg_sprintf(
    "CREATE TABLE IF NOT EXISTS metadata (key TEXT PRIMARY KEY, value TEXT NOT NULL);"
    "CREATE TABLE IF NOT EXISTS documents ("
    "  date TEXT PRIMARY KEY,"
    "  mtime_ms INTEGER NOT NULL,"
    "  size_bytes INTEGER NOT NULL,"
    "  content_hash TEXT NOT NULL,"
    "  character_count INTEGER NOT NULL,"
    "  word_count INTEGER NOT NULL,"
    "  paragraph_count INTEGER NOT NULL,"
    "  sentence_count INTEGER NOT NULL,"
    "  unique_term_count INTEGER NOT NULL,"
    "  analyzer_version TEXT NOT NULL,"
    "  indexed_at TEXT NOT NULL"
    ");"
    "CREATE TABLE IF NOT EXISTS terms ("
    "  date TEXT NOT NULL REFERENCES documents(date) ON DELETE CASCADE,"
    "  term TEXT NOT NULL,"
    "  count INTEGER NOT NULL CHECK (count > 0),"
    "  PRIMARY KEY (date, term)"
    ");"
    "CREATE TABLE IF NOT EXISTS document_locations ("
    "  date TEXT PRIMARY KEY REFERENCES documents(date) ON DELETE CASCADE,"
    "  location_name TEXT NOT NULL"
    ");"
    "CREATE INDEX IF NOT EXISTS terms_by_term ON terms(term, date);"
    "CREATE INDEX IF NOT EXISTS document_locations_by_name ON document_locations(location_name, date);"
    "PRAGMA user_version = %d;",
    SG_ANALYSIS_SCHEMA_VERSION);
  bool schema_ok = a_exec(db, schema_sql, err);
  free(schema_sql);
  if (!schema_ok) {
    sqlite3_close(db);
    return false;
  }

  sqlite3_stmt *astmt = NULL;
  char av[32] = {0};
  if (sqlite3_prepare_v2(db, "SELECT value FROM metadata WHERE key = 'analyzer_version';", -1, &astmt, NULL) == SQLITE_OK) {
    if (sqlite3_step(astmt) == SQLITE_ROW) {
      const char *v = (const char *)sqlite3_column_text(astmt, 0);
      if (v) snprintf(av, sizeof(av), "%s", v);
    }
    sqlite3_finalize(astmt);
  }
  if (strcmp(av, SG_ANALYZER_VERSION) != 0) {
    if (!a_exec(db, "BEGIN IMMEDIATE; DELETE FROM documents; COMMIT;", err)) {
      sqlite3_close(db);
      return false;
    }
    sqlite3_stmt *up = NULL;
    if (sqlite3_prepare_v2(db,
        "INSERT INTO metadata(key, value) VALUES('analyzer_version', ?) "
        "ON CONFLICT(key) DO UPDATE SET value = excluded.value;", -1, &up, NULL) == SQLITE_OK) {
      sqlite3_bind_text(up, 1, SG_ANALYZER_VERSION, -1, SQLITE_STATIC);
      sqlite3_step(up);
      sqlite3_finalize(up);
    }
  }

  store->db = db;
  return true;
}

void sg_analysis_store_close(SgAnalysisStore *store) {
  if (!store) return;
  if (store->db) {
    sqlite3_exec(store->db, "PRAGMA wal_checkpoint(TRUNCATE);", NULL, NULL, NULL);
    sqlite3_close(store->db);
    store->db = NULL;
  }
  free(store->diary_root);
  free(store->analysis_dir);
  free(store->db_path);
  free(store);
}

bool sg_analysis_store_remove_date(SgAnalysisStore *store, const char *date,
                                   bool *out_removed, SgError *err) {
  if (out_removed) *out_removed = false;
  if (!sg_is_valid_diary_date(date)) {
    sg_error_set(err, EINVAL, "日期无效");
    return false;
  }
  if (!store || !store->db) return true;
  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM documents WHERE date = ?;", -1, &stmt, NULL) != SQLITE_OK) {
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  sqlite3_bind_text(stmt, 1, date, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(stmt);
  sqlite3_finalize(stmt);
  if (rc != SQLITE_DONE) {
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  if (out_removed) *out_removed = sqlite3_changes(store->db) > 0;
  return true;
}

bool sg_analysis_store_index_date(SgAnalysisStore *store, const char *date, bool force,
                                  bool *out_indexed, bool *out_removed, SgError *err) {
  if (out_indexed) *out_indexed = false;
  if (out_removed) *out_removed = false;
  if (!sg_analysis_store_open(store, err)) return false;

  char *target = sg_diary_entry_path(store->diary_root, date, err);
  if (!target) return false;

  struct stat st;
  if (stat(target, &st) != 0) {
    int e = errno;
    free(target);
    if (e == ENOENT) {
      return sg_analysis_store_remove_date(store, date, out_removed, err);
    }
    sg_error_set_errno(err, e, "读取日记属性失败");
    return false;
  }
  if (!S_ISREG(st.st_mode)) {
    free(target);
    return sg_analysis_store_remove_date(store, date, out_removed, err);
  }

  int64_t mtime_ms = (int64_t)st.st_mtim.tv_sec * 1000LL + (int64_t)(st.st_mtim.tv_nsec / 1000000L);
  int64_t size_bytes = (int64_t)st.st_size;

  bool has_existing = false;
  int64_t ex_mtime = 0, ex_size = 0;
  char ex_hash[65] = {0}, ex_av[16] = {0};

  sqlite3_stmt *sel = NULL;
  if (sqlite3_prepare_v2(store->db,
      "SELECT mtime_ms, size_bytes, content_hash, analyzer_version FROM documents WHERE date = ?;",
      -1, &sel, NULL) == SQLITE_OK) {
    sqlite3_bind_text(sel, 1, date, -1, SQLITE_TRANSIENT);
    if (sqlite3_step(sel) == SQLITE_ROW) {
      has_existing = true;
      ex_mtime = sqlite3_column_int64(sel, 0);
      ex_size = sqlite3_column_int64(sel, 1);
      const char *h = (const char *)sqlite3_column_text(sel, 2);
      const char *a = (const char *)sqlite3_column_text(sel, 3);
      if (h) snprintf(ex_hash, sizeof(ex_hash), "%s", h);
      if (a) snprintf(ex_av, sizeof(ex_av), "%s", a);
    }
    sqlite3_finalize(sel);
  }

  if (!force && has_existing && ex_mtime == mtime_ms && ex_size == size_bytes
      && strcmp(ex_av, SG_ANALYZER_VERSION) == 0) {
    free(target);
    return true;
  }

  SgBuffer raw;
  if (!sg_read_entire_file(target, SG_MAX_DIARY_CONTENT_BYTES, &raw, err)) {
    free(target);
    return false;
  }
  free(target);

  char hash[65];
  sg_sha256_hex(raw.data, raw.len, hash);
  if (!force && has_existing && strcmp(ex_hash, hash) == 0
      && strcmp(ex_av, SG_ANALYZER_VERSION) == 0) {
    sg_buffer_free(&raw);
    sqlite3_stmt *upd = NULL;
    if (sqlite3_prepare_v2(store->db, "UPDATE documents SET mtime_ms = ?, size_bytes = ? WHERE date = ?;",
        -1, &upd, NULL) == SQLITE_OK) {
      sqlite3_bind_int64(upd, 1, mtime_ms);
      sqlite3_bind_int64(upd, 2, size_bytes);
      sqlite3_bind_text(upd, 3, date, -1, SQLITE_TRANSIENT);
      sqlite3_step(upd);
      sqlite3_finalize(upd);
    }
    return true;
  }

  const char *content = raw.data ? (const char *)raw.data : "";
  SgContentAnalysis analysis;
  if (!sg_analyze_diary_content(content, &analysis, err)) {
    sg_buffer_free(&raw);
    return false;
  }
  char *loc_name = sg_extract_diary_location(content);
  sg_buffer_free(&raw);

  char indexed_at[32];
  sg_now_iso8601_utc(indexed_at);

  if (!a_exec(store->db, "BEGIN IMMEDIATE;", err)) {
    free(loc_name);
    sg_content_analysis_free(&analysis);
    return false;
  }

  sqlite3_stmt *up_doc = NULL;
  const char *up_sql =
    "INSERT INTO documents("
    "  date, mtime_ms, size_bytes, content_hash, character_count, word_count, "
    "  paragraph_count, sentence_count, unique_term_count, analyzer_version, indexed_at"
    ") VALUES (?, ?, ?, ?, ?, ?, ?, ?, ?, ?, ?) "
    "ON CONFLICT(date) DO UPDATE SET "
    "  mtime_ms = excluded.mtime_ms, size_bytes = excluded.size_bytes, content_hash = excluded.content_hash, "
    "  character_count = excluded.character_count, word_count = excluded.word_count, "
    "  paragraph_count = excluded.paragraph_count, sentence_count = excluded.sentence_count, "
    "  unique_term_count = excluded.unique_term_count, analyzer_version = excluded.analyzer_version, "
    "  indexed_at = excluded.indexed_at;";
  if (sqlite3_prepare_v2(store->db, up_sql, -1, &up_doc, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    free(loc_name);
    sg_content_analysis_free(&analysis);
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  sqlite3_bind_text(up_doc, 1, date, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int64(up_doc, 2, mtime_ms);
  sqlite3_bind_int64(up_doc, 3, size_bytes);
  sqlite3_bind_text(up_doc, 4, hash, -1, SQLITE_TRANSIENT);
  sqlite3_bind_int(up_doc, 5, analysis.character_count);
  sqlite3_bind_int(up_doc, 6, analysis.word_count);
  sqlite3_bind_int(up_doc, 7, analysis.paragraph_count);
  sqlite3_bind_int(up_doc, 8, analysis.sentence_count);
  sqlite3_bind_int(up_doc, 9, analysis.unique_term_count);
  sqlite3_bind_text(up_doc, 10, SG_ANALYZER_VERSION, -1, SQLITE_STATIC);
  sqlite3_bind_text(up_doc, 11, indexed_at, -1, SQLITE_TRANSIENT);
  int rc = sqlite3_step(up_doc);
  sqlite3_finalize(up_doc);

  if (rc == SQLITE_DONE) {
    sqlite3_stmt *dt = NULL;
    if (sqlite3_prepare_v2(store->db, "DELETE FROM terms WHERE date = ?;", -1, &dt, NULL) == SQLITE_OK) {
      sqlite3_bind_text(dt, 1, date, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(dt) != SQLITE_DONE) rc = SQLITE_ERROR;
      sqlite3_finalize(dt);
    } else {
      rc = SQLITE_ERROR;
    }
  }

  if (rc == SQLITE_DONE && analysis.term_count > 0) {
    sqlite3_stmt *it = NULL;
    if (sqlite3_prepare_v2(store->db, "INSERT INTO terms(date, term, count) VALUES (?, ?, ?);",
        -1, &it, NULL) == SQLITE_OK) {
      for (size_t i = 0; i < analysis.term_count; i++) {
        sqlite3_reset(it);
        sqlite3_bind_text(it, 1, date, -1, SQLITE_TRANSIENT);
        sqlite3_bind_text(it, 2, analysis.terms[i].term, -1, SQLITE_TRANSIENT);
        sqlite3_bind_int(it, 3, analysis.terms[i].count);
        if (sqlite3_step(it) != SQLITE_DONE) {
          rc = SQLITE_ERROR;
          break;
        }
      }
      sqlite3_finalize(it);
    } else {
      rc = SQLITE_ERROR;
    }
  }

  if (rc == SQLITE_DONE) {
    sqlite3_stmt *dl = NULL;
    if (sqlite3_prepare_v2(store->db, "DELETE FROM document_locations WHERE date = ?;", -1, &dl, NULL) == SQLITE_OK) {
      sqlite3_bind_text(dl, 1, date, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(dl) != SQLITE_DONE) rc = SQLITE_ERROR;
      sqlite3_finalize(dl);
    } else {
      rc = SQLITE_ERROR;
    }
  }

  if (rc == SQLITE_DONE && loc_name[0]) {
    sqlite3_stmt *il = NULL;
    if (sqlite3_prepare_v2(store->db, "INSERT INTO document_locations(date, location_name) VALUES (?, ?);",
        -1, &il, NULL) == SQLITE_OK) {
      sqlite3_bind_text(il, 1, date, -1, SQLITE_TRANSIENT);
      sqlite3_bind_text(il, 2, loc_name, -1, SQLITE_TRANSIENT);
      if (sqlite3_step(il) != SQLITE_DONE) rc = SQLITE_ERROR;
      sqlite3_finalize(il);
    } else {
      rc = SQLITE_ERROR;
    }
  }

  free(loc_name);
  sg_content_analysis_free(&analysis);

  if (rc != SQLITE_DONE) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  if (!a_exec(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    return false;
  }
  if (out_indexed) *out_indexed = true;
  return true;
}

bool sg_analysis_store_synchronize(SgAnalysisStore *store, bool force,
                                   SgAnalysisProgressFn on_progress, void *user_data,
                                   SgSyncResult *out_sync, SgError *err) {
  if (out_sync) memset(out_sync, 0, sizeof(*out_sync));
  if (!sg_analysis_store_open(store, err)) return false;

  SgStringList dates;
  if (!sg_list_diary_dates(store->diary_root, false, false, &dates, err)) return false;

  SgStringList indexed;
  sg_string_list_init(&indexed);
  sqlite3_stmt *sel = NULL;
  if (sqlite3_prepare_v2(store->db, "SELECT date FROM documents;", -1, &sel, NULL) == SQLITE_OK) {
    while (sqlite3_step(sel) == SQLITE_ROW) {
      const char *d = (const char *)sqlite3_column_text(sel, 0);
      if (d) sg_string_list_push(&indexed, d);
    }
    sqlite3_finalize(sel);
  }

  size_t removed = 0;
  if (!a_exec(store->db, "BEGIN IMMEDIATE;", err)) {
    sg_string_list_free(&indexed);
    sg_string_list_free(&dates);
    return false;
  }
  sqlite3_stmt *del = NULL;
  if (sqlite3_prepare_v2(store->db, "DELETE FROM documents WHERE date = ?;", -1, &del, NULL) != SQLITE_OK) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_string_list_free(&indexed);
    sg_string_list_free(&dates);
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  for (size_t i = 0; i < indexed.count; i++) {
    if (!sg_string_list_contains(&dates, indexed.items[i])) {
      sqlite3_reset(del);
      sqlite3_bind_text(del, 1, indexed.items[i], -1, SQLITE_TRANSIENT);
      if (sqlite3_step(del) == SQLITE_DONE) removed++;
    }
  }
  sqlite3_finalize(del);
  sg_string_list_free(&indexed);
  if (!a_exec(store->db, "COMMIT;", err)) {
    sqlite3_exec(store->db, "ROLLBACK;", NULL, NULL, NULL);
    sg_string_list_free(&dates);
    return false;
  }

  size_t changed = 0;
  if (on_progress) {
    SgAnalysisProgress p = {.phase = "index", .completed = 0, .total = dates.count, .changed = 0, .removed = removed};
    on_progress(&p, user_data);
  }
  for (size_t i = 0; i < dates.count; i++) {
    bool did_index = false, did_remove = false;
    if (!sg_analysis_store_index_date(store, dates.items[i], force, &did_index, &did_remove, err)) {
      sg_string_list_free(&dates);
      return false;
    }
    if (did_index) changed++;
    if (on_progress && (((i + 1) % 10 == 0) || (i + 1 == dates.count))) {
      SgAnalysisProgress p = {
        .phase = "index", .completed = i + 1, .total = dates.count, .changed = changed, .removed = removed
      };
      on_progress(&p, user_data);
    }
  }

  char sync_at[32];
  sg_now_iso8601_utc(sync_at);
  sqlite3_stmt *ms = NULL;
  if (sqlite3_prepare_v2(store->db,
      "INSERT INTO metadata(key, value) VALUES('last_synchronized_at', ?) "
      "ON CONFLICT(key) DO UPDATE SET value = excluded.value;", -1, &ms, NULL) == SQLITE_OK) {
    sqlite3_bind_text(ms, 1, sync_at, -1, SQLITE_TRANSIENT);
    sqlite3_step(ms);
    sqlite3_finalize(ms);
  }

  if (out_sync) {
    out_sync->total = dates.count;
    out_sync->changed = changed;
    out_sync->removed = removed;
    snprintf(out_sync->synchronized_at, sizeof(out_sync->synchronized_at), "%s", sync_at);
  }
  sg_string_list_free(&dates);
  return true;
}

/* --- Insights computation --- */

static bool validate_date_range(const char *start_date, const char *end_date, SgError *err) {
  if (start_date && start_date[0] && !sg_is_valid_diary_date(start_date)) {
    sg_error_set(err, EINVAL, "开始日期无效");
    return false;
  }
  if (end_date && end_date[0] && !sg_is_valid_diary_date(end_date)) {
    sg_error_set(err, EINVAL, "结束日期无效");
    return false;
  }
  if (start_date && start_date[0] && end_date && end_date[0] && strcmp(start_date, end_date) > 0) {
    sg_error_set(err, EINVAL, "开始日期不能晚于结束日期");
    return false;
  }
  return true;
}

static int64_t date_day_number(const char *date) {
  int y = atoi(date);
  int m = atoi(date + 5);
  int d = atoi(date + 8);
  return sg_days_from_civil(y, m, d);
}

static char *build_where_clause(const char *col, const char *start_date, const char *end_date,
                                bool use_and_prefix) {
  bool has_s = start_date && start_date[0];
  bool has_e = end_date && end_date[0];
  if (!has_s && !has_e) return sg_strdup("");
  SgBuffer buf;
  sg_buffer_init(&buf);
  sg_buffer_append_str(&buf, use_and_prefix ? " AND " : "WHERE ");
  if (has_s) {
    char *c = sg_sprintf("%s >= ?", col);
    sg_buffer_append_str(&buf, c);
    free(c);
  }
  if (has_s && has_e) sg_buffer_append_str(&buf, " AND ");
  if (has_e) {
    char *c = sg_sprintf("%s <= ?", col);
    sg_buffer_append_str(&buf, c);
    free(c);
  }
  return (char *)buf.data;
}

static int bind_range_params(sqlite3_stmt *stmt, int start_idx, const char *start_date,
                             const char *end_date) {
  int idx = start_idx;
  if (start_date && start_date[0]) sqlite3_bind_text(stmt, idx++, start_date, -1, SQLITE_TRANSIENT);
  if (end_date && end_date[0]) sqlite3_bind_text(stmt, idx++, end_date, -1, SQLITE_TRANSIENT);
  return idx;
}

typedef struct AssocPair {
  char *left;
  char *right;
  int support_days;
  int left_days;
  int right_days;
  double support;
  double conf_left;
  double conf_right;
  double lift;
} AssocPair;

static int cmp_assoc(const void *a, const void *b) {
  const AssocPair *l = (const AssocPair *)a;
  const AssocPair *r = (const AssocPair *)b;
  if (r->lift != l->lift) return r->lift > l->lift ? 1 : -1;
  if (r->support_days != l->support_days) return r->support_days > l->support_days ? 1 : -1;
  return sg_utf8_collate_zh(l->left, r->left);
}

static void compute_associations(sqlite3 *db, const char *start_date, const char *end_date,
                                 int entry_count, const SgTopTerm *top_terms, size_t top_count,
                                 SgTermAssociation **out_assocs, size_t *out_count) {
  *out_assocs = NULL;
  *out_count = 0;
  if (entry_count < 8 || top_count < 2) return;

  size_t cand_count = top_count < TOP_ASSOCIATION_TERMS ? top_count : TOP_ASSOCIATION_TERMS;
  SgBuffer sql;
  sg_buffer_init(&sql);
  sg_buffer_append_str(&sql, "SELECT date, term FROM terms WHERE term IN (");
  for (size_t i = 0; i < cand_count; i++) {
    sg_buffer_append_str(&sql, i ? ", ?" : "?");
  }
  sg_buffer_append_char(&sql, ')');
  char *range_and = build_where_clause("date", start_date, end_date, true);
  sg_buffer_append_str(&sql, range_and);
  free(range_and);
  sg_buffer_append_str(&sql, " ORDER BY date, term;");

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(db, (const char *)sql.data, -1, &stmt, NULL) != SQLITE_OK) {
    sg_buffer_free(&sql);
    return;
  }
  sg_buffer_free(&sql);

  int bidx = 1;
  for (size_t i = 0; i < cand_count; i++) {
    sqlite3_bind_text(stmt, bidx++, top_terms[i].term, -1, SQLITE_TRANSIENT);
  }
  bind_range_params(stmt, bidx, start_date, end_date);

  /* Group term indices per date (sorted by date, term) */
  size_t pair_cap = 128, pair_count = 0;
  AssocPair *pairs = sg_calloc(pair_cap, sizeof(AssocPair));

  char cur_date[11] = {0};
  size_t day_terms[TOP_ASSOCIATION_TERMS];
  size_t day_term_n = 0;

  for (;;) {
    int rc = sqlite3_step(stmt);
    const char *row_date = (rc == SQLITE_ROW) ? (const char *)sqlite3_column_text(stmt, 0) : NULL;
    const char *row_term = (rc == SQLITE_ROW) ? (const char *)sqlite3_column_text(stmt, 1) : NULL;

    bool date_changed = (rc != SQLITE_ROW) || (cur_date[0] && strcmp(cur_date, row_date) != 0);
    if (date_changed && day_term_n >= 2) {
      for (size_t i = 0; i < day_term_n; i++) {
        for (size_t j = i + 1; j < day_term_n; j++) {
          const char *lt = top_terms[day_terms[i]].term;
          const char *rt = top_terms[day_terms[j]].term;
          bool found = false;
          for (size_t p = 0; p < pair_count; p++) {
            if (strcmp(pairs[p].left, lt) == 0 && strcmp(pairs[p].right, rt) == 0) {
              pairs[p].support_days++;
              found = true;
              break;
            }
          }
          if (!found) {
            if (pair_count == pair_cap) {
              pair_cap *= 2;
              pairs = sg_realloc_array(pairs, pair_cap, sizeof(AssocPair));
            }
            AssocPair *ap = &pairs[pair_count++];
            memset(ap, 0, sizeof(*ap));
            ap->left = sg_strdup(lt);
            ap->right = sg_strdup(rt);
            ap->support_days = 1;
            ap->left_days = top_terms[day_terms[i]].document_count;
            ap->right_days = top_terms[day_terms[j]].document_count;
          }
        }
      }
      day_term_n = 0;
    }
    if (rc != SQLITE_ROW) break;
    snprintf(cur_date, sizeof(cur_date), "%s", row_date);
    for (size_t i = 0; i < cand_count; i++) {
      if (strcmp(top_terms[i].term, row_term) == 0) {
        if (day_term_n < TOP_ASSOCIATION_TERMS) day_terms[day_term_n++] = i;
        break;
      }
    }
  }
  sqlite3_finalize(stmt);

  int min_support = (int)ceil((double)entry_count * 0.05);
  if (min_support < 3) min_support = 3;

  size_t kept = 0;
  for (size_t i = 0; i < pair_count; i++) {
    AssocPair *ap = &pairs[i];
    ap->support = sg_round_digits((double)ap->support_days / (double)entry_count, 3);
    ap->conf_left = ap->left_days ? sg_round_digits((double)ap->support_days / (double)ap->left_days, 3) : 0.0;
    ap->conf_right = ap->right_days ? sg_round_digits((double)ap->support_days / (double)ap->right_days, 3) : 0.0;
    ap->lift = (ap->left_days && ap->right_days)
      ? sg_round_digits((double)(ap->support_days * entry_count) / (double)(ap->left_days * ap->right_days), 3)
      : 0.0;
    if (ap->support_days >= min_support && ap->lift >= 1.2) {
      if (kept != i) pairs[kept] = *ap;
      kept++;
    } else {
      free(ap->left);
      free(ap->right);
    }
  }

  if (kept > 1) qsort(pairs, kept, sizeof(AssocPair), cmp_assoc);
  size_t limit = kept < 12 ? kept : 12;
  if (limit > 0) {
    SgTermAssociation *res = sg_calloc(limit, sizeof(SgTermAssociation));
    for (size_t i = 0; i < limit; i++) {
      res[i].left = pairs[i].left;
      res[i].right = pairs[i].right;
      res[i].support_days = pairs[i].support_days;
      res[i].support = pairs[i].support;
      res[i].confidence_left = pairs[i].conf_left;
      res[i].confidence_right = pairs[i].conf_right;
      res[i].lift = pairs[i].lift;
    }
    *out_assocs = res;
    *out_count = limit;
  }
  for (size_t i = limit; i < kept; i++) {
    free(pairs[i].left);
    free(pairs[i].right);
  }
  free(pairs);
}

typedef struct FreqStr {
  char *str;
  int count;
} FreqStr;

static void freq_str_add(FreqStr **arr, size_t *count, const char *s) {
  if (!s || !s[0]) return;
  for (size_t i = 0; i < *count; i++) {
    if (strcmp((*arr)[i].str, s) == 0) {
      (*arr)[i].count++;
      return;
    }
  }
  *arr = sg_realloc_array(*arr, *count + 1, sizeof(FreqStr));
  (*arr)[*count].str = sg_strdup(s);
  (*arr)[*count].count = 1;
  (*count)++;
}

static char *most_frequent_str(FreqStr *arr, size_t count, const char *fallback) {
  if (count == 0) return sg_strdup(fallback ? fallback : "");
  size_t best = 0;
  for (size_t i = 1; i < count; i++) {
    if (arr[i].count > arr[best].count
        || (arr[i].count == arr[best].count && sg_utf8_collate_zh(arr[i].str, arr[best].str) < 0)) {
      best = i;
    }
  }
  return sg_strdup(arr[best].str);
}

static void freq_str_free(FreqStr *arr, size_t count) {
  for (size_t i = 0; i < count; i++) free(arr[i].str);
  free(arr);
}

typedef struct CoordGroup {
  char identity[64];
  double lon;
  double lat;
  FreqStr *canon_names;
  size_t canon_count;
  SgStringList source_names;
  FreqStr *addresses;
  size_t addr_count;
  FreqStr *districts;
  size_t dist_count;
  SgStringList dates;
} CoordGroup;

typedef struct LocRankTmp {
  char *name;
  int entry_count;
  int geocoded_count;
} LocRankTmp;

static int cmp_loc_rank(const void *a, const void *b) {
  const LocRankTmp *l = (const LocRankTmp *)a;
  const LocRankTmp *r = (const LocRankTmp *)b;
  if (r->entry_count != l->entry_count) return r->entry_count - l->entry_count;
  if (r->geocoded_count != l->geocoded_count) return r->geocoded_count - l->geocoded_count;
  return sg_utf8_collate_zh(l->name, r->name);
}

static int cmp_dist_rank(const void *a, const void *b) {
  const SgDistrictStat *l = (const SgDistrictStat *)a;
  const SgDistrictStat *r = (const SgDistrictStat *)b;
  if (r->entry_count != l->entry_count) return r->entry_count - l->entry_count;
  return sg_utf8_collate_zh(l->name, r->name);
}

static int cmp_map_points(const void *a, const void *b) {
  const SgLocationMapPoint *l = (const SgLocationMapPoint *)a;
  const SgLocationMapPoint *r = (const SgLocationMapPoint *)b;
  if (r->entry_count != l->entry_count) return r->entry_count - l->entry_count;
  int c = sg_utf8_collate_zh(l->name, r->name);
  if (c != 0) return c;
  if (l->longitude != r->longitude) return l->longitude < r->longitude ? -1 : 1;
  if (l->latitude != r->latitude) return l->latitude < r->latitude ? -1 : 1;
  return 0;
}

static void compute_location_insights(sqlite3 *db, const char *diary_root,
                                      const char *start_date, const char *end_date,
                                      int entry_count, SgLocationInsights *out) {
  memset(out, 0, sizeof(*out));
  out->coordinate_db_path = sg_location_database_path(diary_root);

  char *range_sql = build_where_clause("date", start_date, end_date, false);
  char *sql = sg_sprintf("SELECT date, location_name FROM document_locations %s ORDER BY date;", range_sql);
  free(range_sql);

  typedef struct DocLoc { char date[11]; char *name; char *key; } DocLoc;
  DocLoc *doc_locs = NULL;
  size_t doc_loc_count = 0, doc_loc_cap = 0;

  sqlite3_stmt *stmt = NULL;
  if (sqlite3_prepare_v2(db, sql, -1, &stmt, NULL) == SQLITE_OK) {
    bind_range_params(stmt, 1, start_date, end_date);
    while (sqlite3_step(stmt) == SQLITE_ROW) {
      if (doc_loc_count == doc_loc_cap) {
        doc_loc_cap = doc_loc_cap ? doc_loc_cap * 2 : 32;
        doc_locs = sg_realloc_array(doc_locs, doc_loc_cap, sizeof(DocLoc));
      }
      const char *d = (const char *)sqlite3_column_text(stmt, 0);
      const char *n = (const char *)sqlite3_column_text(stmt, 1);
      snprintf(doc_locs[doc_loc_count].date, 11, "%s", d ? d : "");
      doc_locs[doc_loc_count].name = sg_strdup(n ? n : "");
      doc_locs[doc_loc_count].key = sg_normalize_location_key(n ? n : "");
      doc_loc_count++;
    }
    sqlite3_finalize(stmt);
  }
  free(sql);

  LocRankTmp *counts = NULL;
  size_t uniq_loc_count = 0;
  for (size_t i = 0; i < doc_loc_count; i++) {
    bool found = false;
    for (size_t k = 0; k < uniq_loc_count; k++) {
      if (strcmp(counts[k].name, doc_locs[i].name) == 0) {
        counts[k].entry_count++;
        found = true;
        break;
      }
    }
    if (!found) {
      counts = sg_realloc_array(counts, uniq_loc_count + 1, sizeof(LocRankTmp));
      counts[uniq_loc_count].name = sg_strdup(doc_locs[i].name);
      counts[uniq_loc_count].entry_count = 1;
      counts[uniq_loc_count].geocoded_count = 0;
      uniq_loc_count++;
    }
  }

  SgDistrictStat *districts = NULL;
  size_t dist_count = 0;
  CoordGroup *cgroups = NULL;
  size_t cgroup_count = 0;
  int geocoded_entry_count = 0;

  if (sg_file_exists(out->coordinate_db_path)) {
    sqlite3 *ldb = NULL;
    if (sqlite3_open_v2(out->coordinate_db_path, &ldb, SQLITE_OPEN_READONLY, NULL) == SQLITE_OK) {
      bool has_source_key = false;
      sqlite3_stmt *pinfo = NULL;
      if (sqlite3_prepare_v2(ldb, "PRAGMA table_info(entry_locations);", -1, &pinfo, NULL) == SQLITE_OK) {
        while (sqlite3_step(pinfo) == SQLITE_ROW) {
          const char *col = (const char *)sqlite3_column_text(pinfo, 1);
          if (col && strcmp(col, "source_key") == 0) has_source_key = true;
        }
        sqlite3_finalize(pinfo);
      }
      out->coordinate_db_available = true;
      char *lrange = build_where_clause("entry_date", start_date, end_date, false);
      char *lsql = sg_sprintf(
        "SELECT entry_date, display_name, %s, address, district, longitude, latitude, coordinate_system "
        "FROM entry_locations %s ORDER BY entry_date;",
        has_source_key ? "source_key" : "display_name", lrange);
      free(lrange);

      sqlite3_stmt *lstmt = NULL;
      if (sqlite3_prepare_v2(ldb, lsql, -1, &lstmt, NULL) == SQLITE_OK) {
        bind_range_params(lstmt, 1, start_date, end_date);
        while (sqlite3_step(lstmt) == SQLITE_ROW) {
          const char *edate = (const char *)sqlite3_column_text(lstmt, 0);
          const char *dname = (const char *)sqlite3_column_text(lstmt, 1);
          const char *skey = (const char *)sqlite3_column_text(lstmt, 2);
          const char *addr = (const char *)sqlite3_column_text(lstmt, 3);
          const char *dist = (const char *)sqlite3_column_text(lstmt, 4);
          double lon = sqlite3_column_double(lstmt, 5);
          double lat = sqlite3_column_double(lstmt, 6);
          const char *csys = (const char *)sqlite3_column_text(lstmt, 7);

          char *norm_skey = sg_normalize_location_key(skey ? skey : "");
          const DocLoc *matched = NULL;
          for (size_t i = 0; i < doc_loc_count; i++) {
            if (strcmp(doc_locs[i].date, edate ? edate : "") == 0) {
              if (strcmp(doc_locs[i].key, norm_skey) == 0) matched = &doc_locs[i];
              break;
            }
          }
          free(norm_skey);
          if (!matched) continue;

          geocoded_entry_count++;
          for (size_t k = 0; k < uniq_loc_count; k++) {
            if (strcmp(counts[k].name, matched->name) == 0) {
              counts[k].geocoded_count++;
              break;
            }
          }

          char *dist_norm = sg_normalize_location_key(dist ? dist : "");
          if (dist_norm[0]) {
            bool dfound = false;
            for (size_t k = 0; k < dist_count; k++) {
              if (strcmp(districts[k].name, dist_norm) == 0) {
                districts[k].entry_count++;
                dfound = true;
                break;
              }
            }
            if (!dfound) {
              districts = sg_realloc_array(districts, dist_count + 1, sizeof(SgDistrictStat));
              districts[dist_count].name = sg_strdup(dist_norm);
              districts[dist_count].entry_count = 1;
              dist_count++;
            }
          }
          free(dist_norm);

          if (!csys || strcmp(csys, "gcj02") != 0
              || !isfinite(lon) || lon < -180.0 || lon > 180.0
              || !isfinite(lat) || lat < -90.0 || lat > 90.0) {
            continue;
          }

          char ident[64];
          snprintf(ident, sizeof(ident), "%.6f,%.6f", lon, lat);
          CoordGroup *grp = NULL;
          for (size_t g = 0; g < cgroup_count; g++) {
            if (strcmp(cgroups[g].identity, ident) == 0) {
              grp = &cgroups[g];
              break;
            }
          }
          if (!grp) {
            cgroups = sg_realloc_array(cgroups, cgroup_count + 1, sizeof(CoordGroup));
            grp = &cgroups[cgroup_count++];
            memset(grp, 0, sizeof(*grp));
            snprintf(grp->identity, sizeof(grp->identity), "%s", ident);
            grp->lon = lon;
            grp->lat = lat;
            sg_string_list_init(&grp->source_names);
            sg_string_list_init(&grp->dates);
          }
          freq_str_add(&grp->canon_names, &grp->canon_count, dname ? dname : "");
          if (!sg_string_list_contains(&grp->source_names, matched->name)) {
            sg_string_list_push(&grp->source_names, matched->name);
          }
          if (addr && addr[0]) freq_str_add(&grp->addresses, &grp->addr_count, addr);
          if (dist && dist[0]) freq_str_add(&grp->districts, &grp->dist_count, dist);
          sg_string_list_push(&grp->dates, edate);
        }
        sqlite3_finalize(lstmt);
      }
      free(lsql);
      sqlite3_close(ldb);
    }
  }

  for (size_t i = 0; i < doc_loc_count; i++) {
    free(doc_locs[i].name);
    free(doc_locs[i].key);
  }
  free(doc_locs);

  int mappable_count = 0;
  if (cgroup_count > 0) {
    out->map_points = sg_calloc(cgroup_count, sizeof(SgLocationMapPoint));
    out->map_point_count = cgroup_count;
    for (size_t g = 0; g < cgroup_count; g++) {
      CoordGroup *cg = &cgroups[g];
      SgLocationMapPoint *mp = &out->map_points[g];
      sg_string_list_sort(&cg->dates, false);
      mp->source_names = cg->source_names;
      if (mp->source_names.count > 1) {
        /* Sort source_names with zh-CN collation */
        for (size_t a = 0; a < mp->source_names.count; a++) {
          for (size_t b = a + 1; b < mp->source_names.count; b++) {
            if (sg_utf8_collate_zh(mp->source_names.items[a], mp->source_names.items[b]) > 0) {
              char *t = mp->source_names.items[a];
              mp->source_names.items[a] = mp->source_names.items[b];
              mp->source_names.items[b] = t;
            }
          }
        }
      }
      const char *fb = mp->source_names.count > 0 ? mp->source_names.items[0] : "日记地点";
      mp->name = most_frequent_str(cg->canon_names, cg->canon_count, fb);
      mp->address = most_frequent_str(cg->addresses, cg->addr_count, "");
      mp->district = most_frequent_str(cg->districts, cg->dist_count, "");
      mp->longitude = cg->lon;
      mp->latitude = cg->lat;
      snprintf(mp->coordinate_system, sizeof(mp->coordinate_system), "%s", "gcj02");
      mp->entry_count = (int)cg->dates.count;
      snprintf(mp->first_date, sizeof(mp->first_date), "%s", cg->dates.items[0]);
      snprintf(mp->last_date, sizeof(mp->last_date), "%s", cg->dates.items[cg->dates.count - 1]);
      mappable_count += mp->entry_count;

      freq_str_free(cg->canon_names, cg->canon_count);
      freq_str_free(cg->addresses, cg->addr_count);
      freq_str_free(cg->districts, cg->dist_count);
      sg_string_list_free(&cg->dates);
    }
    free(cgroups);
    if (out->map_point_count > 1) {
      qsort(out->map_points, out->map_point_count, sizeof(SgLocationMapPoint), cmp_map_points);
    }
  }

  if (uniq_loc_count > 1) qsort(counts, uniq_loc_count, sizeof(LocRankTmp), cmp_loc_rank);
  size_t top_limit = uniq_loc_count < 16 ? uniq_loc_count : 16;
  if (top_limit > 0) {
    out->top_locations = sg_calloc(top_limit, sizeof(SgLocationStat));
    out->top_location_count = top_limit;
    for (size_t i = 0; i < top_limit; i++) {
      out->top_locations[i].name = counts[i].name;
      out->top_locations[i].entry_count = counts[i].entry_count;
      out->top_locations[i].geocoded_entry_count = counts[i].geocoded_count;
    }
  }
  for (size_t i = top_limit; i < uniq_loc_count; i++) free(counts[i].name);
  free(counts);

  if (dist_count > 1) qsort(districts, dist_count, sizeof(SgDistrictStat), cmp_dist_rank);
  size_t dist_limit = dist_count < 12 ? dist_count : 12;
  if (dist_limit > 0) {
    out->districts = sg_calloc(dist_limit, sizeof(SgDistrictStat));
    out->district_count = dist_limit;
    for (size_t i = 0; i < dist_limit; i++) out->districts[i] = districts[i];
  }
  for (size_t i = dist_limit; i < dist_count; i++) free(districts[i].name);
  free(districts);

  int loc_entry_count = (int)doc_loc_count;
  out->location_entry_count = loc_entry_count;
  out->unique_location_count = (int)uniq_loc_count;
  out->geocoded_entry_count = geocoded_entry_count;
  out->unresolved_entry_count = loc_entry_count > geocoded_entry_count
    ? loc_entry_count - geocoded_entry_count : 0;
  out->mappable_entry_count = mappable_count;
  out->unique_coordinate_count = (int)out->map_point_count;
  out->unique_district_count = (int)dist_count;
  out->coverage_rate = entry_count ? sg_round_digits((double)loc_entry_count / (double)entry_count, 3) : 0.0;
  out->geocoded_rate = loc_entry_count ? sg_round_digits((double)geocoded_entry_count / (double)loc_entry_count, 3) : 0.0;
}

bool sg_analysis_store_insights(SgAnalysisStore *store, const char *start_date,
                                const char *end_date, int term_limit,
                                SgAnalysisInsights *out, SgError *err) {
  memset(out, 0, sizeof(*out));
  if (!validate_date_range(start_date, end_date, err)) return false;
  if (!sg_analysis_store_open(store, err)) return false;

  snprintf(out->analyzer_version, sizeof(out->analyzer_version), "%s", SG_ANALYZER_VERSION);
  out->database_path = sg_strdup(store->db_path);
  out->schema_version = SG_ANALYSIS_SCHEMA_VERSION;
  out->requested_start = (start_date && start_date[0]) ? sg_strdup(start_date) : NULL;
  out->requested_end = (end_date && end_date[0]) ? sg_strdup(end_date) : NULL;

  char *range_sql = build_where_clause("date", start_date, end_date, false);
  char *sum_sql = sg_sprintf(
    "SELECT COUNT(*), COALESCE(SUM(character_count), 0), COALESCE(SUM(word_count), 0), "
    "COALESCE(SUM(paragraph_count), 0), COALESCE(SUM(sentence_count), 0), MIN(date), MAX(date) "
    "FROM documents %s;", range_sql);

  sqlite3_stmt *sstmt = NULL;
  if (sqlite3_prepare_v2(store->db, sum_sql, -1, &sstmt, NULL) != SQLITE_OK) {
    free(sum_sql);
    free(range_sql);
    sg_error_set(err, EIO, sqlite3_errmsg(store->db));
    return false;
  }
  free(sum_sql);
  bind_range_params(sstmt, 1, start_date, end_date);
  if (sqlite3_step(sstmt) == SQLITE_ROW) {
    out->entry_count = sqlite3_column_int(sstmt, 0);
    out->active_days = out->entry_count;
    out->character_count = sqlite3_column_int(sstmt, 1);
    out->word_count = sqlite3_column_int(sstmt, 2);
    out->paragraph_count = sqlite3_column_int(sstmt, 3);
    out->sentence_count = sqlite3_column_int(sstmt, 4);
    const char *fd = (const char *)sqlite3_column_text(sstmt, 5);
    const char *ld = (const char *)sqlite3_column_text(sstmt, 6);
    if (fd && fd[0]) out->first_date = sg_strdup(fd);
    if (ld && ld[0]) out->last_date = sg_strdup(ld);
  }
  sqlite3_finalize(sstmt);

  const char *cal_s = (start_date && start_date[0]) ? start_date : out->first_date;
  const char *cal_e = (end_date && end_date[0]) ? end_date : out->last_date;
  if (cal_s && cal_e) {
    out->calendar_days = (int)(date_day_number(cal_e) - date_day_number(cal_s) + 1);
  }
  out->coverage_rate = out->calendar_days
    ? sg_round_digits((double)out->entry_count / (double)out->calendar_days, 3) : 0.0;
  out->average_words_per_entry = out->entry_count
    ? (int)llround((double)out->word_count / (double)out->entry_count) : 0;

  for (int i = 0; i < 7; i++) {
    out->weekdays[i].index = i;
  }

  /* Dates for streaks & weekdays */
  char *dsql = sg_sprintf("SELECT date, word_count FROM documents %s ORDER BY date;", range_sql);
  free(range_sql);
  sqlite3_stmt *dstmt = NULL;
  SgStringList date_list;
  sg_string_list_init(&date_list);
  if (sqlite3_prepare_v2(store->db, dsql, -1, &dstmt, NULL) == SQLITE_OK) {
    bind_range_params(dstmt, 1, start_date, end_date);
    while (sqlite3_step(dstmt) == SQLITE_ROW) {
      const char *d = (const char *)sqlite3_column_text(dstmt, 0);
      int wc = sqlite3_column_int(dstmt, 1);
      if (d && sg_is_valid_diary_date(d)) {
        sg_string_list_push(&date_list, d);
        int wd = sg_weekday_monday_first(atoi(d), atoi(d + 5), atoi(d + 8));
        out->weekdays[wd].entry_count++;
        out->weekdays[wd].word_count += wc;
      }
    }
    sqlite3_finalize(dstmt);
  }
  free(dsql);

  if (date_list.count > 0) {
    int longest = 1, running = 1;
    for (size_t i = 1; i < date_list.count; i++) {
      if (date_day_number(date_list.items[i]) - date_day_number(date_list.items[i - 1]) == 1) {
        running++;
      } else {
        running = 1;
      }
      if (running > longest) longest = running;
    }
    char today[11];
    sg_today_local_date(today);
    int64_t dist = date_day_number(today) - date_day_number(date_list.items[date_list.count - 1]);
    int current = (dist >= 0 && dist <= 1) ? 1 : 0;
    for (size_t i = date_list.count - 1; current && i > 0; i--) {
      if (date_day_number(date_list.items[i]) - date_day_number(date_list.items[i - 1]) != 1) break;
      current++;
    }
    out->longest_streak = longest;
    out->current_streak = current;
  }
  sg_string_list_free(&date_list);

  /* Monthly stats */
  char *mrange = build_where_clause("date", start_date, end_date, false);
  char *msql = sg_sprintf(
    "SELECT substr(date, 1, 7) AS month, COUNT(*), SUM(character_count), SUM(word_count) "
    "FROM documents %s GROUP BY month ORDER BY month;", mrange);
  free(mrange);
  sqlite3_stmt *mstmt = NULL;
  if (sqlite3_prepare_v2(store->db, msql, -1, &mstmt, NULL) == SQLITE_OK) {
    bind_range_params(mstmt, 1, start_date, end_date);
    size_t mcap = 0;
    while (sqlite3_step(mstmt) == SQLITE_ROW) {
      if (out->monthly_count == mcap) {
        mcap = mcap ? mcap * 2 : 12;
        out->monthly = sg_realloc_array(out->monthly, mcap, sizeof(SgMonthlyStat));
      }
      const char *m = (const char *)sqlite3_column_text(mstmt, 0);
      SgMonthlyStat *ms = &out->monthly[out->monthly_count++];
      snprintf(ms->month, sizeof(ms->month), "%s", m ? m : "");
      ms->entry_count = sqlite3_column_int(mstmt, 1);
      ms->character_count = sqlite3_column_int(mstmt, 2);
      ms->word_count = sqlite3_column_int(mstmt, 3);
    }
    sqlite3_finalize(mstmt);
  }
  free(msql);

  /* Top terms */
  int safe_limit = term_limit > 0 ? term_limit : 40;
  if (safe_limit < 10) safe_limit = 10;
  if (safe_limit > 100) safe_limit = 100;

  char *trange = build_where_clause("terms.date", start_date, end_date, false);
  char *tsql = sg_sprintf(
    "SELECT term, SUM(count) AS count, COUNT(*) AS documentCount "
    "FROM terms %s GROUP BY term "
    "HAVING length(term) > 1 OR SUM(count) >= 3 OR COUNT(*) >= 2 "
    "ORDER BY count DESC, documentCount DESC, term ASC LIMIT ?;", trange);
  free(trange);

  sqlite3_stmt *tstmt = NULL;
  if (sqlite3_prepare_v2(store->db, tsql, -1, &tstmt, NULL) == SQLITE_OK) {
    int next_idx = bind_range_params(tstmt, 1, start_date, end_date);
    sqlite3_bind_int(tstmt, next_idx, safe_limit);
    size_t tcap = 0;
    while (sqlite3_step(tstmt) == SQLITE_ROW) {
      if (out->top_term_count == tcap) {
        tcap = tcap ? tcap * 2 : 16;
        out->top_terms = sg_realloc_array(out->top_terms, tcap, sizeof(SgTopTerm));
      }
      const char *term = (const char *)sqlite3_column_text(tstmt, 0);
      SgTopTerm *tt = &out->top_terms[out->top_term_count++];
      tt->term = sg_strdup(term ? term : "");
      tt->count = sqlite3_column_int(tstmt, 1);
      tt->document_count = sqlite3_column_int(tstmt, 2);
      tt->document_ratio = out->entry_count
        ? sg_round_digits((double)tt->document_count / (double)out->entry_count, 3) : 0.0;
    }
    sqlite3_finalize(tstmt);
  }
  free(tsql);

  compute_associations(store->db, start_date, end_date, out->entry_count,
                       out->top_terms, out->top_term_count,
                       &out->associations, &out->association_count);

  compute_location_insights(store->db, store->diary_root, start_date, end_date,
                            out->entry_count, &out->locations);

  sqlite3_stmt *cnt = NULL;
  if (sqlite3_prepare_v2(store->db, "SELECT COUNT(*) FROM documents;", -1, &cnt, NULL) == SQLITE_OK) {
    if (sqlite3_step(cnt) == SQLITE_ROW) out->indexed_entries = sqlite3_column_int(cnt, 0);
    sqlite3_finalize(cnt);
  }
  sqlite3_stmt *syn = NULL;
  if (sqlite3_prepare_v2(store->db, "SELECT value FROM metadata WHERE key = 'last_synchronized_at';",
      -1, &syn, NULL) == SQLITE_OK) {
    if (sqlite3_step(syn) == SQLITE_ROW) {
      const char *s = (const char *)sqlite3_column_text(syn, 0);
      if (s && s[0]) out->synchronized_at = sg_strdup(s);
    }
    sqlite3_finalize(syn);
  }
  return true;
}

void sg_analysis_insights_free(SgAnalysisInsights *insights) {
  if (!insights) return;
  free(insights->database_path);
  free(insights->synchronized_at);
  free(insights->requested_start);
  free(insights->requested_end);
  free(insights->first_date);
  free(insights->last_date);
  free(insights->monthly);
  for (size_t i = 0; i < insights->top_term_count; i++) free(insights->top_terms[i].term);
  free(insights->top_terms);
  for (size_t i = 0; i < insights->association_count; i++) {
    free(insights->associations[i].left);
    free(insights->associations[i].right);
  }
  free(insights->associations);

  for (size_t i = 0; i < insights->locations.top_location_count; i++) {
    free(insights->locations.top_locations[i].name);
  }
  free(insights->locations.top_locations);
  for (size_t i = 0; i < insights->locations.district_count; i++) {
    free(insights->locations.districts[i].name);
  }
  free(insights->locations.districts);
  for (size_t i = 0; i < insights->locations.map_point_count; i++) {
    free(insights->locations.map_points[i].name);
    sg_string_list_free(&insights->locations.map_points[i].source_names);
    free(insights->locations.map_points[i].address);
    free(insights->locations.map_points[i].district);
  }
  free(insights->locations.map_points);
  free(insights->locations.coordinate_db_path);
  memset(insights, 0, sizeof(*insights));
}

void sg_build_analysis_highlights(const SgAnalysisInsights *insights, SgStringList *out_lines) {
  sg_string_list_init(out_lines);
  if (!insights) return;
  if (insights->entry_count > 0) {
    sg_string_list_push_take(out_lines,
      sg_sprintf("所选范围包含 %d 个记录日，共 %d 个分词。",
                 insights->entry_count, insights->word_count));
    sg_string_list_push_take(out_lines,
      sg_sprintf("平均每个记录日 %d 词，最长连续记录 %d 天。",
                 insights->average_words_per_entry, insights->longest_streak));
  }
  if (insights->monthly_count > 0) {
    size_t best = 0;
    for (size_t i = 1; i < insights->monthly_count; i++) {
      if (insights->monthly[i].word_count > insights->monthly[best].word_count) best = i;
    }
    const char *m = insights->monthly[best].month;
    if (strlen(m) == 7) {
      sg_string_list_push_take(out_lines,
        sg_sprintf("%.4s年%d月的正文词数最高，为 %d。",
                   m, atoi(m + 5), insights->monthly[best].word_count));
    }
  }
  if (insights->top_term_count > 0) {
    const SgTopTerm *t = &insights->top_terms[0];
    sg_string_list_push_take(out_lines,
      sg_sprintf("高频实词“%s”出现 %d 次，分布在 %d 个记录日。",
                 t->term, t->count, t->document_count));
  }
  if (insights->association_count > 0) {
    const SgTermAssociation *p = &insights->associations[0];
    sg_string_list_push_take(out_lines,
      sg_sprintf("“%s”与“%s”共同出现 %d 天；这表示文本关联，不代表因果关系。",
                 p->left, p->right, p->support_days));
  }
  if (insights->locations.location_entry_count > 0) {
    int cov = (int)llround(insights->locations.coverage_rate * 100.0);
    if (insights->locations.top_location_count > 0) {
      sg_string_list_push_take(out_lines,
        sg_sprintf("%d 个记录日填写了地点，覆盖率 %d%%；最常记录“%s”，共 %d 天。",
                   insights->locations.location_entry_count, cov,
                   insights->locations.top_locations[0].name,
                   insights->locations.top_locations[0].entry_count));
    } else {
      sg_string_list_push_take(out_lines,
        sg_sprintf("%d 个记录日填写了地点，覆盖率 %d%%；",
                   insights->locations.location_entry_count, cov));
    }
    if (insights->locations.geocoded_entry_count > 0) {
      sg_string_list_push_take(out_lines,
        sg_sprintf("%d 个地点记录已确认坐标，分布在 %d 个行政区。",
                   insights->locations.geocoded_entry_count,
                   insights->locations.unique_district_count));
    }
  }
}
