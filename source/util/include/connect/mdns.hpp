#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace web::mdns {

constexpr uint16_t kTypeA = 1;
constexpr uint16_t kTypePtr = 12;
constexpr uint16_t kTypeTxt = 16;
constexpr uint16_t kTypeSrv = 33;
constexpr uint16_t kTypeAny = 255;
constexpr const char *kService = "_aniketos._tcp.local";
constexpr const char *kServices = "_services._dns-sd._udp.local";
constexpr uint32_t kTtl = 120;
constexpr size_t kMaxHost = 40;

struct Record {
  std::string name;
  uint16_t type = 0;
  bool flush = false;
  uint32_t ttl = 0;
  uint32_t ip = 0;
  std::string target;
  uint16_t port = 0;
  std::vector<std::string> txt;
};

struct Question {
  std::string name;
  uint16_t type = 0;
  bool unicast = false;
};

struct Message {
  uint16_t id = 0;
  bool response = false;
  std::vector<Question> questions;
  std::vector<Record> answers;
  std::vector<Record> authority;
  std::vector<Record> additional;
};

bool parse(const uint8_t *data, size_t size, Message &out);
std::string build(const Message &msg);

bool same_name(const std::string &a, const std::string &b);
std::string txt_value(const std::vector<std::string> &txt, const char *key);

bool valid_host(const std::string &host);
std::string pick_host(const std::string &setting, const std::string &console_name,
                      const std::string &id);
std::string next_host(const std::string &host);

struct Self {
  std::string host;
  uint32_t ip = 0;
  uint16_t port = 0;
  std::vector<std::string> txt;
};

std::vector<Record> own_records(const Self &self, uint32_t ttl = kTtl);

struct Answer {
  std::vector<size_t> answers;
  std::vector<size_t> additional;
  bool unicast = false;
};

Answer answer(const Message &query, const std::vector<Record> &own);
Message make_reply(const Message &query, const std::vector<Record> &own, const Answer &a,
                   bool legacy);
bool conflicts(const Message &msg, const std::vector<Record> &own, bool probing);

Message probe(const std::vector<Record> &own);
Message browse();

struct Peer {
  std::string instance;
  std::string host;
  std::string id;
  std::string name;
  std::string model;
  std::string fw;
  std::string ver;
  uint32_t ip = 0;
  uint16_t port = 0;
  bool pin = false;
  uint32_t ttl = 0;
};

std::vector<Peer> peers_in(const Message &msg);

}

namespace web {

void mdns_apply(bool enabled, int port, const std::string &host_setting);
std::string mdns_host();

}
