#pragma once

#include <cstddef>
#include <string>

namespace aniketos::x5guard_diag {

struct Sent {
  std::string summary;
  std::string json;
};

Sent ForReport(const std::string &full_json, std::size_t max_bytes);

}
