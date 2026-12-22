#include "connect/server_internal.hpp"
#include <arpa/inet.h>
#include <netinet/in.h>
#include <poll.h>
#include <pthread.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>

#include <cerrno>
#include <chrono>
#include <cstring>
#include <vector>

namespace web {

struct Conn {
  int fd = -1;
  std::string input;
  long long body_remaining = 0;
  bool expect_continue = false;
  bool continue_sent = false;
  bool stream = false;
};

namespace {

using Clock = std::chrono::steady_clock;

constexpr int kIdleTimeoutSec = 5;
constexpr int kHeadTimeoutSec = 10;
constexpr int kBodyTimeoutSec = 15;
constexpr int kStreamChunkTimeoutSec = 10;
constexpr size_t kWorkerStackSize = 256 * 1024;
constexpr size_t kReceiveChunkSize = 16 * 1024;
constexpr size_t kSendFileChunkSize = 64 * 1024;
constexpr size_t kSmallResponseLimit = 16 * 1024;
constexpr int kAcceptPollMillis = 100;
constexpr int kStopWaitAttempts = 30;
constexpr int kStopWaitMicros = 50 * 1000;
constexpr int kAcceptFailuresBeforeReopen = 3;
constexpr int kAcceptRetryMicros = 100 * 1000;
constexpr int kReopenRetryMicros = 500 * 1000;

constexpr char kContinueResponse[] = "HTTP/1.1 100 Continue\r\n\r\n";
constexpr size_t kContinueResponseSize = sizeof(kContinueResponse) - 1;

#ifdef MSG_NOSIGNAL
constexpr int kSendFlags = MSG_NOSIGNAL;
#else
constexpr int kSendFlags = 0;
#endif

struct Server {
  std::mutex mu;
  int listen_fd = -1;
  int port = 0;
  bool stopping = false;
  bool accept_live = false;
  int clients[kMaxConns];
  int stream_count = 0;
  Server() {
    for (int &client : clients)
      client = -1;
  }
} server;

struct ConnectionArgs {
  int fd;
  int slot;
  char ip[INET_ADDRSTRLEN];
};

bool receive_more(Conn &conn, Clock::time_point deadline) {
  for (;;) {
    const auto remaining =
        std::chrono::duration_cast<std::chrono::milliseconds>(deadline - Clock::now());
    if (remaining.count() <= 0)
      return false;
    pollfd descriptor{conn.fd, POLLIN, 0};
    const int ready = poll(&descriptor, 1, static_cast<int>(remaining.count()));
    if (ready < 0 && errno == EINTR)
      continue;
    if (ready <= 0)
      return false;
    char chunk[kReceiveChunkSize];
    const ssize_t received = recv(conn.fd, chunk, sizeof(chunk), 0);
    if (received < 0 && errno == EINTR)
      continue;
    if (received <= 0)
      return false;
    conn.input.append(chunk, static_cast<size_t>(received));
    return true;
  }
}

bool send_file(Conn &conn, const Request &request, const Response &response, bool keep_alive) {
  const std::string head = serialize_head(response, response.file_length, keep_alive);
  bool sent = conn_send(conn, head.data(), head.size());
  if (request.method != Method::Head) {
    std::vector<char> buffer(kSendFileChunkSize);
    long long offset = response.file_offset;
    long long remaining = response.file_length;
    while (sent && remaining > 0) {
      const size_t wanted = remaining < static_cast<long long>(buffer.size())
                                ? static_cast<size_t>(remaining)
                                : buffer.size();
      const ssize_t received =
          pread(response.file_fd, buffer.data(), wanted, static_cast<off_t>(offset));
      if (received < 0 && errno == EINTR)
        continue;
      if (received <= 0) {
        sent = false;
        break;
      }
      sent = conn_send(conn, buffer.data(), static_cast<size_t>(received));
      offset += received;
      remaining -= received;
    }
  }
  close(response.file_fd);
  return sent;
}

bool send_response(Conn &conn, const Request &request, const Response &response, bool keep_alive) {
  if (response.file_fd >= 0)
    return send_file(conn, request, response, keep_alive);
  const std::string head =
      serialize_head(response, static_cast<long long>(response.body.size()), keep_alive);
  if (request.method == Method::Head || response.body.empty())
    return conn_send(conn, head.data(), head.size());
  if (response.body.size() < kSmallResponseLimit) {
    const std::string full = head + response.body;
    return conn_send(conn, full.data(), full.size());
  }
  return conn_send(conn, head.data(), head.size()) &&
         conn_send(conn, response.body.data(), response.body.size());
}

void send_error(Conn &conn, int status, const char *code) {
  Request request;
  Response response;
  fail(response, status, code, status_text(status));
  send_response(conn, request, response, false);
}

void fill_session(Request &request) {
  const time_t now = time(nullptr);
  const auto cookie = request.headers.find("cookie");
  const std::string session_token =
      cookie == request.headers.end() ? std::string() : cookie_value(cookie->second, "aks");
  int approval_left = 0;
  const bool known = sessions().lookup(session_token, now, request.approved, approval_left);
  request.session_id = known ? session_token : "";
  request.authed = known || !sessions().pin_set();
  request.approved = request.approved || (request.authed && sessions().trust_all());
  const std::string device_token =
      cookie == request.headers.end() ? std::string() : cookie_value(cookie->second, "akd");
  DeviceTable::Device device;
  if (request.authed && !device_token.empty() && devices().lookup(device_token, now, &device)) {
    request.device_trusted = true;
    request.device_id = device.id;
  }
}

bool serve_request(Conn &conn, const char *client_ip, bool last_request) {
  size_t head_bytes = 0;
  Clock::time_point deadline = Clock::now() + std::chrono::seconds(kIdleTimeoutSec);
  bool head_started = !conn.input.empty();
  if (head_started)
    deadline = Clock::now() + std::chrono::seconds(kHeadTimeoutSec);
  while ((head_bytes = head_length(conn.input.data(), conn.input.size())) == 0) {
    if (conn.input.size() >= kMaxHead) {
      send_error(conn, 431, "headers_too_large");
      return false;
    }
    if (!receive_more(conn, deadline))
      return false;
    if (!head_started) {
      head_started = true;
      deadline = Clock::now() + std::chrono::seconds(kHeadTimeoutSec);
    }
  }
  if (head_bytes > kMaxHead) {
    send_error(conn, 431, "headers_too_large");
    return false;
  }

  Request request;
  request.conn = &conn;
  request.client_ip = client_ip;
  const HeadResult head = parse_head(std::string_view(conn.input.data(), head_bytes - 4), request);
  conn.input.erase(0, head_bytes);
  if (head.status != 0) {
    send_error(conn, head.status, head.code);
    return false;
  }
  bool keep_alive = head.keep_alive && !last_request;
  bool body_pending = request.content_length > 0;
  fill_session(request);

  Response response;
  const Route *route = nullptr;
  std::string allow;
  switch (global_router().match(request.method, request.path, &route, request.params, allow)) {
  case Router::Match::Found: {
    const char *error_code = "";
    const bool streamed = (route->guards & Streamed) != 0;
    if (const int status =
            check_guards(request, route->guards, sessions().pin_set(), &error_code)) {
      fail(response, status, error_code, status_text(status));
      break;
    }
    if (streamed) {
      const bool has_length = request.content_length > 0;
      const bool empty_allowed =
          (route->guards & Empty) != 0 && request.headers.count("content-length") != 0;
      if (!has_length && !empty_allowed) {
        fail(response, 411, "length_required", status_text(411));
        break;
      }
      if (!(route->guards & Large) && request.content_length > kMaxUpload) {
        fail(response, 413, "payload_too_large", status_text(413));
        break;
      }
      conn.body_remaining = request.content_length;
      conn.expect_continue = head.expect_continue;
      conn.continue_sent = false;
      request.body_fd = conn.fd;
    } else if (request.content_length > static_cast<long long>(kMaxJsonBody)) {
      fail(response, 413, "payload_too_large", status_text(413));
      break;
    } else if (body_pending) {
      if (head.expect_continue && !conn_send(conn, kContinueResponse, kContinueResponseSize))
        return false;
      const Clock::time_point body_deadline =
          Clock::now() + std::chrono::seconds(kBodyTimeoutSec);
      const size_t needed = static_cast<size_t>(request.content_length);
      while (conn.input.size() < needed)
        if (!receive_more(conn, body_deadline))
          return false;
      request.body.assign(conn.input, 0, needed);
      conn.input.erase(0, needed);
      body_pending = false;
    }
    route->handler(request, response);
    if (streamed)
      body_pending = conn.body_remaining > 0;
    break;
  }
  case Router::Match::WrongMethod:
    fail(response, 405, "method_not_allowed", status_text(405));
    response.headers.emplace_back("Allow", allow);
    break;
  case Router::Match::NotFound:
    if ((request.method == Method::Get || request.method == Method::Head) &&
        request.path.compare(0, 5, "/api/") != 0 && request.path != "/api" &&
        serve_static(request, response))
      break;
    fail(response, 404, "not_found", status_text(404));
    break;
  }

  if (conn.stream) {
    sse_run(conn);
    return false;
  }
  if (body_pending)
    keep_alive = false;
  return send_response(conn, request, response, keep_alive) && keep_alive;
}

void *connection_thread(void *arg) {
  ConnectionArgs *args = static_cast<ConnectionArgs *>(arg);
  Conn conn;
  conn.fd = args->fd;
  for (int request_count = 1;
       serve_request(conn, args->ip, request_count >= kMaxRequestsPerConn); ++request_count) {
  }
  {
    std::lock_guard<std::mutex> lock(server.mu);
    server.clients[args->slot] = -1;
    if (conn.stream)
      --server.stream_count;
  }
  close(args->fd);
  delete args;
  return nullptr;
}

void set_socket_options(int fd) {
  const timeval timeout{10, 0};
  setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof(timeout));
#ifdef SO_NOSIGPIPE
  const int enabled = 1;
  setsockopt(fd, SOL_SOCKET, SO_NOSIGPIPE, &enabled, sizeof(enabled));
#endif
}

bool accept_client(int listen_fd) {
  sockaddr_in peer{};
  socklen_t peer_length = sizeof(peer);
  int fd;
  do {
    peer_length = sizeof(peer);
    fd = accept(listen_fd, reinterpret_cast<sockaddr *>(&peer), &peer_length);
  } while (fd < 0 && errno == EINTR);
  if (fd < 0)
    return false;
  set_socket_options(fd);
  int slot = -1;
  {
    std::lock_guard<std::mutex> lock(server.mu);
    for (int i = 0; i < kMaxConns && slot < 0 && !server.stopping; ++i)
      if (server.clients[i] < 0)
        slot = i;
    if (slot >= 0)
      server.clients[slot] = fd;
  }
  if (slot < 0) {
    constexpr char kBusyResponse[] =
        "HTTP/1.1 503 Service Unavailable\r\nContent-Type: application/json\r\n"
        "Content-Length: 65\r\nRetry-After: 1\r\nConnection: close\r\n\r\n"
        "{\"error\":{\"code\":\"server_busy\",\"message\":\"Too many connections\"}}";
    send(fd, kBusyResponse, sizeof(kBusyResponse) - 1, kSendFlags | MSG_DONTWAIT);
    close(fd);
    return true;
  }
  ConnectionArgs *args = new ConnectionArgs{fd, slot, ""};
  inet_ntop(AF_INET, &peer.sin_addr, args->ip, sizeof(args->ip));
  pthread_attr_t attributes;
  pthread_attr_init(&attributes);
  pthread_attr_setstacksize(&attributes, kWorkerStackSize);
  pthread_attr_setdetachstate(&attributes, PTHREAD_CREATE_DETACHED);
  pthread_t thread;
  const int error = pthread_create(&thread, &attributes, connection_thread, args);
  pthread_attr_destroy(&attributes);
  if (error != 0) {
    {
      std::lock_guard<std::mutex> lock(server.mu);
      server.clients[slot] = -1;
    }
    close(fd);
    delete args;
  }
  return true;
}

int open_listener(int port, int *listen_fd) {
  const int fd = socket(AF_INET, SOCK_STREAM, 0);
  if (fd < 0)
    return errno;
  const int enabled = 1;
  setsockopt(fd, SOL_SOCKET, SO_REUSEADDR, &enabled, sizeof(enabled));
  sockaddr_in address{};
  address.sin_family = AF_INET;
  address.sin_addr.s_addr = htonl(INADDR_ANY);
  address.sin_port = htons(static_cast<uint16_t>(port));
  if (bind(fd, reinterpret_cast<sockaddr *>(&address), sizeof(address)) != 0 ||
      listen(fd, 16) != 0) {
    const int error = errno;
    close(fd);
    return error != 0 ? error : EIO;
  }
  *listen_fd = fd;
  return 0;
}

void close_listener() {
  std::lock_guard<std::mutex> lock(server.mu);
  if (server.listen_fd >= 0)
    close(server.listen_fd);
  server.listen_fd = -1;
}

// Rest Mode kills the listening socket, so a dead one is replaced here.
void *accept_loop(void *) {
  int failures = 0;
  for (;;) {
    int listen_fd;
    {
      std::lock_guard<std::mutex> lock(server.mu);
      if (server.stopping)
        break;
      if (server.listen_fd < 0)
        (void)open_listener(server.port, &server.listen_fd);
      listen_fd = server.listen_fd;
    }
    if (listen_fd < 0) {
      usleep(kReopenRetryMicros);
      continue;
    }
    pollfd descriptor{listen_fd, POLLIN, 0};
    const int ready = poll(&descriptor, 1, kAcceptPollMillis);
    if (ready < 0 && errno == EINTR)
      continue;
    if (ready == 0)
      continue;
    const bool dead =
        ready < 0 || (descriptor.revents & (POLLERR | POLLHUP | POLLNVAL)) != 0;
    if (!dead && accept_client(listen_fd)) {
      failures = 0;
      continue;
    }
    if (dead || ++failures >= kAcceptFailuresBeforeReopen) {
      close_listener();
      failures = 0;
    }
    usleep(kAcceptRetryMicros);
  }
  close_listener();
  std::lock_guard<std::mutex> lock(server.mu);
  server.accept_live = false;
  return nullptr;
}

}

