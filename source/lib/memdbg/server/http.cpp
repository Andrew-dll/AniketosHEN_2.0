#include "server/http.hpp"

#include "server/json.hpp"

#include <algorithm>
#include <arpa/inet.h>
#include <cerrno>
#include <chrono>
#include <cstring>
#include <netinet/in.h>
#include <poll.h>
#include <sys/socket.h>
#include <unistd.h>

namespace memdbg::http {

namespace {

const std::string *find_pair(const Pairs &pairs, std::string_view name) {
  for (const auto &pair : pairs)
    if (pair.first == name) return &pair.second;
  return nullptr;
}

int hex_value(char c) {
  if (c >= '0' && c <= '9') return c - '0';
  if (c >= 'a' && c <= 'f') return c - 'a' + 10;
  if (c >= 'A' && c <= 'F') return c - 'A' + 10;
  return -1;
}

bool percent_decode(std::string_view in, bool plus_is_space, std::string &out) {
  out.clear();
  for (size_t i = 0; i < in.size(); i++) {
    char c = in[i];
    if (c == '%') {
      if (i + 2 >= in.size()) return false;
      const int high = hex_value(in[i + 1]);
      const int low = hex_value(in[i + 2]);
      if (high < 0 || low < 0) return false;
      c = static_cast<char>(high * 16 + low);
      if (c == 0) return false;
      i += 2;
    } else if (c == '+' && plus_is_space) {
      c = ' ';
    }
    out += c;
  }
  return true;
}

bool is_token_char(char c) {
  if (c >= 'a' && c <= 'z') return true;
  if (c >= 'A' && c <= 'Z') return true;
  if (c >= '0' && c <= '9') return true;
  return c != 0 && std::strchr("!#$%&'*+-.^_`|~", c) != nullptr;
}

ParseResult parse_fail(int status, const char *reason) { return {ParseState::Error, status, reason}; }

std::string_view trim(std::string_view text) {
  while (!text.empty() && (text.front() == ' ' || text.front() == '\t')) text.remove_prefix(1);
  while (!text.empty() && (text.back() == ' ' || text.back() == '\t')) text.remove_suffix(1);
  return text;
}

bool parse_target(std::string_view target, Request &out) {
  if (target == "*") {
    out.path = "*";
    return true;
  }
  if (target.empty() || target[0] != '/') return false;
  for (const char c : target) {
    if (static_cast<unsigned char>(c) <= 0x20 || c == 0x7f) return false;
  }
  const size_t query_start = target.find('?');
  if (!percent_decode(target.substr(0, query_start), false, out.path)) return false;
  if (query_start == std::string_view::npos) return true;
  std::string_view query = target.substr(query_start + 1);
  if (const size_t fragment = query.find('#'); fragment != std::string_view::npos)
    query = query.substr(0, fragment);
  while (!query.empty()) {
    const size_t amp = query.find('&');
    const std::string_view item = query.substr(0, amp);
    query = amp == std::string_view::npos ? std::string_view() : query.substr(amp + 1);
    if (item.empty()) continue;
    const size_t equals = item.find('=');
    std::string name;
    std::string value;
    if (!percent_decode(item.substr(0, equals), true, name)) return false;
    if (equals != std::string_view::npos &&
        !percent_decode(item.substr(equals + 1), true, value))
      return false;
    out.query.emplace_back(std::move(name), std::move(value));
  }
  return true;
}

bool parse_content_length(std::string_view text, uint64_t &length) {
  if (text.empty() || text.size() > 18) return false;
  length = 0;
  for (const char c : text) {
    if (c < '0' || c > '9') return false;
    length = length * 10 + static_cast<uint64_t>(c - '0');
  }
  return true;
}

}

const std::string *Request::query_value(std::string_view name) const { return find_pair(query, name); }
const std::string *Request::header(std::string_view name) const { return find_pair(headers, name); }
const std::string *Request::param(std::string_view name) const { return find_pair(params, name); }

ParseResult parse_request(std::string_view data, const Limits &limits, Request &out) {
  const size_t header_end = data.find("\r\n\r\n");
  if (header_end == std::string_view::npos) {
    if (data.size() > limits.max_header_bytes) return parse_fail(431, "request headers too large");
    return {};
  }
  if (header_end + 4 > limits.max_header_bytes) return parse_fail(431, "request headers too large");

  std::string_view head = data.substr(0, header_end);
  out = Request();

  const size_t request_line_end = head.find("\r\n");
  const std::string_view request_line = head.substr(0, request_line_end);
  head = request_line_end == std::string_view::npos ? std::string_view() : head.substr(request_line_end + 2);

  const size_t method_end = request_line.find(' ');
  const size_t target_end = method_end == std::string_view::npos
                                ? std::string_view::npos
                                : request_line.find(' ', method_end + 1);
  if (target_end == std::string_view::npos) return parse_fail(400, "bad request line");
  const std::string_view method = request_line.substr(0, method_end);
  const std::string_view target = request_line.substr(method_end + 1, target_end - method_end - 1);
  const std::string_view version = request_line.substr(target_end + 1);
  if (method.empty() || method.size() > 16) return parse_fail(400, "bad method");
  for (const char c : method) {
    if (c < 'A' || c > 'Z') return parse_fail(400, "bad method");
  }
  if (version != "HTTP/1.1" && version != "HTTP/1.0") {
    const bool other_http = version.size() == 8 && version.substr(0, 5) == "HTTP/" &&
                            version[6] == '.' && version.find(' ') == std::string_view::npos;
    return other_http ? parse_fail(505, "HTTP version not supported")
                      : parse_fail(400, "bad request line");
  }
  out.method = std::string(method);
  if (!parse_target(target, out)) return parse_fail(400, "bad request target");

  uint64_t content_length = 0;
  bool has_content_length = false;
  while (!head.empty()) {
    const size_t line_end = head.find("\r\n");
    const std::string_view header = head.substr(0, line_end);
    head = line_end == std::string_view::npos ? std::string_view() : head.substr(line_end + 2);

    const size_t colon = header.find(':');
    if (colon == std::string_view::npos || colon == 0) return parse_fail(400, "bad header");
    const std::string_view raw_name = header.substr(0, colon);
    std::string name;
    name.reserve(raw_name.size());
    for (const char c : raw_name) {
      if (!is_token_char(c)) return parse_fail(400, "bad header name");
      name += c >= 'A' && c <= 'Z' ? static_cast<char>(c - 'A' + 'a') : c;
    }

    const std::string_view value = trim(header.substr(colon + 1));
    for (const char c : value) {
      if ((static_cast<unsigned char>(c) < 0x20 && c != '\t') || c == 0x7f)
        return parse_fail(400, "bad header value");
    }

    if (out.headers.size() >= limits.max_headers) return parse_fail(431, "too many headers");
    if (name == "content-length") {
      uint64_t parsed_length = 0;
      if (!parse_content_length(value, parsed_length)) return parse_fail(400, "bad Content-Length");
      if (has_content_length && parsed_length != content_length)
        return parse_fail(400, "bad Content-Length");
      has_content_length = true;
      content_length = parsed_length;
    }
    if (name == "transfer-encoding") return parse_fail(501, "Transfer-Encoding is not supported");
    out.headers.emplace_back(std::move(name), std::string(value));
  }
  if (content_length > limits.max_body_bytes) return parse_fail(413, "request body too large");
  const std::string_view body = data.substr(header_end + 4);
  if (body.size() < content_length) return {};
  out.body = std::string(body.substr(0, static_cast<size_t>(content_length)));
  return {ParseState::Complete, 0, ""};
}

const char *status_text(int status) {
  switch (status) {
  case 200: return "OK";
  case 204: return "No Content";
  case 400: return "Bad Request";
  case 403: return "Forbidden";
  case 404: return "Not Found";
  case 405: return "Method Not Allowed";
  case 408: return "Request Timeout";
  case 409: return "Conflict";
  case 413: return "Content Too Large";
  case 422: return "Unprocessable Content";
  case 429: return "Too Many Requests";
  case 431: return "Request Header Fields Too Large";
  case 500: return "Internal Server Error";
  case 501: return "Not Implemented";
  case 503: return "Service Unavailable";
  case 505: return "HTTP Version Not Supported";
  default: return "Unknown";
  }
}

std::string serialize_response(const Response &response) {
  std::string out = "HTTP/1.1 " + std::to_string(response.status) + " " +
                    status_text(response.status) + "\r\n";
  if (response.status != 204) out += "Content-Type: " + response.content_type + "\r\n";
  out += "Content-Length: " + std::to_string(response.body.size()) + "\r\n";
  out += "Access-Control-Allow-Origin: *\r\n"
         "Access-Control-Allow-Methods: GET, POST, PATCH, DELETE, OPTIONS\r\n"
         "Access-Control-Allow-Headers: Content-Type\r\n"
         "Access-Control-Allow-Private-Network: true\r\n"
         "Access-Control-Max-Age: 600\r\n"
         "Cache-Control: no-store\r\n"
         "Connection: close\r\n";
  for (const auto &header : response.headers) out += header.first + ": " + header.second + "\r\n";
  out += "\r\n";
  out += response.body;
  return out;
}

Response error_response(int status, std::string_view text) {
  Response response;
  response.status = status;
  response.body = json::serialize(json::Value::object().set("error", json::Value(text)));
  return response;
}

void Router::add(std::string method, std::string pattern, Handler handler) {
  Route route{std::move(method), {}, std::move(handler)};
  std::string_view rest = pattern;
  while (!rest.empty()) {
    rest.remove_prefix(1);
    const size_t slash = rest.find('/');
    route.segments.emplace_back(rest.substr(0, slash));
    rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
  }
  routes_.push_back(std::move(route));
}

Response Router::dispatch(Request request) const {
  std::vector<std::string_view> segments;
  std::string_view rest = request.path;
  const bool valid = !rest.empty() && rest[0] == '/';
  while (valid && !rest.empty()) {
    rest.remove_prefix(1);
    const size_t slash = rest.find('/');
    segments.push_back(rest.substr(0, slash));
    rest = slash == std::string_view::npos ? std::string_view() : rest.substr(slash);
  }
  std::vector<std::string> allowed_methods;
  for (const Route &route : routes_) {
    if (!valid || route.segments.size() != segments.size()) continue;
    Pairs params;
    bool match = true;
    for (size_t i = 0; match && i < segments.size(); i++) {
      const std::string &segment = route.segments[i];
      if (segment.size() > 2 && segment.front() == '{' && segment.back() == '}') {
        if (segments[i].empty()) {
          match = false;
        } else {
          params.emplace_back(segment.substr(1, segment.size() - 2), std::string(segments[i]));
        }
      } else if (segment != segments[i]) {
        match = false;
      }
    }
    if (!match) continue;
    if (route.method == request.method) {
      request.params = std::move(params);
      return route.handler(request);
    }
    if (std::find(allowed_methods.begin(), allowed_methods.end(), route.method) == allowed_methods.end())
      allowed_methods.push_back(route.method);
  }
  if (request.method == "OPTIONS") {
    Response response;
    response.status = 204;
    return response;
  }
  if (allowed_methods.empty()) return error_response(404, "no such endpoint");
  std::string allow;
  for (const std::string &method : allowed_methods) {
    if (!allow.empty()) allow += ", ";
    allow += method;
  }
  if (std::find(allowed_methods.begin(), allowed_methods.end(), "OPTIONS") == allowed_methods.end()) {
    if (!allow.empty()) allow += ", ";
    allow += "OPTIONS";
  }
  Response response = error_response(405, "method not allowed");
  response.headers.emplace_back("Allow", std::move(allow));
  return response;
}

namespace {

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

using Clock = std::chrono::steady_clock;

int remaining_ms(Clock::time_point deadline) {
  const auto left = std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
  return left.count() > 0 ? static_cast<int>(left.count()) : 0;
}

bool wait_for(int fd, short events, int timeout_ms) {
  pollfd entry{fd, events, 0};
  int ready;
  if (timeout_ms < 0) timeout_ms = 0;
  do {
    ready = poll(&entry, 1, timeout_ms);
  } while (ready < 0 && errno == EINTR);
  return ready > 0 && (entry.revents & (events | POLLHUP | POLLERR | POLLNVAL)) != 0;
}

void send_all(int fd, const std::string &data, int timeout_ms) {
  size_t sent = 0;
  while (sent < data.size()) {
    if (!wait_for(fd, POLLOUT, timeout_ms)) return;
    const ssize_t written = send(fd, data.data() + sent, data.size() - sent, kSendFlags);
    if (written < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (written <= 0) return;
    sent += static_cast<size_t>(written);
  }
}

}

Server::Server(Handler handler, ServerOptions options)
    : handler_(std::move(handler)), options_(std::move(options)) {}

Server::~Server() { stop(); }

bool Server::start() {
  if (listen_fd_ >= 0) return false;
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0) return false;
  const int enable = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enable, sizeof(enable));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_port = htons(options_.port);
  address.sin_addr.s_addr = htonl(options_.loopback_only ? INADDR_LOOPBACK : INADDR_ANY);
  socklen_t address_length = sizeof(address);
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      listen(fd, 16) != 0 ||
      getsockname(fd, reinterpret_cast<sockaddr *>(&address), &address_length) != 0) {
    close(fd);
    return false;
  }
  listen_fd_ = fd;
  port_ = ntohs(address.sin_port);
  stopping_.store(false);
  accept_thread_ = std::thread([this] { accept_loop(); });
  const int worker_count = std::max(1, options_.workers);
  for (int i = 0; i < worker_count; i++) workers_.emplace_back([this] { worker_loop(); });
  return true;
}

