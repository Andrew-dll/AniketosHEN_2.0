#include "remote/registry.hpp"
#include "remote_internal.hpp"
#include "remote_protocol.hpp"

#include <msg.hpp>
#include <aniketos/ipc_server.hpp>
#include <aniketos/system_tmp.h>
#include <aniketos/version.h>

#include <chrono>
#include <condition_variable>
#include <cstring>
#include <deque>
#include <mutex>
#include <pthread.h>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>
#include <utility>

namespace RemoteBridge::detail {
namespace {

namespace rp = remote_protocol;

struct Op {
  std::string name;
  RemoteFn fn = nullptr;
  bool ui = false;
};

struct Registry {
  std::mutex mu;
  Op ops[64];
};

Registry registry;

struct Outbox {
  std::mutex mu;
  std::condition_variable cv;
  int fd = -1;
  uint32_t link = 0;
  bool sending = false;
  std::deque<std::string> frames;
  std::string changed;
};

Outbox outbox;
constexpr size_t kMaxQueuedFrames = 64;

bool read_frame(int fd, rp::Header &header, std::string &payload) {
  uint8_t raw[rp::kHeaderSize];
  if (aniketos::ipc_network_recv_full(fd, raw, sizeof(raw)) !=
          static_cast<int>(sizeof(raw)) ||
      !rp::decode_header(raw, header))
    return false;
  payload.assign(header.len, '\0');
  return header.len == 0 ||
         aniketos::ipc_network_recv_full(fd, payload.data(),
                                         static_cast<int32_t>(header.len)) ==
             static_cast<int>(header.len);
}

bool send_all(int fd, const std::string &data) {
  return !data.empty() &&
         aniketos::ipc_network_send_full(fd, data.data(),
                                         static_cast<int32_t>(data.size())) ==
             static_cast<int>(data.size());
}

Op find_op(const std::string &name) {
  std::lock_guard<std::mutex> lock(registry.mu);
  for (const Op &op : registry.ops)
    if (!op.name.empty() && name == op.name)
      return op;
  return {};
}

int attach(bool *refused) {
  *refused = false;
  const int fd = aniketos::ipc_unix_connect(ANIKETOS_SYSTEM_TMP_UTIL_SOCKET);
  if (fd < 0)
    return -1;
  const timeval timeout{35, 0};
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

  IPCMessage attach_msg{};
  attach_msg.cmd = BREW_UTIL_REMOTE_ATTACH;
  std::strcpy(attach_msg.msg, "{}");
  IPCMessage attach_reply{};
  bool ok =
      aniketos::ipc_network_send_full(fd, &attach_msg, sizeof(attach_msg)) ==
          static_cast<int>(sizeof(attach_msg)) &&
      aniketos::ipc_network_recv_full(fd, &attach_reply, sizeof(attach_reply)) ==
          static_cast<int>(sizeof(attach_reply)) &&
      attach_reply.error == 0;
  *refused = !ok;
  if (ok) {
    cJSON *hello = cJSON_CreateObject();
    cJSON_AddNumberToObject(hello, "proto", rp::kProto);
    cJSON_AddStringToObject(hello, "build", ANIKETOSHEN_VERSION);
    rp::Header header;
    std::string payload;
    ok = send_all(fd, rp::frame(rp::Type::Hello, 0,
                                onion_cjson::print_owned(hello))) &&
         read_frame(fd, header, payload) && header.type == rp::Type::Hello;
    if (ok) {
      onion_cjson::Root hello_reply(payload);
      *refused = !hello_reply ||
                 !onion_cjson::bool_item(hello_reply.get(), "ok", false);
      ok = !*refused;
    }
  }
  if (!ok) {
    (void)shutdown(fd, SHUT_RDWR);
    aniketos::ipc_network_close(fd);
    return -1;
  }
  return fd;
}

void dispatch(uint32_t link, uint32_t id, const std::string &payload) {
  std::string op;
  std::string args;
  int timeout_ms = 0;
  if (!rp::parse_request(payload, op, args, timeout_ms)) {
    reply(link, id, false, "bad_request");
    return;
  }
  const uint64_t deadline = now_ms() + (timeout_ms > 0 ? timeout_ms : 5000);
  std::string result;
  std::string code;
  if (op == "approval") {
    if (!approval_request(link, id, args, deadline, code))
      reply(link, id, false, code);
    return;
  }
  const Op handler = find_op(op);
  if (!handler.fn) {
    reply(link, id, false, "unknown_op");
  } else if (handler.ui) {
    if (!queue_push(link, id, handler.fn, std::move(args), deadline))
      reply(link, id, false, "busy");
  } else {
    const bool ok = handler.fn(args, result, code);
    reply(link, id, ok, ok ? result : code);
  }
}

void serve(int fd, uint32_t link) {
  rp::Header header;
  std::string payload;
  while (read_frame(fd, header, payload)) {
    if (header.type == rp::Type::Request)
      dispatch(link, header.id, payload);
    else if (header.type != rp::Type::Pong)
      return;
  }
}

void *reader_thread(void *) {
  while (true) {
    bool refused = false;
    const int fd = attach(&refused);
    if (fd < 0) {
      sleep(refused ? 30 : 1);
      continue;
    }
    uint32_t link = 0;
    {
      std::lock_guard<std::mutex> lock(outbox.mu);
      outbox.fd = fd;
      link = ++outbox.link;
      outbox.frames.clear();
      outbox.changed.clear();
    }
    outbox.cv.notify_all();

    serve(fd, link);

    (void)shutdown(fd, SHUT_RDWR);
    {
      std::unique_lock<std::mutex> lock(outbox.mu);
      outbox.fd = -1;
      outbox.frames.clear();
      outbox.changed.clear();
      outbox.cv.wait(lock, [] { return !outbox.sending; });
    }
    aniketos::ipc_network_close(fd);
    queue_clear();
    sleep(1);
  }
  return nullptr;
}

void *writer_thread(void *) {
  uint64_t last_ping = 0;
  while (true) {
    std::deque<std::string> batch;
    int fd = -1;
    {
      std::unique_lock<std::mutex> lock(outbox.mu);
      outbox.cv.wait_for(lock, std::chrono::seconds(10), [] {
        return outbox.fd >= 0 &&
               (!outbox.frames.empty() || !outbox.changed.empty());
      });
      if (outbox.fd < 0)
        continue;
      batch.swap(outbox.frames);
      if (!outbox.changed.empty()) {
        batch.push_back(std::move(outbox.changed));
        outbox.changed.clear();
      }
      fd = outbox.fd;
      outbox.sending = true;
    }
    const uint64_t now = now_ms();
    if (now - last_ping >= 10000) {
      batch.push_back(rp::frame(rp::Type::Ping, 0, {}));
      last_ping = now;
    }
    for (const std::string &frame : batch) {
      if (!send_all(fd, frame)) {
        (void)shutdown(fd, SHUT_RDWR);
        break;
      }
    }
    {
      std::lock_guard<std::mutex> lock(outbox.mu);
      outbox.sending = false;
    }
    outbox.cv.notify_all();
  }
  return nullptr;
}

}

uint64_t now_ms() {
  timespec ts{};
  clock_gettime(CLOCK_MONOTONIC, &ts);
  return static_cast<uint64_t>(ts.tv_sec) * 1000u +
         static_cast<uint64_t>(ts.tv_nsec / 1000000);
}

void reply(uint32_t link, uint32_t id, bool ok, const std::string &body) {
  std::string frame;
  if (ok) {
    frame = rp::frame(rp::Type::Reply, id, body);
    if (frame.empty())
      frame = rp::frame(rp::Type::Reply, id, rp::error_payload("too_large"),
                        rp::kFlagError);
  } else {
    frame = rp::frame(rp::Type::Reply, id,
                      rp::error_payload(body.empty() ? "internal"
                                                     : body.c_str()),
                      rp::kFlagError);
  }
  {
    std::lock_guard<std::mutex> lock(outbox.mu);
    if (outbox.fd < 0 || link != outbox.link)
      return;
    outbox.frames.push_back(std::move(frame));
  }
  outbox.cv.notify_all();
}

bool start_threads() {
  pthread_t reader{};
  pthread_t writer{};
  if (pthread_create(&writer, nullptr, writer_thread, nullptr) != 0)
    return false;
  pthread_detach(writer);
  if (pthread_create(&reader, nullptr, reader_thread, nullptr) != 0)
    return false;
  pthread_detach(reader);
  return true;
}

}

