#include "memdbg/test.hpp"
#include "server/http.hpp"

#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

using namespace memdbg::http;

static ParseResult parse_heap_copy(const std::string &wire, Request &out, Limits limits = {}) {
  const std::vector<char> copy(wire.begin(), wire.end());
  const std::string_view view = copy.empty() ? std::string_view() : std::string_view(copy.data(), copy.size());
  return parse_request(view, limits, out);
}

static int status_for(const std::string &wire, Limits limits = {}) {
  Request request;
  const ParseResult result = parse_heap_copy(wire, request, limits);
  if (result.state == ParseState::Error) return result.status;
  if (result.state == ParseState::Complete) return 200;
  return 0;
}

static void test_parser() {
  Request request;
  const std::string valid_request = "POST /api/v1/table/7?session=s1&x=a%20b+c&flag&e= HTTP/1.1\r\n"
                                    "Host: ps5:9050\r\n"
                                    "Content-Type: application/json\r\n"
                                    "Content-Length:  5 \r\n\r\n"
                                    "helloEXTRA";
  CHECK(parse_heap_copy(valid_request, request).state == ParseState::Complete);
  CHECK(request.method == "POST" && request.path == "/api/v1/table/7" && request.body == "hello");
  CHECK(request.query.size() == 4 && *request.query_value("session") == "s1" && *request.query_value("x") == "a b c");
  CHECK(*request.query_value("flag") == "" && *request.query_value("e") == "" && !request.query_value("nope"));
  CHECK(*request.header("content-type") == "application/json" && *request.header("host") == "ps5:9050");

  CHECK(parse_heap_copy("GET /a%2Fb%41 HTTP/1.0\r\n\r\n", request).state == ParseState::Complete &&
        request.path == "/a/bA");
  CHECK(parse_heap_copy("OPTIONS * HTTP/1.1\r\n\r\n", request).state == ParseState::Complete && request.path == "*");
  CHECK(parse_heap_copy("GET /x?a=1#frag HTTP/1.1\r\n\r\n", request).state == ParseState::Complete &&
        *request.query_value("a") == "1");

  const std::string complete_request = valid_request.substr(0, valid_request.size() - 5);
  for (size_t cut = 0; cut < complete_request.size(); cut++)
    CHECK(status_for(complete_request.substr(0, cut)) == 0);

  for (const char *invalid_request : {
           "\r\n\r\n",
           "GET\r\n\r\n",
           "GET /\r\n\r\n",
           "GET / HTTP/1.1 extra\r\n\r\n",
           " GET / HTTP/1.1\r\n\r\n",
           "get / HTTP/1.1\r\n\r\n",
           "G\x01T / HTTP/1.1\r\n\r\n",
           "ABCDEFGHIJKLMNOPQRS / HTTP/1.1\r\n\r\n",
           "GET x HTTP/1.1\r\n\r\n",
           "GET http://host/ HTTP/1.1\r\n\r\n",
           "GET /a\tb HTTP/1.1\r\n\r\n",
           "GET /%zz HTTP/1.1\r\n\r\n",
           "GET /% HTTP/1.1\r\n\r\n",
           "GET /%4 HTTP/1.1\r\n\r\n",
           "GET /%00 HTTP/1.1\r\n\r\n",
           "GET /?a=%0 HTTP/1.1\r\n\r\n",
           "GET /?%=1 HTTP/1.1\r\n\r\n",
           "GET / FTP/1.1\r\n\r\n",
           "GET / HTTP/1.1\r\nNoColon\r\n\r\n",
           "GET / HTTP/1.1\r\n: empty\r\n\r\n",
           "GET / HTTP/1.1\r\nBad Name: x\r\n\r\n",
           "GET / HTTP/1.1\r\n folded: x\r\n\r\n",
           "GET / HTTP/1.1\r\nA: b\x01\r\n\r\n",
           "GET / HTTP/1.1\r\nA: b\nC: d\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: -1\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 1x\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length:\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 0x10\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 99999999999999999999999999\r\n\r\n",
           "POST / HTTP/1.1\r\nContent-Length: 1\r\nContent-Length: 2\r\n\r\nab",
       })
    CHECK(status_for(invalid_request) == 400);
  CHECK(status_for(std::string("GET /a\0b HTTP/1.1\r\n\r\n", 22)) == 400);
  CHECK(status_for("GET / HTTP/2.0\r\n\r\n") == 505);
  CHECK(status_for("POST / HTTP/1.1\r\nTransfer-Encoding: chunked\r\n\r\n") == 501);
  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 2\r\nContent-Length: 2\r\n\r\nab") == 200);

  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 1048577\r\n\r\n") == 413);
  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 999999999999999999\r\n\r\n") == 413);
  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 1048576\r\n\r\n") == 0);
  CHECK(status_for("GET /" + std::string(9000, 'a')) == 431);
  CHECK(status_for("GET /" + std::string(9000, 'a') + " HTTP/1.1\r\n\r\n") == 431);
  CHECK(status_for("GET / HTTP/1.1\r\nA: " + std::string(8000, 'b')) == 0);
  CHECK(status_for(std::string(100000, '\n')) == 431);
  std::string many_headers = "GET / HTTP/1.1\r\n";
  for (int i = 0; i < 65; i++) many_headers += "H: v\r\n";
  CHECK(status_for(many_headers + "\r\n") == 431);
  Limits tiny_limits;
  tiny_limits.max_body_bytes = 4;
  tiny_limits.max_header_bytes = 64;
  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 5\r\n\r\nhello", tiny_limits) == 413);
  CHECK(status_for("POST / HTTP/1.1\r\nContent-Length: 4\r\n\r\nhell", tiny_limits) == 200);

  uint32_t random_state = 12345;
  const auto next_random = [&random_state] { return random_state = random_state * 1664525u + 1013904223u; };
  int outcome_counts[3] = {0, 0, 0};
  for (int round = 0; round < 20000; round++) {
    std::string wire = valid_request;
    const int edits = 1 + static_cast<int>(next_random() % 4);
    for (int i = 0; i < edits; i++) {
      const size_t at = next_random() % wire.size();
      switch (next_random() % 4) {
      case 0:
        wire[at] = static_cast<char>(next_random());
        break;
      case 1:
        wire.erase(at, 1 + next_random() % 8);
        break;
      case 2:
        wire.insert(at, 1 + next_random() % 3, "\r\n%: ?&=\0 "[next_random() % 10]);
        break;
      default:
        wire.resize(at);
        break;
      }
      if (wire.empty()) wire = "G";
    }
    Request mutated_request;
    outcome_counts[static_cast<int>(parse_heap_copy(wire, mutated_request).state)]++;
  }
  CHECK(outcome_counts[0] > 0 && outcome_counts[1] > 0 && outcome_counts[2] > 0);
  for (int round = 0; round < 2000; round++) {
    std::string noise(next_random() % 300, ' ');
    for (char &c : noise) c = static_cast<char>(next_random() >> 8);
    Request noise_request;
    parse_heap_copy(noise, noise_request);
    parse_heap_copy(noise + "\r\n\r\n", noise_request);
  }
}