void Server::stop() {
  if (listen_fd_ < 0) return;
  {
    std::lock_guard<std::mutex> lock(mutex_);
    stopping_.store(true);
    for (const int fd : active_) shutdown(fd, SHUT_RDWR);
  }
  wake_.notify_all();
  accept_thread_.join();
  for (std::thread &worker : workers_) worker.join();
  workers_.clear();
  active_.clear();
  for (const int fd : pending_) close(fd);
  pending_.clear();
  close(listen_fd_);
  listen_fd_ = -1;
  port_ = 0;
}

void Server::accept_loop() {
  while (!stopping_.load()) {
    if (!wait_for(listen_fd_, POLLIN, 100)) continue;
    const int fd = accept(listen_fd_, nullptr, nullptr);
    if (fd < 0) continue;
#ifdef SO_NOSIGPIPE
    const int enable = 1;
    setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enable, sizeof(enable));
#endif
    bool queued = false;
    {
      std::lock_guard<std::mutex> lock(mutex_);
      if (pending_.size() < options_.max_pending) {
        pending_.push_back(fd);
        queued = true;
      }
    }
    if (queued) {
      wake_.notify_one();
    } else {
      send_all(fd, serialize_response(error_response(503, "server busy")), 200);
      close(fd);
    }
  }
}

