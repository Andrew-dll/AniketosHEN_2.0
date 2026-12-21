/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "dump_upload.hpp"

#include <onion_cjson.hpp>

#include <algorithm>
#include <cerrno>
#include <cstdlib>
#include <limits>
#include <utility>

namespace aniketos::dump_upload {

namespace {

std::string FieldValue(const std::string &line, const char *key, size_t from) {
  const std::string tag = std::string(" ") + key + "=";
  const size_t at = line.find(tag, from);
  if (at == std::string::npos)
    return {};
  const size_t start = at + tag.size();
  return line.substr(start, line.find(' ', start) - start);
}

bool IsSafeFileName(const std::string &name) {
  if (name.empty() || name.size() > 128 || name[0] == '.')
    return false;
  for (char c : name) {
    if (!((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
          (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.'))
      return false;
  }
  return true;
}

std::string ToLower(std::string text) {
  for (char &c : text) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  return text;
}

}

bool IsSha1(const std::string &text) {
  if (text.size() != 40)
    return false;
  for (char c : text) {
    if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
      return false;
  }
  return true;
}

bool ParseIndexLine(const std::string &line, Entry *out) {
  if (!out)
    return false;
  Entry entry;
  size_t rest = 0;
  const size_t app_at = line.find(" app=\"");
  if (app_at != std::string::npos) {
    const size_t start = app_at + 6;
    const size_t end = line.find("\" file=", start);
    if (end == std::string::npos)
      return false;
    const std::string app = line.substr(start, end - start);
    entry.app = app.substr(0, std::min(app.find(" ("), app.find(" [")));
    const size_t open = app.find('(');
    if (open != std::string::npos) {
      const size_t close = app.find(')', open + 1);
      if (close == open + 10)
        entry.title_id = app.substr(open + 1, 9);
    }
    rest = end;
  }
  entry.file = FieldValue(line, "file", rest);
  if (!IsSafeFileName(entry.file))
    return false;
  entry.version = FieldValue(line, "version", rest);
  const std::string sha1 = ToLower(FieldValue(line, "sha1", rest));
  entry.sha1 = IsSha1(sha1) ? sha1 : std::string();
  const std::string size_text = FieldValue(line, "size", rest);
  char *end = nullptr;
  errno = 0;
  const long long bytes = std::strtoll(size_text.c_str(), &end, 10);
  entry.size = !size_text.empty() && end != size_text.c_str() &&
                       *end == '\0' && errno != ERANGE && bytes >= 0
                   ? bytes
                   : -1;
  *out = std::move(entry);
  return true;
}

std::vector<Entry> ParseIndex(const std::string &text) {
  std::vector<Entry> entries;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();
    std::string line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    Entry entry;
    if (ParseIndexLine(line, &entry))
      entries.push_back(std::move(entry));
    start = end + 1;
  }
  return entries;
}

bool IsFirmwareName(const std::string &name) {
  if (name.empty() || name.size() > 8 || name[0] == '.')
    return false;
  for (char c : name) {
    if (!((c >= '0' && c <= '9') || c == '.'))
      return false;
  }
  return true;
}

std::string HeaderValue(const std::string &value) {
  constexpr size_t kMaxLength = 120;
  std::string out;
  out.reserve(std::min(value.size(), kMaxLength));
  for (char c : value) {
    if (out.size() >= kMaxLength)
      break;
    out += c >= ' ' && c <= '~' ? c : '_';
  }
  const size_t first = out.find_first_not_of(' ');
  if (first == std::string::npos)
    return "unknown";
  const size_t last = out.find_last_not_of(' ');
  return out.substr(first, last - first + 1);
}

std::string RelayBase(const std::string &report_url) {
  const size_t scheme = report_url.find("://");
  if (scheme == std::string::npos)
    return {};
  const bool http = report_url.compare(0, scheme, "http") == 0;
  const bool https = report_url.compare(0, scheme, "https") == 0;
  if (!http && !https)
    return {};
  const size_t host_start = scheme + 3;
  if (host_start >= report_url.size() || report_url[host_start] == '/' ||
      report_url[host_start] == '?' || report_url[host_start] == '#' ||
      report_url[host_start] == ':')
    return {};
  const size_t fragment = report_url.find_first_of("?#", host_start);
  const std::string address = report_url.substr(0, fragment);
  const size_t path = address.find('/', host_start);
  if (path == std::string::npos)
    return address;
  const size_t ours = address.find("/aniketoshen/", path);
  return address.substr(0, ours == std::string::npos ? path : ours);
}

std::set<std::string> ParseSentList(const std::string &text) {
  std::set<std::string> sent;
  size_t start = 0;
  while (start < text.size()) {
    size_t end = text.find('\n', start);
    if (end == std::string::npos)
      end = text.size();
    std::string line = text.substr(start, end - start);
    if (!line.empty() && line.back() == '\r')
      line.pop_back();
    line = ToLower(std::move(line));
    if (IsSha1(line))
      sent.insert(std::move(line));
    start = end + 1;
  }
  return sent;
}

Have ParseHave(const std::string &json) {
  Have have;
  onion_cjson::Root root(json);
  if (!root || !onion_cjson::bool_item(root.get(), "ok"))
    return have;
  have.ok = true;
  have.complete = onion_cjson::bool_item(root.get(), "complete");
  const cJSON *max = onion_cjson::item(root.get(), "max_gz_bytes");
  if (cJSON_IsNumber(max) && max->valuedouble > 0) {
    constexpr long long kMaxBytes = std::numeric_limits<long long>::max();
    have.max_gz_bytes =
        max->valuedouble >= static_cast<double>(kMaxBytes)
            ? kMaxBytes
            : static_cast<long long>(max->valuedouble);
  }
  const cJSON *sha1 = nullptr;
  cJSON_ArrayForEach(sha1, onion_cjson::item(root.get(), "have")) {
    if (cJSON_IsString(sha1) && sha1->valuestring) {
      const std::string text = ToLower(sha1->valuestring);
      if (IsSha1(text))
        have.sha1s.insert(text);
    }
  }
  return have;
}

std::string ParseStored(const std::string &json) {
  onion_cjson::Root root(json);
  if (!root || !onion_cjson::bool_item(root.get(), "ok"))
    return {};
  const std::string stored = onion_cjson::string_item(root.get(), "stored", "");
  return stored == "new" || stored == "duplicate" || stored == "complete"
             ? stored
             : std::string();
}

std::vector<size_t> ToSend(const std::vector<Entry> &entries,
                           const std::set<std::string> &have,
                           const std::set<std::string> &sent, size_t cap) {
  std::vector<size_t> out;
  out.reserve(std::min(entries.size(), cap));
  std::set<std::string> taken;
  for (size_t i = 0; i < entries.size() && out.size() < cap; i++) {
    const std::string &sha1 = entries[i].sha1;
    if (IsSha1(sha1) && !have.count(sha1) && !sent.count(sha1) &&
        taken.insert(sha1).second)
      out.push_back(i);
  }
  return out;
}

}
