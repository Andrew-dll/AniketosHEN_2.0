#include "cheats/i_cheat_parser.hpp"

#include <cctype>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>

#include "cheats/cheat_engine_internal.h"

namespace aniketos::cheats {
namespace {

bool is_xml_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

bool is_tag_boundary(char c) {
  return is_xml_space(c) || c == '>' || c == '/';
}

void unescape_xml_value(char *text, size_t size) {
  aniketos_cheat_replace_all(text, size, "\\&quot;", "\"");
  aniketos_cheat_xml_unescape(text);
}

const char *find_tag_end(const char *text, const char *end) {
  char quote = '\0';
  while (text < end) {
    if (quote != '\0') {
      if (*text == quote) {
        quote = '\0';
      }
    } else if (*text == '"' || *text == '\'') {
      quote = *text;
    } else if (*text == '>') {
      return text;
    }
    ++text;
  }
  return end;
}

void read_xml_tag_value(const char *start, const char *end, const char *tag,
                         char *out, size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return;
  }
  out[0] = '\0';
  if (start == nullptr || end == nullptr || start >= end || tag == nullptr) {
    return;
  }
  char open_tag[64];
  char close_tag[64];

  std::snprintf(open_tag, sizeof(open_tag), "<%s>", tag);
  std::snprintf(close_tag, sizeof(close_tag), "</%s>", tag);

  const char *open = std::strstr(start, open_tag);
  if (open == nullptr || open >= end) {
    return;
  }
  open += std::strlen(open_tag);
  const char *close = std::strstr(open, close_tag);
  if (close == nullptr || close >= end) {
    return;
  }

