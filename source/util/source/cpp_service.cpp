/* Copyright (C) 2025 OnionHEN / LightningMods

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
<http://www.gnu.org/licenses/>.  */

#include <aniketos/net.h>
#include <aniketos/platform.h>
#include <aniketos/settings.hpp>
#include "common_utils.h"

#include <pthread.h>
#include <cstring>
#include <unistd.h>

namespace {

constexpr unsigned kIpPollSeconds = 10;

char g_last_ip[ANIKETOS_NET_IP_ADDRESS_SIZE] = {};
pthread_mutex_t g_ip_mutex = PTHREAD_MUTEX_INITIALIZER;

bool read_current_ip(char *out) {
  char current[ANIKETOS_NET_IP_ADDRESS_SIZE] = {};
  if (get_ip_address(current, sizeof(current)) < 0)
    return false;
  current[sizeof(current) - 1] = '\0';
  std::strncpy(out, current, ANIKETOS_NET_IP_ADDRESS_SIZE - 1);
  out[ANIKETOS_NET_IP_ADDRESS_SIZE - 1] = '\0';
  return true;
}

void check_ip_change(void) {
  char current[ANIKETOS_NET_IP_ADDRESS_SIZE] = {};
  pthread_mutex_lock(&g_ip_mutex);
  if (read_current_ip(current) && std::strcmp(g_last_ip, current) != 0) {
    aniketos_notify(true, "notify.net.ip_changed", current);
    std::strncpy(g_last_ip, current, sizeof(g_last_ip) - 1);
    g_last_ip[sizeof(g_last_ip) - 1] = '\0';
  }
  pthread_mutex_unlock(&g_ip_mutex);
}

void *ip_monitor_thread(void *arg) {
  (void)arg;
  for (;;) {
    sleep(1);
    if (read_current_ip(g_last_ip))
      break;
  }
  for (;;) {
    check_ip_change();
    sleep(kIpPollSeconds);
  }
}

}

void start_ip_thread(void) {
  pthread_attr_t attr;
  if (pthread_attr_init(&attr) != 0)
    return;
  const int state =
      pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
  if (state == 0) {
    pthread_t thread;
    (void)pthread_create(&thread, &attr, ip_monitor_thread, NULL);
  }
  pthread_attr_destroy(&attr);
}
