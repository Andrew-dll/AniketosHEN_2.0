#pragma once

#include <aniketos/plugin_session.hpp>
#include <aniketos/plugin_ui.hpp>

namespace aniketos::daemon::plugin_ipc {

bool start();
void stop();
void restart();
bool is_listening();

void serve_connection(int socket, plugin_session::SessionDirectory &directory,
                      plugin_ui::ProtocolBroker &ui_broker,
                      plugin_session::EventSource *events = nullptr,
                      plugin_session::HostServices *host = nullptr);

}
