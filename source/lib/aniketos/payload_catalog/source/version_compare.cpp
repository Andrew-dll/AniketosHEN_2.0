#include <aniketos/version_compare.h>

#include <stddef.h>
#include <string.h>

namespace {

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_alpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z');
}

char to_lower(char c) { return c >= 'A' && c <= 'Z' ? c - 'A' + 'a' : c; }

struct Token {
  const char *start;
  size_t length;
  bool numeric;
};

const char *skip_prefix(const char *text) {
  if (!text)
    return "";
  while (*text == ' ' || (*text >= '\t' && *text <= '\r'))
    ++text;
  return *text == 'v' || *text == 'V' ? text + 1 : text;
}

bool next_token(const char **cursor, Token *token) {
  const char *p = *cursor;
  while (*p && !is_digit(*p) && !is_alpha(*p))
    ++p;
  if (!*p)
    return false;
  token->start = p;
  token->numeric = is_digit(*p);
  while (*p && (token->numeric ? is_digit(*p) : is_alpha(*p)))
    ++p;
  token->length = static_cast<size_t>(p - token->start);
  *cursor = p;
  return true;
}

int compare_numeric(Token a, Token b) {
  while (a.length && *a.start == '0') {
    ++a.start;
    --a.length;
  }
  while (b.length && *b.start == '0') {
    ++b.start;
    --b.length;
  }
  if (a.length != b.length)
    return a.length < b.length ? -1 : 1;
  const int cmp = memcmp(a.start, b.start, a.length);
  return cmp < 0 ? -1 : cmp > 0 ? 1 : 0;
}

int compare_alpha(Token a, Token b) {
  const size_t count = a.length < b.length ? a.length : b.length;
  for (size_t i = 0; i < count; ++i) {
    const char ca = to_lower(a.start[i]);
    const char cb = to_lower(b.start[i]);
    if (ca != cb)
      return ca < cb ? -1 : 1;
  }
  return a.length == b.length ? 0 : a.length < b.length ? -1 : 1;
}

int compare_tokens(const Token &a, const Token &b) {
  if (a.numeric != b.numeric)
    return a.numeric ? 1 : -1;
  return a.numeric ? compare_numeric(a, b) : compare_alpha(a, b);
}

}

extern "C" int aniketos_version_compare(const char *first, const char *second) {
  const char *a = skip_prefix(first);
  const char *b = skip_prefix(second);
  for (;;) {
    Token ta, tb;
    const bool have_a = next_token(&a, &ta);
    const bool have_b = next_token(&b, &tb);
    if (!have_a && !have_b)
      return 0;
    if (!have_a || !have_b) {
      const bool remaining_numeric = have_a ? ta.numeric : tb.numeric;
      return have_a == remaining_numeric ? 1 : -1;
    }
    const int cmp = compare_tokens(ta, tb);
    if (cmp != 0)
      return cmp;
  }
}
