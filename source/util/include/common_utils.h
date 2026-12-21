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

#pragma once

#include <arpa/inet.h>
#include <netinet/in.h>
#include <pthread.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <aniketos/lnc.h>
#include <aniketos/net.h>
#include <aniketos/platform.h>

#ifdef __cplusplus
extern "C++" {
#include <aniketos/settings.hpp>
extern aniketos::SettingsStore g_settings;
bool LoadSettings();
}
#endif

typedef struct OrbisNotificationRequest {
  int32_t type;
  int32_t req_id;
  int32_t priority;
  int32_t msg_id;
  int32_t target_id;
  int32_t user_id;
  int32_t unk1;
  int32_t unk2;
  int32_t app_id;
  int32_t error_num;
  int32_t unk3;
  char use_icon_image_uri;
  char message[1024];
  char uri[1024];
  char unkstr[1024];
} OrbisNotificationRequest;

#ifdef __cplusplus
extern "C" {
#endif
bool copyFile(const char *source, const char *destination);
int32_t sceKernelSendNotificationRequest(int32_t device,
                                         OrbisNotificationRequest *req,
                                         size_t size, int32_t blocking);
int get_ip_address(char *ip_address, size_t size);
int sceNetCtlInit(void);
int sceUserServiceInitialize(void *ptr);
bool load_payload(const char *path);
bool load_payload_with_key(const char *path, const char *key);
#ifdef __cplusplus
}
#endif
