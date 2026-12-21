/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/distribution.h>
#include <aniketos/notify.h>
#include <aniketos/notify_i18n.h>
#include "cJSON.hpp"
#include "notify_toast.h"

#include <stdarg.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

typedef struct {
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
  char pad[3];
} OrbisNotificationRequest;

_Static_assert(sizeof(OrbisNotificationRequest) == 0xC30,
               "OrbisNotificationRequest must be 0xC30");

static aniketos_notify_send_fn g_send = NULL;
static aniketos_notify_rich_send_fn g_rich_send = NULL;

void aniketos_notify_set_send(aniketos_notify_send_fn fn) { g_send = fn; }

void aniketos_notify_set_rich_send(aniketos_notify_rich_send_fn fn) {
  g_rich_send = fn;
}

void aniketos_notify_format(char *out, size_t out_sz, int show_watermark,
                            const char *fmt, va_list ap) {
  char buff[3075];

  vsnprintf(buff, sizeof(buff), aniketos_notify_tr(fmt), ap);
  if (show_watermark) {
    snprintf(out, out_sz, "[" ANIKETOS_DIST_NAME "] %s", buff);
  } else {
    snprintf(out, out_sz, "%s", buff);
  }
}

static void send_notification_request(OrbisNotificationRequest *req,
                                      int with_system_icon) {
  req->type = 0;
  req->unk3 = 0;
  req->target_id = -1;
  if (with_system_icon) {
    req->use_icon_image_uri = 1;
    strncpy(req->uri, "cxml://psnotification/tex_icon_system",
            sizeof(req->uri) - 1);
  } else {
    req->use_icon_image_uri = 0;
    req->uri[0] = '\0';
  }

  if (!g_send) {
    return;
  }
  (void)g_send(0, req, sizeof(*req), 0);
}

void aniketos_notify_v(int show_watermark, const char *fmt, va_list ap) {
  OrbisNotificationRequest req = {0};
  aniketos_notify_format(req.message, sizeof(req.message), show_watermark, fmt,
                         ap);
  send_notification_request(&req, 1);
}

void aniketos_notify(int show_watermark, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  aniketos_notify_v(show_watermark, fmt, args);
  va_end(args);
}

void aniketos_notify_debug_v(const char *fmt, va_list ap) {
  OrbisNotificationRequest req = {0};
  aniketos_notify_format(req.message, sizeof(req.message), 0, fmt, ap);
  send_notification_request(&req, 0);
}

void aniketos_notify_debug(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  aniketos_notify_debug_v(fmt, args);
  va_end(args);
}

static int send_rich_payload(const char *payload, bool logged) {
  if (!payload || payload[0] == '\0' || !g_rich_send) {
    return -1;
  }
  if (!logged) {
    return aniketos_notify_send_toast(g_rich_send, payload);
  }
  return g_rich_send(0xFE, true, payload);
}

static void try_send_rich(const char *payload, const char *plain_key,
                          bool logged) {
  if (send_rich_payload(payload, logged) == 0) {
    return;
  }
  aniketos_notify(0, "%s",
                  aniketos_notify_tr(plain_key ? plain_key : ""));
}

void aniketos_notify_try_rich(const char *payload, const char *plain_key) {
  try_send_rich(payload, plain_key, true);
}

void aniketos_notify_try_rich_toast(const char *payload,
                                    const char *plain_key) {
  try_send_rich(payload, plain_key, false);
}

