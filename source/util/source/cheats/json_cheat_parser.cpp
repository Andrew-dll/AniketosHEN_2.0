#include "cheats/i_cheat_parser.hpp"

#include <cstdio>
#include <cstdlib>
#include <cstring>

#include "cheats/cheat_engine_internal.h"
#include "onion_cjson.hpp"

namespace aniketos::cheats {
namespace {

bool copyStringItem(const cJSON *object, const char *key, char *out,
                    size_t out_size) {
  const char *value = onion_cjson::string_item(object, key);
  if (value == nullptr || out_size == 0) {
    return false;
  }
  std::snprintf(out, out_size, "%s", value);
  return true;
}

bool parseMemoryObject(const cJSON *object, aniketos_patch_t *patch) {
  if (!cJSON_IsObject(object)) {
    return false;
  }
  const cJSON *offset = onion_cjson::item(object, "offset");
  const char *on = onion_cjson::string_item(object, "on");
  const char *off = onion_cjson::string_item(object, "off");
  if (offset == nullptr || on == nullptr || off == nullptr) {
    return false;
  }

  std::memset(patch, 0, sizeof(*patch));
  patch->offset =
      std::strtoull(onion_cjson::scalar_string(offset).c_str(), nullptr, 16);
  if (aniketos_cheat_hex_decode(on, patch->on, sizeof(patch->on),
                                &patch->on_len) < 0 ||
      aniketos_cheat_hex_decode(off, patch->off, sizeof(patch->off),
                                &patch->off_len) < 0 ||
      patch->on_len == 0 || patch->off_len == 0) {
    return false;
  }

  const cJSON *section = onion_cjson::item(object, "section");
  if (section != nullptr) {
    const int value = onion_cjson::int_value(section);
    if (value >= 0 && value < MODULE_INFO_MAX_SECTIONS) {
      patch->section = value;
    }
  }
  patch->absolute =
      onion_cjson::bool_value(onion_cjson::item(object, "absolute"));
  return true;
}

bool parseModObject(const cJSON *object, const char *process_name,
                    aniketos_cheat_entry_t *entry) {
  if (!cJSON_IsObject(object)) {
    return false;
  }
  std::memset(entry, 0, sizeof(*entry));
  if (!copyStringItem(object, "name", entry->name, sizeof(entry->name))) {
    return false;
  }
  const char *description = onion_cjson::string_item(object, "description", "");
  std::snprintf(entry->description, sizeof(entry->description), "%s",
                description);
  std::snprintf(entry->module_name, sizeof(entry->module_name), "%s",
                process_name);

  const cJSON *memory = onion_cjson::item(object, "memory");
  if (memory == nullptr) {
    return true;
  }
  if (!cJSON_IsArray(memory)) {
    return false;
  }

  cJSON *patch_json = nullptr;
  cJSON_ArrayForEach(patch_json, memory) {
    if (!cJSON_IsObject(patch_json)) {
      continue;
    }
    if (aniketos_cheat_entry_ensure_patch(entry) != 0) {
      return false;
    }
    if (parseMemoryObject(patch_json, &entry->patches[entry->patch_count])) {
      ++entry->patch_count;
    }
  }
  return true;
}

void parseAuthorArray(const cJSON *root, const char *key,
                      aniketos_cheat_file_t &out) {
  const cJSON *authors = onion_cjson::item(root, key);
  if (!cJSON_IsArray(authors)) {
    return;
  }
  cJSON *author = nullptr;
  cJSON_ArrayForEach(author, authors) {
    const char *name = onion_cjson::string_value(author);
    if (name != nullptr) {
      aniketos_cheat_file_add_author(&out, name);
    }
  }
}

void clearEntry(aniketos_cheat_entry_t &entry) {
  if (entry.patches != nullptr) {
    aniketos_cheat_secure_zero(entry.patches,
                               entry.patch_capacity * sizeof(aniketos_patch_t));
  }
  std::free(entry.patches);
  std::memset(&entry, 0, sizeof(entry));
}

}

class JsonCheatParser final : public ICheatParser {
public:
  const char *name() const override { return "json"; }

  int parse(const uint8_t *data, size_t size,
            aniketos_cheat_file_t &out) override {
    aniketos_cheat_file_clear(&out);
    if (data == nullptr || size == 0) {
      return -1;
    }
    onion_cjson::Root root(reinterpret_cast<const char *>(data), size);
    if (!root || !cJSON_IsObject(root.get())) {
      return -1;
    }

    if (!copyStringItem(root.get(), "process", out.process,
                        sizeof(out.process)) ||
        !copyStringItem(root.get(), "name", out.name, sizeof(out.name))) {
      aniketos_cheat_file_clear(&out);
      return -1;
    }

    parseAuthorArray(root.get(), "credits", out);
    parseAuthorArray(root.get(), "authors", out);

    const cJSON *mods = onion_cjson::item(root.get(), "mods");
    if (!cJSON_IsArray(mods)) {
      aniketos_cheat_file_clear(&out);
      return -1;
    }
    bool failed = false;
    cJSON *mod = nullptr;
    cJSON_ArrayForEach(mod, mods) {
      if (!cJSON_IsObject(mod)) {
        continue;
      }
      aniketos_cheat_entry_t entry{};
      if (!parseModObject(mod, out.process, &entry) || entry.patch_count == 0) {
        clearEntry(entry);
        continue;
      }
      if (aniketos_cheat_file_ensure_cheat(&out) != 0) {
        clearEntry(entry);
        failed = true;
        break;
      }
      out.cheats[out.cheat_count] = entry;
      ++out.cheat_count;
    }
    if (failed || out.cheat_count == 0) {
      aniketos_cheat_file_clear(&out);
      return -1;
    }
    return 0;
  }
};

std::unique_ptr<ICheatParser> makeJsonCheatParser() {
  return std::make_unique<JsonCheatParser>();
}

}
