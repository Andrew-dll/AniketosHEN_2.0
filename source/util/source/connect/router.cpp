#include "connect/server_internal.hpp"

namespace web {
namespace {

std::vector<std::string_view> split_path(std::string_view path) {
  std::vector<std::string_view> segments;
  if (!path.empty() && path.front() == '/')
    path.remove_prefix(1);
  for (;;) {
    const size_t slash = path.find('/');
    segments.push_back(path.substr(0, slash));
    if (slash == std::string_view::npos)
      break;
    path.remove_prefix(slash + 1);
  }
  return segments;
}

bool is_param_segment(std::string_view segment) {
  return segment.size() > 2 && segment.front() == '{' && segment.back() == '}';
}

bool has_allow_method(const std::string &allow, std::string_view method) {
  size_t start = 0;
  while (start <= allow.size()) {
    const size_t comma = allow.find(',', start);
    const size_t end = comma == std::string::npos ? allow.size() : comma;
    std::string_view token(allow.data() + start, end - start);
    while (!token.empty() && token.front() == ' ')
      token.remove_prefix(1);
    while (!token.empty() && token.back() == ' ')
      token.remove_suffix(1);
    if (token == method)
      return true;
    if (comma == std::string::npos)
      break;
    start = comma + 1;
  }
  return false;
}

void add_allow_method(std::string &allow, const char *method) {
  if (has_allow_method(allow, method))
    return;
  if (!allow.empty())
    allow += ", ";
  allow += method;
}
}

void Router::add(Method method, const char *pattern, unsigned guards, Handler handler) {
  Route entry{method, {}, guards, std::move(handler)};
  for (std::string_view segment : split_path(pattern))
    entry.segments.emplace_back(segment);
  routes_.push_back(std::move(entry));
}

Router::Match Router::match(Method method, std::string_view raw_path, const Route **route,
                            std::map<std::string, std::string> &params,
                            std::string &allow) const {
  const std::vector<std::string_view> path_segments = split_path(raw_path);
  const Route *best = nullptr;
  int best_literals = -1;
  bool path_known = false;
  params.clear();
  allow.clear();
  *route = nullptr;
  for (const Route &candidate : routes_) {
    if (candidate.segments.size() != path_segments.size())
      continue;
    int literals = 0;
    bool fits = true;
    for (size_t i = 0; fits && i < path_segments.size(); ++i) {
      if (is_param_segment(candidate.segments[i])) {
        fits = !path_segments[i].empty();
      } else if (candidate.segments[i] == path_segments[i]) {
        ++literals;
      } else {
        fits = false;
      }
    }
    if (!fits)
      continue;
    path_known = true;
    const bool method_matches =
        candidate.method == method || (method == Method::Head && candidate.method == Method::Get);
    if (!method_matches) {
      add_allow_method(allow, method_name(candidate.method));
      if (candidate.method == Method::Get)
        add_allow_method(allow, "HEAD");
      continue;
    }
    if (literals > best_literals) {
      best = &candidate;
      best_literals = literals;
    }
  }
  if (!best)
    return path_known ? Match::WrongMethod : Match::NotFound;
  std::map<std::string, std::string> decoded;
  for (size_t i = 0; i < path_segments.size(); ++i) {
    if (!is_param_segment(best->segments[i]))
      continue;
    std::string value;
    if (!url_decode(path_segments[i], value, false))
      return Match::NotFound;
    const std::string &segment = best->segments[i];
    decoded[segment.substr(1, segment.size() - 2)] = std::move(value);
  }
  params = std::move(decoded);
  *route = best;
  return Match::Found;
}

Router &global_router() {
  static Router router;
  return router;
}

void route(Method method, const char *pattern, unsigned guards, Handler handler) {
  global_router().add(method, pattern, guards, std::move(handler));
}
}
