#include "aniketos_shell/rn_scripts/js_string.hpp"

std::string JsString(const std::string &text) {
  static constexpr char kHexDigits[] = "0123456789abcdef";
  const auto append_escape = [](std::string &out, unsigned code_unit) {
    out += "\\u";
    out += kHexDigits[(code_unit >> 12) & 0x0fu];
    out += kHexDigits[(code_unit >> 8) & 0x0fu];
    out += kHexDigits[(code_unit >> 4) & 0x0fu];
    out += kHexDigits[code_unit & 0x0fu];
  };
  std::string out;
  out.reserve(text.size() + 2);
  out += '"';
  for (std::size_t i = 0; i < text.size();) {
    const unsigned char lead = static_cast<unsigned char>(text[i]);
    unsigned code_point = lead;
    std::size_t sequence_length = 1;
    if (lead >= 0xf0 && i + 3 < text.size()) {
      code_point = lead & 0x07u;
      sequence_length = 4;
    } else if (lead >= 0xe0 && i + 2 < text.size()) {
      code_point = lead & 0x0fu;
      sequence_length = 3;
    } else if (lead >= 0xc0 && i + 1 < text.size()) {
      code_point = lead & 0x1fu;
      sequence_length = 2;
    }
    for (std::size_t k = 1; k < sequence_length; ++k)
      code_point = (code_point << 6) |
                   (static_cast<unsigned char>(text[i + k]) & 0x3fu);
    i += sequence_length;
    if (code_point >= 0x10000u) {
      const unsigned surrogate = code_point - 0x10000u;
      append_escape(out, 0xd800u + (surrogate >> 10));
      append_escape(out, 0xdc00u + (surrogate & 0x3ffu));
    } else if (code_point < 0x20u || code_point > 0x7eu ||
               code_point == '"' || code_point == '\\') {
      append_escape(out, code_point);
    } else {
      out += static_cast<char>(code_point);
    }
  }
  out += '"';
  return out;
}
