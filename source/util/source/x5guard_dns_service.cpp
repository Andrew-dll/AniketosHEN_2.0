/* Ported from nanoDNS 0.4 (https://github.com/drakmor/nanoDNS),
   (c) Drakmor, GPL-3.0.

   This program is free software; you can redistribute it and/or modify it
   under the terms of the GNU General Public License as published by the
   Free Software Foundation; either version 3, or (at your option) any
   later version. */
#include "x5guard_dns_service.hpp"

#include "x5guard_dns.hpp"

#include <aniketos/fs.h>
#include <aniketos/notify.h>
#include <aniketos/proc_query.h>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <mutex>
#include <string>

namespace {

using namespace aniketos::x5guard_dns;

constexpr size_t kConfigCap = 256 * 1024;
constexpr int kPollMs = 250;
constexpr int kListenerRetryMs = 1000;
constexpr int kIpv6RetryMs = 60000;
constexpr int kStatusEveryMs = 30000;
constexpr const char *kOtherServer = "nanodns.elf";

enum class State { Off, Starting, Running, Busy, Failed };
constexpr const char *kStateNames[] = {"off", "starting", "running", "busy",
                                      "failed"};

struct Server {
  std::mutex apply_lock;
  pthread_t thread{};
  bool started = false;
  std::atomic<bool> stop{false};
  Service service;

  std::mutex lock;
  State state = State::Off;
  int error = 0;
  std::string bind;
  std::string holder;
  size_t rules = 0;
  size_t exceptions = 0;
  std::atomic<uint32_t> requests{0};
  std::atomic<uint32_t> blocked{0};
  std::atomic<uint32_t> forwarded{0};
  std::atomic<uint32_t> failed{0};
  std::atomic<uint32_t> refused{0};
} server;

int64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return int64_t(ts.tv_sec) * 1000 + ts.tv_nsec / 1000000;
}

void write_status() {
  const std::string json = x5guard_dns_status_json();
  (void)write_file_atomic_if_changed(server.service.status_path.c_str(),
                                     json.data(), json.size());
}

void set_state(State state, int error = 0, const std::string &holder = {}) {
  {
    std::lock_guard<std::mutex> guard(server.lock);
    server.state = state;
    server.error = error;
    server.holder = holder;
  }
  write_status();
}

bool read_text(const std::string &path, std::string *out) {
  FILE *file = std::fopen(path.c_str(), "rb");
  if (!file)
    return false;
  out->resize(kConfigCap + 1);
  const size_t got = std::fread(out->data(), 1, out->size(), file);
  const bool failed = std::ferror(file) != 0;
  std::fclose(file);
  if (failed || got > kConfigCap)
    return false;
  out->resize(got);
  return true;
}

int open_listener(int family, const Config &config, uint16_t port) {
  if (family != AF_INET && family != AF_INET6)
    return -EAFNOSUPPORT;
  const int fd = socket(family, SOCK_DGRAM, 0);
  if (fd < 0)
    return -errno;

  int bind_result = 0;
  if (family == AF_INET6) {
    const int on = 1;
    if (setsockopt(fd, IPPROTO_IPV6, IPV6_V6ONLY, &on, sizeof(on)) != 0) {
      const int err = errno;
      close(fd);
      return -err;
    }
    sockaddr_in6 addr{};
    addr.sin6_family = AF_INET6;
    addr.sin6_port = htons(port);
    std::memcpy(&addr.sin6_addr, config.bind6, 16);
    bind_result =
        bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  } else {
    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(port);
    addr.sin_addr.s_addr = config.bind4;
    bind_result =
        bind(fd, reinterpret_cast<sockaddr *>(&addr), sizeof(addr));
  }
  if (bind_result != 0) {
    const int err = errno;
    close(fd);
    return -err;
  }
  return fd;
}

std::string ip_text(int family, const void *addr) {
  char text[INET6_ADDRSTRLEN] = "?";
  if (!inet_ntop(family, addr, text, sizeof(text)))
    return "?";
  return text;
}

struct Listener {
  int family;
  int fd = -1;
  int64_t retry_at = 0;
};

struct Run {
  Config config;
  Listener v4{AF_INET};
  Listener v6{AF_INET6};
  size_t first_upstream = 0;
  State told = State::Starting;
  uint8_t query[kMaxPacket + 1];
  uint8_t reply[kMaxPacket + 1];

