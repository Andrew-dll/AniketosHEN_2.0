#pragma once

#include <string>

namespace X5Guard::PsnShield {

bool WantsApp(const std::string &app);
const char *InjectedScript();
std::string ScriptConfig(const std::string &app);
void Tick();

}
