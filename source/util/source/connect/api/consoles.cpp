#include "api_common.hpp"
#include "connect/api.hpp"
#include "connect/mdns.hpp"
#include <aniketos/version.h>

#include <algorithm>
#include <array>
#include <arpa/inet.h>
#include <atomic>
#include <cerrno>
#include <cstdio>
#include <ctime>
#include <fcntl.h>
#include <map>
#include <mutex>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

extern "C" {
#include <sha256.h>
int sceSystemServiceParamGetString(int param_id, char *buf, size_t size);
int sceKernelGetHwModelName(char *name);
int sceKernelGetHwSerialNumber(char *serial);
}

#include "common_utils.h"
#include "util_platform.h"
#include <aniketos/net.h>

namespace web {
namespace {

namespace md = web::mdns;

constexpr uint16_t kMdnsPort = 5353;
constexpr const char *kMulticastGroup = "224.0.0.251";
constexpr int kSystemNameParam = 6;
constexpr uint64_t kBrowseIntervalMs = 60000;
constexpr uint64_t kIpCheckIntervalMs = 5000;
constexpr int kMaxUnicastPerSecond = 20;
constexpr size_t kMaxPeers = 32;
constexpr uint32_t kMaxPeerTtl = 4500;
constexpr size_t kMaxTxtNameBytes = 180;
constexpr uint64_t kConflictWindowMs = 10000;
constexpr int kConflictThreshold = 15;
constexpr uint64_t kConflictBackoffMs = 5000;

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000 + static_cast<uint64_t>(ts.tv_nsec) / 1000000;
}

uint32_t current_ip() {
  char text[64] = "";
  in_addr address{};
  if (get_ip_address(text, sizeof(text)) < 0 || inet_pton(AF_INET, text, &address) != 1)
    return 0;
  return ntohl(address.s_addr);
}

std::string ip_text(uint32_t ip) {
  char out[INET_ADDRSTRLEN] = "";
  in_addr address{};
  address.s_addr = htonl(ip);
  inet_ntop(AF_INET, &address, out, sizeof(out));
  return out;
}

struct PeerEntry {
  md::Peer peer;
  time_t last_seen = 0;
  uint64_t expires_ms = 0;
};

struct Responder {
  std::mutex lock;
  pthread_t thread{};
  bool started = false;
  int port = 0;
  std::string setting;
  std::string host;
  std::string state = "off";
  std::map<std::string, PeerEntry> peers;
  std::string id;
  std::string name;
  std::string model;
  std::string fw;
  std::atomic<bool> stop{false};
  std::atomic<bool> browse_now{false};
};

Responder responder;

std::string console_id() {
  char serial[128] = {};
  std::string source;
  if (sceKernelGetHwSerialNumber(serial) == 0) {
    serial[sizeof(serial) - 1] = '\0';
    if (serial[0])
      source = serial;
  }
  if (source.empty()) {
    char mac[32] = {};
    if (aniketos_net_get_mac_address(mac, sizeof(mac))) {
      mac[sizeof(mac) - 1] = '\0';
      source = mac;
    }
  }
  const std::string salted = "AniketosHEN console id:" + source;
  SHA256_CTX ctx;
  uint8_t digest[SHA256_BLOCK_SIZE];
  sha256_init(&ctx);
  sha256_update(&ctx, reinterpret_cast<const uint8_t *>(salted.data()), salted.size());
  sha256_final(&ctx, digest);
  static constexpr char kHexDigits[] = "0123456789abcdef";
  std::string out;
  out.reserve(12);
  for (int i = 0; i < 6; ++i) {
    out.push_back(kHexDigits[digest[i] >> 4]);
    out.push_back(kHexDigits[digest[i] & 0x0f]);
  }
  return out;
}

void read_identity() {
  std::lock_guard<std::mutex> lock(responder.lock);
  if (!responder.id.empty())
    return;
  responder.id = console_id();
  char name[128] = {};
  if (sceSystemServiceParamGetString(kSystemNameParam, name, sizeof(name) - 1) == 0) {
    name[sizeof(name) - 1] = '\0';
    responder.name = name;
  }
  char model[128] = {};
  if (sceKernelGetHwModelName(model) == 0) {
    model[sizeof(model) - 1] = '\0';
    responder.model = model;
  }
  const uint32_t major = util_system_fw_major();
  char fw[16] = "";
  if (major)
    std::snprintf(fw, sizeof(fw), "%x.%02x", (major >> 8) & 0xff, major & 0xff);
  responder.fw = fw;
}

cJSON *console_json(const md::Peer &peer, time_t last_seen) {
  cJSON *out = cJSON_CreateObject();
  const std::string ip = ip_text(peer.ip);
  const std::string host = peer.host.empty() ? ip : peer.host + ".local";
  const std::string url =
      "http://" + host + ":" + std::to_string(peer.port) + "/";
  cJSON_AddStringToObject(out, "id", peer.id.c_str());
  cJSON_AddStringToObject(out, "host", peer.host.c_str());
  cJSON_AddStringToObject(out, "url", url.c_str());
  cJSON_AddStringToObject(out, "ip", ip.c_str());
  cJSON_AddNumberToObject(out, "port", peer.port);
  cJSON_AddStringToObject(out, "name", peer.name.c_str());
  cJSON_AddStringToObject(out, "model", peer.model.c_str());
  cJSON_AddStringToObject(out, "fw", peer.fw.c_str());
  cJSON_AddStringToObject(out, "ver", peer.ver.c_str());
  cJSON_AddBoolToObject(out, "pin", peer.pin);
  cJSON_AddNumberToObject(out, "last_seen", static_cast<double>(last_seen));
  return out;
}

md::Peer self_peer(uint32_t ip) {
  md::Peer peer;
  peer.id = responder.id;
  peer.host = responder.host;
  peer.name = responder.name;
  peer.model = responder.model;
  peer.fw = responder.fw;
  peer.ver = ANIKETOSHEN_VERSION;
  peer.pin = pin_set();
  peer.ip = ip;
  peer.port = static_cast<uint16_t>(responder.port);
  return peer;
}

cJSON *consoles_json() {
  const uint32_t ip = current_ip();
  std::lock_guard<std::mutex> lock(responder.lock);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddItemToObject(data, "self", console_json(self_peer(ip), time(nullptr)));
  std::vector<const PeerEntry *> entries;
  entries.reserve(responder.peers.size());
  for (const auto &entry : responder.peers)
    entries.push_back(&entry.second);
  std::sort(entries.begin(), entries.end(), [](const PeerEntry *a, const PeerEntry *b) {
    if (a->peer.name != b->peer.name)
      return a->peer.name < b->peer.name;
    return a->peer.id < b->peer.id;
  });
  cJSON *items = cJSON_AddArrayToObject(data, "items");
  for (const PeerEntry *entry : entries)
    cJSON_AddItemToArray(items, console_json(entry->peer, entry->last_seen));
  cJSON_AddStringToObject(data, "mdns", responder.state.c_str());
  return data;
}

void publish_change() { sse_broadcast("consoles", onion_cjson::print_owned(consoles_json())); }

void set_state(const char *state, const std::string &host) {
  {
    std::lock_guard<std::mutex> lock(responder.lock);
    if (responder.state == state && responder.host == host)
      return;
    responder.state = state;
    responder.host = host;
  }
  publish_change();
}

int open_socket(uint32_t ip) {
  const int fd = socket(AF_INET, SOCK_DGRAM, 0);
  if (fd < 0)
    return -errno;
  int one = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &one, sizeof(one));
  setsockopt(fd, SOL_SOCKET, SO_REUSEPORT, &one, sizeof(one));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(kMdnsPort);
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  ip_mreq membership{};
  inet_pton(AF_INET, kMulticastGroup, &membership.imr_multiaddr);
  membership.imr_interface.s_addr = htonl(ip);
  in_addr interface = membership.imr_interface;
  unsigned char ttl = 255;
  unsigned char loop = 0;
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      setsockopt(fd, IPPROTO_IP, IP_ADD_MEMBERSHIP, &membership, sizeof(membership)) != 0) {
    const int error = errno;
    close(fd);
    return -error;
  }
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_IF, &interface, sizeof(interface));
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl));
  setsockopt(fd, IPPROTO_IP, IP_MULTICAST_LOOP, &loop, sizeof(loop));
  fcntl(fd, F_SETFL, fcntl(fd, F_GETFL) | O_NONBLOCK);
  return fd;
}

