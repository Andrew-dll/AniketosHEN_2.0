/* Bluetooth audio for AniketosHEN.
 * Ported from HearBridge-PS5 (https://github.com/X-F1REBALL-X/HearBridge-PS5),
 * Copyright (C) 2026 X-F1REBALL-X, licensed under GPL-3.0-or-later. */
#ifndef BT_AUDIO_SMP_CRYPTO_H
#define BT_AUDIO_SMP_CRYPTO_H

#include <stddef.h>
#include <stdint.h>

void smp_e(const uint8_t k[16], const uint8_t block_in[16], uint8_t block_out[16]);
void smp_cmac(const uint8_t key[16], const uint8_t *m, size_t mlen, uint8_t t[16]);
uint32_t smp_ah(const uint8_t k[16], uint32_t r24);
void smp_f4(const uint8_t u[32], const uint8_t v[32], const uint8_t x[16],
            uint8_t z, uint8_t confirm[16]);
void smp_f5(const uint8_t w[32], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t a1[7], const uint8_t a2[7],
            uint8_t mackey[16], uint8_t ltk[16]);
void smp_f6(const uint8_t w[16], const uint8_t n1[16], const uint8_t n2[16],
            const uint8_t r[16], const uint8_t iocap[3],
            const uint8_t a1[7], const uint8_t a2[7], uint8_t check[16]);
uint32_t smp_g2(const uint8_t u[32], const uint8_t v[32],
                const uint8_t x[16], const uint8_t y[16]);
void smp_swap(uint8_t *to, const uint8_t *from, size_t len);

#endif
