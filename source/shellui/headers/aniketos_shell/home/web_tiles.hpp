#pragma once

#include <string>

namespace WebTiles {

inline constexpr const char *kRegistryKey = "aniketos.web_tiles";

std::string ScriptConfig();
const char *InjectedScript();
std::string HomeState();
void HandleScriptMessage(const std::string &message);
void Tick();

}
