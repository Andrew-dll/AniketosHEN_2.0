#pragma once

#include <aniketos/distribution.h>

#include <cstdint>
#include <string>

namespace aniketos::x5guard_dns {

struct Service {
  uint16_t port = 53;
  uint16_t upstream_port = 53;
  std::string config_path = ANIKETOS_DIST_DATA_ROOT "/x5guard_dns.ini";
  std::string import_path = "/data/nanodns/nanodns.ini";
  std::string log_path = ANIKETOS_DIST_DATA_ROOT "/x5guard_dns.log";
  std::string status_path = ANIKETOS_DIST_DATA_ROOT "/x5guard_dns.json";
  bool notify = true;
  int port_retry_ms = 5000;
};

}

void x5guard_dns_apply(bool enabled, const aniketos::x5guard_dns::Service &service = {});
std::string x5guard_dns_status_json();