  void load_config() {
    const Service &service = server.service;
    std::string text;
    if (!read_text(service.config_path, &text)) {
      if (if_exists(service.config_path.c_str())) {
        text = default_config_text();
      } else {
        if (!read_text(service.import_path, &text))
          text = default_config_text();
        (void)write_file_atomic(service.config_path.c_str(), text.data(),
                                text.size());
      }
    }
    config = parse_config(text);
    std::lock_guard<std::mutex> guard(server.lock);
    server.bind = ip_text(AF_INET, &config.bind4);
    server.rules = config.rules.size();
    server.exceptions = config.exceptions.size();
  }

  void tell(State state, int error, const std::string &holder) {
    if (told == state)
      return;
    told = state;
    if (!server.service.notify)
      return;
    if (state == State::Running)
      aniketos_notify(true, "notify.x5guard.dns.started_fmt",
                      server.bind.c_str());
    else if (state == State::Busy && !holder.empty())
      aniketos_notify(true, "notify.x5guard.dns.busy_fmt", holder.c_str());
    else if (state == State::Busy)
      aniketos_notify(true, "notify.x5guard.dns.busy");
    else if (state == State::Failed)
      aniketos_notify(true, "notify.x5guard.dns.failed_fmt", error);
  }

  void open_listeners(int64_t now) {
    const uint16_t port = server.service.port;
    if (v4.fd < 0 && now >= v4.retry_at) {
      const int fd = open_listener(AF_INET, config, port);
      if (fd >= 0) {
        v4.fd = fd;
        set_state(State::Running);
        tell(State::Running, 0, {});
      } else {
        v4.retry_at = now + server.service.port_retry_ms;
        const int err = -fd;
        const bool busy = err == EADDRINUSE;
        const std::string holder =
            busy && aniketos_find_pid(kOtherServer) > 0 ? kOtherServer : "";
        const State state = busy ? State::Busy : State::Failed;
        set_state(state, err, holder);
        tell(state, err, holder);
      }
    }
    if (config.bind6_on && v4.fd >= 0 && v6.fd < 0 && now >= v6.retry_at) {
      const int fd = open_listener(AF_INET6, config, port);
      if (fd >= 0)
        v6.fd = fd;
      else
        v6.retry_at = now + kIpv6RetryMs;
    }
  }

  void drop(Listener &listener, int retry_ms) {
    if (listener.fd >= 0)
      close(listener.fd);
    listener.fd = -1;
    listener.retry_at = now_ms() + retry_ms;
    if (&listener == &v4) {
      set_state(State::Starting);
      tell(State::Starting, 0, {});
    }
  }

  bool forward(const Question &question, size_t query_size,
               size_t *reply_size) {
    const size_t count = config.upstreams.size();
    const int64_t deadline = now_ms() + config.timeout_ms;
    for (size_t turn = 0; turn < count && !server.stop.load(); ++turn) {
      const int64_t began = now_ms();
      if (began >= deadline)
        break;
      const size_t index = (first_upstream + turn) % count;
      const int64_t slice_end =
          began + (deadline - began) / static_cast<int64_t>(count - turn);
      const int fd = socket(AF_INET, SOCK_DGRAM, 0);
      if (fd < 0)
        return false;

      sockaddr_in to{};
      to.sin_family = AF_INET;
      to.sin_port = htons(server.service.upstream_port);
      to.sin_addr.s_addr = config.upstreams[index];
      bool sent =
          connect(fd, reinterpret_cast<sockaddr *>(&to), sizeof(to)) == 0 &&
          send(fd, query, query_size, MSG_DONTWAIT) ==
              static_cast<ssize_t>(query_size);
      while (sent && !server.stop.load()) {
        const int64_t remaining = slice_end - now_ms();
        if (remaining <= 0)
          break;
        pollfd descriptor{fd, POLLIN, 0};
        const int ready =
            poll(&descriptor, 1,
                 static_cast<int>(std::min<int64_t>(remaining, 100)));
        if (ready < 0) {
          if (errno == EINTR)
            continue;
          break;
        }
        if (ready == 0)
          continue;
        const ssize_t got = recv(fd, reply, sizeof(reply), MSG_DONTWAIT);
        if (got < 0) {
          if (errno == EINTR || errno == EAGAIN || errno == EWOULDBLOCK)
            continue;
          break;
        }
        if (reply_matches(query, question, reply, static_cast<size_t>(got))) {
          close(fd);
          first_upstream = index;
          *reply_size = static_cast<size_t>(got);
          return true;
        }
      }
      close(fd);
    }
    return false;
  }

