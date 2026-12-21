/* Copyright (C) 2026 OnionHEN / LightningMods */
#pragma once

#include <aniketos/update_files.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum { UPDATE_CHAIN_VERSION_MAX = 33, UPDATE_CHAIN_SHA256_HEX = 64 };

typedef struct UpdateReady {
  char version[UPDATE_CHAIN_VERSION_MAX];
  unsigned long long size;
  char sha256[UPDATE_CHAIN_SHA256_HEX + 1];
  uint8_t sig[64];
} UpdateReady;

typedef struct UpdateAttempt {
  char version[UPDATE_CHAIN_VERSION_MAX];
  int count;
  int failed;
  bool sent;
} UpdateAttempt;

typedef struct UpdateChainInput {
  const char *own_version;
  const UpdateReady *ready;
  const uint8_t *elf;
  size_t elf_size;
  const uint8_t *pubkey;
  bool skip;
  const UpdateAttempt *attempt;
  bool previous_cut_short;
} UpdateChainInput;

typedef enum UpdateChainAction {
  UPDATE_CHAIN_NONE = 0,
  UPDATE_CHAIN_SEND,
  UPDATE_CHAIN_PAUSE,
  UPDATE_CHAIN_REJECT,
  UPDATE_CHAIN_INVALID,
} UpdateChainAction;

enum { UPDATE_CHAIN_MAX_FAILED = 2 };
enum { UPDATE_CHAIN_MAX_SILENT = 3 };

bool update_chain_parse_ready(const char *json, UpdateReady *out);
bool update_chain_parse_attempt(const char *json, UpdateAttempt *out);
bool update_chain_format_attempt(const UpdateAttempt *attempt, char *out,
                                 size_t size);
bool update_chain_wanted(const char *own_version, const UpdateReady *ready);
UpdateChainAction update_chain_decide(const UpdateChainInput *in,
                                      UpdateAttempt *next, const char **why);

#ifdef __cplusplus
}
#endif
