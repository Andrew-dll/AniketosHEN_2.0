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
#include <cstdint>
#include <mutex>
#include <string>
#include <vector>

using AniketosIpcNotifyFn = void (*)(const char *text);
void aniketos_ipc_set_notify(AniketosIpcNotifyFn fn);

struct PluginInventoryItem {
  std::string plugin_id;
  std::string version;
  std::string name;
  bool running = false;
  bool auto_start = false;
};

struct SprxInventoryItem {
  std::string id;
  std::string path;
  bool enabled = true;
  bool auto_start = false;
  int priority = 0;
  bool matches_current_target = false;
  bool loaded_for_current_target = false;
  std::vector<std::string> titles;
  std::vector<std::string> prefixes;
  std::string error;
  std::string source;
};

class IPC_Client {
public:
  IPC_Client(const IPC_Client &) = delete;
  IPC_Client &operator=(const IPC_Client &) = delete;

  static IPC_Client &getInstance(bool is_util_daemon);

  bool is_util() const { return util_daemon_; }

  void set_recv_timeout_ms(int ms) {
    recv_timeout_ms_.store(ms, std::memory_order_relaxed);
  }
  int recv_timeout_ms() const {
    return recv_timeout_ms_.load(std::memory_order_relaxed);
  }

  int OpenConnection(const char *path);
  bool IPCOpenConnection();
  bool IPCOpenIfNotConnected();
  bool IsAvailable();
  int IPCReceiveData(IPCMessage &msg, std::string &ipc_msg);
  int IPCSendData(const IPCMessage &msg);
  int IPCCloseConnection();
  bool IPCSendCommand(DaemonCommands cmd, std::string &ipc_msg1,
                      std::string ipc_msg2 = "");

  int GetDaemonPid();
  IPC_Ret ToggleSetting(DaemonCommands cmd, bool turn_on);
  bool SetSystemLanguage(int language);
  void KillDaemon();
  void ShutdownStack();
  bool RestartShellUI();
  void ForceKillPID(int pid);
  IPC_Ret CopyFile(std::string src, std::string dest);
  IPC_Ret LaunchPayload(std::string payload_path, std::string tid);
  bool GameVerFromTid(std::string tid, std::string &out_ver);
  bool ListGameVersions(std::string &out);
  bool Remount(const char *src, const char *dest);
  bool GetGameCheats(const std::string &tid, std::string &cheats,
                     const std::string &mode, int pid = 0, int appid = 0,
                     const std::string &process = {}, uint64_t generation = 0,
                     bool quiet = false);
  bool ToggleGameCheat(const std::string &session_id,
                       const std::string &cheat_key, bool enabled,
                       std::string &cheat_status);
  bool DownloadCheats(const char *catalog, const char *mirror,
                      std::string &out);
  bool CheatSyncStatus(std::string &out);
  bool CancelCheatSync(uint32_t task_id, std::string &out);
  bool WebTileIcon(const std::string &id, const std::string &url,
                   const std::string &title);
  bool RefreshPayloadCatalog(const std::string &source_id, std::string &out);
  bool InstallPayload(const std::string &source_id,
                      const std::string &item_id, bool replace,
                      std::string &out);
  bool InstallPayloadFromUrl(const std::string &url, bool replace,
                             std::string &out);
  bool PayloadInstallStatus(std::string &out);
  bool ConnectStatus(std::string &out);
  bool ConnectDevices(std::string &out);
  bool ConnectDeviceRevoke(const std::string &id, std::string &out);
  bool ConnectDevicesRevokeAll(std::string &out);
  bool BtAudioStatus(std::string &out);
  bool BtAudioCommand(const std::string &command, const std::string &argument,
                      std::string &out);
  bool CancelPayloadInstall(uint32_t task_id, std::string &out);
  bool RemovePayload(const std::string &identity, std::string &out);
  bool UpdateCheck(const std::string &channel, std::string &out);
  bool UpdateDownload(const std::string &channel, std::string &out);
  bool UpdateStatus(std::string &out);
  bool UpdateCancel(uint32_t task_id, std::string &out);
  bool LauncherInstall(std::string &out);
  bool LauncherRun(std::string &out);
  bool LauncherStatus(std::string &out);
  bool LauncherCancel(uint32_t task_id, std::string &out);
  void Reload_Daemon_Settings();
  bool Launch_Elfldr();
  bool Set_Fan_Threshold(int temp, bool enabled);
  bool SetSystemToggle(const std::string &key, bool enabled, std::string &out);
  bool EnableToolbox();
  bool ListPlugins(std::vector<PluginInventoryItem> &plugins);
  bool StartPlugin(const std::string &plugin_id);
  bool StopPlugin(const std::string &plugin_id);
  bool ReloadPlugin(const std::string &plugin_id);
  bool DeletePlugin(const std::string &plugin_id);
  bool SetPluginAutoStart(const std::string &plugin_id, bool enabled);
  bool ListSprx(std::vector<SprxInventoryItem> &sprx);
  bool SetSprxEnabled(const std::string &id, bool enabled);
  bool DeleteSprx(const std::string &id);

  const bool util_daemon;

private:
  explicit IPC_Client(bool util_daemon, int recv_timeout_ms);

  bool util_daemon_;
  int socket_fd_;
  std::atomic<int> recv_timeout_ms_;
  mutable std::mutex mu_;

  const char *socket_path() const;
  bool require_util(const char *what) const;
  bool require_crit(const char *what) const;
  bool PluginOperation(DaemonCommands command, const std::string &plugin_id);
  bool SprxOperation(DaemonCommands command, const std::string &id,
                     bool enabled = false);

  int send_frame_unlocked(const IPCMessage &msg);
  int recv_frame_unlocked(IPCMessage &msg);
};
