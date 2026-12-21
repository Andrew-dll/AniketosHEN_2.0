/* Copyright (C) 2026 OnionHEN / LightningMods
 *
 * SHA-1 in C, Steve Reid <steve@edmweb.com>, public domain.
 */

#include "sha1.h"

#include <stdint.h>
#include <string.h>

typedef struct {
  uint32_t state[5];
  uint32_t count[2];
  unsigned char buffer[64];
} Sha1Context;

#define ROTL32(value, bits) (((value) << (bits)) | ((value) >> (32 - (bits))))

static uint32_t load_be32(const uint8_t *bytes) {
  return ((uint32_t)bytes[0] << 24) | ((uint32_t)bytes[1] << 16) |
         ((uint32_t)bytes[2] << 8) | (uint32_t)bytes[3];
}

static void sha1_transform(uint32_t state[5], const uint8_t block[64]) {
  uint32_t words[80];
  for (size_t i = 0; i < 16; i++)
    words[i] = load_be32(block + i * 4);
  for (size_t i = 16; i < 80; i++)
    words[i] = ROTL32(words[i - 3] ^ words[i - 8] ^ words[i - 14] ^
                          words[i - 16],
                      1);

  uint32_t a = state[0];
  uint32_t b = state[1];
  uint32_t c = state[2];
  uint32_t d = state[3];
  uint32_t e = state[4];

  for (size_t i = 0; i < 80; i++) {
    uint32_t f;
    uint32_t k;
    if (i < 20) {
      f = (b & c) | (~b & d);
      k = 0x5A827999u;
    } else if (i < 40) {
      f = b ^ c ^ d;
      k = 0x6ED9EBA1u;
    } else if (i < 60) {
      f = (b & c) | (b & d) | (c & d);
      k = 0x8F1BBCDCu;
    } else {
      f = b ^ c ^ d;
      k = 0xCA62C1D6u;
    }

    const uint32_t temp = ROTL32(a, 5) + f + e + k + words[i];
    e = d;
    d = c;
    c = ROTL32(b, 30);
    b = a;
    a = temp;
  }

  state[0] += a;
  state[1] += b;
  state[2] += c;
  state[3] += d;
  state[4] += e;
}

static void sha1_init(Sha1Context *context) {
  memset(context, 0, sizeof(*context));
  context->state[0] = 0x67452301u;
  context->state[1] = 0xEFCDAB89u;
  context->state[2] = 0x98BADCFEu;
  context->state[3] = 0x10325476u;
  context->state[4] = 0xC3D2E1F0u;
}

static void sha1_update(Sha1Context *context, const uint8_t *data,
                        uint32_t length) {
  if (length == 0)
    return;

  const uint32_t previous_low = context->count[0];
  context->count[0] = previous_low + (length << 3);
  context->count[1] +=
      (length >> 29) + (context->count[0] < previous_low ? 1u : 0u);

  const size_t total = length;
  size_t offset = (previous_low >> 3) & 63u;
  size_t input_index = 0;

  if (total >= 64u - offset) {
    const size_t fill = 64u - offset;
    memcpy(context->buffer + offset, data, fill);
    sha1_transform(context->state, context->buffer);
    input_index = fill;
    while (total - input_index >= 64u) {
      sha1_transform(context->state, data + input_index);
      input_index += 64u;
    }
    offset = 0;
  }

  const size_t remaining = total - input_index;
  if (remaining > 0)
    memcpy(context->buffer + offset, data + input_index, remaining);
}

static void sha1_final(uint8_t digest[SHA1_DIGEST_SIZE],
                       Sha1Context *context) {
  uint8_t length_be[8];
  for (size_t i = 0; i < sizeof(length_be); i++)
    length_be[i] = (uint8_t)(context->count[i >= 4 ? 0 : 1] >>
                             ((3u - (i & 3u)) * 8u));

  const uint8_t one = 0x80;
  sha1_update(context, &one, 1u);
  const uint8_t zero = 0;
  while (((context->count[0] >> 3) & 63u) != 56u)
    sha1_update(context, &zero, 1u);
  sha1_update(context, length_be, (uint32_t)sizeof(length_be));

  for (size_t i = 0; i < 5; i++) {
    const uint32_t word = context->state[i];
    digest[i * 4] = (uint8_t)(word >> 24);
    digest[i * 4 + 1] = (uint8_t)(word >> 16);
    digest[i * 4 + 2] = (uint8_t)(word >> 8);
    digest[i * 4 + 3] = (uint8_t)word;
  }
  memset(context, 0, sizeof(*context));
}

static int hex_nibble(char c) {
  if (c >= '0' && c <= '9')
    return c - '0';
  if (c >= 'a' && c <= 'f')
    return c - 'a' + 10;
  if (c >= 'A' && c <= 'F')
    return c - 'A' + 10;
  return -1;
}

static bool is_ascii_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

bool sha1_parse_hex(const char *hex, uint8_t digest[SHA1_DIGEST_SIZE]) {
  if (!hex || !digest)
    return false;

  while (is_ascii_space(*hex))
    hex++;

  uint8_t parsed[SHA1_DIGEST_SIZE];
  for (size_t i = 0; i < SHA1_DIGEST_SIZE; i++) {
    const int high = hex_nibble(hex[i * 2]);
    if (high < 0)
      return false;
    const int low = hex_nibble(hex[i * 2 + 1]);
    if (low < 0)
      return false;
    parsed[i] = (uint8_t)((high << 4) | low);
  }

  hex += SHA1_HEX_SIZE;
  while (is_ascii_space(*hex))
    hex++;
  if (*hex != '\0')
    return false;

  memcpy(digest, parsed, sizeof(parsed));
  return true;
}

void sha1_hash(const uint8_t *data, size_t len,
               uint8_t digest[SHA1_DIGEST_SIZE]) {
  Sha1Context context;
  sha1_init(&context);
  if (data) {
    while (len > 0) {
      const uint32_t chunk = len > UINT32_MAX ? UINT32_MAX : (uint32_t)len;
      sha1_update(&context, data, chunk);
      data += chunk;
      len -= chunk;
    }
  }
  sha1_final(digest, &context);
}
