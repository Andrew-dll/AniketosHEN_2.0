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

#pragma once

#include <msg.hpp>

#include <atomic>
#include <string>

namespace aniketos {

struct IpcClientArgs {
  std::string ip;
  int socket = -1;
  int cl_nmb = 0;
};

using IpcCommandHandler = void (*)(IpcClientArgs *client, std::string &message,
                                   DaemonCommands command);

int ipc_network_listen(const char *socket_path);
int ipc_network_accept(int socket_fd);
int ipc_unix_connect(const char *path);
int ipc_network_recv(int socket_fd, void *buffer, int32_t size);
int ipc_network_recv_full(int socket_fd, void *buffer, int32_t size);
int ipc_network_send_full(int socket_fd, const void *buffer, int32_t size);
int ipc_network_send(int socket_fd, void *buffer, int32_t size);
int ipc_network_close(int socket_fd);

inline bool ipc_frame_is_complete(int nbytes) {
  return nbytes == static_cast<int>(sizeof(IPCMessage));
}

inline void ipc_message_force_nul(IPCMessage &message) {
  message.msg[sizeof(message.msg) - 1] = '\0';
}

std::string ipc_json_escape(const std::string &value);
std::string ipc_format_reply_body(bool error, const std::string &out_var);

void ipc_reply(int sender_socket, DaemonCommands reply_cmd, bool error,
               const std::string &out_var = "Nothing");

struct IpcServerOptions {
  const char *socket_path = nullptr;
  IpcCommandHandler handler = nullptr;
  DaemonCommands reply_cmd = BREW_RETURN_VALUE;
  bool detach_clients = true;
  const char *tag = "ipc";
  std::atomic_bool *running = nullptr;
  std::atomic<int> *server_fd = nullptr;
};

void *ipc_server_loop(void *options_ptr);
void ipc_server_stop(IpcServerOptions *options);
void ipc_release_fd(std::atomic<int> *fd);
void ipc_release_listen_fd(std::atomic<int> *fd);
void ipc_server_restart(IpcServerOptions *options);

}

using clientArgs = aniketos::IpcClientArgs;
