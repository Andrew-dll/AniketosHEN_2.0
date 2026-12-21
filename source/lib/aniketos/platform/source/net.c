/* Copyright (C) 2025 OnionHEN / LightningMods */

#include <aniketos/net.h>

#include <ps5/net_ctl.h>

#include <stdio.h>
#include <string.h>

aniketos_net_ip_status aniketos_net_get_ip_address(char *out, size_t out_size) {
  SceNetCtlInfo info;

  if (out == NULL || out_size < ANIKETOS_NET_IP_ADDRESS_SIZE)
    return ANIKETOS_NET_IP_BAD_BUFFER;

  memset(&info, 0, sizeof(info));

  const int32_t result = sceNetCtlGetInfo(SCE_NET_CTL_INFO_IP_ADDRESS, &info);
  if (result < 0) {
    memcpy(out, ANIKETOS_NET_IP_UNKNOWN, sizeof(ANIKETOS_NET_IP_UNKNOWN));
    switch ((uint32_t)result) {
    case SCE_NET_CTL_ERROR_NOT_CONNECTED:
      return ANIKETOS_NET_IP_DISCONNECTED;
    case SCE_NET_CTL_ERROR_NOT_AVAIL:
      return ANIKETOS_NET_IP_UNAVAILABLE;
    default:
      return ANIKETOS_NET_IP_ERROR;
    }
  }

  memcpy(out, info.ip_address, sizeof(info.ip_address));
  out[sizeof(info.ip_address) - 1] = '\0';
  return ANIKETOS_NET_IP_OK;
}

bool aniketos_net_has_ipv4(void) {
  char ip[ANIKETOS_NET_IP_ADDRESS_SIZE];
  return aniketos_net_get_ip_address(ip, sizeof(ip)) == ANIKETOS_NET_IP_OK;
}

bool aniketos_net_get_mac_address(char *out, size_t out_size) {
  SceNetCtlInfo info;

  if (out == NULL || out_size == 0)
    return false;
  out[0] = '\0';
  if (out_size < ANIKETOS_NET_MAC_ADDRESS_SIZE)
    return false;
  memset(&info, 0, sizeof(info));
  if (sceNetCtlGetInfo(SCE_NET_CTL_INFO_ETHER_ADDR, &info) < 0)
    return false;
  const uint8_t *mac = info.ether_addr.data;
  snprintf(out, out_size, "%02x:%02x:%02x:%02x:%02x:%02x",
           (unsigned)mac[0], (unsigned)mac[1], (unsigned)mac[2],
           (unsigned)mac[3], (unsigned)mac[4], (unsigned)mac[5]);
  return true;
}
