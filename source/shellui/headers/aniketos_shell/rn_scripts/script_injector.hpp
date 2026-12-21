#pragma once

#include <string>

#include "external_symbols.hpp"

namespace ScriptInjector {

void Install(MonoImage *react_pui);
void NoteRequestedReload(const char *title_id);
bool HomeAlive();
bool Eval(MonoObject *executor, const char *source, const char *url);
const char *PresenceName();
std::string PresenceStateFields();

}
