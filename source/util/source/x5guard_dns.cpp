/* Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0.

   This program is free software; you can redistribute it and/or modify it
   under the terms of the GNU General Public License as published by the
   Free Software Foundation; either version 3, or (at your option) any
   later version. */
#include "x5guard_dns.hpp"

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <string_view>

namespace aniketos::x5guard_dns {
namespace {

constexpr const char kDefaultConfig[] =
    "# x5Guard built-in DNS (Toolbox > x5Guard > Built-in DNS).\n"
    "# Same format as nanoDNS's nanodns.ini. Turn the switch off and on\n"
    "# after a change.\n"
    "#\n"
    "# [general]\n"
    "# bind=<IPv4>       0.0.0.0 listens on every network interface\n"
    "# bind6=<IPv6>|off  :: listens on every interface, off = no IPv6\n"
    "#\n"
    "# [upstream]\n"
    "# server=<IPv4>     tried in order until one answers\n"
    "# timeout_ms=<n>    for one request, all servers together\n"
    "#\n"
    "# [overrides]\n"
    "# <mask>=<IPv4>     masks: *.example.com, api??.test.local, [ab]*.lab\n"
    "#\n"
    "# [exceptions]\n"
    "# one name or mask per line; these skip the overrides\n"
    "\n"
    "[general]\n"
    "bind=127.0.0.1\n"
    "bind6=::1\n"
    "\n"
    "[upstream]\n"
    "server=1.1.1.1\n"
    "server=8.8.8.8\n"
    "server=77.88.8.8\n"
    "timeout_ms=1500\n"
    "\n"
    "[overrides]\n"
    "*.playstation.com=0.0.0.0\n"
    "*.playstation.com.*=0.0.0.0\n"
    "playstation.com=0.0.0.0\n"
    "*.playstation.net=0.0.0.0\n"
    "*.playstation.net.*=0.0.0.0\n"
    "*.psndl.net=0.0.0.0\n"
    "playstation.net=0.0.0.0\n"
    "psndl.net=0.0.0.0\n"
    "# *.example.com=192.168.0.10\n"
    "# exact.host.local=10.0.0.42\n"
    "\n"
    "[exceptions]\n"
    "feature.api.playstation.com\n"
    "*.stun.playstation.net\n"
    "stun.*.playstation.net\n"
    "ena.net.playstation.net\n"
    "post.net.playstation.net\n"
    "gst.prod.dl.playstation.net\n"
    "# auth.api.playstation.net\n"
    "# *.allowed.playstation.net\n";

constexpr const char *kBuiltinUpstreams[] = {"1.1.1.1", "8.8.8.8", "77.88.8.8"};

uint16_t read_u16(const uint8_t *p) {
  return static_cast<uint16_t>((p[0] << 8) | p[1]);
}

void write_u16(uint8_t *p, uint16_t value) {
  p[0] = static_cast<uint8_t>(value >> 8);
  p[1] = static_cast<uint8_t>(value);
}

char ascii_lower(char c) {
  return c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
}

bool is_space(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

std::string_view trim_ascii(std::string_view text) {
  while (!text.empty() && is_space(text.front()))
    text.remove_prefix(1);
  while (!text.empty() && is_space(text.back()))
    text.remove_suffix(1);
  return text;
}

bool has_embedded_nul(std::string_view text) {
  return text.find('\0') != std::string_view::npos;
}

bool equals_ignore_case(std::string_view a, std::string_view b) {
  if (a.size() != b.size())
    return false;
  for (size_t i = 0; i < a.size(); ++i)
    if (ascii_lower(a[i]) != ascii_lower(b[i]))
      return false;
  return true;
}

std::string normalize_mask(std::string_view mask) {
  if (has_embedded_nul(mask))
    return {};
  while (!mask.empty() && mask.back() == '.')
    mask.remove_suffix(1);
  if (mask.size() >= kMaxName)
    return {};
  std::string out(mask);
  for (char &c : out)
    c = ascii_lower(c);
  return out;
}

bool parse_ipv4(std::string_view text, void *out) {
  if (has_embedded_nul(text))
    return false;
  const std::string value(text);
  return inet_pton(AF_INET, value.c_str(), out) == 1;
}

bool parse_ipv6(std::string_view text, void *out) {
  if (has_embedded_nul(text))
    return false;
  const std::string value(text);
  return inet_pton(AF_INET6, value.c_str(), out) == 1;
}

void add_warning(Config &config, size_t line, const char *what,
                 std::string_view value) {
  if (config.warnings.size() >= kMaxWarnings)
    return;
  config.warnings.push_back("line " + std::to_string(line) + ": " + what + " '" +
                            std::string(value.substr(0, 80)) + "'");
}

bool is_disabled_value(std::string_view value) {
  return equals_ignore_case(value, "off") ||
         equals_ignore_case(value, "disabled") ||
         equals_ignore_case(value, "none") ||
         equals_ignore_case(value, "no") ||
         equals_ignore_case(value, "false") ||
         equals_ignore_case(value, "0");
}

void parse_general(Config &config, size_t line, std::string_view key,
                   std::string_view value) {
  if (equals_ignore_case(key, "bind")) {
    uint32_t addr = 0;
    if (parse_ipv4(value, &addr))
      config.bind4 = addr;
    else
      add_warning(config, line, "bind is not an IPv4 address", value);
  } else if (equals_ignore_case(key, "bind6")) {
    if (is_disabled_value(value)) {
      config.bind6_on = false;
    } else {
      uint8_t addr[16] = {};
      if (parse_ipv6(value, addr)) {
        std::memcpy(config.bind6, addr, sizeof(addr));
        config.bind6_on = true;
      } else {
        add_warning(config, line, "bind6 is not an IPv6 address", value);
      }
    }
  }
}

void parse_upstream(Config &config, size_t line, std::string_view key,
                    std::string_view value) {
  if (equals_ignore_case(key, "server") || equals_ignore_case(key, "dns")) {
    uint32_t addr = 0;
    if (!parse_ipv4(value, &addr))
      add_warning(config, line, "upstream server is not an IPv4 address", value);
    else if (config.upstreams.size() >= kMaxUpstreams)
      add_warning(config, line, "too many upstream servers, ignored", value);
    else
      config.upstreams.push_back(addr);
  } else if (equals_ignore_case(key, "timeout_ms")) {
    if (has_embedded_nul(value)) {
      add_warning(config, line, "timeout_ms is not a positive number", value);
      return;
    }
    const std::string text(value);
    char *end = nullptr;
    const long ms = std::strtol(text.c_str(), &end, 10);
    if (end != text.c_str() + text.size() || ms <= 0)
      add_warning(config, line, "timeout_ms is not a positive number", value);
    else
      config.timeout_ms =
          ms > kMaxTimeoutMs ? kMaxTimeoutMs : static_cast<int>(ms);
  }
}

void parse_override(Config &config, size_t line, std::string_view key,
                    std::string_view value, std::string_view text) {
  Rule rule;
  rule.mask = normalize_mask(key);
  if (rule.mask.empty() || !parse_ipv4(value, rule.addr))
    add_warning(config, line, "override is not <mask>=<IPv4>", text);
  else if (config.rules.size() >= kMaxRules)
    add_warning(config, line, "too many overrides, ignored", key);
  else
    config.rules.push_back(rule);
}

bool match_mask_atom(const char *mask, unsigned char c, size_t *used) {
  *used = 1;
  if (*mask == '?')
    return true;
  if (*mask == '\\' && mask[1]) {
    *used = 2;
    return static_cast<unsigned char>(mask[1]) == c;
  }
  if (*mask != '[')
    return static_cast<unsigned char>(*mask) == c;

  const char *p = mask + 1;
  bool negate = false;
  bool matched = false;
  if (*p == '!' || *p == '^') {
    negate = true;
    ++p;
  }
  if (*p == ']') {
    matched = c == ']';
    ++p;
  }
  while (*p && *p != ']') {
    auto member = [&p]() -> unsigned char {
      if (*p == '\\' && p[1]) {
        p += 2;
        return static_cast<unsigned char>(p[-1]);
      }
      return static_cast<unsigned char>(*p++);
    };
    const unsigned char first = member();
    unsigned char last = first;
    if (*p == '-' && p[1] && p[1] != ']') {
      ++p;
      last = member();
    }
    if (c >= first && c <= last)
      matched = true;
  }
  if (*p != ']')
    return c == '[';
  *used = static_cast<size_t>(p + 1 - mask);
  return matched != negate;
}

}

const char *default_config_text() { return kDefaultConfig; }

Config parse_config(std::string_view text) {
  enum class Section { General, Upstream, Overrides, Exceptions, Ignored };
  Config config;
  inet_pton(AF_INET, "127.0.0.1", &config.bind4);
  inet_pton(AF_INET6, "::1", config.bind6);

  Section section = Section::General;
  size_t line_no = 0;
  while (!text.empty()) {
    const size_t eol = text.find('\n');
    std::string_view line = trim_ascii(text.substr(0, eol));
    text.remove_prefix(eol == std::string_view::npos ? text.size() : eol + 1);
    ++line_no;
    if (line.empty() || line[0] == '#' || line[0] == ';')
      continue;
    if (line[0] == '[') {
      const size_t close = line.find(']');
      if (close == std::string_view::npos)
        continue;
      const std::string_view name = trim_ascii(line.substr(1, close - 1));
      if (equals_ignore_case(name, "general") ||
          equals_ignore_case(name, "settings"))
        section = Section::General;
      else if (equals_ignore_case(name, "upstream") ||
               equals_ignore_case(name, "upstreams"))
        section = Section::Upstream;
      else if (equals_ignore_case(name, "override") ||
               equals_ignore_case(name, "overrides"))
        section = Section::Overrides;
      else if (equals_ignore_case(name, "exception") ||
               equals_ignore_case(name, "exceptions"))
        section = Section::Exceptions;
      else
        section = Section::Ignored;
      continue;
    }
    line = trim_ascii(line.substr(0, line.find_first_of("#;")));
    if (line.empty())
      continue;

    const size_t eq = line.find('=');
    const std::string_view key = trim_ascii(line.substr(0, eq));
    if (section == Section::Exceptions) {
      const std::string mask = normalize_mask(key);
      if (mask.empty())
        continue;
      if (config.exceptions.size() >= kMaxRules)
        add_warning(config, line_no, "too many exceptions, ignored", key);
      else
        config.exceptions.push_back(mask);
      continue;
    }
    if (section == Section::Ignored || eq == std::string_view::npos)
      continue;
    const std::string_view value = trim_ascii(line.substr(eq + 1));
    if (key.empty() || value.empty())
      continue;

    if (section == Section::General)
      parse_general(config, line_no, key, value);
    else if (section == Section::Upstream)
      parse_upstream(config, line_no, key, value);
    else
      parse_override(config, line_no, key, value, line);
  }

  if (config.upstreams.empty()) {
    for (const char *server : kBuiltinUpstreams) {
      uint32_t addr = 0;
      if (parse_ipv4(server, &addr))
        config.upstreams.push_back(addr);
    }
  }
  return config;
}

bool mask_match(const char *mask, const char *name) {
  const char *retry_mask = nullptr;
  const char *retry_name = nullptr;
  while (*name) {
    if (*mask == '*') {
      while (*mask == '*')
        ++mask;
      if (!*mask)
        return true;
      retry_mask = mask;
      retry_name = name;
      continue;
    }
    size_t used = 0;
    if (*mask &&
        match_mask_atom(mask, static_cast<unsigned char>(*name), &used)) {
      mask += used;
      ++name;
      continue;
    }
    if (!retry_mask)
      return false;
    mask = retry_mask;
    name = ++retry_name;
  }
  while (*mask == '*')
    ++mask;
  return !*mask;
}

bool parse_query(const uint8_t *packet, size_t size, Question *out) {
  if (!packet || !out || size < 12 || size > kMaxPacket)
    return false;
  Question question;
  question.id = read_u16(packet);
  question.flags = read_u16(packet + 2);
  if ((question.flags & 0xF800) != 0 || read_u16(packet + 4) != 1 ||
      read_u16(packet + 6) != 0 || read_u16(packet + 8) != 0)
    return false;

  size_t at = 12;
  size_t length = 0;
  for (;;) {
    if (at >= size)
      return false;
    const size_t label_size = packet[at++];
    if (label_size == 0)
      break;
    if ((label_size & 0xC0) != 0 || at + label_size > size)
      return false;
    if (at - 12 + label_size + 1 > 255)
      return false;
    if (length)
      question.name[length++] = '.';
    for (size_t i = 0; i < label_size; ++i) {
      const char c = ascii_lower(static_cast<char>(packet[at + i]));
      question.name[length++] = c < 0x21 || c > 0x7E || c == '.' ? '?' : c;
    }
    at += label_size;
  }
  question.name[length] = '\0';
  if (at + 4 > size)
    return false;
  question.qtype = read_u16(packet + at);
  question.qclass = read_u16(packet + at + 2);
  question.end = at + 4;
  *out = question;
  return true;
}

Decision decide(const Config &config, const Question &question) {
  if (question.qclass != kClassIn)
    return {};
  for (const std::string &mask : config.exceptions)
    if (mask_match(mask.c_str(), question.name))
      return {};
  for (const Rule &rule : config.rules)
    if (mask_match(rule.mask.c_str(), question.name))
      return {question.qtype == kTypeA || question.qtype == kTypeAny
                  ? Action::Override
                  : Action::NoData,
              &rule};
  return {};
}

size_t build_empty(const uint8_t *query, const Question &question, uint16_t rcode,
                   uint8_t *out, size_t cap) {
  if (!query || !out || question.end < 12 || cap < question.end)
    return 0;
  std::memcpy(out, query, question.end);
  write_u16(out + 2, static_cast<uint16_t>(0x8000 | (question.flags & 0x0100) |
                                           0x0080 | (rcode & 0x000F)));
  write_u16(out + 4, 1);
  write_u16(out + 6, 0);
  write_u16(out + 8, 0);
  write_u16(out + 10, 0);
  return question.end;
}

size_t build_override(const uint8_t *query, const Question &question,
                      const uint8_t addr[4], uint8_t *out, size_t cap) {
  if (!addr || question.end > cap || cap - question.end < 16 ||
      !build_empty(query, question, 0, out, cap))
    return 0;
  write_u16(out + 6, 1);
  uint8_t *record = out + question.end;
  write_u16(record, 0xC00C);
  write_u16(record + 2, kTypeA);
  write_u16(record + 4, kClassIn);
  write_u16(record + 6, 0);
  write_u16(record + 8, static_cast<uint16_t>(kOverrideTtl));
  write_u16(record + 10, 4);
  std::memcpy(record + 12, addr, 4);
  return question.end + 16;
}

bool reply_matches(const uint8_t *query, const Question &question,
                   const uint8_t *reply, size_t reply_size) {
  if (!query || !reply || reply_size < 12 || reply_size > kMaxPacket)
    return false;
  const uint16_t flags = read_u16(reply + 2);
  if (read_u16(reply) != question.id || !(flags & 0x8000))
    return false;
  const uint16_t questions = read_u16(reply + 4);
  if (questions == 0)
    return (flags & 0x000F) != 0;
  if (questions != 1 || question.end < 16 || reply_size < question.end)
    return false;
  const size_t name_end = question.end - 4;
  for (size_t i = 12; i < name_end; ++i) {
    if (ascii_lower(static_cast<char>(reply[i])) !=
        ascii_lower(static_cast<char>(query[i])))
      return false;
  }
  return std::memcmp(reply + name_end, query + name_end, 4) == 0;
}

const char *type_name(uint16_t qtype) {
  switch (qtype) {
  case 1: return "A";
  case 2: return "NS";
  case 5: return "CNAME";
  case 6: return "SOA";
  case 12: return "PTR";
  case 15: return "MX";
  case 16: return "TXT";
  case 28: return "AAAA";
  case 33: return "SRV";
  case 64: return "SVCB";
  case 65: return "HTTPS";
  case 255: return "ANY";
  default: return "TYPE";
  }
}

}
