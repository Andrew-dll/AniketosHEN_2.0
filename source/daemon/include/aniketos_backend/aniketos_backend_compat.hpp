/* Copyright (C) 2026 AniketosHEN
 *
 * Compatibility helpers for backend modules lifted from nexHEN
 * (https://github.com/ItsJokerZz/nexHEN, Copyright (C) 2026 ItsJokerZz,
 * GPL-3.0-or-later). The adapted modules keep their original headers and
 * algorithms; this layer maps their small runtime surface onto AniketosHEN.
 */
#pragma once

#include <aniketos/distribution.h>
#include <aniketos/notify.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace aniketos::daemon::backend {

inline constexpr const char *kDataRoot = ANIKETOS_DIST_DATA_ROOT;
inline constexpr const char *kPkgsDir = "/data/pkg/";
inline constexpr const char *kPluginsDir = ANIKETOS_DIST_DATA_ROOT "/plugins/";
inline constexpr const char *kStagedPluginsDir =
    ANIKETOS_DIST_DATA_ROOT "/plugins/.staged/";
inline constexpr const char *kPluginsIniPath =
    ANIKETOS_DIST_DATA_ROOT "/plugins.ini";
inline constexpr const char *kPkgConfigPath =
    ANIKETOS_DIST_DATA_ROOT "/pkg_server.ini";
inline constexpr uint16_t kPkgServerPort = 9090;

enum LogLevel { DEBUG, INFO, PASS, WARN, FAIL, ERROR, CRIT };

void hen_log(LogLevel level, const char *format, ...)
    __attribute__((format(printf, 2, 3)));
int notify(const char *format, ...)
    __attribute__((format(printf, 1, 2)));

bool path_exists(const char *path);
size_t fsize(const char *path);
std::string read_text_file(const std::string &path);
bool write_asset(const char *path, const uint8_t *data, size_t size);
std::string trim_text(const std::string &text);
std::string base_name(const std::string &full_path);
std::string ini_line(const std::string &line);
std::string upper_text(std::string text);
std::string lower_text(std::string text);
bool valid_title_id(const std::string &title_id);
std::string sfo_text(const std::string &sfo, const char *wanted_key);
bool list_dir(const std::string &path, std::vector<std::string> &names);

bool write_all(int fd, const void *buffer, size_t size);
size_t read_all(int fd, void *buffer, size_t size);
bool send_all(int fd, const void *data, size_t size);
int listen_on(uint32_t host, int port, int backlog = 4);
bool port_open(int port);

int64_t uptime_ms();

bool config_enabled(const std::string &key);
bool toggle_config(const std::string &key, int override_flag = -1);
bool set_config_bool(const std::string &key, int override_flag, bool &saved);

std::string plugins_ini_template();

}
