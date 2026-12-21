#include "connect/bridge.hpp"

#include "connect/http.hpp"
#include "remote_protocol.hpp"

#include <aniketos/ipc_server.hpp>
#include <aniketos/version.h>

#include <chrono>
#include <condition_variable>
#include <cstdint>
#include <cstring>
#include <mutex>
#include <string>
#include <sys/socket.h>
#include <sys/time.h>

namespace web {
namespace {

namespace rp = remote_protocol;

constexpr int kSlotCount = 32;

enum class SlotState { Free, Waiting, Done };

struct Slot {
  SlotState state = SlotState::Free;
  uint32_t id = 0;
  uint32_t link = 0;
  bool ok = false;
  std::string result;
};

struct Bridge {
  std::mutex send_mu;
  std::mutex mu;
  std::condition_variable cv;
  int fd = -1;
  uint32_t link = 0;
  uint32_t next_id = 0;
  Slot slots[kSlotCount];
};

Bridge bridge;

bool send_frame(int fd, const std::string &frame) {
  return !frame.empty() &&
         aniketos::ipc_network_send_full(fd, frame.data(),
                                         static_cast<int32_t>(frame.size())) ==
             static_cast<int>(frame.size());
}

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

void fail_link(uint32_t link) {
  for (Slot &slot : bridge.slots) {
    if (slot.state != SlotState::Waiting || slot.link != link)
      continue;
    slot.state = SlotState::Done;
    slot.ok = false;
    slot.result = "shellui_unavailable";
  }
  bridge.cv.notify_all();
}

void on_reply(const rp::Header &header, std::string &payload) {
  std::lock_guard<std::mutex> lock(bridge.mu);
  for (Slot &slot : bridge.slots) {
    if (slot.state != SlotState::Waiting || slot.id != header.id)
      continue;
    slot.ok = !(header.flags & rp::kFlagError);
    slot.result = slot.ok ? std::move(payload) : rp::error_code(payload);
    slot.state = SlotState::Done;
    bridge.cv.notify_all();
    return;
  }
}

void on_event(const std::string &payload) {
  std::string event;
  std::string data;
  if (rp::parse_event(payload, event, data))
    sse_broadcast(event.c_str(), data);
}

bool handshake(int fd) {
  rp::Header header;
  std::string payload;
  if (!read_frame(fd, header, payload) || header.type != rp::Type::Hello)
    return false;

  onion_cjson::Root hello(payload);
  const bool same =
      hello && onion_cjson::int_item(hello.get(), "proto", 0) == rp::kProto &&
      std::strcmp(onion_cjson::string_item(hello.get(), "build", ""),
                  ANIKETOSHEN_VERSION) == 0;
  const std::string reply =
      rp::frame(rp::Type::Hello, 0, same ? "{\"ok\":true}" : "{\"ok\":false}");
  const bool sent = send_frame(fd, reply);
  return sent && same;
}

}

bool bridge_connected() {
  std::lock_guard<std::mutex> lock(bridge.mu);
  return bridge.fd >= 0;
}

bool bridge_call(const char *op, const std::string &args_json,
                 std::string &result_json, int timeout_ms) {
  const std::string payload = rp::request_payload(op, args_json, timeout_ms);
  if (payload.empty() || payload.size() > rp::kMaxPayload) {
    result_json = "bad_request";
    return false;
  }
  const auto deadline =
      std::chrono::steady_clock::now() + std::chrono::milliseconds(timeout_ms);

  std::unique_lock<std::mutex> lock(bridge.mu);
  if (bridge.fd < 0) {
    result_json = "shellui_unavailable";
    return false;
  }

  Slot *slot = nullptr;
  for (Slot &candidate : bridge.slots) {
    if (candidate.state == SlotState::Free) {
      slot = &candidate;
      break;
    }
  }
  if (!slot) {
    result_json = "shellui_busy";
    return false;
  }

  if (++bridge.next_id == 0)
    ++bridge.next_id;
  const uint32_t id = bridge.next_id;
  const uint32_t link = bridge.link;
  *slot = Slot{SlotState::Waiting, id, link, false, {}};
  const std::string frame = rp::frame(rp::Type::Request, id, payload);
  lock.unlock();

  {
    std::lock_guard<std::mutex> send(bridge.send_mu);
    if (bridge.link == link && bridge.fd >= 0 && !send_frame(bridge.fd, frame))
      (void)shutdown(bridge.fd, SHUT_RDWR);
  }

  lock.lock();
  bridge.cv.wait_until(lock, deadline,
                       [slot] { return slot->state == SlotState::Done; });
  const bool done = slot->state == SlotState::Done;
  const bool success = done && slot->ok;
  result_json = done ? std::move(slot->result) : "shellui_timeout";
  *slot = Slot{};
  return success;
}

void bridge_serve(int fd) {
  timeval timeout{30, 0};
  (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof(timeout));
  (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));

  if (!handshake(fd)) {
    (void)shutdown(fd, SHUT_RDWR);
    return;
  }

  uint32_t link = 0;
  {
    std::lock_guard<std::mutex> send(bridge.send_mu);
    std::lock_guard<std::mutex> lock(bridge.mu);
    if (bridge.fd >= 0) {
      (void)shutdown(bridge.fd, SHUT_RDWR);
      fail_link(bridge.link);
    }
    bridge.fd = fd;
    link = ++bridge.link;
    sse_broadcast("shellui", "{\"online\":true}");
  }

  rp::Header header;
  std::string payload;
  while (read_frame(fd, header, payload)) {
    if (header.type == rp::Type::Reply) {
      on_reply(header, payload);
    } else if (header.type == rp::Type::Event) {
      on_event(payload);
    } else if (header.type == rp::Type::Ping) {
      std::unique_lock<std::mutex> send(bridge.send_mu, std::try_to_lock);
      if (send && bridge.link == link &&
          !send_frame(fd, rp::frame(rp::Type::Pong, 0, {})))
        break;
    } else {
      break;
    }
  }

  {
    std::lock_guard<std::mutex> send(bridge.send_mu);
    std::lock_guard<std::mutex> lock(bridge.mu);
    if (bridge.link == link) {
      bridge.fd = -1;
      fail_link(link);
      sse_broadcast("shellui", "{\"online\":false}");
    }
  }
  (void)shutdown(fd, SHUT_RDWR);
}

}
