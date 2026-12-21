#pragma once

#include <aniketos/plugin_session.hpp>
#include <aniketos/plugin_ui.hpp>

namespace aniketos::daemon::plugin_ui_bridge {

bool start(plugin_ui::ProtocolBroker &broker, plugin_ui::Registry &registry);
void stop();
void restart();
bool is_listening();
plugin_session::EventSource &event_source();

}
