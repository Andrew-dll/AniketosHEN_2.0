#pragma once

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>

struct OrbisNotificationRequest {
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
};

static_assert(sizeof(OrbisNotificationRequest) == 0xC30);

extern "C" int32_t sceKernelSendNotificationRequest(int32_t device, OrbisNotificationRequest *req, size_t size, int32_t blocking);

void printf_notification(const char *fmt, ...);
