#pragma once

#include <atomic>
#include <condition_variable>
#include <cstddef>
#include <cstdint>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <string_view>
#include <thread>
#include <utility>
#include <vector>

namespace memdbg::http {

using Pairs = std::vector<std::pair<std::string, std::string>>;

struct Request {
  std::string method;
  std::string path;
  Pairs query;
  Pairs headers;
  Pairs params;
  std::string body;

  const std::string *query_value(std::string_view name) const;
  const std::string *header(std::string_view name) const;
  const std::string *param(std::string_view name) const;
};

struct Response {
  int status = 200;
  std::string content_type = "application/json";
  Pairs headers;
  std::string body;
};

struct Limits {
  size_t max_header_bytes = 8 * 1024;
  size_t max_headers = 64;
  size_t max_body_bytes = 1024 * 1024;
};

enum class ParseState { Incomplete, Complete, Error };

struct ParseResult {
  ParseState state = ParseState::Incomplete;
  int status = 0;
  const char *reason = "";
};

ParseResult parse_request(std::string_view data, const Limits &limits, Request &out);

std::string serialize_response(const Response &response);

const char *status_text(int status);

using Handler = std::function<Response(const Request &)>;

class Router {
public:
  void add(std::string method, std::string pattern, Handler handler);
  Response dispatch(Request request) const;

private:
  struct Route {
    std::string method;
    std::vector<std::string> segments;
    Handler handler;
  };
  std::vector<Route> routes_;
};

Response error_response(int status, std::string_view text);

struct ServerOptions {
  uint16_t port = 9050;
  bool loopback_only = false;
  int workers = 4;
  size_t max_pending = 32;
  int io_timeout_ms = 5000;
  int request_timeout_ms = 10000;
  Limits limits;
};

class Server {
public:
  Server(Handler handler, ServerOptions options = {});
  ~Server();
  Server(const Server &) = delete;
  Server &operator=(const Server &) = delete;

  bool start();
  void stop();
  uint16_t port() const { return port_; }

private:
  void accept_loop();
  void worker_loop();
  void serve(int fd);

  Handler handler_;
  ServerOptions options_;
  int listen_fd_ = -1;
  uint16_t port_ = 0;
  std::atomic<bool> stopping_{false};
  std::thread accept_thread_;
  std::vector<std::thread> workers_;
  std::mutex mutex_;
  std::condition_variable wake_;
  std::deque<int> pending_;
  std::vector<int> active_;
};

}
