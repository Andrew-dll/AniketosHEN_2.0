#pragma once

#include <cstddef>

namespace ClockText {

enum class Separators { Colon, ColonOrDot, ClockLabel };

struct Time {
  int hour = 0;
  int minute = 0;
  int hour_digits = 0;
  bool twelve_hour = false;
};

namespace detail {

inline constexpr std::size_t kMinLength = 4;
inline constexpr std::size_t kMaxLength = 48;
inline constexpr std::size_t kMaxBefore = 12;
inline constexpr std::size_t kMaxAfter = 32;

inline bool IsDigit(unsigned char ch) { return ch >= '0' && ch <= '9'; }

inline std::size_t BlankLength(const unsigned char *p) {
  if (p[0] == ' ' || p[0] == '\t')
    return 1;
  if (p[0] == 0xC2 && p[1] == 0xA0)
    return 2;
  if (p[0] == 0xE2 && p[1] == 0x80 &&
      (p[2] == 0x8E || p[2] == 0x8F || (p[2] >= 0xAA && p[2] <= 0xAF)))
    return 3;
  if (p[0] == 0xE2 && p[1] == 0x81 && p[2] >= 0xA6 && p[2] <= 0xA9)
    return 3;
  return 0;
}

inline bool IsMarker(const unsigned char *begin, const unsigned char *end,
                     bool *hasLetters) {
  *hasLetters = false;
  for (const unsigned char *p = begin; p < end;) {
    if (IsDigit(*p) || *p == ':' || *p == '\n' || *p == '\r')
      return false;
    if (const std::size_t blank = BlankLength(p)) {
      p += blank;
      continue;
    }
    *hasLetters = true;
    ++p;
  }
  return true;
}

inline bool IsFinnishMarker(const unsigned char *p, const unsigned char *end) {
  std::size_t blank = 0;
  std::size_t blankCount = 0;
  while (p < end && (blank = BlankLength(p)) != 0) {
    p += blank;
    ++blankCount;
  }
  if (blankCount == 0 || end - p < 2 ||
      (p[0] != 'A' && p[0] != 'P') || p[1] != 'M')
    return false;
  p += 2;
  while (p < end) {
    blank = BlankLength(p);
    if (blank == 0)
      return false;
    p += blank;
  }
  return true;
}

inline bool IsSeparator(unsigned char ch, Separators separators) {
  return ch == ':' || (ch == '.' && separators != Separators::Colon);
}

inline bool ParseTwoDigits(const unsigned char *p, int *value) {
  if (!IsDigit(p[0]) || !IsDigit(p[1]))
    return false;
  *value = (p[0] - '0') * 10 + (p[1] - '0');
  return true;
}

}

inline bool Parse(const char *text, Time *out = nullptr,
                  Separators separators = Separators::Colon) {
  if (!text)
    return false;
  const auto *s = reinterpret_cast<const unsigned char *>(text);
  std::size_t length = 0;
  while (length <= detail::kMaxLength && s[length])
    ++length;
  if (length < detail::kMinLength || length > detail::kMaxLength)
    return false;
  const unsigned char *const end = s + length;

  const unsigned char *start = s;
  while (start < end && !detail::IsDigit(*start))
    ++start;
  if (start == end)
    return false;

  const unsigned char *p = start;
  Time time;
  time.hour = *p++ - '0';
  time.hour_digits = 1;
  if (p < end && detail::IsDigit(*p)) {
    time.hour = time.hour * 10 + (*p++ - '0');
    time.hour_digits = 2;
  }
  if (p >= end || !detail::IsSeparator(*p, separators))
    return false;
  const unsigned char separator = *p++;
  if (end - p < 2 || !detail::ParseTwoDigits(p, &time.minute))
    return false;
  p += 2;
  if (time.hour > 23 || time.minute > 59)
    return false;

  if (separators == Separators::ClockLabel && p < end && *p == separator) {
    int second = 0;
    if (end - p < 3 || !detail::ParseTwoDigits(p + 1, &second) ||
        second > 59)
      return false;
    p += 3;
  }

  if (static_cast<std::size_t>(start - s) > detail::kMaxBefore ||
      static_cast<std::size_t>(end - p) > detail::kMaxAfter)
    return false;
  bool hasBefore = false;
  bool hasAfter = false;
  if (!detail::IsMarker(s, start, &hasBefore) ||
      !detail::IsMarker(p, end, &hasAfter) || (hasBefore && hasAfter))
    return false;
  if (separator == '.' &&
      (hasBefore || (hasAfter && !detail::IsFinnishMarker(p, end))))
    return false;
  const bool twelveHour = hasBefore || hasAfter;
  if (twelveHour && (time.hour == 0 || time.hour > 12))
    return false;
  time.twelve_hour = twelveHour;
  if (out)
    *out = time;
  return true;
}

inline bool ShowsTimeOfDay(const Time &time, int hour24, int minute) {
  const int cycleMinutes = time.twelve_hour ? 720 : 1440;
  const int shownHour = time.twelve_hour ? time.hour % 12 : time.hour;
  const int currentHour = time.twelve_hour ? hour24 % 12 : hour24;
  const int shown = shownHour * 60 + time.minute;
  const int current = currentHour * 60 + minute;
  const int diff = (shown - current + cycleMinutes) % cycleMinutes;
  return diff <= 1 || diff == cycleMinutes - 1;
}

}
