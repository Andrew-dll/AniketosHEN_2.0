/* Copyright (C) 2025 OnionHEN / LightningMods

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.  */

#include <aniketos/ipc_server.hpp>
#include <aniketos/system_tmp.h>

#include "onion_cjson.hpp"

#include <cstring>
#include <errno.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <unistd.h>

namespace aniketos {
namespace {

struct ClientThreadContext {
  IpcClientArgs *client;
  IpcCommandHandler handler;
};

void *client_thread(void *arg) {
  auto *context = static_cast<ClientThreadContext *>(arg);
  IpcClientArgs *client = context->client;
  const IpcCommandHandler handler = context->handler;
  delete context;

  for (;;) {
    IPCMessage message{};
    const int read_size = ipc_network_recv_full(
        client->socket, &message, static_cast<int32_t>(sizeof(message)));
    if (read_size <= 0 || !ipc_frame_is_complete(read_size)) {
      break;
    }
    ipc_message_force_nul(message);

    if (message.magic == static_cast<int>(0xDEADBABE)) {
      std::string payload = message.msg;
      handler(client, payload, message.cmd);
    } else {
      message.error = -1;
      ipc_network_send_full(client->socket, &message,
                            static_cast<int32_t>(sizeof(message)));
    }
  }

  ipc_network_close(client->socket);
  delete client;
  return nullptr;
}

}

int ipc_network_listen(const char *socket_path) {
  if (!socket_path || !socket_path[0]) {
    return INVAIL;
  }

  sockaddr_un address{};
  if (std::strlen(socket_path) >= sizeof(address.sun_path)) {
    return INVAIL;
  }
  address.sun_family = AF_UNIX;
  std::strncpy(address.sun_path, socket_path, sizeof(address.sun_path) - 1);

  const int listener = socket(AF_UNIX, SOCK_STREAM, 0);
  if (listener < 0) {
    return INVAIL;
  }

  mkdir(ANIKETOS_SYSTEM_TMP_ROOT, 0777);
  mkdir(ANIKETOS_SYSTEM_TMP_IPC_ROOT, 0777);
  unlink(socket_path);

  if (bind(listener, reinterpret_cast<sockaddr *>(&address),
           SUN_LEN(&address)) < 0) {
    close(listener);
    return INVAIL;
  }

  if (listen(listener, 100) < 0) {
    close(listener);
    return INVAIL;
  }
  return listener;
}

int ipc_network_accept(int socket_fd) {
  for (;;) {
    const int client = accept(socket_fd, nullptr, nullptr);
    if (client >= 0 || errno != EINTR) {
      return client;
    }
  }
}

int ipc_unix_connect(const char *path) {
  if (!path || !path[0]) {
    return -1;
  }

  sockaddr_un address{};
  if (std::strlen(path) >= sizeof(address.sun_path)) {
    return -1;
  }
  address.sun_family = AF_UNIX;
  std::strncpy(address.sun_path, path, sizeof(address.sun_path) - 1);

  const int connection = socket(AF_UNIX, SOCK_STREAM, 0);
  if (connection < 0) {
    return -1;
  }

  if (connect(connection, reinterpret_cast<sockaddr *>(&address),
              SUN_LEN(&address)) == -1) {
    close(connection);
    return -1;
  }
  return connection;
}

int ipc_network_recv(int socket_fd, void *buffer, int32_t size) {
  if (!buffer || size <= 0) {
    return -1;
  }
  return static_cast<int>(
      recv(socket_fd, buffer, static_cast<size_t>(size), 0));
}

int ipc_network_recv_full(int socket_fd, void *buffer, int32_t size) {
  if (!buffer || size <= 0) {
    return -1;
  }
  auto *destination = static_cast<char *>(buffer);
  int32_t received = 0;
  while (received < size) {
    const ssize_t n = recv(socket_fd, destination + received,
                           static_cast<size_t>(size - received), 0);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    if (n == 0) {
      return received;
    }
    received += static_cast<int32_t>(n);
  }
  return received;
}

int ipc_network_send(int socket_fd, void *buffer, int32_t size) {
  if (!buffer || size <= 0) {
    return -1;
  }
  return static_cast<int>(
      send(socket_fd, buffer, static_cast<size_t>(size), MSG_NOSIGNAL));
}

int ipc_network_send_full(int socket_fd, const void *buffer, int32_t size) {
  if (!buffer || size <= 0) {
    return -1;
  }
  const auto *source = static_cast<const char *>(buffer);
  int32_t sent = 0;
  while (sent < size) {
    const ssize_t n = send(socket_fd, source + sent,
                           static_cast<size_t>(size - sent), MSG_NOSIGNAL);
    if (n < 0) {
      if (errno == EINTR) {
        continue;
      }
      return -1;
    }
    if (n == 0) {
      return sent;
    }
    sent += static_cast<int32_t>(n);
  }
  return sent;
}

int ipc_network_close(int socket_fd) { return close(socket_fd); }

std::string ipc_json_escape(const std::string &value) {
  const std::string quoted =
      onion_cjson::print_owned(cJSON_CreateString(value.c_str()));
  if (quoted.size() < 2 || quoted.front() != '"' || quoted.back() != '"') {
    return {};
  }
  return quoted.substr(1, quoted.size() - 2);
}

std::string ipc_format_reply_body(bool error, const std::string &out_var) {
  cJSON *root = cJSON_CreateObject();
  if (!root) {
    return {};
  }
  if (!cJSON_AddNumberToObject(root, "res", error ? -1 : 0) ||
      !cJSON_AddStringToObject(root, "var", out_var.c_str())) {
    cJSON_Delete(root);
    return {};
  }
  return onion_cjson::print_owned(root);
}

void ipc_reply(int sender_socket, DaemonCommands reply_cmd, bool error,
               const std::string &out_var) {
  std::string body = ipc_format_reply_body(error, out_var);
  if (body.empty() || body.size() >= DAEMON_BUFF_MAX) {
    error = true;
    body = ipc_format_reply_body(true, "IPC response too large");
  }

  IPCMessage output{};
  output.magic = 0xDEADBABE;
  output.cmd = reply_cmd;
  output.error = error ? -1 : 0;
  std::memcpy(output.msg, body.data(), body.size());
  ipc_message_force_nul(output);

  ipc_network_send_full(sender_socket, &output,
                        static_cast<int32_t>(sizeof(output)));
}

void *ipc_server_loop(void *options_ptr) {
  auto *options = static_cast<IpcServerOptions *>(options_ptr);
  if (!options || !options->socket_path || !options->handler) {
    return nullptr;
  }

  const bool stoppable = options->running != nullptr;
  constexpr int kAcceptPollTimeoutMs = 200;
  int next_client_id = 0;

  while (!stoppable || options->running->load()) {
    const int listen_fd = ipc_network_listen(options->socket_path);
    if (listen_fd < 0) {
      if (stoppable && !options->running->load()) {
        break;
      }
      sleep(1);
      continue;
    }
    if (options->server_fd) {
      options->server_fd->store(listen_fd);
    }

    for (;;) {
      if (stoppable && !options->running->load()) {
        break;
      }
      if (options->server_fd && options->server_fd->load() != listen_fd) {
        break;
      }

      pollfd listener_event{listen_fd, POLLIN, 0};
      const int ready = poll(&listener_event, 1, kAcceptPollTimeoutMs);
      if (ready < 0) {
        if (errno == EINTR) {
          continue;
        }
        break;
      }
      if (ready == 0) {
        continue;
      }
      if (!(listener_event.revents & POLLIN)) {
        if (listener_event.revents != 0) {
          break;
        }
        continue;
      }
      if (stoppable && !options->running->load()) {
        break;
      }
      if (options->server_fd && options->server_fd->load() != listen_fd) {
        break;
      }
      const int client_fd = ipc_network_accept(listen_fd);
      if (client_fd < 0) {
        break;
      }

      auto *client = new IpcClientArgs();
      client->ip = "localhost";
      client->socket = client_fd;
      client->cl_nmb = next_client_id;

      auto *context = new ClientThreadContext{client, options->handler};
      pthread_t thread{};
      if (pthread_create(&thread, nullptr, client_thread, context) != 0) {
        ipc_network_close(client_fd);
        delete client;
        delete context;
        continue;
      }
      if (options->detach_clients) {
        pthread_detach(thread);
      }
      ++next_client_id;
    }

    if (options->server_fd) {
      ipc_release_listen_fd(options->server_fd);
    } else {
      ipc_network_close(listen_fd);
    }
    if (stoppable && !options->running->load()) {
      break;
    }
    sleep(1);
  }

  return nullptr;
}

void ipc_server_stop(IpcServerOptions *options) {
  if (!options) {
    return;
  }
  if (options->running) {
    options->running->store(false);
  }
  ipc_server_restart(options);
}

void ipc_release_fd(std::atomic<int> *fd) {
  if (!fd) {
    return;
  }
  const int descriptor = fd->exchange(-1);
  if (descriptor >= 0) {
    shutdown(descriptor, SHUT_RDWR);
    ipc_network_close(descriptor);
  }
}

void ipc_release_listen_fd(std::atomic<int> *fd) { ipc_release_fd(fd); }

void ipc_server_restart(IpcServerOptions *options) {
  if (!options) {
    return;
  }
  ipc_release_listen_fd(options->server_fd);
}

}
