/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <aniketos/distribution.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include <aniketos/notify_i18n.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_NOTIFY_ICON_PATH ANIKETOS_DIST_USER_DATA_ROOT "/aniketoshen.png"
#define ANIKETOS_LOGO_DIR ANIKETOS_DIST_USER_DATA_ROOT "/logo"

typedef int32_t (*aniketos_notify_send_fn)(int32_t device, void *req, size_t size,
                                        int32_t blocking);
typedef int32_t (*aniketos_notify_rich_send_fn)(int32_t user_id, bool is_logged,
                                            const char *payload);

void aniketos_notify_set_send(aniketos_notify_send_fn fn);
void aniketos_notify_set_rich_send(aniketos_notify_rich_send_fn fn);
typedef int32_t (*aniketos_notify_user_fn)(void);
void aniketos_notify_set_toast_user(aniketos_notify_user_fn fn);

void aniketos_notify_v(int show_watermark, const char *fmt, va_list ap);
void aniketos_notify(int show_watermark, const char *fmt, ...);
void aniketos_notify_debug_v(const char *fmt, va_list ap);
void aniketos_notify_debug(const char *fmt, ...);
void aniketos_notify_rich(const char *message, const char *sub_message,
                       const char *icon_url, const char *preview_icon,
                       const char *notification_id);
void aniketos_notify_try_rich(const char *payload, const char *plain_key);
void aniketos_notify_rich_toast(const char *message, const char *sub_message,
                             const char *icon_url, const char *preview_icon,
                             const char *notification_id);
void aniketos_notify_try_rich_toast(const char *payload, const char *plain_key);

void aniketos_notify_format(char *out, size_t out_sz, int show_watermark,
                         const char *fmt, va_list ap);

#if !defined(__cplusplus) && !defined(ANIKETOS_NOTIFY_NO_LEGACY_MACRO)
#define notify(show_wm, ...) aniketos_notify((show_wm), __VA_ARGS__)
#endif

#ifdef __cplusplus
}
#endif
