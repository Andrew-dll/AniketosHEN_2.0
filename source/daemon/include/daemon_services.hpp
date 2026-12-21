/*
Copyright (C) 2026 ItsJokerZz

This program is free software; you can redistribute it and/or modify it
under the terms of the GNU General Public License as published by the
Free Software Foundation; either version 3, or (at your option) any
later version.

This program is distributed in the hope that it will be useful,
but WITHOUT ANY WARRANTY; without even the implied warranty of
MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
GNU General Public License for more details.

You should have received a copy of the GNU General Public License
along with this program; see the file COPYING. If not, see
<http://www.gnu.org/licenses/>.
*/

#pragma once

#include <cstdint>
#include <functional>
#include <string>

#include <aniketos/settings.hpp>

enum service_id : int {
  WEBSRV = 0,
  SHSRV,
  GDBSRV,
  RPCSRV,
  FTPSRV,
  KLOGSRV
};

struct service_definition {
  int id;
  const char *key;
  const char *file;
  uint16_t port;
};

inline constexpr service_definition service_payloads[] = {
    {WEBSRV, "websrv", "websrv.elf", 8080},
    {SHSRV, "shsrv", "shsrv.elf", 2323},
    {GDBSRV, "gdbsrv", "gdbsrv.elf", 2159},
    {RPCSRV, "rpcsrv", "rpcsrv.elf", 8000},
    {FTPSRV, "ftpsrv", "ftpsrv.elf", 2121},
    {KLOGSRV, "klogsrv", "klogsrv.elf", 3232},
};

inline const service_definition *service_for(int id) {
  for (const service_definition &service : service_payloads)
    if (service.id == id)
      return &service;
  return nullptr;
}

bool persist_settings(const std::function<void(aniketos::Settings &)> &change,
                      std::string &error);
void *services_startup_thread(void *args);
void start_services();
void shutdown_services();
bool set_service_by_key(const std::string &key, bool wanted,
                        std::string &message);
