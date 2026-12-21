#pragma once

extern "C" {
	#include <stddef.h>
	#include <stdint.h>
}

#include "../../nid.hpp"

namespace {

constexpr char BASE64_ALPHABET[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";
constexpr uint32_t BASE64_INDEX_MASK = 0x3F;

}

static inline constexpr void b64encode(char (&dest)[NID_LENGTH + 1], const unsigned char *src) {
	size_t srcIndex = 0;
	size_t destIndex = 0;

	while (destIndex + 4 <= NID_LENGTH) {
		const uint32_t first = src[srcIndex++];
		const uint32_t second = src[srcIndex++];
		const uint32_t third = src[srcIndex++];
		const uint32_t triple = (first << 16) | (second << 8) | third;

		dest[destIndex++] = BASE64_ALPHABET[(triple >> 18) & BASE64_INDEX_MASK];
		dest[destIndex++] = BASE64_ALPHABET[(triple >> 12) & BASE64_INDEX_MASK];
		dest[destIndex++] = BASE64_ALPHABET[(triple >> 6) & BASE64_INDEX_MASK];
		dest[destIndex++] = BASE64_ALPHABET[triple & BASE64_INDEX_MASK];
	}

	const uint32_t first = src[srcIndex++];
	const uint32_t second = src[srcIndex++];
	const uint32_t triple = (first << 16) | (second << 8);

	dest[destIndex++] = BASE64_ALPHABET[(triple >> 18) & BASE64_INDEX_MASK];
	dest[destIndex++] = BASE64_ALPHABET[(triple >> 12) & BASE64_INDEX_MASK];
	dest[destIndex++] = BASE64_ALPHABET[(triple >> 6) & BASE64_INDEX_MASK];
	dest[NID_LENGTH] = '\0';
}
