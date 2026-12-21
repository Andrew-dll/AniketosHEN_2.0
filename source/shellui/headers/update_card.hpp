#pragma once

#include "monodef.h"

#include <string>

inline constexpr const char *kUpdateCardId = "id_update_card";

void update_bind_page(MonoObject *page);
bool update_handle_popping(MonoObject *outgoing);
void update_attach_card(const std::string &id, MonoObject *item);

namespace UpdateCard {
void Tick();
}