  void serve(Listener &listener) {
    sockaddr_storage from{};
    socklen_t from_size = sizeof(from);
    const ssize_t got =
        recvfrom(listener.fd, query, sizeof(query), MSG_DONTWAIT,
                 reinterpret_cast<sockaddr *>(&from), &from_size);
    if (got < 0) {
      if (errno == EBADF || errno == EINVAL || errno == ENOTSOCK)
        drop(listener, kListenerRetryMs);
      return;
    }
    Question question;
    if (!parse_query(query, static_cast<size_t>(got), &question)) {
      ++server.refused;
      return;
    }
    ++server.requests;
    const Decision decision = decide(config, question);
    size_t size = 0;
    if (decision.action == Action::Override) {
      size = build_override(query, question, decision.rule->addr, reply,
                            kMaxPacket);
      ++server.blocked;
    } else if (decision.action == Action::NoData) {
      size = build_empty(query, question, 0, reply, kMaxPacket);
      ++server.blocked;
    } else if (forward(question, static_cast<size_t>(got), &size)) {
      ++server.forwarded;
    } else {
      size = build_empty(query, question, kRcodeServFail, reply, kMaxPacket);
      ++server.failed;
    }
    if (size)
      sendto(listener.fd, reply, size, MSG_DONTWAIT,
             reinterpret_cast<sockaddr *>(&from), from_size);
  }

  void loop() {
    load_config();
    int64_t status_at = now_ms() + kStatusEveryMs;
    while (!server.stop.load()) {
      const int64_t now = now_ms();
      open_listeners(now);
      if (now >= status_at) {
        write_status();
        status_at = now + kStatusEveryMs;
      }
      Listener *open[2];
      pollfd fds[2];
      nfds_t count = 0;
      for (Listener *listener : {&v4, &v6}) {
        if (listener->fd >= 0) {
          open[count] = listener;
          fds[count++] = {listener->fd, POLLIN, 0};
        }
      }
      if (count == 0) {
        usleep(kPollMs * 1000);
        continue;
      }
      if (poll(fds, count, kPollMs) <= 0)
        continue;
      for (nfds_t i = 0; i < count; ++i) {
        if (fds[i].revents & (POLLERR | POLLHUP | POLLNVAL))
          drop(*open[i], kListenerRetryMs);
        else if (fds[i].revents & POLLIN)
          serve(*open[i]);
      }
    }
    for (Listener *listener : {&v4, &v6})
      if (listener->fd >= 0)
        close(listener->fd);
  }
};

void *server_thread(void *) {
  Run run;
  run.loop();
  return nullptr;
}

}

void x5guard_dns_apply(bool enabled, const Service &service) {
  std::lock_guard<std::mutex> guard(server.apply_lock);
  if (!enabled) {
    if (!server.started) {
      bool off = false;
      {
        std::lock_guard<std::mutex> state_guard(server.lock);
        off = server.state == State::Off;
      }
      if (off)
        return;
    } else {
      server.stop = true;
      pthread_join(server.thread, nullptr);
      server.started = false;
    }
    set_state(State::Off);
    return;
  }
  if (server.started)
    return;

  server.service = service;
  server.stop = false;
  for (auto *counter : {&server.requests, &server.blocked, &server.forwarded,
                        &server.failed, &server.refused}) {
    *counter = 0;
  }
  set_state(State::Starting);
  const int err = pthread_create(&server.thread, nullptr, server_thread, nullptr);
  server.started = err == 0;
  if (err != 0)
    set_state(State::Failed, err);
}

std::string x5guard_dns_status_json() {
  std::lock_guard<std::mutex> guard(server.lock);
  char out[384];
  std::snprintf(
      out, sizeof(out),
      "{\"state\":\"%s\",\"bind\":\"%s\",\"port\":%u,\"rules\":%zu,"
      "\"exceptions\":%zu,\"holder\":\"%s\",\"error\":%d,\"requests\":%u,"
      "\"blocked\":%u,\"forwarded\":%u,\"failed\":%u,\"refused\":%u}",
      kStateNames[static_cast<int>(server.state)], server.bind.c_str(),
      static_cast<unsigned>(server.service.port), server.rules,
      server.exceptions, server.holder.c_str(), server.error,
      static_cast<unsigned>(server.requests.load()),
      static_cast<unsigned>(server.blocked.load()),
      static_cast<unsigned>(server.forwarded.load()),
      static_cast<unsigned>(server.failed.load()),
      static_cast<unsigned>(server.refused.load()));
  return out;
}