static void test_router() {
  Router router;
  const auto make_reply = [](const char *text) {
    return [text](const Request &request) {
      Response response;
      response.body = text;
      if (const std::string *id = request.param("id")) response.body += ":" + *id;
      return response;
    };
  };
  router.add("GET", "/api/v1/table", make_reply("list"));
  router.add("POST", "/api/v1/table", make_reply("add"));
  router.add("GET", "/api/v1/table/export", make_reply("export"));
  router.add("PATCH", "/api/v1/table/{id}", make_reply("patch"));
  router.add("DELETE", "/api/v1/table/{id}", make_reply("delete"));
  const auto dispatch = [&router](const char *method, const char *path) {
    Request request;
    request.method = method;
    request.path = path;
    return router.dispatch(request);
  };
  CHECK(dispatch("GET", "/api/v1/table").body == "list" && dispatch("POST", "/api/v1/table").body == "add");
  CHECK(dispatch("GET", "/api/v1/table/export").body == "export");
  CHECK(dispatch("PATCH", "/api/v1/table/17").body == "patch:17");
  CHECK(dispatch("DELETE", "/api/v1/table/a b").body == "delete:a b");
  CHECK(dispatch("GET", "/api/v1/table/17").status == 405);
  CHECK(dispatch("PUT", "/api/v1/table").status == 405);
  const Response not_allowed = dispatch("PUT", "/api/v1/table/1");
  CHECK(not_allowed.headers.size() == 1 && not_allowed.headers[0].second == "PATCH, DELETE, OPTIONS");
  CHECK(not_allowed.body == "{\"error\":\"method not allowed\"}");
  for (const char *path : {"/", "", "/api", "/api/v1/table/", "/api/v1/table/1/2", "/api/v1/tablex",
                           "//api/v1/table", "/api/v1/table//", "*", "api/v1/table"})
    CHECK(dispatch("GET", path).status == 404);
  CHECK(dispatch("PATCH", "/api/v1/table/").status == 404);
  CHECK(dispatch("OPTIONS", "/api/v1/table/3").status == 204 && dispatch("OPTIONS", "*").status == 204);
  CHECK(dispatch("OPTIONS", "/anything").body.empty());
}

static void test_serialize() {
  const std::string wire = serialize_response(error_response(404, "no \"such\" thing"));
  CHECK(wire.rfind("HTTP/1.1 404 Not Found\r\n", 0) == 0);
  CHECK(wire.find("Content-Type: application/json\r\n") != std::string::npos);
  CHECK(wire.find("Content-Length: 29\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Origin: *\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Methods: GET, POST, PATCH, DELETE, OPTIONS\r\n") != std::string::npos);
  CHECK(wire.find("Access-Control-Allow-Headers: Content-Type\r\n") != std::string::npos);
  CHECK(wire.find("Connection: close\r\n") != std::string::npos);
  CHECK(wire.substr(wire.size() - 33) == "\r\n\r\n{\"error\":\"no \\\"such\\\" thing\"}");
  Response empty_response;
  empty_response.status = 204;
  const std::string preflight = serialize_response(empty_response);
  CHECK(preflight.find("Content-Type: ") == std::string::npos);
  CHECK(preflight.find("Content-Length: 0\r\n") != std::string::npos);
  CHECK(std::string(status_text(999)) == "Unknown");
}

TEST_MAIN({
  test_parser();
  test_router();
  test_serialize();
})
