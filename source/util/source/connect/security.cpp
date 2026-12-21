#include "connect/server_internal.hpp"

namespace web {
namespace {

std::string to_lower(std::string_view text) {
  std::string lowered(text);
  for (char &c : lowered)
    if (c >= 'A' && c <= 'Z')
      c = static_cast<char>(c - 'A' + 'a');
  return lowered;
}

bool ends_with(const std::string &text, std::string_view suffix) {
  return text.size() >= suffix.size() &&
         text.compare(text.size() - suffix.size(), suffix.size(), suffix) == 0;
}

bool is_port(std::string_view port) {
  if (port.empty() || port.size() > 5)
    return false;
  unsigned value = 0;
  for (char c : port) {
    if (c < '0' || c > '9')
      return false;
    value = value * 10 + static_cast<unsigned>(c - '0');
  }
  return value > 0 && value <= 65535;
}

bool is_ipv6_literal(std::string_view host) {
  if (host.size() < 4 || host.front() != '[')
    return false;
  const size_t close = host.find(']');
  if (close == std::string_view::npos || close == 1)
    return false;
  const std::string_view address = host.substr(1, close - 1);
  if (address.find(':') == std::string_view::npos ||
      address.find_first_not_of("0123456789abcdefABCDEF:.%") != std::string_view::npos)
    return false;
  if (close + 1 == host.size())
    return true;
  return host[close + 1] == ':' && is_port(host.substr(close + 2));
}

bool is_ipv4(const std::string &host) {
  int parts = 0;
  int value = 0;
  int digits = 0;
  for (char c : host) {
    if (c == '.') {
      if (digits == 0 || value > 255)
        return false;
      ++parts;
      value = 0;
      digits = 0;
    } else if (c >= '0' && c <= '9' && digits < 3) {
      value = value * 10 + (c - '0');
      ++digits;
    } else {
      return false;
    }
  }
  return digits > 0 && parts == 3 && value <= 255;
}
}

bool host_allowed(std::string_view host) {
  if (host.empty())
    return true;
  if (host.front() == '[')
    return is_ipv6_literal(host);
  std::string_view host_name = host;
  const size_t colon = host_name.find(':');
  if (colon != std::string_view::npos) {
    if (!is_port(host_name.substr(colon + 1)))
      return false;
    host_name = host_name.substr(0, colon);
  }
  std::string lowered = to_lower(host_name);
  if (!lowered.empty() && lowered.back() == '.')
    lowered.pop_back();
  if (lowered.empty() ||
      lowered.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-.") != std::string::npos)
    return false;
  if (is_ipv4(lowered) || lowered.find('.') == std::string::npos)
    return true;
  for (const char *suffix : {".localhost", ".local", ".lan", ".home", ".home.arpa", ".internal"})
    if (ends_with(lowered, suffix))
      return true;
  return false;
}

bool origin_matches(std::string_view origin, std::string_view host) {
  constexpr std::string_view kScheme = "http://";
  return origin.size() > kScheme.size() &&
         to_lower(origin.substr(0, kScheme.size())) == kScheme &&
         to_lower(origin.substr(kScheme.size())) == to_lower(host);
}

int check_guards(const Request &req, unsigned guards, bool pin_is_set, const char **code) {
  if (guards & Dangerous)
    guards |= Authed | Mutating;
  const auto find_header = [&req](const char *name) -> const std::string * {
    const auto it = req.headers.find(name);
    return it == req.headers.end() ? nullptr : &it->second;
  };
  const std::string *host = find_header("host");
  const std::string_view host_value = host ? std::string_view(*host) : std::string_view{};
  if (!host_allowed(host_value)) {
    *code = "forbidden_host";
    return 403;
  }
  if (const std::string *site = find_header("sec-fetch-site");
      site && *site == "cross-site") {
    *code = "forbidden";
    return 403;
  }
  if ((guards & Authed) && pin_is_set && !req.authed) {
    *code = "unauthorized";
    return 401;
  }
  if ((guards & Mutating) || (req.method != Method::Get && req.method != Method::Head)) {
    const std::string *ak = find_header("x-ak");
    const std::string *origin = find_header("origin");
    if (!ak || *ak != "1" || (origin && !origin_matches(*origin, host_value))) {
      *code = "forbidden";
      return 403;
    }
  }
  if ((guards & Dangerous) && !pin_is_set && !req.approved) {
    *code = "approval_required";
    return 403;
  }
  return 0;
}

bool RateLimiter::allow(const std::string &ip, time_t now, int &retry_in) {
  std::lock_guard<std::mutex> lock(mu_);
  Entry *slot = nullptr;
  for (Entry &entry : entries_) {
    if (entry.ip == ip) {
      slot = &entry;
      break;
    }
  }
  if (!slot) {
    slot = &entries_[0];
    for (Entry &entry : entries_)
      if (entry.start < slot->start)
        slot = &entry;
    *slot = Entry{ip, now, 0};
  }
  if (slot->hits == 0 || now < slot->start || now - slot->start >= window_)
    *slot = Entry{ip, now, 0};
  if (++slot->hits <= max_)
    return true;
  retry_in = static_cast<int>(slot->start + window_ - now);
  if (retry_in < 1)
    retry_in = 1;
  return false;
}
}
