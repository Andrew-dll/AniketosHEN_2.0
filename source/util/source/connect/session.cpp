#include "connect/server_internal.hpp"

#include <cJSON.hpp>
#include <onion_cjson.hpp>

#include <cerrno>
#include <cstdio>
#include <fcntl.h>
#include <unistd.h>

namespace web {
namespace {

bool same_secret(const std::string &lhs, const std::string &rhs) {
  unsigned difference = static_cast<unsigned>(lhs.size() ^ rhs.size());
  for (size_t i = 0; i < lhs.size(); ++i) {
    const unsigned char rhs_byte =
        i < rhs.size() ? static_cast<unsigned char>(rhs[i]) : 0;
    difference |= static_cast<unsigned char>(lhs[i]) ^ rhs_byte;
  }
  return difference == 0;
}

RateLimiter login_rate(10, 60);

void set_cookie(Response &res, const std::string &token, bool clear) {
  const std::string value =
      clear ? "aks=; Path=/; HttpOnly; SameSite=Strict; Max-Age=0"
            : "aks=" + token +
                  "; Path=/; HttpOnly; SameSite=Strict; Max-Age=" +
                  std::to_string(SessionTable::kSessionSec);
  res.headers.emplace_back("Set-Cookie", value);
}

void respond_too_many(Response &res, const char *code, const char *message,
                      int retry_in) {
  cJSON *root = cJSON_CreateObject();
  cJSON *error = cJSON_AddObjectToObject(root, "error");
  cJSON_AddStringToObject(error, "code", code);
  cJSON_AddStringToObject(error, "message", message);
  cJSON_AddNumberToObject(error, "retry_in", retry_in);
  res.status = 429;
  res.body = onion_cjson::print_owned(root);
  res.headers.emplace_back("Retry-After", std::to_string(retry_in));
}

}

std::string valid_pin(const std::string &pin) {
  if (pin.size() < 4 || pin.size() > 8)
    return {};
  for (char c : pin)
    if (c < '0' || c > '9')
      return {};
  return pin;
}

bool new_token(std::string &out) {
  unsigned char bytes[16];
  const int fd = open("/dev/urandom", O_RDONLY);
  if (fd < 0)
    return false;
  size_t received_total = 0;
  while (received_total < sizeof(bytes)) {
    const ssize_t received =
        read(fd, bytes + received_total, sizeof(bytes) - received_total);
    if (received < 0 && errno == EINTR)
      continue;
    if (received <= 0)
      break;
    received_total += static_cast<size_t>(received);
  }
  close(fd);
  if (received_total != sizeof(bytes))
    return false;
  char hex[33];
  for (size_t i = 0; i < sizeof(bytes); ++i)
    std::snprintf(hex + i * 2, 3, "%02x", static_cast<unsigned>(bytes[i]));
  out = hex;
  return true;
}

void SessionTable::clear_locked() {
  for (Slot &slot : slots_)
    slot = Slot{};
  next_ = 0;
  fails_ = 0;
  locked_until_ = 0;
  lock_sec_ = kFirstLockSec;
}

void SessionTable::set_pin(const std::string &pin) {
  const std::string normalized = valid_pin(pin);
  std::lock_guard<std::mutex> guard(mu_);
  if (normalized == pin_)
    return;
  pin_ = normalized;
  clear_locked();
}

bool SessionTable::pin_set() const {
  std::lock_guard<std::mutex> guard(mu_);
  return !pin_.empty();
}

SessionTable::Login SessionTable::login(const std::string &given, time_t now,
                                        std::string &token, int &retry_in) {
  std::lock_guard<std::mutex> guard(mu_);
  if (!pin_.empty()) {
    if (now < locked_until_) {
      retry_in = static_cast<int>(locked_until_ - now);
      return Login::Locked;
    }
    if (!same_secret(pin_, given)) {
      if (++fails_ < kMaxFails)
        return Login::Wrong;
      fails_ = 0;
      locked_until_ = now + lock_sec_;
      retry_in = lock_sec_;
      const int doubled_lock_sec = lock_sec_ * 2;
      lock_sec_ = doubled_lock_sec > kMaxLockSec ? kMaxLockSec : doubled_lock_sec;
      return Login::Locked;
    }
    fails_ = 0;
    lock_sec_ = kFirstLockSec;
  }
  if (!new_token(token))
    return Login::NoRandom;
  slots_[next_] = Slot{token, now, 0};
  next_ = (next_ + 1) % kMaxSessions;
  return Login::Ok;
}

int SessionTable::find(const std::string &token, time_t now) const {
  if (token.size() != 32)
    return -1;
  for (int i = 0; i < kMaxSessions; ++i) {
    const Slot &slot = slots_[i];
    if (!slot.token.empty() && now - slot.created < kSessionSec &&
        same_secret(slot.token, token))
      return i;
  }
  return -1;
}

bool SessionTable::lookup(const std::string &token, time_t now, bool &approved,
                          int &approval_left) const {
  std::lock_guard<std::mutex> guard(mu_);
  const int index = find(token, now);
  approved = index >= 0 && slots_[index].approved_until > now;
  approval_left =
      approved ? static_cast<int>(slots_[index].approved_until - now) : 0;
  return index >= 0;
}

void SessionTable::logout(const std::string &token, time_t now) {
  std::lock_guard<std::mutex> guard(mu_);
  const int index = find(token, now);
  if (index >= 0)
    slots_[index] = Slot{};
}

void SessionTable::approve(const std::string &token, int ttl, time_t now) {
  std::lock_guard<std::mutex> guard(mu_);
  const int index = find(token, now);
  if (index >= 0)
    slots_[index].approved_until = now + ttl;
}

SessionTable &sessions() {
  static SessionTable table;
  return table;
}

bool pin_set() { return sessions().pin_set(); }

bool trust_all() { return sessions().trust_all(); }

void session_approve(const std::string &session_id, int ttl_seconds) {
  sessions().approve(session_id, ttl_seconds, time(nullptr));
}

void session_login(Request &req, Response &res) {
  const time_t now = time(nullptr);
  int retry_in = 0;
  if (!login_rate.allow(req.client_ip, now, retry_in)) {
    respond_too_many(res, "rate_limited",
                     "Too many attempts from this address", retry_in);
    return;
  }
  std::string given;
  if (!req.body.empty()) {
    onion_cjson::Root body(req.body);
    if (!body || !cJSON_IsObject(body.get())) {
      fail(res, 400, "bad_request", "Body must be {\"pin\":\"<digits>\"}");
      return;
    }
    const cJSON *pin = cJSON_GetObjectItemCaseSensitive(body.get(), "pin");
    if (pin && (!cJSON_IsString(pin) || !pin->valuestring ||
                std::string(pin->valuestring).size() > 16)) {
      fail(res, 400, "bad_request", "Body must be {\"pin\":\"<digits>\"}");
      return;
    }
    if (pin)
      given = pin->valuestring;
  }
  std::string token;
  switch (sessions().login(given, now, token, retry_in)) {
  case SessionTable::Login::Ok: {
    set_cookie(res, token, false);
    req.session_id = token;
    req.authed = true;
    cJSON *data = cJSON_CreateObject();
    cJSON_AddBoolToObject(data, "authed", true);
    cJSON_AddBoolToObject(data, "pin", pin_set());
    ok(res, data);
    return;
  }
  case SessionTable::Login::Wrong:
    fail(res, 401, "wrong_pin", "Wrong PIN");
    return;
  case SessionTable::Login::Locked:
    respond_too_many(res, "locked", "Too many wrong PINs; try again later",
                     retry_in);
    return;
  case SessionTable::Login::NoRandom:
    fail(res, 500, "internal", "No random source");
    return;
  }
}

void session_logout(Request &req, Response &res) {
  sessions().logout(req.session_id, time(nullptr));
  req.session_id.clear();
  set_cookie(res, {}, true);
  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "authed", false);
  ok(res, data);
}

