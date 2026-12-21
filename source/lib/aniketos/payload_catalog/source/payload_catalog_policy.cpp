#include <aniketos/payload_catalog_policy.hpp>

#include <aniketos/version_compare.h>

#include <array>
#include <cctype>
#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <utility>

namespace aniketos::payload_catalog {
namespace {

constexpr std::size_t kMaxSlugLength = 80;
constexpr std::size_t kSha256HexLength = 64;
constexpr std::size_t kDateKeyLength = 8;

bool is_digit(char c) { return c >= '0' && c <= '9'; }

bool is_lower_hex_digit(char c) {
  return is_digit(c) || (c >= 'a' && c <= 'f');
}

bool date_key(std::string_view value, std::string *out) {
  std::string digits;
  digits.reserve(kDateKeyLength);
  for (const char c : value) {
    if (!is_digit(c))
      continue;
    digits.push_back(c);
    if (digits.size() == kDateKeyLength)
      break;
  }
  if (digits.size() < kDateKeyLength)
    return false;
  *out = std::move(digits);
  return true;
}

std::string hex_string(uint64_t value, std::size_t digits) {
  static constexpr char kHex[] = "0123456789abcdef";
  std::string out(digits, '0');
  for (std::size_t i = digits; i > 0; --i) {
    out[i - 1] = kHex[value & 0xfu];
    value >>= 4;
  }
  return out;
}

}

std::string trim(std::string_view text) {
  std::size_t first = 0;
  while (first < text.size() &&
         std::isspace(static_cast<unsigned char>(text[first])))
    ++first;
  std::size_t last = text.size();
  while (last > first &&
         std::isspace(static_cast<unsigned char>(text[last - 1])))
    --last;
  return std::string(text.substr(first, last - first));
}

std::string ascii_lower(std::string_view text) {
  std::string out(text);
  for (char &c : out) {
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  }
  return out;
}

uint32_t fnv1a32(std::string_view text) {
  uint32_t hash = 2166136261u;
  for (const char c : text) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 16777619u;
  }
  return hash;
}

uint64_t fnv1a64(std::string_view text) {
  uint64_t hash = 14695981039346656037ull;
  for (const char c : text) {
    hash ^= static_cast<uint8_t>(c);
    hash *= 1099511628211ull;
  }
  return hash;
}

std::string hex32(uint32_t value) { return hex_string(value, 8); }

std::string hex64(uint64_t value) { return hex_string(value, 16); }

std::string source_hash8(std::string_view url) { return hex32(fnv1a32(url)); }

std::string icon_cache_name(std::string_view icon_key) {
  return hex64(fnv1a64(icon_key));
}

bool is_https_url(std::string_view url) {
  return url.size() > 8 && url.starts_with("https://");
}

bool is_http_url(std::string_view url) {
  return url.size() > 7 && url.starts_with("http://");
}

std::string resolve_url(std::string_view base, std::string_view reference) {
  const std::string ref = trim(reference);
  if (ref.empty())
    return {};
  if (is_https_url(ref) || is_http_url(ref))
    return ref;
  const std::string source = trim(base);
  const std::size_t scheme_end = source.find("://");
  if (scheme_end == std::string::npos)
    return {};
  if (ref.starts_with("//"))
    return source.substr(0, scheme_end + 1) + ref;
  const std::size_t host_end = source.find('/', scheme_end + 3);
  const std::string origin =
      host_end == std::string::npos ? source : source.substr(0, host_end);
  if (ref.front() == '/')
    return origin + ref;
  const std::size_t slash = source.find_last_of('/');
  if (slash == std::string::npos || slash < scheme_end + 3)
    return origin + "/" + ref;
  return source.substr(0, slash + 1) + ref;
}

bool valid_url(std::string_view url) {
  if (url.size() > kMaxUrlLength ||
      (!is_https_url(url) && !is_http_url(url)))
    return false;
  for (const char c : url) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x21 || uc == 0x7f)
      return false;
  }
  const std::size_t scheme = url.find("://");
  const std::string_view host = url.substr(scheme + 3);
  const std::size_t host_end = host.find_first_of("/?#");
  return !host.substr(0, host_end).empty();
}

bool valid_filename(std::string_view filename) {
  if (filename.empty() || filename.size() > kMaxNameLength)
    return false;
  if (filename == "." || filename == "..")
    return false;
  for (const char c : filename) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if (uc < 0x20 || uc == 0x7f || c == '/' || c == '\\' || c == ':')
      return false;
  }
  return true;
}

bool is_binary_filename(std::string_view filename) {
  return ascii_lower(filename).ends_with(".bin");
}

bool valid_checksum(std::string_view checksum) {
  return normalize_checksum(checksum, nullptr);
}

bool normalize_checksum(std::string_view checksum, std::string *out) {
  std::string value = ascii_lower(trim(checksum));
  if (value.starts_with("sha256:") || value.starts_with("sha256="))
    value.erase(0, 7);
  if (value.size() != kSha256HexLength)
    return false;
  for (const char c : value) {
    if (!is_lower_hex_digit(c))
      return false;
  }
  if (out)
    *out = std::move(value);
  return true;
}

bool has_elf_header(const void *data, std::size_t size) {
  if (!data || size < 16)
    return false;
  const auto *bytes = static_cast<const uint8_t *>(data);
  return bytes[0] == 0x7f && bytes[1] == 'E' && bytes[2] == 'L' &&
         bytes[3] == 'F' && bytes[4] == 2 && bytes[5] == 1;
}

std::string slug(std::string_view name) {
  std::string out;
  bool pending_separator = false;
  for (const char c : ascii_lower(name)) {
    const unsigned char uc = static_cast<unsigned char>(c);
    if ((c >= 'a' && c <= 'z') || is_digit(c)) {
      if (pending_separator && !out.empty())
        out.push_back('-');
      out.push_back(static_cast<char>(uc));
      pending_separator = false;
    } else {
      pending_separator = true;
    }
  }
  if (out.size() > kMaxSlugLength)
    out.resize(kMaxSlugLength);
  while (!out.empty() && out.back() == '-')
    out.pop_back();
  if (out.empty())
    return "payload";
  return out;
}

int version_compare(std::string_view first, std::string_view second) {
  return aniketos_version_compare(std::string(first).c_str(),
                                  std::string(second).c_str());
}

int compare_versions(std::string_view first, std::string_view first_update,
                     std::string_view second, std::string_view second_update) {
  const int cmp = version_compare(first, second);
  if (cmp != 0)
    return cmp;
  std::string a;
  std::string b;
  if (!date_key(first_update, &a) || !date_key(second_update, &b))
    return 0;
  return (a > b) - (a < b);
}

bool is_system_or_conflicting_name(std::string_view name) {
  const std::string value = ascii_lower(name);
  if (value.starts_with("kstuff"))
    return true;
  static constexpr std::array<std::string_view, 8> kConflictingNames = {
      "elfldr", "etahen", "pldmgr", "lapy-jb", "backpork",
      "ps5-linux-loader", "onionhen", "aniketoshen"};
  for (const std::string_view known : kConflictingNames) {
    if (value.find(known) != std::string::npos)
      return true;
  }
  return false;
}

bool autostart_allowed(std::string_view filename) {
  return ascii_lower(filename).find("elfldr") == std::string::npos;
}

}
