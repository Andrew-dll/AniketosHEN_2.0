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

#include "ipc.hpp"
#include <msg.hpp>

#include <atomic>
#include <string>

void handleIPC(clientArgs *client, std::string &input,
               DaemonCommands command);

void reply(int sender_socket, bool error, std::string out_var = "Nothing") {
  aniketos::ipc_reply(sender_socket, BREW_UTIL_RETURN_VALUE, error, out_var);
}

static void handle_ipc_adapt(aniketos::IpcClientArgs *client,
                             std::string &message, DaemonCommands command) {
  handleIPC(client, message, command);
}

static std::atomic_bool g_util_ipc_running{true};
static std::atomic<int> g_util_ipc_server_fd{-1};

static aniketos::IpcServerOptions g_util_ipc_opts = {
    UTIL_IPC_SOC,
    handle_ipc_adapt,
    BREW_UTIL_RETURN_VALUE,
    true,
    "util",
    &g_util_ipc_running,
    &g_util_ipc_server_fd,
};

void *IPC_loop(void *) {
  return aniketos::ipc_server_loop(&g_util_ipc_opts);
}
