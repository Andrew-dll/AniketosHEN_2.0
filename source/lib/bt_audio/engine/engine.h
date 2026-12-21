/* Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_ENGINE_H
#define BT_AUDIO_ENGINE_H

#ifdef __cplusplus
extern "C" {
#endif

void bta_engine_prepare(int adapter_choice);
void bta_engine_run(void);

int bta_engine_scan(void);
int bta_engine_connect(const char *address);
int bta_engine_forget(const char *address);
int bta_engine_disconnect(void);
int bta_engine_reconnect(void);
int bta_engine_set_adapter(int choice);
int bta_engine_set_volume(int percent);

void bta_notify(const char *key, const char *text);

#ifdef __cplusplus
}
#endif

#endif
