#pragma once

#include "monodef.h"

#include <cstdint>

namespace AniketosTheme::MonoText {

inline int32_t Length(const MonoString *text) {
  return text ? text->length : 0;
}

inline bool EqualsAscii(const MonoString *text, const char *ascii) {
  const int32_t length = Length(text);
  int32_t i = 0;
  for (; i < length && ascii[i]; ++i)
    if (text->chars[i] != static_cast<unsigned char>(ascii[i]))
      return false;
  return i == length && !ascii[i];
}

inline bool ContainsAscii(const MonoString *text, const char *ascii) {
  const int32_t length = Length(text);
  for (int32_t start = 0; start < length; ++start) {
    int32_t i = 0;
    while (ascii[i] && start + i < length &&
           text->chars[start + i] == static_cast<unsigned char>(ascii[i]))
      ++i;
    if (!ascii[i])
      return true;
  }
  return false;
}

inline uint64_t Hash(const MonoString *text) {
  const int32_t length = Length(text);
  if (length <= 0)
    return 0;
  uint64_t hash = 14695981039346656037ull;
  for (int32_t i = 0; i < length; ++i)
    hash = (hash ^ text->chars[i]) * 1099511628211ull;
  return hash ? hash : 1;
}

inline bool TimeShape(const MonoString *text) {
  const int32_t length = Length(text);
  for (int32_t i = 0; i + 1 < length; ++i)
    if (text->chars[i] >= '0' && text->chars[i] <= '9' &&
        (text->chars[i + 1] == ':' || text->chars[i + 1] == '.'))
      return true;
  return false;
}

}
