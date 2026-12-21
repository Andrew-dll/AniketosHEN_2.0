#pragma once

#include <cstdint>
#include <string>
#include <vector>

bool connect_port_allowed(long port);
std::string connect_url(const std::string &address, int port);
std::string connect_address(const std::string &host, const std::string &ip);
bool connect_hostname_valid(const std::string &name);
std::vector<uint8_t> connect_qr_png(const std::string &text, int module_px,
                                    int *side);

struct QrLook {
  uint32_t from = 0x000000;
  uint32_t to = 0x000000;
  const uint8_t *logo_rgba = nullptr;
  int logo_side = 0;
  int max_side = 296;
  int quiet = 2;
  int corner = 0;
};

std::vector<uint8_t> connect_qr_png(const std::string &text,
                                    const QrLook &look, int *side);
uint32_t connect_qr_ink(uint32_t rgb);
std::string connect_qr_name(const std::string &address, int port);
