/* Copyright (C) 2026 AniketosHEN */
#include "kbm_toolbox_internal.hpp"

#include "aniketos_shell/games/game_title.hpp"

#include "aniketos_ui/small_file.hpp"
#include "onion_cjson.hpp"

#include <dirent.h>

#include <algorithm>
#include <cctype>
#include <cstdint>

namespace kbm_toolbox {

std::vector<Game> s_games;

namespace {

namespace GameTitle = AniketosShell::GameTitle;

std::string read_file(const std::string &path) {
  std::string text;
  AniketosUI::ReadSmallFile(path, 256 * 1024, text);
  return text;
}

std::string title_from_param_json(const std::string &text) {
  onion_cjson::Root root(text);
  if (!root)
    return {};
  cJSON *localized = onion_cjson::item(root.get(), "localizedParameters");
  const char *language = onion_cjson::string_item(localized, "defaultLanguage", "en-US");
  return onion_cjson::string_item(onion_cjson::item(localized, language), "titleName", "");
}

std::string read_param_json(const std::string &id) {
  std::string json = read_file("/user/appmeta/" + id + "/param.json");
  if (json.empty())
    json = read_file("/user/app/" + id + "/sce_sys/param.json");
  return json;
}

std::string read_ps4_sfo(const std::string &id) {
  std::string sfo = read_file("/user/appmeta/" + id + "/param.sfo");
  return sfo.empty() ? read_file("/system_data/priv/appmeta/" + id + "/param.sfo")
                     : sfo;
}

std::string clean_utf8(const std::string &input) {
  std::string output;
  output.reserve(input.size());
  for (size_t i = 0; i < input.size();) {
    const unsigned char lead = static_cast<unsigned char>(input[i]);
    size_t length = 0;
    if (lead < 0x80)
      length = 1;
    else if ((lead >> 5) == 0x6)
      length = 2;
    else if ((lead >> 4) == 0xe)
      length = 3;
    else if ((lead >> 3) == 0x1e)
      length = 4;
    if (length == 0 || i + length > input.size()) {
      ++i;
      continue;
    }
    const unsigned char lead_mask =
        length == 1 ? 0x7f : length == 2 ? 0x1f : length == 3 ? 0x0f : 0x07;
    std::uint32_t code_point = lead & lead_mask;
    bool valid = true;
    for (size_t k = 1; k < length; ++k) {
      const unsigned char byte = static_cast<unsigned char>(input[i + k]);
      if ((byte & 0xc0) != 0x80) {
        valid = false;
        break;
      }
      code_point = (code_point << 6) | (byte & 0x3f);
    }
    if (valid) {
      if (length == 2 && code_point < 0xa0)
        valid = false;
      else if (length == 3 &&
               (code_point < 0x800 || (code_point >= 0xd800 && code_point <= 0xdfff)))
        valid = false;
      else if (length == 4 &&
               (code_point < 0x10000 || code_point > 0x10ffff))
        valid = false;
    }
    if (!valid) {
      ++i;
      continue;
    }
    if (length > 1 || (lead >= 0x20 && lead != 0x7f))
      output.append(input, i, length);
    i += length;
  }
  return output;
}

std::string title_name(const std::string &id) {
  std::string name =
      title_from_param_json(read_file("/user/appmeta/" + id + "/param.json"));
  if (name.empty())
    name = title_from_param_json(
        read_file("/user/app/" + id + "/sce_sys/param.json"));
  if (name.empty())
    name = GameTitle::SfoString(read_ps4_sfo(id), "TITLE");
  name = clean_utf8(name);
  return name.empty() ? id : name;
}

std::string to_lower(std::string text) {
  for (char &c : text)
    c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
  return text;
}

}

bool is_game(const std::string &id) {
  return GameTitle::IsGame(id, read_param_json(id), read_ps4_sfo(id));
}

void scan_games() {
  s_games.clear();
  DIR *dir = opendir("/user/app");
  if (!dir)
    return;
  while (dirent *entry = readdir(dir)) {
    const std::string id = entry->d_name;
    if (id.size() == 9 && kb::IsValidTitleId(id))
      s_games.push_back({id, title_name(id)});
  }
  closedir(dir);
  std::sort(s_games.begin(), s_games.end(), [](const Game &a, const Game &b) {
    return to_lower(a.name) < to_lower(b.name);
  });
}

std::string game_name(const std::string &title) {
  if (title == "default")
    return tr("kbm.default");
  for (const Game &game : s_games)
    if (game.id == title)
      return game.name;
  return title_name(title);
}

}
