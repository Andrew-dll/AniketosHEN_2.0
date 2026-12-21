/* Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_FORGOT_H
#define BT_AUDIO_FORGOT_H

#define BTA_FORGOT_MAX 8

void bta_forgot_add(const unsigned char addr[6]);
int bta_forgot_has(const unsigned char addr[6]);
void bta_forgot_clear(const unsigned char addr[6]);
int bta_forgot_count(void);
const unsigned char *bta_forgot_at(int i);

enum { BTA_FORGET_NOW = 0, BTA_FORGET_AFTER_DISCONNECT = 1 };

int bta_forget_action(int is_current, int streaming);

#endif
