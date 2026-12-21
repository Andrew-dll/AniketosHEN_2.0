/* Copyright (C) 2026 OnionHEN / LightningMods */

#include "bootstrap_payload.h"

#include <stdint.h>
#include <stdlib.h>

#include "LzmaLib.h"

#define LZMA_CLI_HEADER_SIZE 13

#ifndef ANIKETOSHEN_BOOTSTRAPPER_LZMA
#define ANIKETOSHEN_BOOTSTRAPPER_LZMA "../../bin/bootstrapper.elf.lzma"
#endif
#ifndef ANIKETOSHEN_BOOTSTRAPPER_SIZE
#define ANIKETOSHEN_BOOTSTRAPPER_SIZE "../../bin/bootstrapper.elf.lzma.size"
#endif
#ifndef ANIKETOSHEN_BOOTSTRAPPER_SHA1
#define ANIKETOSHEN_BOOTSTRAPPER_SHA1 "../../bin/bootstrapper.elf.sha1"
#endif

__asm__(".intel_syntax noprefix\n"
        ".section .data\n"
        ".global aniketoshen_compressed\n"
        ".type   aniketoshen_compressed, @object\n"
        ".align  16\n"
        "aniketoshen_compressed:\n"
        ".incbin \"" ANIKETOSHEN_BOOTSTRAPPER_LZMA "\"\n"
        "aniketoshen_compressed_end:\n"
        ".global aniketoshen_compressed_size\n"
        ".type  aniketoshen_compressed_size, @object\n"
        ".align  4\n"
        "aniketoshen_compressed_size:\n"
        ".int    aniketoshen_compressed_end - aniketoshen_compressed\n"
        ".global aniketoshen_decompressed_size\n"
        ".type   aniketoshen_decompressed_size, @object\n"
        ".align  16\n"
        "aniketoshen_decompressed_size:\n"
        ".incbin \"" ANIKETOSHEN_BOOTSTRAPPER_SIZE "\"\n"
        ".byte 0\n"
        ".global aniketoshen_sha1_hex\n"
        ".type   aniketoshen_sha1_hex, @object\n"
        ".align  16\n"
        "aniketoshen_sha1_hex:\n"
        ".incbin \"" ANIKETOSHEN_BOOTSTRAPPER_SHA1 "\"\n"
        ".byte 0\n"
        ".text\n"
        ".att_syntax prefix\n");

extern uint32_t aniketoshen_compressed_size;
extern uint8_t aniketoshen_compressed[];
extern uint8_t aniketoshen_decompressed_size[];
extern uint8_t aniketoshen_sha1_hex[];

static bool is_size_space(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

size_t bootstrap_payload_expected_size(void) {
  const char *cursor = (const char *)aniketoshen_decompressed_size;
  while (is_size_space(*cursor))
    cursor++;
  if (*cursor < '0' || *cursor > '9')
    return 0;

  size_t value = 0;
  while (*cursor >= '0' && *cursor <= '9') {
    const size_t digit = (size_t)(*cursor - '0');
    if (value > (SIZE_MAX - digit) / 10)
      return 0;
    value = value * 10 + digit;
    cursor++;
  }

  while (is_size_space(*cursor))
    cursor++;
  if (*cursor != '\0' || value == 0)
    return 0;
  return value;
}

bool bootstrap_payload_expected_sha1(uint8_t digest[SHA1_DIGEST_SIZE]) {
  return sha1_parse_hex((const char *)aniketoshen_sha1_hex, digest);
}

bootstrap_payload_status bootstrap_payload_decompress(uint8_t **out,
                                                      size_t *out_size) {
  if (!out || !out_size)
    return BOOTSTRAP_PAYLOAD_INVALID;
  *out = NULL;
  *out_size = 0;

  const size_t compressed_size = aniketoshen_compressed_size;
  if (compressed_size <= LZMA_CLI_HEADER_SIZE)
    return BOOTSTRAP_PAYLOAD_INVALID;

  const size_t expected = bootstrap_payload_expected_size();
  if (expected == 0)
    return BOOTSTRAP_PAYLOAD_INVALID;
  if (expected == SIZE_MAX)
    return BOOTSTRAP_PAYLOAD_NOMEM;

  uint8_t *output = (uint8_t *)malloc(expected + 1);
  if (!output)
    return BOOTSTRAP_PAYLOAD_NOMEM;

  size_t output_length = expected + 1;
  size_t input_length = compressed_size - LZMA_CLI_HEADER_SIZE;
  const int result = LzmaUncompress(
      output, &output_length, aniketoshen_compressed + LZMA_CLI_HEADER_SIZE,
      &input_length, aniketoshen_compressed, LZMA_PROPS_SIZE);
  if (result != 0 || output_length != expected) {
    free(output);
    return BOOTSTRAP_PAYLOAD_LZMA;
  }

  *out = output;
  *out_size = output_length;
  return BOOTSTRAP_PAYLOAD_OK;
}
