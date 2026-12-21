#pragma once

#include "ps5_settings_ui.hpp"

#include <string>
#include <string_view>

namespace aniketos::shellui::external_sprx {

struct DispatchResult {
  bool owned = false;
  bool success = false;
  std::string id;
};

bool append_inventory(ps5ui::Page &page);
void generate_config_xml(std::string &xml_buffer, std::string_view id);
bool control_value(std::string_view control_id, std::string &out);
DispatchResult dispatch(std::string_view control_id, std::string_view value);

}
