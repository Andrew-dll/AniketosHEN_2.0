/* Copyright (C) 2025 OnionHEN / LightningMods */

#include "daemon_ops.hpp"
#include <aniketos/ipc_server.hpp>
#include <msg.hpp>

#include <arpa/inet.h>
#include <netinet/in.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <atomic>

bool is_handler_enabled = true;
std::atomic_bool g_stack_shutting_down{false};

static std::atomic_bool g_crit_ipc_running{true};
static std::atomic<int> g_crit_ipc_server_fd{-1};

static aniketos::IpcServerOptions g_crit_ipc_opts = {
    CRIT_IPC_SOC,
    handleIPC,
    BREW_RETURN_VALUE,
    true,
    "crit",
    &g_crit_ipc_running,
    &g_crit_ipc_server_fd,
};

void *IPC_loop(void *) {
  return aniketos::ipc_server_loop(&g_crit_ipc_opts);
}

void restart_crit_ipc_server() {
  aniketos::ipc_server_restart(&g_crit_ipc_opts);
}

bool crit_ipc_is_listening() {
  return g_crit_ipc_server_fd.load(std::memory_order_acquire) >= 0;
}

static std::atomic<int> g_ctrl_fd{-1};
static std::atomic<int> g_ctrl_client_fd{-1};

constexpr useconds_t kListenRetryDelayUs = 500 * 1000;
constexpr useconds_t kShutdownDelayUs = 100 * 1000;
constexpr int kControlBacklog = 2;
constexpr int kControlReceiveTimeoutSeconds = 2;

void control_tcp_restart() {
  aniketos::ipc_release_fd(&g_ctrl_client_fd);
  aniketos::ipc_release_listen_fd(&g_ctrl_fd);
}

bool control_tcp_is_listening() {
  return g_ctrl_fd.load(std::memory_order_acquire) >= 0;
}

static int create_control_listener() {
  const int listener = socket(AF_INET, SOCK_STREAM, 0);
  if (listener < 0)
    return -1;

  const int reuse = 1;
  (void)setsockopt(listener, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse));

  sockaddr_in address{};
  address.sin_len = sizeof(address);
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(ANIKETOS_CTRL_TCP_PORT);
  if (bind(listener, reinterpret_cast<sockaddr *>(&address),
           sizeof(address)) < 0) {
    close(listener);
    return -1;
  }

  if (listen(listener, kControlBacklog) < 0) {
    close(listener);
    return -1;
  }
  return listener;
}

void *control_tcp_loop(void *) {
  while (is_handler_enabled) {
    const int listener = create_control_listener();
    if (listener < 0) {
      if (!is_handler_enabled)
        break;
      usleep(kListenRetryDelayUs);
      continue;
    }

    g_ctrl_fd.store(listener);

    while (is_handler_enabled) {
      const int client = accept(listener, nullptr, nullptr);
      if (client < 0)
        break;

      g_ctrl_client_fd.store(client, std::memory_order_release);
      timeval receive_timeout{};
      receive_timeout.tv_sec = kControlReceiveTimeoutSeconds;
      (void)setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &receive_timeout,
                       sizeof(receive_timeout));

      uint32_t frame[2]{};
      const ssize_t received = recv(client, frame, sizeof(frame), MSG_WAITALL);
      const bool shutdown_requested =
          received == static_cast<ssize_t>(sizeof(frame)) &&
          frame[0] == ANIKETOS_CTRL_TCP_MAGIC &&
          frame[1] == ANIKETOS_CTRL_TCP_CMD_SHUTDOWN;
      const uint8_t response = shutdown_requested ? 0 : 1;
      (void)send(client, &response, 1, MSG_NOSIGNAL);
      aniketos::ipc_release_fd(&g_ctrl_client_fd);
      if (!shutdown_requested)
        continue;

      aniketos::ipc_release_listen_fd(&g_ctrl_fd);
      usleep(kShutdownDelayUs);
      cmd_shutdown_aniketos_stack();
    }

    aniketos::ipc_release_listen_fd(&g_ctrl_fd);
    if (!is_handler_enabled)
      break;
    usleep(kListenRetryDelayUs);
  }
  return nullptr;
}
