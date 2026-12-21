#pragma once

#include "b64.hpp"
#include "../../nid.hpp"
#include "../../util.hpp"
#include <sha1.hpp>
#include <stddef.h>

static constexpr uint8_t NID_KEY[]{
	0x51, 0x8D, 0x64, 0xA6,
	0x35, 0xDE, 0xD8, 0xC1,
	0xE6, 0xB0, 0x39, 0xB1,
	0xC3, 0xE5, 0x52, 0x30
};

static inline void genSha1(uint8_t *result, const StringView &symbol) {
	SHA1_CTX ctx;

	SHA1Init(&ctx);
	SHA1Update(&ctx, reinterpret_cast<const unsigned char *>(symbol.c_str()), symbol.length());
	SHA1Update(&ctx, NID_KEY, sizeof(NID_KEY));
	SHA1Final(result, &ctx);
}

static inline void fillNid(Nid &nid, const StringView &symbol) {
	constexpr size_t NID_DIGEST_LENGTH = 8;
	constexpr size_t NID_SHA_LENGTH = 20;
	uint8_t encodedDigest[NID_DIGEST_LENGTH];
	uint8_t sha1[NID_SHA_LENGTH];
	genSha1(sha1, symbol);
	for (size_t i = 0; i < NID_DIGEST_LENGTH; i++) {
		encodedDigest[i] = sha1[NID_DIGEST_LENGTH - 1 - i];
	}
	b64encode(nid.str, encodedDigest);
}
