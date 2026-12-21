#include "notify_toast.h"

#include "cJSON.hpp"

static aniketos_notify_user_fn s_toast_user_fn = NULL;

void aniketos_notify_set_toast_user(aniketos_notify_user_fn fn) {
  s_toast_user_fn = fn;
}

static char *extract_toast_payload(const char *payload) {
  cJSON *root = cJSON_Parse(payload);
  cJSON *raw_data =
      root ? cJSON_DetachItemFromObjectCaseSensitive(root, "rawData") : NULL;
  char *serialized =
      cJSON_IsObject(raw_data) ? cJSON_PrintUnformatted(raw_data) : NULL;
  cJSON_Delete(raw_data);
  cJSON_Delete(root);
  return serialized;
}

int aniketos_notify_send_toast(aniketos_notify_rich_send_fn send,
                               const char *payload) {
  int32_t user_id = 0xFE;
  if (s_toast_user_fn) {
    const int32_t user = s_toast_user_fn();
    if (user >= 0) {
      user_id = user;
    }
  }

  char *toast = extract_toast_payload(payload);
  const int result = send(user_id, false, toast ? toast : payload);
  cJSON_free(toast);
  return result;
}
