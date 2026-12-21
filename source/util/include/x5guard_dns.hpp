/* Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0. */
#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace aniketos::x5guard_dns {

constexpr size_t kMaxPacket = 4096;
constexpr size_t kMaxName = 256;
constexpr size_t kMaxUpstreams = 8;
constexpr size_t kMaxRules = 512;
constexpr size_t kMaxWarnings = 32;
constexpr int kDefaultTimeoutMs = 1500;
constexpr int kMaxTimeoutMs = 10000;
constexpr uint32_t kOverrideTtl = 60;

constexpr uint16_t kTypeA = 1, kTypeAny = 255, kClassIn = 1;
constexpr uint16_t kRcodeServFail = 2;

struct Rule {
  std::string mask;
  uint8_t addr[4] = {};
};

struct Config {
  std::vector<uint32_t> upstreams;
  std::vector<Rule> rules;
  std::vector<std::string> exceptions;
  int timeout_ms = kDefaultTimeoutMs;
  uint32_t bind4 = 0;
  bool bind6_on = true;
  uint8_t bind6[16] = {};
  std::vector<std::string> warnings;
};

const char *default_config_text();
Config parse_config(std::string_view text);

bool mask_match(const char *mask, const char *name);

struct Question {
  uint16_t id = 0;
  uint16_t flags = 0;
  uint16_t qtype = 0;
  uint16_t qclass = 0;
  size_t end = 0;
  char name[kMaxName] = "";
};

bool parse_query(const uint8_t *packet, size_t size, Question *out);

enum class Action { Forward, Override, NoData };
struct Decision {
  Action action = Action::Forward;
  const Rule *rule = nullptr;
};
Decision decide(const Config &config, const Question &question);

size_t build_override(const uint8_t *query, const Question &question,
                      const uint8_t addr[4], uint8_t *out, size_t cap);
size_t build_empty(const uint8_t *query, const Question &question,
                   uint16_t rcode, uint8_t *out, size_t cap);

bool reply_matches(const uint8_t *query, const Question &question,
                   const uint8_t *reply, size_t reply_size);

const char *type_name(uint16_t qtype);

}
