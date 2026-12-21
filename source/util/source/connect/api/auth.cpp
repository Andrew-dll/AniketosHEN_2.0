#include "connect/api.hpp"
#include "connect/http.hpp"

namespace web::api {

void register_auth() {
  route(Method::Get, "/api/v1/session", Public, session_info);
  route(Method::Post, "/api/v1/session", Mutating, session_login);
  route(Method::Delete, "/api/v1/session", Mutating, session_logout);
}

}