void session_info(Request &req, Response &res) {
  const time_t now = time(nullptr);
  bool approved = false;
  int approval_left = 0;
  const bool known =
      sessions().lookup(req.session_id, now, approved, approval_left);
  const bool has_pin = pin_set();
  const bool authed = has_pin ? known : true;
  const bool trust_all_open = trust_all();

  const auto cookie = req.headers.find("cookie");
  const std::string device_token =
      cookie == req.headers.end()
          ? std::string()
          : cookie_value(cookie->second, "akd");
  DeviceTable::Device device;
  const bool paired =
      req.device_trusted && !device_token.empty() &&
      devices().lookup(device_token, now, &device);
  const long long device_left =
      paired && device.expires > 0 ? device.expires - now : 0;
  if (paired && device.expires == 0)
    set_device_cookie(res, device_token, kDeviceNeverCookieSec);

  cJSON *data = cJSON_CreateObject();
  cJSON_AddBoolToObject(data, "authed", authed);
  cJSON_AddBoolToObject(data, "pin", has_pin);
  cJSON_AddBoolToObject(data, "session", known);
  cJSON_AddBoolToObject(data, "approved",
                        approved || (authed && trust_all_open));
  cJSON_AddNumberToObject(data, "approval_expires_in", approval_left);
  cJSON_AddBoolToObject(data, "trust_all", trust_all_open);
  cJSON_AddBoolToObject(data, "device", paired);
  cJSON_AddNumberToObject(data, "device_expires_in",
                          static_cast<double>(device_left));
  cJSON_AddStringToObject(data, "device_label",
                          paired ? device.label.c_str() : "");
  ok(res, data);
}

}
