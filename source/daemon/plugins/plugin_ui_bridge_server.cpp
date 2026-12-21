#include "plugin_ui_bridge_server.hpp"

#include <aniketos/ipc_server.hpp>
#include <aniketos/plugin_ui_bridge.hpp>
#include <aniketos/system_tmp.h>

#include <atomic>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <map>
#include <mutex>
#include <pthread.h>
#include <span>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <vector>

namespace aniketos::daemon::plugin_ui_bridge {
namespace {

constexpr size_t kMaxQueuedEventsPerOwner = 64;

class EventQueue final : public plugin_session::EventSource {
public:
  void push(const plugin_ui::ActionEvent &event) {
    std::vector<uint8_t> encoded;
    if (!plugin_bridge::encode_ui_event(event, encoded)) return;
    std::lock_guard<std::mutex> lock(mutex_);
    std::deque<std::vector<uint8_t>> &queue = queues_by_owner_[event.owner];
    if (queue.size() >= kMaxQueuedEventsPerOwner) queue.pop_front();
    queue.push_back(std::move(encoded));
  }

  plugin_ui::WireResponse poll(std::string_view owner) override {
    std::lock_guard<std::mutex> lock(mutex_);
    auto queue_it = queues_by_owner_.find(std::string(owner));
    if (queue_it == queues_by_owner_.end() || queue_it->second.empty())
      return {plugin_ui::Status::NotFound, {}};
    std::vector<uint8_t> event = std::move(queue_it->second.front());
    queue_it->second.pop_front();
    if (queue_it->second.empty()) queues_by_owner_.erase(queue_it);
    return {plugin_ui::Status::Ok, std::move(event)};
  }

