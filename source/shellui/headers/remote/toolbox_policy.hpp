#pragma once

#include <string>
#include <string_view>
#include <vector>

namespace remote_toolbox {

enum class RowClass {
  Plain,
  Trusted,
  Confirm,
  ConsoleOnly,
  Disconnects,
};

inline constexpr std::string_view kPluginUiPrefix = "id_onion_ui_";

RowClass classify(std::string_view id);

struct Row {
  std::string id;
  std::string kind;
  std::string title;
};

std::vector<Row> rows(std::string_view xml);

bool actionable(std::string_view kind);

std::string resource_for(std::string_view requested, std::string_view root);

}
