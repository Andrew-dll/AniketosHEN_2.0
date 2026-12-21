#pragma once

#include <string>

void connect_server_apply(bool enabled, int port, const std::string &pin,
                          bool trust_all, const std::string &hostname,
                          int device_days);
std::string connect_server_status_json();
std::string connect_server_devices_json();
bool connect_server_device_revoke(const std::string &id);
bool connect_server_devices_revoke_all();
