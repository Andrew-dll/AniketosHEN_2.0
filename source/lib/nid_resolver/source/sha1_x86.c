/*
   SHA-1 in C
   By Steve Reid <steve@edmweb.com>
   100% Public Domain
   Based on code from Intel, and by Sean Gulley for the miTLS project.
 */

#include <stdint.h>
#include <string.h>

typedef struct {
	uint32_t state[5];
	uint32_t count[2];
	uint8_t buffer[64];
} Sha1Context;

static inline uint32_t sha1_rol(uint32_t value, unsigned bits) {
	return (value << bits) | (value >> (32 - bits));
}

static inline void sha1_transform(uint32_t *restrict state, const uint8_t *restrict data) {
	uint32_t w[80];
	for (unsigned i = 0; i < 16; i++) {
		w[i] = ((uint32_t)data[i * 4] << 24) |
		       ((uint32_t)data[i * 4 + 1] << 16) |
		       ((uint32_t)data[i * 4 + 2] << 8) |
		       (uint32_t)data[i * 4 + 3];
	}
	for (unsigned i = 16; i < 80; i++) {
		w[i] = sha1_rol(w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
	}

	uint32_t a = state[0];
	uint32_t b = state[1];
	uint32_t c = state[2];
	uint32_t d = state[3];
	uint32_t e = state[4];
	for (unsigned i = 0; i < 80; i++) {
		uint32_t f;
		uint32_t k;
		if (i < 20) {
			f = (b & c) | (~b & d);
			k = 0x5A827999U;
		} else if (i < 40) {
			f = b ^ c ^ d;
			k = 0x6ED9EBA1U;
		} else if (i < 60) {
			f = (b & c) | (b & d) | (c & d);
			k = 0x8F1BBCDCU;
		} else {
			f = b ^ c ^ d;
			k = 0xCA62C1D6U;
		}
		const uint32_t t = sha1_rol(a, 5) + f + e + k + w[i];
		e = d;
		d = c;
		c = sha1_rol(b, 30);
		b = a;
		a = t;
	}

	state[0] += a;
	state[1] += b;
	state[2] += c;
	state[3] += d;
	state[4] += e;
}

static inline void sha1_init(Sha1Context *restrict context) {
	context->state[0] = 0x67452301;
	context->state[1] = 0xEFCDAB89;
	context->state[2] = 0x98BADCFE;
	context->state[3] = 0x10325476;
	context->state[4] = 0xC3D2E1F0;
	context->count[0] = 0;
	context->count[1] = 0;
}

static inline void sha1_update(Sha1Context *restrict context, const uint8_t *restrict data, size_t len) {
	const uint32_t previous = context->count[0];
	context->count[0] += (uint32_t)(len << 3);
	if (context->count[0] < previous) {
		context->count[1]++;
	}
	context->count[1] += (uint32_t)(len >> 29);

	size_t j = (previous >> 3) & 63;
	size_t i = 0;
	if (j + len > 63) {
		const size_t first = 64 - j;
		memcpy(&context->buffer[j], data, first);
		sha1_transform(context->state, context->buffer);
		for (i = first; i + 64 <= len; i += 64) {
			sha1_transform(context->state, &data[i]);
		}
		j = 0;
	}
	memcpy(&context->buffer[j], &data[i], len - i);
}

static inline void sha1_final(uint8_t *digest, Sha1Context *context) {
	uint8_t final_count[8];

	for (unsigned i = 0; i < 8; i++) {
		final_count[i] = (uint8_t)((context->count[i >= 4 ? 0 : 1] >> ((3 - (i & 3)) * 8)) & 0xFF);
	}

	uint8_t pad = 0x80;
	sha1_update(context, &pad, 1);
	while ((context->count[0] & 0x1F8) != 448) {
		pad = 0;
		sha1_update(context, &pad, 1);
	}
	sha1_update(context, final_count, sizeof(final_count));

	for (unsigned i = 0; i < 20; i++) {
		digest[i] = (uint8_t)((context->state[i >> 2] >> ((3 - (i & 3)) * 8)) & 0xFF);
	}
}

static const uint8_t nid_key[] = {
	0x51, 0x8D, 0x64, 0xA6,
	0x35, 0xDE, 0xD8, 0xC1,
	0xE6, 0xB0, 0x39, 0xB1,
	0xC3, 0xE5, 0x52, 0x30
};

uint64_t gen_nid_sha1(uint8_t *restrict res, const char *restrict str, const size_t length) {
	Sha1Context context;
	sha1_init(&context);
	sha1_update(&context, (const uint8_t *)str, length);
	sha1_update(&context, nid_key, sizeof(nid_key));
	sha1_final(res, &context);

	uint64_t digest;
	memcpy(&digest, res, sizeof(digest));
	return __builtin_bswap64(digest);
}