void send_to(int fd, const md::Message &message, const sockaddr_in *to) {
  sockaddr_in group{};
  if (!to) {
    group.sin_family = AF_INET;
    group.sin_port = htons(kMdnsPort);
    inet_pton(AF_INET, kMulticastGroup, &group.sin_addr);
    to = &group;
  }
  const std::string packet = md::build(message);
  sendto(fd, packet.data(), packet.size(), 0, reinterpret_cast<const sockaddr *>(to),
         sizeof(*to));
}

class ResponderRun {
public:
  ResponderRun(int fd, uint32_t ip, std::string host)
      : fd_(fd), ip_(ip), host_(std::move(host)) {}

  void loop() {
    restart(now_ms() % 250);
    uint64_t ip_check = now_ms() + kIpCheckIntervalMs;
    while (!responder.stop.load()) {
      const uint64_t now = now_ms();
      const int wait = next_step_ms_ > now
                           ? static_cast<int>(std::min<uint64_t>(next_step_ms_ - now, 500))
                           : 0;
      pollfd descriptor{fd_, POLLIN, 0};
      if (poll(&descriptor, 1, wait) > 0 && (descriptor.revents & POLLIN))
        receive();
      if (responder.stop.load())
        break;
      const uint64_t current = now_ms();
      if (current >= next_step_ms_)
        step(current);
      if (phase_ == Phase::Running && responder.browse_now.exchange(false))
        send_to(fd_, md::browse(), nullptr);
      expire(current);
      if (current >= ip_check) {
        ip_check = current + kIpCheckIntervalMs;
        if (current_ip() != ip_)
          break;
        if (txt() != self_.txt)
          announce_again(current);
      }
    }
    if (phase_ != Phase::Probing)
      send_to(fd_, unsolicited(md::own_records(self_, 0)), nullptr);
  }

private:
  enum class Phase { Probing, Announcing, Running };

