#pragma once

#include <cstdint>
#include <string>

struct MonoObject;

namespace AniketosShell::ShellMenu {

void Initialize();
void BindHost(MonoObject *root);
void EnterGameSession();
void LeaveGameSession();
void UnbindHost();
void Show();
void Hide();
void Toggle();
void Tick();
void HandleInput(uint32_t buttons_down);
bool IsVisible();
bool IsClosing();
bool IsAttached();

struct RemoteChange {
  std::string page;
  std::string row;
  std::string value;
  bool action = false;
  bool trusted = false;
};

enum class RemotePowerAction { Rest, Reboot, PowerOff, RestartUi, Unload };

bool RemotePage(const std::string &page, std::string &json, std::string &error);
bool RemoteApply(const RemoteChange &change, std::string &json,
                 std::string &error);
bool RemoteRescan(const std::string &kind);
bool RemoteAccountAvatar(const std::string &file, bool trusted,
                         std::string &error);
bool RemotePower(RemotePowerAction action, std::string &error);

}
