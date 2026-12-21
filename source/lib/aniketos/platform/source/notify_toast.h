#pragma once

#include <aniketos/notify.h>

int aniketos_notify_send_toast(aniketos_notify_rich_send_fn send,
                               const char *payload);
