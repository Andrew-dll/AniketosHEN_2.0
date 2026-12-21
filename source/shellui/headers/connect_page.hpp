#pragma once

#include "monodef.h"

#include <string>

void generate_connect_xml(std::string &xml);
void connect_presence_register();
void connect_bind_page(MonoObject *page);
bool connect_handle_popping(MonoObject *outgoing);
void connect_attach_card(const std::string &id, MonoObject *item);

namespace ConnectPage {
void Tick();
}
