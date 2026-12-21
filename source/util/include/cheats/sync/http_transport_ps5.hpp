#pragma once

#include "cheats/sync/i_http_transport.hpp"

#include <cstddef>
#include <functional>

namespace aniketos::cheats::sync {

class Ps5HttpTransport final : public IHttpTransport {
public:
  SyncStatus perform(
      const HttpRequest &req,
      const std::function<SyncStatus(const void *, size_t)> &on_data) override;
};

}
