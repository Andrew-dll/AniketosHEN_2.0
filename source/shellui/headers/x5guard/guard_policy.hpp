#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <unordered_map>

namespace X5Guard::Policy {

constexpr size_t kMaxDetail = 96;
constexpr size_t kMaxLabel = 48;
constexpr int64_t kSameEventMs = 2500;
constexpr int64_t kAnyBannerMs = 400;

inline std::string Clean(const std::string &text) {
  std::string out;
  out.reserve(kMaxDetail);
  for (unsigned char c : text) {
    if (out.size() >= kMaxDetail)
      break;
    if (c >= 0x20 && c != 0x7f)
      out += static_cast<char>(c);
  }
  if (out.size() == kMaxDetail) {
    size_t start = out.size();
    while (start > 0 &&
           (static_cast<unsigned char>(out[start - 1]) & 0xC0) == 0x80)
      --start;
    if (start > 0) {
      const unsigned char lead = static_cast<unsigned char>(out[start - 1]);
      const size_t needed = lead < 0x80                 ? 1
                            : (lead & 0xE0) == 0xC0 ? 2
                            : (lead & 0xF0) == 0xE0 ? 3
                            : (lead & 0xF8) == 0xF0 ? 4
                                                    : 1;
      if (out.size() - (start - 1) < needed)
        out.erase(start - 1);
    }
  }
  return out;
}

inline bool Silent(const char *event) {
  return event && std::string_view(event) == "update.check";
}

inline std::string Tagged(const char *what, const std::string &name) {
  const std::string label = what;
  auto truncated = [](std::string_view text, size_t limit) {
    if (text.size() <= limit)
      return std::string(text);
    if (limit <= 2)
      return std::string("..");
    size_t end = limit - 2;
    while (end > 0 &&
           (static_cast<unsigned char>(text[end]) & 0xC0) == 0x80)
      --end;
    return std::string(text.substr(0, end)) + "..";
  };
  if (name.empty() || label.size() + 5 > kMaxLabel)
    return truncated(label, kMaxLabel);
  const size_t room = kMaxLabel - label.size() - 3;
  return label + " [" + truncated(name, room) + "]";
}

inline std::string Label(const char *event, const std::string &raw_detail) {
  const std::string detail = Clean(raw_detail);
  const std::string_view code = event ? event : "";
  struct Entry {
    const char *code;
    const char *description;
    const char *fixed_detail;
  };
  static constexpr Entry kCatalog[] = {
      {"signin.utility", "PSN sign-in request", "SigninUtility.Open"},
      {"signin.link", "PSN auth deeplink", "psaccounts:signin"},
      {"signin.app", "PSN sign-in app launch", nullptr},
      {"signin.dialog", "Game PSN sign-in dialog", nullptr},
      {"signin.native", "PSN authentication call", nullptr},
      {"update.link", "Firmware update link", nullptr},
      {"update.dialog", "Firmware update dialog", "SystemUpdaterDialog"},
      {"update.app", "Firmware updater launch", nullptr},
      {"update.process", "Firmware updater call", nullptr},
      {"update.auto", "Auto-update registry write", nullptr},
      {"update.feature", "Feature update fetch", nullptr},
      {"update.check", "Firmware update check", nullptr},
      {"notify.drop", "PSN notification", nullptr},
      {"native.errordialog", "PSN error dialog", nullptr},
      {"native.nettest", "PSN connection test", nullptr},
      {"native.signup", "PSN account sign-up", nullptr},
      {"native.launchupdate", "Firmware update launch", nullptr},
  };
  for (const Entry &entry : kCatalog)
    if (code == entry.code)
      return Tagged(entry.description,
                    entry.fixed_detail ? std::string(entry.fixed_detail)
                                       : detail);
  if (code.starts_with("native."))
    return Tagged("PSN system call",
                  detail.empty() ? std::string(code.substr(7)) : detail);
  return detail.empty() ? std::string(code) : detail;
}

inline std::string BannerName(const char *event, const std::string &detail) {
  if (detail.empty())
    return Label(event, detail);
  const bool method = detail.find('.') != std::string::npos &&
                      detail.find_first_of(": /") == std::string::npos &&
                      detail.back() != ')';
  return method ? detail + "()" : detail;
}

inline std::string BannerText(const std::string &prefix, const char *fmt,
                              const std::string &label) {
  const std::string tmpl = fmt ? fmt : "";
  const size_t at = tmpl.find("%s");
  const bool valid = at != std::string::npos && tmpl.find('%') == at &&
                     tmpl.find('%', at + 2) == std::string::npos;
  const std::string body =
      valid ? tmpl.substr(0, at) + label + tmpl.substr(at + 2)
            : label + " blocked";
  return prefix.empty() ? body : prefix + " " + body;
}

class RateLimit {
public:
  bool Allow(const std::string &key, int64_t now_ms) {
    if (last_any_ms_ >= 0 && now_ms - last_any_ms_ < kAnyBannerMs)
      return false;
    const auto found = last_by_key_.find(key);
    if (found != last_by_key_.end() &&
        now_ms - found->second < kSameEventMs)
      return false;
    if (last_by_key_.size() >= kMaxTrackedKeys) {
      for (auto it = last_by_key_.begin(); it != last_by_key_.end();)
        it = now_ms - it->second >= kSameEventMs ? last_by_key_.erase(it)
                                                 : ++it;
    }
    last_by_key_[key] = now_ms;
    last_any_ms_ = now_ms;
    return true;
  }

private:
  static constexpr size_t kMaxTrackedKeys = 64;
  std::unordered_map<std::string, int64_t> last_by_key_;
  int64_t last_any_ms_ = -1;
};

}
