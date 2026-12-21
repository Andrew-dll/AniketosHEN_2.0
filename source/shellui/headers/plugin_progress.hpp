/* Copyright (C) 2025 OnionHEN / LightningMods */
#pragma once

#include "monodef.h"

#include <string>
#include <string_view>

void plugin_progress_show(std::string_view plugin_id, bool start);
bool plugin_progress_open_page(void);
void generate_plugin_progress_xml(std::string &xml_buffer);
void plugin_progress_attach_panel(std::string_view id, MonoObject *widget);
void plugin_progress_bind_page(MonoObject *page);
bool plugin_progress_handle_popping(MonoObject *outgoing);
void shellui_poll_plugin_progress(void);
