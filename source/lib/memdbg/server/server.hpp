#pragma once

#include "memdbg/types.hpp"
#include "server/api.hpp"
#include "server/http.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
#include <string>

namespace memdbg {

struct ServerOptions {
  http::ServerOptions http;
  size_t max_sessions = 4;
  uint32_t max_read_bytes = 256 * 1024;
  size_t max_page = 1000;
  size_t default_page = 100;
  size_t max_value_bytes = 256;
  size_t max_write_bytes = 64 * 1024;
  uint32_t max_entry_length = 4096;
  std::string dump_dir;
  uint64_t max_dump_bytes = 2ull << 30;
  uint64_t dump_reserve_bytes = 1ull << 30;
  std::function<void(const std::string &)> log;
  std::function<std::string()> running_title;
};

class Server {
public:
  Server(ProcessSource &processes, api::Backend &backend, ServerOptions options = {});
  ~Server();
  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  bool start();
  void stop();
  uint16_t port() const;

  http::Response handle(const http::Request &request);

private:
  struct Impl;
  std::unique_ptr<Impl> impl_;
};

}