  void disconnect(std::string_view owner) override {
    std::lock_guard<std::mutex> lock(mutex_);
    queues_by_owner_.erase(std::string(owner));
  }

private:
  std::mutex mutex_;
  std::map<std::string, std::deque<std::vector<uint8_t>>> queues_by_owner_;
};

std::atomic_bool g_running{false};
std::atomic<int> g_listener_fd{-1};
std::atomic<int> g_client_fd{-1};
std::mutex g_lifecycle_mutex;
pthread_t g_server_thread{};
bool g_thread_started = false;
std::mutex g_publish_mutex;
std::mutex g_send_mutex;
std::mutex g_snapshot_mutex;
std::vector<uint8_t> g_snapshot;
uint64_t g_snapshot_generation = 0;
plugin_ui::ProtocolBroker *g_broker = nullptr;
EventQueue g_events;

bool send_frame_locked(int socket_fd, plugin_bridge::MessageType type,
                       std::span<const uint8_t> payload) {
  if (socket_fd < 0 || payload.size() > plugin_bridge::kMaxPayloadSize)
    return false;
  uint8_t header[plugin_bridge::kFrameHeaderSize];
  if (!plugin_bridge::encode_frame_header(
          {type, static_cast<uint32_t>(payload.size())}, header))
    return false;
  if (ipc_network_send_full(socket_fd, header, sizeof(header)) !=
      static_cast<int>(sizeof(header)))
    return false;
  if (payload.empty()) return true;
  return ipc_network_send_full(socket_fd, payload.data(),
                               static_cast<int32_t>(payload.size())) ==
         static_cast<int>(payload.size());
}

void publish_snapshot(const plugin_ui::RegistrySnapshot &snapshot, void *) {
  std::vector<uint8_t> encoded;
  if (!plugin_bridge::encode_snapshot(snapshot, encoded)) return;

  std::lock_guard<std::mutex> publish_lock(g_publish_mutex);
  {
    std::lock_guard<std::mutex> snapshot_lock(g_snapshot_mutex);
    if (snapshot.generation < g_snapshot_generation) return;
    g_snapshot = encoded;
    g_snapshot_generation = snapshot.generation;
  }

  std::lock_guard<std::mutex> send_lock(g_send_mutex);
  const int client_fd = g_client_fd.load(std::memory_order_acquire);
  if (client_fd < 0) return;
  if (!send_frame_locked(client_fd, plugin_bridge::MessageType::Snapshot,
                         encoded))
    (void)shutdown(client_fd, SHUT_RDWR);
}

bool attach_client(int client_fd) {
  std::lock_guard<std::mutex> publish_lock(g_publish_mutex);
  std::vector<uint8_t> snapshot;
  {
    std::lock_guard<std::mutex> snapshot_lock(g_snapshot_mutex);
    snapshot = g_snapshot;
  }
  if (snapshot.empty()) return false;
  std::lock_guard<std::mutex> send_lock(g_send_mutex);
  if (!send_frame_locked(client_fd, plugin_bridge::MessageType::Snapshot,
                         snapshot))
    return false;
  g_client_fd.store(client_fd, std::memory_order_release);
  return true;
}

void handle_action(std::span<const uint8_t> payload) {
  plugin_bridge::ActionRequest action;
  if (!plugin_bridge::decode_action(payload, action) || !g_broker) return;
  plugin_ui::ActionEvent event;
  const plugin_ui::Status status = g_broker->dispatch_action(
      action.handle, action.node_id, action.value, event);
  if (status != plugin_ui::Status::Ok) return;
  g_events.push(event);
}

void serve_client(int client_fd) {
  while (g_running.load(std::memory_order_acquire)) {
    uint8_t header_bytes[plugin_bridge::kFrameHeaderSize];
    if (ipc_network_recv_full(client_fd, header_bytes, sizeof(header_bytes)) !=
        static_cast<int>(sizeof(header_bytes)))
      break;
    plugin_bridge::FrameHeader header;
    if (!plugin_bridge::decode_frame_header(header_bytes, header) ||
        header.type != plugin_bridge::MessageType::Action)
      break;
    std::vector<uint8_t> payload(header.payload_size);
    if (!payload.empty() &&
        ipc_network_recv_full(client_fd, payload.data(),
                              static_cast<int32_t>(payload.size())) !=
            static_cast<int>(payload.size()))
      break;
    handle_action(payload);
  }
}

void close_client_socket(int client_fd) {
  std::lock_guard<std::mutex> lock(g_send_mutex);
  int expected_fd = client_fd;
  if (!g_client_fd.compare_exchange_strong(expected_fd, -1)) return;
  (void)shutdown(expected_fd, SHUT_RDWR);
  ipc_network_close(expected_fd);
}

void release_client_socket() {
  std::lock_guard<std::mutex> lock(g_send_mutex);
  ipc_release_listen_fd(&g_client_fd);
}

void *server_thread(void *) {
  while (g_running.load(std::memory_order_acquire)) {
    const int listener_fd =
        ipc_network_listen(ANIKETOS_SYSTEM_TMP_SHELLUI_PLUGIN_SOCKET);
    if (listener_fd < 0) {
      if (!g_running.load(std::memory_order_acquire)) break;
      sleep(1);
      continue;
    }
    g_listener_fd.store(listener_fd, std::memory_order_release);
    while (g_running.load(std::memory_order_acquire)) {
      const int client_fd = ipc_network_accept(listener_fd);
      if (client_fd < 0) break;
      if (!g_running.load(std::memory_order_acquire)) {
        ipc_network_close(client_fd);
        break;
      }
      if (!attach_client(client_fd)) {
        ipc_network_close(client_fd);
        continue;
      }
      serve_client(client_fd);
      close_client_socket(client_fd);
    }
    int expected_listener = listener_fd;
    if (g_listener_fd.compare_exchange_strong(expected_listener, -1))
      ipc_network_close(listener_fd);
    if (g_running.load(std::memory_order_acquire)) sleep(1);
  }
  return nullptr;
}

}

bool start(plugin_ui::ProtocolBroker &broker, plugin_ui::Registry &registry) {
  std::lock_guard<std::mutex> lifecycle_lock(g_lifecycle_mutex);
  if (g_thread_started) return true;
  g_broker = &broker;
  broker.set_snapshot_sink(publish_snapshot, nullptr);
  publish_snapshot(registry.snapshot(), nullptr);
  g_running.store(true, std::memory_order_release);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, server_thread, nullptr) != 0) {
    g_running.store(false, std::memory_order_release);
    broker.set_snapshot_sink(nullptr, nullptr);
    g_broker = nullptr;
    return false;
  }
  g_server_thread = thread;
  g_thread_started = true;
  return true;
}

void stop() {
  std::lock_guard<std::mutex> lifecycle_lock(g_lifecycle_mutex);
  g_running.store(false, std::memory_order_release);
  if (g_broker) g_broker->set_snapshot_sink(nullptr, nullptr);
  ipc_release_listen_fd(&g_listener_fd);
  release_client_socket();
  if (g_thread_started) {
    (void)pthread_join(g_server_thread, nullptr);
    g_server_thread = {};
    g_thread_started = false;
  }
  g_broker = nullptr;
  unlink(ANIKETOS_SYSTEM_TMP_SHELLUI_PLUGIN_SOCKET);
}

void restart() {
  std::lock_guard<std::mutex> lifecycle_lock(g_lifecycle_mutex);
  if (!g_running.load(std::memory_order_acquire)) return;
  ipc_release_listen_fd(&g_listener_fd);
  release_client_socket();
}

bool is_listening() {
  return g_listener_fd.load(std::memory_order_acquire) >= 0;
}

plugin_session::EventSource &event_source() { return g_events; }

}
