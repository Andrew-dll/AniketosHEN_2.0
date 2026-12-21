#include "plugin_ipc_server.hpp"
#include "plugin_host_services.hpp"
#include "plugin_ui_bridge_server.hpp"

#include <aniketos/ipc_server.hpp>
#include <aniketos/system_tmp.h>

#include <atomic>
#include <mutex>
#include <new>
#include <pthread.h>
#include <sys/socket.h>
#include <unistd.h>
#include <unordered_set>

namespace aniketos::daemon::plugin_ipc {
namespace {

constexpr size_t kMaxClients = 32;

struct ClientArgs {
  int socket = -1;
};

std::atomic_bool g_running{false};
std::atomic_bool g_started{false};
std::atomic<int> g_listener{-1};
std::mutex g_lifecycle_mutex;
std::mutex g_clients_mutex;
pthread_t g_server_thread{};
std::unordered_set<int> g_clients;
plugin_ui::Registry g_registry;
plugin_ui::ProtocolBroker g_ui_broker(g_registry);
plugin_session::SessionDirectory g_sessions;

void forget_client(int socket) {
  std::lock_guard<std::mutex> lock(g_clients_mutex);
  g_clients.erase(socket);
}

void shutdown_clients() {
  std::lock_guard<std::mutex> lock(g_clients_mutex);
  for (int socket : g_clients) (void)shutdown(socket, SHUT_RDWR);
}

void close_listener(int expected) {
  if (g_listener.compare_exchange_strong(expected, -1))
    ipc_network_close(expected);
}

void *client_thread(void *opaque) {
  auto *args = static_cast<ClientArgs *>(opaque);
  const int socket = args->socket;
  delete args;

  serve_connection(socket, g_sessions, g_ui_broker,
                   &plugin_ui_bridge::event_source(),
                   &plugin_host::host_services());
  forget_client(socket);
  ipc_network_close(socket);
  return nullptr;
}

void *server_thread(void *) {
  while (g_running.load(std::memory_order_acquire)) {
    const int listener = ipc_network_listen(ANIKETOS_SYSTEM_TMP_PLUGIN_SOCKET);
    if (listener < 0) {
      if (!g_running.load(std::memory_order_acquire)) break;
      sleep(1);
      continue;
    }
    g_listener.store(listener, std::memory_order_release);

    while (g_running.load(std::memory_order_acquire)) {
      const int client = ipc_network_accept(listener);
      if (client < 0) break;
      if (!g_running.load(std::memory_order_acquire)) {
        ipc_network_close(client);
        break;
      }

      bool accepted = false;
      {
        std::lock_guard<std::mutex> lock(g_clients_mutex);
        if (g_running.load(std::memory_order_acquire) &&
            g_clients.size() < kMaxClients) {
          g_clients.insert(client);
          accepted = true;
        }
      }
      if (!accepted) {
        ipc_network_close(client);
        if (!g_running.load(std::memory_order_acquire)) break;
        continue;
      }

      auto *args = new (std::nothrow) ClientArgs{client};
      pthread_t thread{};
      if (!args || pthread_create(&thread, nullptr, client_thread, args) != 0) {
        delete args;
        forget_client(client);
        ipc_network_close(client);
        continue;
      }
      (void)pthread_detach(thread);
    }

    close_listener(listener);
    if (!g_running.load(std::memory_order_acquire)) break;
    sleep(1);
  }
  return nullptr;
}

}

void serve_connection(int socket, plugin_session::SessionDirectory &directory,
                      plugin_ui::ProtocolBroker &ui_broker,
                      plugin_session::EventSource *events,
                      plugin_session::HostServices *host) {
  plugin_session::ConnectionProtocol protocol(directory, ui_broker, events,
                                              host);
  for (;;) {
    plugin_session::Frame request{};
    if (ipc_network_recv_full(socket, &request,
                              static_cast<int32_t>(sizeof(request))) !=
        static_cast<int>(sizeof(request))) {
      break;
    }

    const plugin_session::FrameResult result = protocol.handle(request);
    if (ipc_network_send_full(socket, &result.response,
                              static_cast<int32_t>(sizeof(result.response))) !=
        static_cast<int>(sizeof(result.response))) {
      break;
    }
    if (result.close_connection) break;
  }
}

bool start() {
  std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
  if (g_started.load(std::memory_order_acquire)) return true;
  if (!plugin_ui_bridge::start(g_ui_broker, g_registry)) return false;
  g_running.store(true, std::memory_order_release);
  pthread_t thread{};
  if (pthread_create(&thread, nullptr, server_thread, nullptr) != 0) {
    g_running.store(false, std::memory_order_release);
    plugin_ui_bridge::stop();
    return false;
  }
  g_server_thread = thread;
  g_started.store(true, std::memory_order_release);
  return true;
}

void stop() {
  std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
  g_running.store(false, std::memory_order_release);
  plugin_ui_bridge::stop();
  ipc_release_listen_fd(&g_listener);
  shutdown_clients();
  if (g_started.exchange(false, std::memory_order_acq_rel)) {
    (void)pthread_join(g_server_thread, nullptr);
    g_server_thread = {};
  }
  unlink(ANIKETOS_SYSTEM_TMP_PLUGIN_SOCKET);
}

void restart() {
  std::lock_guard<std::mutex> lock(g_lifecycle_mutex);
  if (!g_running.load(std::memory_order_acquire)) return;
  plugin_ui_bridge::restart();
  ipc_release_listen_fd(&g_listener);
  shutdown_clients();
}

bool is_listening() {
  return g_listener.load(std::memory_order_acquire) >= 0 &&
         plugin_ui_bridge::is_listening();
}

}