  size_t len = static_cast<size_t>(close - open);
  if (len >= out_size) {
    return;
  }
  std::memcpy(out, open, len);
  out[len] = '\0';
  unescape_xml_value(out, out_size);
}

int find_xml_attr(const char *start, const char *end, const char *tag,
                  const char *attr, char *out, size_t out_size) {
  if (out == nullptr || out_size == 0) {
    return -1;
  }
  out[0] = '\0';
  if (start == nullptr || end == nullptr || start >= end || tag == nullptr ||
      attr == nullptr) {
    return -1;
  }
  char marker[64];
  char attr_marker[64];

  std::snprintf(marker, sizeof(marker), "<%s", tag);
  std::snprintf(attr_marker, sizeof(attr_marker), "%s=\"", attr);
  const size_t marker_len = std::strlen(marker);
  const size_t attr_len = std::strlen(attr_marker);

  const char *node = start;
  while (node < end) {
    node = std::strstr(node, marker);
    if (node == nullptr || node >= end) {
      return -1;
    }
    const char *after = node + marker_len;
    if (after >= end) {
      return -1;
    }
    if (!is_tag_boundary(*after)) {
      node = after;
      continue;
    }
    const char *tag_end = find_tag_end(after, end);
    const char *found = after;
    while (found < tag_end) {
      found = std::strstr(found, attr_marker);
      if (found == nullptr || found >= tag_end ||
          static_cast<size_t>(tag_end - found) < attr_len) {
        return -1;
      }
      if (found > after && is_xml_space(found[-1])) {
        break;
      }
      ++found;
    }
    if (found >= tag_end) {
      return -1;
    }
    const char *val = found + attr_len;
    const size_t avail = static_cast<size_t>(tag_end - val);
    const char *closing =
        static_cast<const char *>(std::memchr(val, '"', avail));
    if (closing == nullptr) {
      return -1;
    }
    size_t len = static_cast<size_t>(closing - val);
    if (len >= out_size) {
      len = out_size - 1;
    }
    std::memcpy(out, val, len);
    out[len] = '\0';
    unescape_xml_value(out, out_size);
    return 0;
  }
  return -1;
}

bool xml_flag_value(const char *text) {
  if (text == nullptr) {
    return false;
  }
  while (is_xml_space(*text)) {
    ++text;
  }
  const char *end = text + std::strlen(text);
  while (end > text && is_xml_space(end[-1])) {
    --end;
  }
  const size_t len = static_cast<size_t>(end - text);
  if (len == 0) {
    return false;
  }
  static const char *const kFalseValues[] = {"0", "false", "no", "off"};
  for (const char *value : kFalseValues) {
    const size_t value_len = std::strlen(value);
    if (len != value_len) {
      continue;
    }
    bool same = true;
    for (size_t i = 0; i < len; ++i) {
      if (std::tolower(static_cast<unsigned char>(text[i])) != value[i]) {
        same = false;
        break;
      }
    }
    if (same) {
      return false;
    }
  }
  return true;
}

void strip_dashes(char *text) {
  char *cursor = text;
  while (*cursor != '\0') {
    if (*cursor == '-') {
      std::memmove(cursor, cursor + 1, std::strlen(cursor));
    } else {
      ++cursor;
    }
  }
}

int parse_xml_mutating(char *xml, aniketos_cheat_file_t &out) {
  aniketos_cheat_file_clear(&out);

  const char *const xml_end = xml + std::strlen(xml);
  char process[128];
  char game_name[128];
  if (find_xml_attr(xml, xml_end, "Trainer", "Process", process,
                    sizeof(process)) < 0 ||
      find_xml_attr(xml, xml_end, "Trainer", "Game", game_name,
                    sizeof(game_name)) < 0) {
    return -1;
  }
  std::snprintf(out.process, sizeof(out.process), "%s", process);
  std::snprintf(out.name, sizeof(out.name), "%s", game_name);

  char author[ANIKETOS_AUTHOR_NAME_LEN];
  if (find_xml_attr(xml, xml_end, "Trainer", "Moder", author,
                    sizeof(author)) == 0 &&
      author[0] != '\0') {
    aniketos_cheat_file_add_author(&out, author);
  }

  bool failed = false;
  const char *cursor = xml;
  while ((cursor = std::strstr(cursor, "<Cheat ")) != nullptr) {
    const char *const cheat_end = std::strstr(cursor, "</Cheat>");
    if (cheat_end == nullptr) {
      break;
    }
    char name[128];
    if (find_xml_attr(cursor, cheat_end, "Cheat", "Text", name, sizeof(name)) <
        0) {
      cursor = cheat_end + 8;
      continue;
    }
    if (aniketos_cheat_file_ensure_cheat(&out) != 0) {
      failed = true;
      break;
    }
    aniketos_cheat_entry_t *entry = &out.cheats[out.cheat_count];
    std::memset(entry, 0, sizeof(*entry));

    char description[256];
    find_xml_attr(cursor, cheat_end, "Cheat", "Description", description,
                  sizeof(description));
    std::snprintf(entry->name, sizeof(entry->name), "%s", name);
    std::snprintf(entry->description, sizeof(entry->description), "%s",
                  description);
    std::snprintf(entry->module_name, sizeof(entry->module_name), "%s",
                  process);

    const char *line_cursor = cursor;
    while ((line_cursor = std::strstr(line_cursor, "<Cheatline>")) != nullptr &&
           line_cursor < cheat_end) {
      const char *const line_end = std::strstr(line_cursor, "</Cheatline>");
      if (line_end == nullptr || line_end > cheat_end) {
        break;
      }

      char offset[64];
      char section[32];
      char on[ANIKETOS_MAX_PATCH_BYTES * 3 + 1];
      char off[ANIKETOS_MAX_PATCH_BYTES * 3 + 1];
      char absolute[32];
      read_xml_tag_value(line_cursor, line_end, "Offset", offset,
                         sizeof(offset));
      read_xml_tag_value(line_cursor, line_end, "Section", section,
                         sizeof(section));
      read_xml_tag_value(line_cursor, line_end, "ValueOn", on, sizeof(on));
      read_xml_tag_value(line_cursor, line_end, "ValueOff", off, sizeof(off));
      read_xml_tag_value(line_cursor, line_end, "Absolute", absolute,
                         sizeof(absolute));

      if (offset[0] == '\0' || on[0] == '\0' || off[0] == '\0') {
        line_cursor = line_end + 12;
        continue;
      }

      aniketos_patch_t candidate {};
      candidate.offset = std::strtoull(offset, nullptr, 16);
      if (section[0] != '\0') {
        char *section_end = nullptr;
        const long section_num = std::strtol(section, &section_end, 10);
        if (section_end != section) {
          while (is_xml_space(*section_end)) {
            ++section_end;
          }
          if (*section_end == '\0' && section_num >= 0 &&
              section_num < MODULE_INFO_MAX_SECTIONS) {
            candidate.section = static_cast<int>(section_num);
          }
        }
      }
      candidate.absolute = xml_flag_value(absolute);

      strip_dashes(on);
      strip_dashes(off);

      if (aniketos_cheat_hex_decode(on, candidate.on, sizeof(candidate.on),
                                    &candidate.on_len) != 0 ||
          aniketos_cheat_hex_decode(off, candidate.off, sizeof(candidate.off),
                                    &candidate.off_len) != 0 ||
          candidate.on_len == 0 || candidate.off_len == 0) {
        line_cursor = line_end + 12;
        continue;
      }
      if (aniketos_cheat_entry_ensure_patch(entry) != 0) {
        failed = true;
        break;
      }
      entry->patches[entry->patch_count] = candidate;
      entry->patch_count++;
      line_cursor = line_end + 12;
    }

    if (entry->patch_count > 0) {
      out.cheat_count++;
    }
    if (failed) {
      break;
    }
    cursor = cheat_end + 8;
  }

  if (failed || out.cheat_count == 0) {
    aniketos_cheat_file_clear(&out);
    return -1;
  }
  return 0;
}

}

int parseXmlBuffer(char *xml, aniketos_cheat_file_t &out) {
  if (xml == nullptr) {
    aniketos_cheat_file_clear(&out);
    return -1;
  }
  return parse_xml_mutating(xml, out);
}

class XmlCheatParser final : public ICheatParser {
public:
  const char *name() const override { return "shn"; }

  int parse(const uint8_t *data, size_t size,
            aniketos_cheat_file_t &out) override {
    aniketos_cheat_file_clear(&out);
    if (data == nullptr || size == 0) {
      return -1;
    }
    std::vector<char> buf(size + 1);
    std::memcpy(buf.data(), data, size);
    return parse_xml_mutating(buf.data(), out);
  }
};

std::unique_ptr<ICheatParser> makeXmlCheatParser() {
  return std::make_unique<XmlCheatParser>();
}

}