  std::vector<std::string> txt() {
    std::lock_guard<std::mutex> lock(responder.lock);
    const std::string name = responder.name.substr(0, kMaxTxtNameBytes);
    return {"id=" + responder.id,
            "name=" + name,
            "model=" + responder.model,
            "fw=" + responder.fw,
            std::string("ver=") + ANIKETOSHEN_VERSION,
            pin_set() ? "pin=1" : "pin=0"};
  }

  void restart(uint64_t delay_ms) {
    self_ = {host_, ip_, static_cast<uint16_t>(port()), txt()};
    own_ = md::own_records(self_);
    phase_ = Phase::Probing;
    sent_ = 0;
    next_step_ms_ = now_ms() + delay_ms;
    set_state("probing", "");
  }

  void announce_again(uint64_t now) {
    self_.txt = txt();
    own_ = md::own_records(self_);
    phase_ = Phase::Announcing;
    sent_ = 0;
    next_step_ms_ = now;
    publish_change();
  }

  static int port() {
    std::lock_guard<std::mutex> lock(responder.lock);
    return responder.port;
  }

  static md::Message unsolicited(std::vector<md::Record> records) {
    md::Message message;
    message.response = true;
    message.answers = std::move(records);
    return message;
  }

  void step(uint64_t now) {
    switch (phase_) {
    case Phase::Probing:
      if (sent_ < 3) {
        send_to(fd_, md::probe(own_), nullptr);
        ++sent_;
        next_step_ms_ = now + 250;
      } else {
        phase_ = Phase::Announcing;
        sent_ = 0;
        next_step_ms_ = now;
      }
      break;
    case Phase::Announcing:
      send_to(fd_, unsolicited(own_), nullptr);
      for (uint64_t &time : last_multicast_ms_)
        time = now;
      if (++sent_ == 1) {
        set_state("running", host_);
        send_to(fd_, md::browse(), nullptr);
      }
      next_step_ms_ = now + 1000;
      if (sent_ == 2) {
        phase_ = Phase::Running;
        next_step_ms_ = now + kBrowseIntervalMs;
      }
      break;
    case Phase::Running:
      send_to(fd_, md::browse(), nullptr);
      next_step_ms_ = now + kBrowseIntervalMs;
      break;
    }
  }

  void conflict(uint64_t now) {
    host_ = md::next_host(host_);
    if (now - conflict_window_ms_ > kConflictWindowMs) {
      conflict_window_ms_ = now;
      conflicts_ = 0;
    }
    restart(++conflicts_ >= kConflictThreshold ? kConflictBackoffMs : 0);
  }

  void receive() {
    for (int i = 0; i < 32; ++i) {
      sockaddr_in from{};
      socklen_t len = sizeof(from);
      const ssize_t n =
          recvfrom(fd_, buffer_.data(), buffer_.size(), 0,
                   reinterpret_cast<sockaddr *>(&from), &len);
      if (n <= 0)
        return;
      if (ntohl(from.sin_addr.s_addr) == ip_ && ntohs(from.sin_port) == kMdnsPort)
        continue;
      md::Message message;
      if (!md::parse(buffer_.data(), static_cast<size_t>(n), message))
        continue;
      const uint64_t now = now_ms();
      if (md::conflicts(message, own_, phase_ == Phase::Probing)) {
        conflict(now);
        return;
      }
      if (message.response)
        learn(message, now);
      else if (phase_ != Phase::Probing)
        reply(message, from, now);
    }
  }

  void reply(const md::Message &query, const sockaddr_in &from, uint64_t now) {
    md::Answer answer = md::answer(query, own_);
    if (answer.answers.empty())
      return;
    const bool legacy = ntohs(from.sin_port) != kMdnsPort;
    if (legacy || answer.unicast) {
      if (now - unicast_window_ms_ >= 1000) {
        unicast_window_ms_ = now;
        unicast_count_ = 0;
      }
      if (++unicast_count_ > kMaxUnicastPerSecond)
        return;
      send_to(fd_, md::make_reply(query, own_, answer, legacy), &from);
      return;
    }
    const auto recent = [&](size_t i) { return now - last_multicast_ms_[i] < 1000; };
    std::erase_if(answer.answers, recent);
    std::erase_if(answer.additional, recent);
    if (answer.answers.empty())
      return;
    for (size_t i : answer.answers)
      last_multicast_ms_[i] = now;
    for (size_t i : answer.additional)
      last_multicast_ms_[i] = now;
    send_to(fd_, md::make_reply(query, own_, answer, false), nullptr);
  }

