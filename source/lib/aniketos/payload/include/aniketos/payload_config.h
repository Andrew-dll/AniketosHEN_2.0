#pragma once

#include <stdbool.h>

#include <aniketos/payload_identity.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_PAYLOAD_PRIORITY_MAX 999
#define ANIKETOS_PAYLOAD_DELAY_MAX 300

typedef struct AniketosPayloadConfig {
  int priority;
  int delay_seconds;
} AniketosPayloadConfig;

bool aniketos_payload_config_load(const char *path, AniketosPayloadConfig *out);
bool aniketos_payload_config_save(const char *path,
                                  const AniketosPayloadConfig *config);

int aniketos_payload_compare(int priority_a, const char *path_a,
                             int priority_b, const char *path_b);

#ifdef __cplusplus
}
#endif
