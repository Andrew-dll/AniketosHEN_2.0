#include "plugin_ui_bridge_client.hpp"

#include "dynamic_ui_runtime.hpp"
#include "remote/registry.hpp"

#include <aniketos/ipc_server.hpp>
#include <aniketos/plugin_ui_bridge.hpp>
#include <aniketos/system_tmp.h>

#include <atomic>
#include <cstdint>
#include <mutex>
#include <pthread.h>
#include <string>
#include <string_view>
#include <sys/socket.h>
#include <unistd.h>
#include <utility>
#include <vector>

namespace aniketos::shellui::plugin_ui_bridge {
namespace {

std::atomic_bool g_started{false};
std::atomic<int> g_socket{-1};
std::mutex g_socket_mutex;

bool send_all(int socket, const void *data, std::size_t size) {
  return ipc_network_send_full(socket, data, static_cast<int32_t>(size)) ==
         static_cast<int>(size);
}

bool recv_all(int socket, void *data, std::size_t size) {
  return ipc_network_recv_full(socket, data, static_cast<int32_t>(size)) ==
         static_cast<int>(size);
}

bool send_action(plugin_ui::Handle handle, const plugin_ui::Node &node,
                 std::string_view value, void *) {
  std::vector<uint8_t> payload;
  if (!aniketos::plugin_bridge::encode_action(
          {handle, node.id, std::string(value)}, payload))
    return false;

  uint8_t header[aniketos::plugin_bridge::kFrameHeaderSize];
  if (!aniketos::plugin_bridge::encode_frame_header(
          {aniketos::plugin_bridge::MessageType::Action,
           static_cast<uint32_t>(payload.size())},
          header))
    return false;

  std::lock_guard<std::mutex> lock(g_socket_mutex);
  const int socket = g_socket.load(std::memory_order_acquire);
  if (socket < 0)
    return false;
  const bool sent = send_all(socket, header, sizeof(header)) &&
                    send_all(socket, payload.data(), payload.size());
  if (!sent)
    (void)shutdown(socket, SHUT_RDWR);
  return sent;
}

void close_socket(int expected) {
  std::lock_guard<std::mutex> lock(g_socket_mutex);
  if (g_socket.compare_exchange_strong(expected, -1)) {
    (void)shutdown(expected, SHUT_RDWR);
    (void)ipc_network_close(expected);
  }
}

bool receive_snapshots(int socket) {
  for (;;) {
    uint8_t header_bytes[aniketos::plugin_bridge::kFrameHeaderSize];
    if (!recv_all(socket, header_bytes, sizeof(header_bytes)))
      return false;

    aniketos::plugin_bridge::FrameHeader header;
    if (!aniketos::plugin_bridge::decode_frame_header(header_bytes, header) ||
        header.type != aniketos::plugin_bridge::MessageType::Snapshot)
      return false;

    std::vector<uint8_t> payload(header.payload_size);
    if (!payload.empty() && !recv_all(socket, payload.data(), payload.size()))
      return false;

    plugin_ui::RegistrySnapshot snapshot;
    if (!aniketos::plugin_bridge::decode_snapshot(payload, snapshot))
      return false;
    dynamic_ui::replace_snapshot(std::move(snapshot));
    remote_emit("changed", "{\"domain\":\"toolbox\"}");
  }
}

void *reader_thread(void *) {
  for (;;) {
    const int socket =
        ipc_unix_connect(ANIKETOS_SYSTEM_TMP_SHELLUI_PLUGIN_SOCKET);
    if (socket < 0) {
      sleep(1);
      continue;
    }
    {
      std::lock_guard<std::mutex> lock(g_socket_mutex);
      g_socket.store(socket, std::memory_order_release);
    }
    (void)receive_snapshots(socket);
    close_socket(socket);
    dynamic_ui::replace_snapshot({});
    sleep(1);
  }
}

}

bool start() {
  bool expected = false;
  if (!g_started.compare_exchange_strong(expected, true))
    return true;
  dynamic_ui::set_action_sink(send_action, nullptr);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, reader_thread, nullptr) != 0) {
    dynamic_ui::set_action_sink(nullptr, nullptr);
    g_started.store(false, std::memory_order_release);
    return false;
  }
  pthread_detach(thread);
  return true;
}

}