void Server::worker_loop() {
  while (true) {
    int fd = -1;
    {
      std::unique_lock<std::mutex> lock(mutex_);
      wake_.wait(lock, [this] { return stopping_.load() || !pending_.empty(); });
      if (stopping_.load()) return;
      fd = pending_.front();
      pending_.pop_front();
      active_.push_back(fd);
    }
    serve(fd);
    {
      std::lock_guard<std::mutex> lock(mutex_);
      const auto it = std::find(active_.begin(), active_.end(), fd);
      if (it != active_.end()) active_.erase(it);
    }
    close(fd);
  }
}

void Server::serve(int fd) {
  const auto deadline = Clock::now() + std::chrono::milliseconds(options_.request_timeout_ms);
  std::string data;
  Request request;
  ParseResult result;
  char buffer[4096];
  while (true) {
    result = parse_request(data, options_.limits, request);
    if (result.state != ParseState::Incomplete) break;
    const int wait_ms = std::min(options_.io_timeout_ms, remaining_ms(deadline));
    if (stopping_.load() || wait_ms == 0 || !wait_for(fd, POLLIN, wait_ms)) {
      if (!data.empty()) result = {ParseState::Error, 408, "request timed out"};
      break;
    }
    const ssize_t received = recv(fd, buffer, sizeof(buffer), 0);
    if (received < 0 && (errno == EINTR || errno == EAGAIN)) continue;
    if (received <= 0) return;
    data.append(buffer, static_cast<size_t>(received));
  }
  if (result.state == ParseState::Incomplete) return;
  const Response response = result.state == ParseState::Complete
                                ? handler_(request)
                                : error_response(result.status, result.reason);
  send_all(fd, serialize_response(response), options_.io_timeout_ms);
  shutdown(fd, SHUT_WR);
  for (int i = 0; i < 8 && wait_for(fd, POLLIN, 50); i++) {
    if (recv(fd, buffer, sizeof(buffer), 0) <= 0) break;
  }
}

}
