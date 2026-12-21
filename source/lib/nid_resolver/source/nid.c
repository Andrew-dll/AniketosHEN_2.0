#include <string.h>

#include "nid.h"

#define NID_DIGEST_LENGTH 8
#define NID_SHA_LENGTH 20

extern uint64_t gen_nid_sha1(uint8_t *restrict res, const char *restrict str, const size_t length);

static const char base64_alphabet[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+-";

static void base64_encode(char *restrict dest, const unsigned char *restrict src) {
	for (size_t i = 0, j = 0; j < NID_LENGTH;) {
		const uint32_t a = src[i++];
		const uint32_t b = src[i++];
		const uint32_t c = src[i++];
		const uint32_t abc = (a << 16) | (b << 8) | c;

		dest[j++] = base64_alphabet[(abc >> 18) & 0x3F];
		dest[j++] = base64_alphabet[(abc >> 12) & 0x3F];
		dest[j++] = base64_alphabet[(abc >> 6) & 0x3F];
		dest[j++] = base64_alphabet[abc & 0x3F];
	}
	dest[NID_LENGTH] = '\0';
}

static void fill_nid(Nid *restrict nid, const char *restrict sym, const size_t length) {
	uint8_t sha1[NID_SHA_LENGTH];
	uint8_t encoded_digest[NID_DIGEST_LENGTH + 1];
	const uint64_t digest = gen_nid_sha1(sha1, sym, length);

	memcpy(encoded_digest, &digest, sizeof(digest));
	encoded_digest[NID_DIGEST_LENGTH] = '\0';
	base64_encode(nid->str, encoded_digest);
}

Nid make_nid(const char *restrict sym, const size_t length) {
	Nid nid;

	fill_nid(&nid, sym, length);
	return nid;
}
