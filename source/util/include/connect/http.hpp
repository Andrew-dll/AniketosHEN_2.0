#pragma once

#include <cstddef>
#include <functional>
#include <map>
#include <string>
#include <utility>
#include <vector>

struct cJSON;

namespace web {

enum class Method { Get, Post, Put, Patch, Delete, Head };

struct Conn;

struct Request {
  Method method = Method::Get;
  std::string path;
  std::map<std::string, std::string> params;
  std::map<std::string, std::string> query;
  std::map<std::string, std::string> headers;
  std::string body;
  int body_fd = -1;
  long long content_length = 0;
  std::string client_ip;
  bool authed = false;
  bool approved = false;
  bool device_trusted = false;
  std::string device_id;
  std::string session_id;
  Conn *conn = nullptr;
};

struct Response {
  int status = 200;
  std::string content_type = "application/json";
  std::string body;
  std::vector<std::pair<std::string, std::string>> headers;
  int file_fd = -1;
  long long file_offset = 0;
  long long file_length = 0;
};

using Handler = std::function<void(Request &, Response &)>;

enum Guard : unsigned {
  Public = 0,
  Authed = 1,
  Mutating = 2,
  Dangerous = 4,
  Streamed = 8,
  Large = 16,
  Empty = 32
};

void route(Method, const char *pattern, unsigned guards, Handler);
void register_api_routes();

void ok(Response &, cJSON *data, int status = 200);
void fail(Response &, int status, const char *code, const char *message);

bool read_body(Request &, void *buf, size_t n, size_t *got);

void sse_broadcast(const char *event, const std::string &json);
int sse_stream_count();

void session_login(Request &, Response &);
void session_logout(Request &, Response &);
void session_info(Request &, Response &);
bool pin_set();
bool trust_all();
void session_approve(const std::string &session_id, int ttl_seconds);

}
