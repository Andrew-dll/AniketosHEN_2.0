/* Copyright (C) 2026 AniketosHEN
 *
 * Public surface of the nexHEN-derived package installer backend
 * (pkg_server.cpp, pkg_install.cpp, storage.cpp; Copyright (C) 2026
 * ItsJokerZz, GPL-3.0-or-later).
 */
#pragma once

#include <atomic>
#include <cstddef>
#include <string>
#include <vector>

namespace aniketos::daemon::backend {

extern std::atomic_bool stopping;

enum class QState { Waiting, Paused, Uploading, Installing, Done, Error };

bool start_pkg_server();
void stop_pkg_server();

bool install_pkg(const std::string &target, bool *already_queued = nullptr,
                 std::string *message = nullptr);
std::string pkg_queue_status();
size_t install_pkgs_in(std::string folder, size_t *found = nullptr);
bool pkg_queue_remove(const std::string &target);
size_t pkg_queue_clear();

bool is_pkg_handoff(const std::string &raw);
bool handle_pkg_handoff(int fd, const std::string &raw);

bool remote_target(const std::string &target);
std::string package_url(const std::string &url);
bool valid_target(const std::string &target);

bool item_exists(int id);
void remove_item(int id);
void clear_cancel_request(int id);
void set_pct(int id, double pct);
void set_state(int id, QState state, const std::string &message = "");
void item_requests(int id, bool *cancel, bool *pause);
bool wait_while_paused(int id);
bool run_install(int id, const std::string &target, const std::string &label);

std::string read_package_sfo(const std::string &path);
std::string find_packages();
std::vector<std::string> found_payloads();
std::vector<std::string> found_plugins();
void rescan_storage(bool limited = true);
void start_storage_scan();
void await_storage_scan();
std::string describe_packages(const std::string &list);
std::vector<std::string> storage_folders(const char *name);
bool payload_extension(const std::string &extension);
std::string file_extension(const std::string &name);

}
