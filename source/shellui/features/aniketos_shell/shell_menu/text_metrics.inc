uint32_t next_utf8_character(const unsigned char *&cursor) {
  const uint32_t lead = *cursor++;
  if (lead < 0x80u)
    return lead;

  int continuation_count = 0;
  uint32_t code_point = 0;
  uint32_t minimum = 0;
  if (lead >= 0xc2u && lead <= 0xdfu) {
    continuation_count = 1;
    code_point = lead & 0x1fu;
    minimum = 0x80u;
  } else if (lead >= 0xe0u && lead <= 0xefu) {
    continuation_count = 2;
    code_point = lead & 0x0fu;
    minimum = 0x800u;
  } else if (lead >= 0xf0u && lead <= 0xf4u) {
    continuation_count = 3;
    code_point = lead & 0x07u;
    minimum = 0x10000u;
  } else {
    return lead;
  }

  for (int i = 0; i < continuation_count; ++i) {
    const unsigned char byte = cursor[i];
    if ((byte & 0xc0u) != 0x80u)
      return lead;
    code_point = (code_point << 6u) | (byte & 0x3fu);
  }
  if (code_point < minimum || code_point > 0x10ffffu ||
      (code_point >= 0xd800u && code_point <= 0xdfffu))
    return lead;
  cursor += continuation_count;
  return code_point;
}

float character_advance(uint32_t character) {
  const bool combining =
      (character >= 0x0300u && character <= 0x036fu) ||
      (character >= 0x1ab0u && character <= 0x1affu) ||
      (character >= 0x1dc0u && character <= 0x1dffu) ||
      (character >= 0x20d0u && character <= 0x20ffu) ||
      (character >= 0xfe20u && character <= 0xfe2fu);
  if (combining)
    return 0.0f;
  const bool full_width =
      (character >= 0x1100u && character <= 0x115fu) ||
      (character >= 0x2e80u && character <= 0xa4cfu) ||
      (character >= 0xac00u && character <= 0xd7a3u) ||
      (character >= 0xf900u && character <= 0xfaffu) ||
      (character >= 0xfe10u && character <= 0xfe6fu) ||
      (character >= 0xff01u && character <= 0xff60u) ||
      (character >= 0xffe0u && character <= 0xffe6u) ||
      (character >= 0x1f300u && character <= 0x1faffu) ||
      (character >= 0x20000u && character <= 0x3fffdu);
  if (full_width)
    return 1.0f;
  if (character == ' ')
    return 0.30f;
  if (character < 0x80u &&
      std::strchr("ilI.,:;'!|", static_cast<int>(character)))
    return 0.29f;
  if (character < 0x80u && std::strchr("MW@", static_cast<int>(character)))
    return 0.88f;
  if (character < 0x80u && std::strchr("mw", static_cast<int>(character)))
    return 0.76f;
  if (character >= 'A' && character <= 'Z')
    return 0.64f;
  if (character >= '0' && character <= '9')
    return 0.56f;
  if (character == 0x2605u)
    return 0.72f;
  return 0.52f;
}

float approximate_text_width(const char *text, float font_size) {
  if (!text)
    return 0.0f;
  float em = 0.0f;
  const auto *cursor = reinterpret_cast<const unsigned char *>(text);
  while (*cursor)
    em += character_advance(next_utf8_character(cursor));
  return em * font_size;
}
