#pragma once

#include "connect/http.hpp"

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <ctime>
#include <map>
#include <mutex>
#include <string>
#include <string_view>
#include <vector>

namespace web {

constexpr size_t kMaxHead = 8 * 1024;
constexpr size_t kMaxJsonBody = 64 * 1024;
constexpr long long kMaxUpload = 64LL * 1024 * 1024;
constexpr int kMaxConns = 24;
constexpr int kMaxStreams = 8;
constexpr int kMaxRequestsPerConn = 100;

struct HeadResult {
  int status = 0;
  const char *code = "";
  bool keep_alive = true;
  bool expect_continue = false;
};

size_t head_length(const char *buf, size_t len);
HeadResult parse_head(std::string_view head, Request &out);
bool url_decode(std::string_view in, std::string &out, bool plus_is_space);
std::string cookie_value(const std::string &cookie_header, std::string_view name);
const char *status_text(int status);
const char *method_name(Method);
std::string serialize_head(const Response &, long long content_length, bool keep_alive);
std::string error_json(const char *code, const char *message);

struct Route {
  Method method;
  std::vector<std::string> segments;
  unsigned guards;
  Handler handler;
};

class Router {
public:
  enum class Match { Found, WrongMethod, NotFound };
  void add(Method, const char *pattern, unsigned guards, Handler);
  Match match(Method, std::string_view raw_path, const Route **route,
              std::map<std::string, std::string> &params, std::string &allow) const;
  void clear() { routes_.clear(); }

private:
  std::vector<Route> routes_;
};

Router &global_router();

std::string valid_pin(const std::string &pin);

class SessionTable {
public:
  static constexpr int kMaxSessions = 16;
  static constexpr int kMaxFails = 5;
  static constexpr int kFirstLockSec = 30;
  static constexpr int kMaxLockSec = 300;
  static constexpr int kSessionSec = 30 * 24 * 3600;

  enum class Login { Ok, Wrong, Locked, NoRandom };

  void set_pin(const std::string &pin);
  bool pin_set() const;
  void set_trust_all(bool on) { trust_all_ = on; }
  bool trust_all() const { return trust_all_; }
  Login login(const std::string &given, time_t now, std::string &token, int &retry_in);
  bool lookup(const std::string &token, time_t now, bool &approved, int &approval_left) const;
  void logout(const std::string &token, time_t now);
  void approve(const std::string &token, int ttl, time_t now);

private:
  struct Slot {
    std::string token;
    time_t created = 0;
    time_t approved_until = 0;
  };
  int find(const std::string &token, time_t now) const;
  void clear_locked();

  mutable std::mutex mu_;
  std::atomic<bool> trust_all_{false};
  std::string pin_;
  Slot slots_[kMaxSessions];
  int next_ = 0;
  int fails_ = 0;
  time_t locked_until_ = 0;
  int lock_sec_ = kFirstLockSec;
};

SessionTable &sessions();
bool new_token(std::string &out);

class DeviceTable {
public:
  static constexpr size_t kMaxDevices = 16;
  static constexpr size_t kTokenBytes = 32;
  static constexpr size_t kTokenLength = kTokenBytes * 2;
  static constexpr long long kOnlineSec = 300;

  struct Device {
    std::string id;
    std::string label;
    std::string ip;
    long long created = 0;
    long long expires = 0;
    long long last_seen = 0;
  };

  DeviceTable();
  explicit DeviceTable(std::string path);
  DeviceTable(const DeviceTable &) = delete;
  DeviceTable &operator=(const DeviceTable &) = delete;

  void set_path_for_tests(const std::string &path);
  void set_default_days(int days);
  int default_days() const;
  bool pair(const std::string &label, const std::string &ip, long long now,
            std::string *token, std::string *id, long long *expires = nullptr);
  bool lookup(const std::string &token, long long now, Device *out);
  bool revoke(const std::string &id, bool *write_failed = nullptr);
  void revoke_all();
  std::vector<Device> list(long long now);
  size_t count(long long now);
  size_t online_count(long long now);

private:
  struct Record {
    std::string id;
    std::string hash;
    std::string salt;
    std::string label;
    std::string ip;
    long long created = 0;
    long long expires = 0;
    long long last_seen = 0;
  };

  void ensure_loaded_locked();
  void prune_locked(long long now);
  bool write_locked(long long now);

  mutable std::mutex mu_;
  std::string path_;
  std::vector<Record> records_;
  bool loaded_ = false;
  int default_days_ = 30;
};

DeviceTable &devices();

constexpr long long kDeviceNeverCookieSec = 400LL * 24 * 60 * 60;
void set_device_cookie(Response &, const std::string &token, long long max_age);
void clear_device_cookie(Response &);

class RateLimiter {
public:
  RateLimiter(int max_hits, int window_sec) : max_(max_hits), window_(window_sec) {}
  bool allow(const std::string &ip, time_t now, int &retry_in);

private:
  struct Entry {
    std::string ip;
    time_t start = 0;
    int hits = 0;
  };
  std::mutex mu_;
  Entry entries_[16];
  int max_, window_;
};

bool host_allowed(std::string_view host);
bool origin_matches(std::string_view origin, std::string_view host);
int check_guards(const Request &, unsigned guards, bool pin_is_set, const char **code);

struct SiteFile {
  const char *name;
  const unsigned char *data;
  const uint64_t *size;
};
extern const SiteFile kSiteFiles[];

const SiteFile *site_find(const SiteFile *table, std::string_view decoded_path);
const char *mime_of(std::string_view name);
const char *cache_of(std::string_view name);
bool serve_static(const Request &, Response &);
unsigned site_page_loads();
void site_reset_page_loads();

class EventRing {
public:
  static constexpr int kSize = 32;
  uint64_t publish(std::string frame);
  uint64_t head() const { return head_; }
  bool since(uint64_t &cursor, std::vector<std::string> &out) const;

private:
  std::string frames_[kSize];
  uint64_t head_ = 0;
};

std::string sse_frame(const char *event, const std::string &json);
void sse_run(Conn &);
void sse_handler(Request &, Response &);
void sse_wake_all();

int server_start(int port);
bool server_stop();
bool conn_send(Conn &, const void *data, size_t len);
bool conn_peer_gone(Conn &);
bool conn_mark_stream(Conn &);

}
