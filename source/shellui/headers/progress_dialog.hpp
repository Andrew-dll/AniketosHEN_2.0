/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include "monodef.h"

#include <cstdint>
#include <string>
#include <string_view>

void cheat_progress_show(uint32_t task_id);
bool cheat_progress_open_page(void);
void generate_cheat_progress_xml(std::string &xml_buffer);
void cheat_progress_attach_panel(std::string_view id, MonoObject *widget);
void cheat_progress_bind_page(MonoObject *page);
bool cheat_progress_handle_popping(MonoObject *outgoing);
void shellui_poll_cheat_progress(void);