static cJSON *build_rich_json(const char *message, const char *sub_message,
                              const char *icon_url, const char *preview_icon,
                              const char *notification_id) {
  cJSON *root = cJSON_CreateObject();
  cJSON *raw = root ? cJSON_AddObjectToObject(root, "rawData") : NULL;
  cJSON *view = raw ? cJSON_AddObjectToObject(raw, "viewData") : NULL;
  cJSON *icon = view ? cJSON_AddObjectToObject(view, "icon") : NULL;
  cJSON *icon_params =
      icon ? cJSON_AddObjectToObject(icon, "parameters") : NULL;
  cJSON *message_obj =
      view ? cJSON_AddObjectToObject(view, "message") : NULL;
  cJSON *sub_message_obj =
      view ? cJSON_AddObjectToObject(view, "subMessage") : NULL;
  cJSON *platform = raw ? cJSON_AddObjectToObject(raw, "platformViews") : NULL;
  cJSON *preview =
      platform ? cJSON_AddObjectToObject(platform, "previewDisabled") : NULL;
  cJSON *preview_view =
      preview ? cJSON_AddObjectToObject(preview, "viewData") : NULL;
  cJSON *preview_icon_obj =
      preview_view ? cJSON_AddObjectToObject(preview_view, "icon") : NULL;
  cJSON *preview_icon_params =
      preview_icon_obj ? cJSON_AddObjectToObject(preview_icon_obj, "parameters")
                       : NULL;
  cJSON *preview_message =
      preview_view ? cJSON_AddObjectToObject(preview_view, "message") : NULL;

  if (!root || !raw || !view || !icon || !icon_params || !message_obj ||
      !sub_message_obj || !platform || !preview || !preview_view ||
      !preview_icon_obj || !preview_icon_params || !preview_message ||
      !cJSON_AddStringToObject(raw, "viewTemplateType",
                               "InteractiveToastTemplateB") ||
      !cJSON_AddStringToObject(raw, "channelType", "Downloads") ||
      !cJSON_AddStringToObject(raw, "useCaseId", "IDC") ||
      !cJSON_AddStringToObject(raw, "toastOverwriteType", "No") ||
      !cJSON_AddBoolToObject(raw, "isImmediate", 1) ||
      !cJSON_AddNumberToObject(raw, "priority", 100) ||
      !cJSON_AddStringToObject(icon, "type", "Url") ||
      !cJSON_AddStringToObject(icon_params, "url", icon_url) ||
      !cJSON_AddStringToObject(message_obj, "body", message) ||
      !cJSON_AddStringToObject(sub_message_obj, "body", sub_message) ||
      !cJSON_AddStringToObject(preview_icon_obj, "type", "Predefined") ||
      !cJSON_AddStringToObject(preview_icon_params, "icon", preview_icon) ||
      !cJSON_AddStringToObject(preview_message, "body",
                               sub_message[0] ? sub_message : message) ||
      !cJSON_AddStringToObject(root, "createdDateTime",
                               "2025-12-14T03:14:51.473Z") ||
      !cJSON_AddStringToObject(root, "localNotificationId", notification_id)) {
    cJSON_Delete(root);
    return NULL;
  }
  return root;
}

static void send_rich_notification(const char *message,
                                   const char *sub_message,
                                   const char *icon_url,
                                   const char *preview_icon,
                                   const char *notification_id, bool logged) {
  const char *plain_key =
      (sub_message && sub_message[0] != '\0')
          ? sub_message
          : (message && message[0] != '\0') ? message : "notify.brand";
  if (icon_url && icon_url[0] == '\0') {
    try_send_rich(NULL, plain_key, logged);
    return;
  }

  const char *translated_message =
      aniketos_notify_tr(message ? message : "notify.brand");
  const char *translated_sub_message =
      aniketos_notify_tr(sub_message ? sub_message : "");

  cJSON *root = build_rich_json(
      translated_message, translated_sub_message,
      icon_url ? icon_url : ANIKETOS_NOTIFY_ICON_PATH,
      preview_icon ? preview_icon : "download",
      notification_id ? notification_id : "588193127");
  if (!root) {
    try_send_rich(NULL, plain_key, logged);
    return;
  }

  char *payload = cJSON_Print(root);
  cJSON_Delete(root);
  if (!payload || strlen(payload) >= 4096) {
    cJSON_free(payload);
    try_send_rich(NULL, plain_key, logged);
    return;
  }

  try_send_rich(payload, plain_key, logged);
  cJSON_free(payload);
}

void aniketos_notify_rich(const char *message, const char *sub_message,
                          const char *icon_url, const char *preview_icon,
                          const char *notification_id) {
  send_rich_notification(message, sub_message, icon_url, preview_icon,
                         notification_id, true);
}

void aniketos_notify_rich_toast(const char *message, const char *sub_message,
                                const char *icon_url, const char *preview_icon,
                                const char *notification_id) {
  send_rich_notification(message, sub_message, icon_url, preview_icon,
                         notification_id, false);
}