bool conn_send(Conn &conn, const void *data, size_t length) {
  const char *cursor = static_cast<const char *>(data);
  while (length > 0) {
    const ssize_t written = send(conn.fd, cursor, length, kSendFlags);
    if (written < 0 && errno == EINTR)
      continue;
    if (written <= 0)
      return false;
    cursor += written;
    length -= static_cast<size_t>(written);
  }
  return true;
}

bool conn_peer_gone(Conn &conn) {
  char byte;
  const ssize_t received = recv(conn.fd, &byte, 1, MSG_PEEK | MSG_DONTWAIT);
  return received == 0 ||
         (received < 0 && errno != EAGAIN && errno != EWOULDBLOCK && errno != EINTR);
}

int sse_stream_count() {
  std::lock_guard<std::mutex> lock(server.mu);
  return server.stream_count;
}

bool conn_mark_stream(Conn &conn) {
  std::lock_guard<std::mutex> lock(server.mu);
  if (server.stream_count >= kMaxStreams)
    return false;
  ++server.stream_count;
  conn.stream = true;
  return true;
}

bool read_body(Request &request, void *buffer, size_t capacity, size_t *read) {
  *read = 0;
  if (!request.conn)
    return false;
  Conn &conn = *request.conn;
  if (conn.body_remaining <= 0 || capacity == 0)
    return true;
  if (conn.expect_continue && !conn.continue_sent) {
    conn.continue_sent = true;
    if (!conn_send(conn, kContinueResponse, kContinueResponseSize))
      return false;
  }
  if (conn.input.empty() &&
      !receive_more(conn, Clock::now() + std::chrono::seconds(kStreamChunkTimeoutSec)))
    return false;
  size_t available = conn.input.size() < capacity ? conn.input.size() : capacity;
  if (static_cast<long long>(available) > conn.body_remaining)
    available = static_cast<size_t>(conn.body_remaining);
  std::memcpy(buffer, conn.input.data(), available);
  conn.input.erase(0, available);
  conn.body_remaining -= static_cast<long long>(available);
  *read = available;
  return true;
}

int server_start(int port) {
  if (port < 0 || port > 65535)
    return EINVAL;
  std::lock_guard<std::mutex> lock(server.mu);
  if (server.accept_live)
    return EBUSY;
  int listen_fd = -1;
  if (const int error = open_listener(port, &listen_fd); error != 0)
    return error;
  server.port = port;
  server.listen_fd = listen_fd;
  server.stopping = false;
  pthread_t thread;
  const int error = pthread_create(&thread, nullptr, accept_loop, nullptr);
  if (error != 0) {
    close(listen_fd);
    server.listen_fd = -1;
    return error;
  }
  pthread_detach(thread);
  server.accept_live = true;
  return 0;
}

bool server_stop() {
  {
    std::lock_guard<std::mutex> lock(server.mu);
    if (!server.accept_live)
      return true;
    server.stopping = true;
    for (int fd : server.clients)
      if (fd >= 0)
        shutdown(fd, SHUT_RDWR);
  }
  sse_wake_all();
  for (int attempt = 0; attempt < kStopWaitAttempts; ++attempt) {
    {
      std::lock_guard<std::mutex> lock(server.mu);
      if (!server.accept_live)
        return true;
    }
    usleep(kStopWaitMicros);
  }
  return false;
}
}
