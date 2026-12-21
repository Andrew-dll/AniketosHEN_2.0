#include "table/table.hpp"

#include <cerrno>
#include <cctype>
#include <charconv>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace memdbg {
namespace {

constexpr char kHexDigits[] = "0123456789ABCDEF";

bool is_signed_type(ValueType type) {
  return type == ValueType::I8 || type == ValueType::I16 || type == ValueType::I32 ||
         type == ValueType::I64;
}

uint64_t read_unsigned(const uint8_t *data, size_t size) {
  uint64_t value = 0;
  std::memcpy(&value, data, size);
  return value;
}

int64_t sign_extend(uint64_t value, size_t size) {
  const unsigned shift = 64 - 8 * static_cast<unsigned>(size);
  return static_cast<int64_t>(value << shift) >> shift;
}

template <typename T> T read_scalar(const uint8_t *data) {
  T value;
  std::memcpy(&value, data, sizeof(value));
  return value;
}

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

bool parse_integer(std::string_view text, bool with_sign, size_t size, uint64_t &out) {
  bool negative = false;
  if (!text.empty() && (text[0] == '-' || text[0] == '+')) {
    negative = text[0] == '-';
    text.remove_prefix(1);
  }
  int base = 10;
  if (text.size() > 2 && text[0] == '0' && (text[1] == 'x' || text[1] == 'X')) {
    base = 16;
    text.remove_prefix(2);
  }
  uint64_t magnitude = 0;
  const char *end = text.data() + text.size();
  const auto result = std::from_chars(text.data(), end, magnitude, base);
  if (result.ec != std::errc() || result.ptr != end) return false;
  const uint64_t all = size == 8 ? ~0ull : (1ull << (8 * size)) - 1;
  const uint64_t top = 1ull << (8 * size - 1);
  const uint64_t limit =
      negative ? (with_sign ? top : 0) : (with_sign && base == 10 ? top - 1 : all);
  if (magnitude > limit) return false;
  out = negative ? 0 - magnitude : magnitude;
  return true;
}

bool parse_float(std::string_view text, double &out) {
  const std::string copy(text);
  if (copy.empty() || copy.size() > 64) return false;
  if (std::isspace(static_cast<unsigned char>(copy.front()))) return false;
  errno = 0;
  char *end = nullptr;
  const double value = std::strtod(copy.c_str(), &end);
  if (end != copy.c_str() + copy.size()) return false;
  if (std::isinf(value) && errno == ERANGE) return false;
  out = value;
  return true;
}

std::string format_float(double value, int precision, int max_precision, bool as_float) {
  char buffer[48];
  for (;; precision++) {
    std::snprintf(buffer, sizeof(buffer), "%.*g", precision, value);
    if (precision >= max_precision) break;
    const double parsed = std::strtod(buffer, nullptr);
    if (as_float ? static_cast<float>(parsed) == static_cast<float>(value) : parsed == value)
      break;
  }
  return buffer;
}

bool next_code_point(std::string_view text, size_t &at, uint32_t &out) {
  const auto byte = [&](size_t i) { return static_cast<uint8_t>(text[i]); };
  const uint8_t lead = byte(at);
  const size_t count =
      lead < 0x80 ? 1 : (lead >> 5) == 6 ? 2 : (lead >> 4) == 14 ? 3 : (lead >> 3) == 30 ? 4 : 0;
  if (!count || at + count > text.size()) return false;
  uint32_t value = count == 1 ? lead : lead & (0x3f >> (count - 1));
  for (size_t i = 1; i < count; i++) {
    if ((byte(at + i) & 0xc0) != 0x80) return false;
    value = (value << 6) | (byte(at + i) & 0x3f);
  }
  static constexpr uint32_t kSmallest[] = {0, 0, 0x80, 0x800, 0x10000};
  if (value < kSmallest[count] || value > 0x10ffff || (value >= 0xd800 && value <= 0xdfff))
    return false;
  at += count;
  out = value;
  return true;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

}

bool table_valid_utf8(std::string_view text) {
  uint32_t code_point = 0;
  for (size_t at = 0; at < text.size();) {
    if (!next_code_point(text, at, code_point)) return false;
  }
  return true;
}

void table_append_utf8(std::string &out, uint32_t cp) {
  if (cp < 0x80) {
    out += static_cast<char>(cp);
  } else if (cp < 0x800) {
    out += static_cast<char>(0xc0 | (cp >> 6));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  } else if (cp < 0x10000) {
    out += static_cast<char>(0xe0 | (cp >> 12));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  } else {
    out += static_cast<char>(0xf0 | (cp >> 18));
    out += static_cast<char>(0x80 | ((cp >> 12) & 0x3f));
    out += static_cast<char>(0x80 | ((cp >> 6) & 0x3f));
    out += static_cast<char>(0x80 | (cp & 0x3f));
  }
}

bool table_parse_value(ValueType type, size_t length, std::string_view text,
                       std::vector<uint8_t> &out) {
  out.clear();
  const size_t size = value_size(type);
  if (type == ValueType::F32 || type == ValueType::F64) {
    double value = 0;
    if (!parse_float(trim(text), value)) return false;
    if (type == ValueType::F64) {
      out.resize(size);
      std::memcpy(out.data(), &value, sizeof(value));
      return true;
    }
    const float narrow = static_cast<float>(value);
    if (std::isfinite(value) && !std::isfinite(narrow)) return false;
    out.resize(size);
    std::memcpy(out.data(), &narrow, sizeof(narrow));
    return true;
  }
  if (size) {
    uint64_t value = 0;
    if (!parse_integer(trim(text), is_signed_type(type), size, value)) return false;
    out.resize(size);
    std::memcpy(out.data(), &value, size);
    return true;
  }
  if (length == 0 || length > kTableMaxValueLength) return false;
  if (type == ValueType::Bytes) {
    int high = -1;
    for (char c : text) {
      if (c == ' ' || c == '\t' || c == ',') {
        if (high >= 0) return false;
        continue;
      }
      const int digit = hex_value(c);
      if (digit < 0) return false;
      if (high < 0) {
        high = digit;
      } else {
        out.push_back(static_cast<uint8_t>(high << 4 | digit));
        high = -1;
      }
    }
    return high < 0 && out.size() == length;
  }
  if (type == ValueType::Utf8) {
    if (text.size() > length || !table_valid_utf8(text)) return false;
    out.assign(text.begin(), text.end());
    out.resize(length, 0);
    return true;
  }
  if (length % 2) return false;
  const auto append_unit = [&](uint32_t unit) {
    out.push_back(static_cast<uint8_t>(unit));
    out.push_back(static_cast<uint8_t>(unit >> 8));
  };
  uint32_t code_point = 0;
  for (size_t at = 0; at < text.size();) {
    if (!next_code_point(text, at, code_point)) return false;
    if (code_point >= 0x10000) {
      append_unit(0xd800 + ((code_point - 0x10000) >> 10));
      append_unit(0xdc00 + ((code_point - 0x10000) & 0x3ff));
    } else {
      append_unit(code_point);
    }
  }
  if (out.size() > length) return false;
  out.resize(length, 0);
  return true;
}

std::string table_format_value(ValueType type, const uint8_t *data, size_t size) {
  switch (type) {
  case ValueType::F32:
    return format_float(read_scalar<float>(data), 6, 9, true);
  case ValueType::F64:
    return format_float(read_scalar<double>(data), 15, 17, false);
  case ValueType::Bytes: {
    std::string out;
    out.reserve(size * 3);
    for (size_t i = 0; i < size; i++) {
      if (i) out += ' ';
      const uint8_t byte = data[i];
      out += kHexDigits[byte >> 4];
      out += kHexDigits[byte & 0x0f];
    }
    return out;
  }
  case ValueType::Utf8: {
    const std::string_view text(reinterpret_cast<const char *>(data),
                                strnlen(reinterpret_cast<const char *>(data), size));
    std::string out;
    for (size_t at = 0; at < text.size();) {
      uint32_t code_point = 0;
      const size_t start = at;
      if (next_code_point(text, at, code_point)) {
        out.append(text.substr(start, at - start));
      } else {
        out += '?';
        at++;
      }
    }
    return out;
  }
  case ValueType::Utf16: {
    std::string out;
    for (size_t i = 0; i + 1 < size; i += 2) {
      uint32_t code_point = read_scalar<uint16_t>(data + i);
      if (!code_point) break;
      if (code_point >= 0xd800 && code_point <= 0xdfff) {
        const uint32_t low = i + 3 < size ? read_scalar<uint16_t>(data + i + 2) : 0;
        if (code_point < 0xdc00 && low >= 0xdc00 && low <= 0xdfff) {
          code_point = 0x10000 + ((code_point - 0xd800) << 10) + (low - 0xdc00);
          i += 2;
        } else {
          code_point = 0xfffd;
        }
      }
      table_append_utf8(out, code_point);
    }
    return out;
  }
  default:
    break;
  }
  const size_t integer_size = value_size(type);
  const uint64_t raw = read_unsigned(data, integer_size);
  return is_signed_type(type) ? std::to_string(sign_extend(raw, integer_size))
                              : std::to_string(raw);
}

int table_compare_values(ValueType type, const uint8_t *a, const uint8_t *b) {
  const auto order = [](auto x, auto y) { return x < y ? -1 : x > y ? 1 : 0; };
  if (type == ValueType::F32) return order(read_scalar<float>(a), read_scalar<float>(b));
  if (type == ValueType::F64) return order(read_scalar<double>(a), read_scalar<double>(b));
  const size_t size = value_size(type);
  if (!size) return 0;
  if (is_signed_type(type)) {
    return order(sign_extend(read_unsigned(a, size), size),
                 sign_extend(read_unsigned(b, size), size));
  }
  return order(read_unsigned(a, size), read_unsigned(b, size));
}

}
