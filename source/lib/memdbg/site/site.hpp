#pragma once

#include "server/http.hpp"

#include <string>
#include <string_view>

namespace memdbg::site {

constexpr std::string_view kPrefix = "/api/v1/memdbg";

std::string api_path(std::string_view site_path);

const char *error_code(int status);

http::Response to_site(const http::Response &reply);

}