  void learn(const md::Message &message, uint64_t now) {
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(responder.lock);
      for (md::Peer &peer : md::peers_in(message)) {
        if (!peer.id.empty() && peer.id == responder.id)
          continue;
        if (peer.ttl == 0) {
          changed |= std::erase_if(responder.peers, [&](const auto &entry) {
                       return md::same_name(entry.second.peer.instance, peer.instance);
                     }) > 0;
          continue;
        }
        if (responder.peers.size() >= kMaxPeers && !responder.peers.count(peer.id))
          continue;
        PeerEntry &entry = responder.peers[peer.id];
        const md::Peer &previous = entry.peer;
        changed |= previous.host != peer.host || previous.ip != peer.ip ||
                   previous.port != peer.port || previous.name != peer.name ||
                   previous.model != peer.model || previous.fw != peer.fw ||
                   previous.ver != peer.ver || previous.pin != peer.pin;
        entry.expires_ms =
            now + static_cast<uint64_t>(std::min<uint32_t>(peer.ttl, kMaxPeerTtl)) * 1000;
        entry.last_seen = time(nullptr);
        entry.peer = std::move(peer);
      }
    }
    if (changed)
      publish_change();
  }

  void expire(uint64_t now) {
    bool changed = false;
    {
      std::lock_guard<std::mutex> lock(responder.lock);
      changed = std::erase_if(responder.peers, [&](const auto &entry) {
                  return entry.second.expires_ms <= now;
                }) > 0;
    }
    if (changed)
      publish_change();
  }

  int fd_;
  std::vector<uint8_t> buffer_ = std::vector<uint8_t>(9000);
  uint32_t ip_;
  std::string host_;
  md::Self self_;
  std::vector<md::Record> own_;
  Phase phase_ = Phase::Probing;
  int sent_ = 0;
  uint64_t next_step_ms_ = 0;
  std::array<uint64_t, 5> last_multicast_ms_{};
  uint64_t unicast_window_ms_ = 0;
  uint64_t conflict_window_ms_ = 0;
  int unicast_count_ = 0;
  int conflicts_ = 0;
};

void nap(int ms) {
  for (; ms > 0 && !responder.stop.load(); ms -= 250)
    usleep(250 * 1000);
}

void *responder_thread(void *) {
  read_identity();
  std::string host;
  {
    std::lock_guard<std::mutex> lock(responder.lock);
    host = md::pick_host(responder.setting, responder.name, responder.id);
  }
  while (!responder.stop.load()) {
    const uint32_t ip = current_ip();
    if (!ip) {
      set_state("probing", "");
      nap(2000);
      continue;
    }
    const int fd = open_socket(ip);
    if (fd == -EADDRINUSE) {
      set_state("unavailable", "");
      return nullptr;
    }
    if (fd < 0) {
      nap(10000);
      continue;
    }
    ResponderRun(fd, ip, host).loop();
    close(fd);
  }
  return nullptr;
}

void get_consoles(Request &req, Response &res) {
  const auto refresh = req.query.find("refresh");
  if (refresh != req.query.end() && refresh->second == "1")
    responder.browse_now = true;
  ok(res, consoles_json());
}

}

void mdns_apply(bool enabled, int port, const std::string &setting) {
  if (responder.started) {
    {
      std::lock_guard<std::mutex> lock(responder.lock);
      if (enabled && responder.port == port && responder.setting == setting)
        return;
    }
    responder.stop = true;
    pthread_join(responder.thread, nullptr);
    responder.started = false;
    bool changed_state = false;
    {
      std::lock_guard<std::mutex> lock(responder.lock);
      changed_state = responder.state != "off" || !responder.host.empty() ||
                      !responder.peers.empty();
      responder.state = "off";
      responder.host.clear();
      responder.peers.clear();
    }
    if (changed_state)
      publish_change();
  }
  if (!enabled)
    return;
  {
    std::lock_guard<std::mutex> lock(responder.lock);
    responder.port = port;
    responder.setting = setting;
  }
  responder.stop = false;
  responder.started = pthread_create(&responder.thread, nullptr, responder_thread, nullptr) == 0;
}

std::string mdns_host() {
  std::lock_guard<std::mutex> lock(responder.lock);
  return responder.host;
}

namespace api {
void register_consoles() { route(Method::Get, "/api/v1/consoles", Authed, get_consoles); }
}

}