void remote_register(const char *op, RemoteFn fn, bool ui_thread) {
  using namespace RemoteBridge::detail;
  if (!remote_protocol::name_ok(op) || !fn)
    return;
  std::lock_guard<std::mutex> lock(registry.mu);
  Op *free_slot = nullptr;
  for (Op &slot : registry.ops) {
    if (!slot.name.empty() && slot.name == op) {
      slot = {op, fn, ui_thread};
      return;
    }
    if (slot.name.empty() && !free_slot)
      free_slot = &slot;
  }
  if (free_slot)
    *free_slot = {op, fn, ui_thread};
}

void remote_emit(const char *event, const std::string &json) {
  using namespace RemoteBridge::detail;
  std::string frame = remote_protocol::frame(
      remote_protocol::Type::Event, 0,
      remote_protocol::event_payload(event, json));
  if (frame.size() <= remote_protocol::kHeaderSize)
    return;
  {
    std::lock_guard<std::mutex> lock(outbox.mu);
    if (outbox.fd < 0)
      return;
    if (std::strcmp(event, "changed") == 0)
      outbox.changed = std::move(frame);
    else if (outbox.frames.size() < kMaxQueuedFrames)
      outbox.frames.push_back(std::move(frame));
  }
  outbox.cv.notify_all();
}
