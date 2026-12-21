/* Copyright (C) 2025 OnionHEN / LightningMods */

#pragma once

#include <stdbool.h>
#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

#define ANIKETOS_NET_IP_ADDRESS_SIZE 16

#define ANIKETOS_NET_IP_UNKNOWN "IP NOT FOUND"

typedef enum {
  ANIKETOS_NET_IP_OK = 0,
  ANIKETOS_NET_IP_DISCONNECTED,
  ANIKETOS_NET_IP_UNAVAILABLE,
  ANIKETOS_NET_IP_ERROR,
  ANIKETOS_NET_IP_BAD_BUFFER,
} aniketos_net_ip_status;

aniketos_net_ip_status aniketos_net_get_ip_address(char *out, size_t out_size);

bool aniketos_net_has_ipv4(void);

#define ANIKETOS_NET_MAC_ADDRESS_SIZE 18

bool aniketos_net_get_mac_address(char *out, size_t out_size);

#ifdef __cplusplus
}
#endif
