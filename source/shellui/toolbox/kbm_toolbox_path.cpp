/* Copyright (C) 2026 AniketosHEN */
#include "kbm_toolbox_internal.hpp"

#include <algorithm>
#include <utility>

namespace kbm_toolbox {
namespace {

bool is_word(std::string_view s) {
  return !s.empty() && std::all_of(s.begin(), s.end(), [](char c) {
    return (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
  });
}

int index_token(std::string_view s, char letter) {
  if (s.size() < 2 || s.size() > 4 || s[0] != letter)
    return -1;
  int value = 0;
  for (char c : s.substr(1)) {
    if (c < '0' || c > '9')
      return -1;
    value = value * 10 + (c - '0');
  }
  return value;
}

}

bool parse_tokens(std::string_view text, Path *out) {
  Path path;
  size_t at = 0;
  for (int token_index = 0; at <= text.size(); ++token_index) {
    const size_t dash = text.find('-', at);
    const std::string_view token = text.substr(
        at, dash == std::string_view::npos ? std::string_view::npos : dash - at);
    at = dash == std::string_view::npos ? text.size() + 1 : dash + 1;
    if (token_index == 0) {
      path.title = std::string(token);
      if (path.title != "all" && path.title != "default" &&
          path.title != "help" && !kb::IsValidTitleId(path.title))
        return false;
      continue;
    }
    if (!path.word.empty())
      return false;
    int *slot = nullptr;
    int value = -1;
    const std::pair<char, int *> slots[] = {
        {'l', &path.layer}, {'b', &path.binding}, {'o', &path.output},
        {'m', &path.macro}, {'s', &path.step}};
    for (const auto &[letter, target] : slots)
      if ((value = index_token(token, letter)) >= 0) {
        slot = target;
        break;
      }
    if (slot) {
      if (*slot >= 0)
        return false;
      *slot = value;
    } else if (is_word(token)) {
      path.word = std::string(token);
    } else {
      return false;
    }
  }
  *out = std::move(path);
  return true;
}

std::string path_text(const Path &path) {
  std::string text = path.title;
  const std::pair<char, int> parts[] = {
      {'l', path.layer}, {'b', path.binding}, {'o', path.output},
      {'m', path.macro}, {'s', path.step}};
  for (const auto &[letter, value] : parts)
    if (value >= 0)
      text += std::string("-") + letter + std::to_string(value);
  return text;
}

std::string element_id(const Path &path, const char *field_name) {
  return "id_kbm-" + path_text(path) + "-" + field_name;
}

Path with(Path path, char letter, int value) {
  if (letter == 'l')
    path.layer = value;
  else if (letter == 'b')
    path.binding = value;
  else if (letter == 'o')
    path.output = value;
  else if (letter == 'm')
    path.macro = value;
  else if (letter == 's')
    path.step = value;
  path.word.clear();
  return path;
}

Path field(Path path, const char *name) {
  path.word = name;
  return path;
}

bool parse_id(std::string_view id, Path *out) {
  constexpr std::string_view kPrefix = "id_kbm-";
  if (!id.starts_with(kPrefix))
    return false;
  Path parsed;
  if (!parse_tokens(id.substr(kPrefix.size()), &parsed) || parsed.word.empty())
    return false;
  *out = std::move(parsed);
  return true;
}

std::string resource(const Path &path, const char *page) {
  return "kbm-" + path_text(path) +
         (page ? std::string("-") + page : std::string()) + ".xml";
}

}
