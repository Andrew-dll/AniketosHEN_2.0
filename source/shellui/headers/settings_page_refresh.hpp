#pragma once

#include "ps5_settings_ui.hpp"

#include <functional>
#include <string>

struct MonoObject;

namespace aniketos::shellui::settings {

using PageSource = std::function<bool(ps5ui::Node &)>;
std::string publish(const ps5ui::Node &model, PageSource source);
void bind(MonoObject *page);
void refresh(MonoObject *page, const std::string &focus = {});
void refresh_shown();
void release(MonoObject *page);
bool set_value(MonoObject *page, const std::string &id, const std::string &value);
std::string page_id(MonoObject *page);
std::string focused(MonoObject *page);

}
